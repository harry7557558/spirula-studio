#include "cluster/jobs/TaskFields.h"

#include "data/JsonWrite.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace spirula::cluster {
namespace {

using Type = JsonValue::Type;
using namespace jobs_detail;
constexpr std::size_t kTaskBytes = 16 * 1024;
constexpr std::size_t kDetailBytes = 4096;

[[noreturn]] void bad(const char* why) { throw std::invalid_argument(why); }
bool digit(char c) { return c >= '0' && c <= '9'; }

bool utf8(std::string_view text) {
    for (std::size_t i = 0; i < text.size();) {
        auto byte = static_cast<unsigned char>(text[i++]);
        if (byte < 0x80) continue;
        unsigned n = byte < 0xe0 ? 1u : byte < 0xf0 ? 2u : 3u;
        if (byte < 0xc2 || byte > 0xf4 || n > text.size() - i) return false;
        unsigned cp = byte & (0x7fu >> (n + 1));
        for (unsigned j = 0; j < n; ++j) {
            byte = static_cast<unsigned char>(text[i++]);
            if ((byte & 0xc0u) != 0x80u) return false;
            cp = (cp << 6) | (byte & 0x3fu);
        }
        const unsigned min[] = {0, 0x80, 0x800, 0x10000};
        if (cp < min[n] || cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff)) return false;
    }
    return true;
}

// Json.h accepts Python extensions and strtod syntax for dataset compatibility.
// The wire accepts only JSON tokens; object/schema checks follow parsing.
void check_tokens(std::string_view bytes) {
    if (!utf8(bytes)) bad("non-UTF-8 job record");
    for (std::size_t i = 0; i < bytes.size();) {
        const char c = bytes[i++];
        if (c == '"') {
            bool closed = false;
            while (i < bytes.size()) {
                const char ch = bytes[i++];
                if (static_cast<unsigned char>(ch) < 0x20) bad("unescaped JSON control byte");
                if (ch == '"') { closed = true; break; }
                if (ch == '\\' && i < bytes.size()) {
                    if (static_cast<unsigned char>(bytes[i++]) < 0x20) bad("bad JSON escape");
                }
            }
            if (!closed) bad("unclosed JSON string");
        } else if (c == '-' || digit(c)) {
            if (c == '-' && (i == bytes.size() || !digit(bytes[i++]))) bad("invalid JSON number");
            if (bytes[i - 1] != '0') while (i < bytes.size() && digit(bytes[i])) ++i;
            const auto digits = [&] {
                const auto start = i;
                while (i < bytes.size() && digit(bytes[i])) ++i;
                if (start == i) bad("invalid JSON number");
            };
            if (i < bytes.size() && bytes[i] == '.') { ++i; digits(); }
            if (i < bytes.size() && (bytes[i] == 'e' || bytes[i] == 'E')) {
                ++i;
                if (i < bytes.size() && (bytes[i] == '+' || bytes[i] == '-')) ++i;
                digits();
            }
            if (i < bytes.size() && std::string_view(",]} \t\r\n").find(bytes[i]) == std::string_view::npos)
                bad("invalid JSON number suffix");
        } else if (c == 't' || c == 'f' || c == 'n') {
            const std::string_view word = c == 't' ? "rue" : c == 'f' ? "alse" : "ull";
            if (bytes.substr(i, word.size()) != word) bad("invalid JSON literal");
            i += word.size();
        } else if (std::string_view("{}[],: \t\r\n").find(c) == std::string_view::npos) {
            bad("invalid JSON token");
        }
    }
}

constexpr const char* kKinds[] = {"train", "mesh", "extract", "match", "geometry", "mask", "map",
                                  "partition_split", "partition_merge", "evaluate", "benchmark"};
constexpr const char* kOutcomes[] = {"completed", "stopped", "work_error", "infrastructure_error"};

template<class E, std::size_t N>
const char* name(E value, const char* const (&names)[N]) {
    const auto i = static_cast<std::size_t>(value);
    if (i >= N) bad("unknown job enum value");
    return names[i];
}

template<class E, std::size_t N>
E named(const std::string& value, const char* const (&names)[N]) {
    for (std::size_t i = 0; i < N; ++i)
        if (value == names[i]) return static_cast<E>(i);
    bad("unknown job enum name");
}

void write_attempt(JsonWriter& w, const Attempt& attempt) {
    w.object().field("job", attempt.job).field("task", attempt.task)
        .field("number", static_cast<int>(attempt.number)).end();
}
Attempt read_attempt(const JsonValue& value) {
    check_fields(value, {"job", "task", "number"});
    return {field(value, "job", Type::String).str, field(value, "task", Type::String).str,
            count(field(value, "number", Type::Number), kMaxAttempts)};
}

void write_blob(JsonWriter& w, const Blob& blob) {
    validate_blob(blob);
    // JsonValue is double-backed. The wire keeps byte counts lossless across all platforms.
    w.object().field("sha256", blob.sha256).field("size", std::to_string(blob.size)).end();
}
Blob read_blob(const JsonValue& value) {
    check_fields(value, {"sha256", "size"});
    Blob blob{field(value, "sha256", Type::String).str, decimal(field(value, "size", Type::String))};
    validate_blob(blob);
    return blob;
}
const JsonValue& required(const JsonValue& value, const char* key) {
    const auto* found = value.find(key);
    if (!found) bad("missing job field");
    return *found;
}
std::optional<Blob> optional_blob(const JsonValue& value) {
    return value.is_null() ? std::nullopt : std::optional<Blob>(read_blob(value));
}

void validate_task(const TaskSpec& task) {
    validate_attempt(task.attempt);
    validate_blob(task.manifest);
    if (task.probes) validate_blob(*task.probes);
    if (task.needs.cores == 0 || task.needs.cores > 65535 || (!task.needs.gpu && task.needs.vram_bytes))
        bad("invalid task resources");
    validate_settings(task);
}

void validate_result(const TaskResult& result) {
    validate_attempt(result.attempt);
    name(result.outcome, kOutcomes);
    if (result.manifest) validate_blob(*result.manifest);
    if ((result.outcome == Outcome::Completed && !result.manifest) ||
        ((result.outcome == Outcome::WorkError || result.outcome == Outcome::InfrastructureError) &&
         result.manifest)) bad("result manifest does not match outcome");
    if (result.detail.size() > kDetailBytes || !utf8(result.detail) ||
        result.detail.find('\0') != std::string::npos) bad("invalid result detail");
}

struct Option {
    const char* name;
    enum Kind { Path, Bool, Integer, Real, Choice } kind;
    double low = 0, high = 0;
    std::string_view choices{};
};
using Opt = Option;

// Required settings are checked below. No output location, argv, environment,
// executable, or arbitrary string is a setting.
constexpr Option train[] = {{"train_config", Opt::Path}, {"part", Opt::Integer, 0, 253}};
constexpr Option mesh[] = {{"checkpoint", Opt::Path}, {"format", Opt::Choice, 0, 0, "ply|obj|glb"}};
constexpr Option stage[] = {{"stage_config", Opt::Path}};
constexpr Option partition[] = {{"parts", Opt::Integer, 2, 254}};
constexpr Option split[] = {partition[0], {"train_config", Opt::Path}};
constexpr Option evaluate[] = {{"train_config", Opt::Path}};
constexpr Option benchmark[] = {{"capability", Opt::Choice, 0, 0,
    "network|disk|train|extract|match|geometry|mask|mesh"},
    {"target", Opt::Integer, 0, 1023}, {"device", Opt::Integer, 0, 1023}};

struct Options { const Option* begin; const Option* end; };
template<std::size_t N> constexpr Options options(const Option (&array)[N]) { return {array, array + N}; }

constexpr Options schemas[] = {options(train), options(mesh), options(stage), options(stage),
    options(stage), options(stage), options(stage), options(split), options(partition),
    options(evaluate), options(benchmark)};

bool choice(std::string_view choices, std::string_view value) {
    for (;;) {
        const auto sep = choices.find('|');
        if (choices.substr(0, sep) == value) return true;
        if (sep == std::string_view::npos) return false;
        choices.remove_prefix(sep + 1);
    }
}

} // namespace

namespace jobs_detail {

void validate_id(std::string_view id) {
    if (id.empty() || id.size() > 64 || !std::all_of(id.begin(), id.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || digit(c) || c == '-' || c == '_';
    })) bad("invalid job or task ID");
}
void validate_attempt(const Attempt& attempt) {
    validate_id(attempt.job);
    validate_id(attempt.task);
    if (!attempt.number || attempt.number > kMaxAttempts) bad("invalid attempt number");
}
JsonValue parse_record(std::string_view bytes, std::size_t limit) {
    if (bytes.empty() || bytes.size() > limit) bad("invalid job record size");
    check_tokens(bytes);
    return json_parse(std::string(bytes));
}
void check_fields(const JsonValue& value, std::initializer_list<std::string_view> fields) {
    if (!value.is_object() || value.obj.size() != fields.size()) bad("wrong job schema");
    for (auto key : fields) {
        if (std::count_if(value.obj.begin(), value.obj.end(), [&](const auto& item) { return item.first == key; }) != 1)
            bad("unknown or duplicate job field");
    }
}
const JsonValue& field(const JsonValue& value, const char* key, Type type) {
    const auto& found = required(value, key);
    if (found.type != type) bad("wrong job field type");
    return found;
}
std::uint64_t decimal(const JsonValue& value) {
    std::uint64_t n = 0;
    const auto end = value.str.data() + value.str.size();
    const auto parsed = std::from_chars(value.str.data(), end, n);
    if (parsed.ec != std::errc{} || parsed.ptr != end || (value.str.size() > 1 && value.str[0] == '0'))
        bad("invalid decimal job field");
    return n;
}
unsigned count(const JsonValue& value, unsigned limit) {
    if (!std::isfinite(value.num) || value.num < 0 || value.num > limit || std::floor(value.num) != value.num)
        bad("invalid integer job field");
    return static_cast<unsigned>(value.num);
}

void validate_settings(const TaskSpec& task, const std::function<void(std::string_view)>& check_path) {
    name(task.kind, kKinds);
    const auto schema = schemas[static_cast<std::size_t>(task.kind)];
    if (schema.begin == train || schema.begin == evaluate) field(task.settings, "train_config", Type::String);
    if (schema.begin == mesh) {
        check_fields(task.settings, {"checkpoint", "format"});
        if (field(task.settings, "checkpoint", Type::String).str != "splat.ply") bad("invalid mesh checkpoint");
        if (task.attempt.task != "mesh" || task.probes || !task.needs.gpu) bad("invalid mesh task");
    }
    if (schema.begin == partition) check_fields(task.settings, {"parts"});
    if (schema.begin == split) check_fields(task.settings, {"parts", "train_config"});
    if (schema.begin == stage) {
        check_fields(task.settings, {"stage_config"});
        if (field(task.settings, "stage_config", Type::String).str != "stage.json") bad("invalid dataset stage config");
    }
    if (!task.settings.is_object() || task.settings.obj.size() > static_cast<std::size_t>(schema.end - schema.begin))
        bad("invalid task settings object");
    for (const auto& [key, val] : task.settings.obj) {
        const auto* option = std::find_if(schema.begin, schema.end, [&](const auto& opt) { return key == opt.name; });
        if (option == schema.end || std::count_if(task.settings.obj.begin(), task.settings.obj.end(),
            [&](const auto& item) { return item.first == key; }) != 1) bad("unknown or duplicate task option");
        switch (option->kind) {
        case Opt::Path:
            if (val.type != Type::String || val.str.size() > 1024 || !utf8(val.str)) bad("invalid task path");
            validate_manifest({{val.str, task.manifest}});
            if (check_path) check_path(val.str);
            break;
        case Opt::Bool:
            if (val.type != Type::Bool) bad("invalid boolean task option");
            break;
        case Opt::Integer:
        case Opt::Real:
            if (val.type != Type::Number || !std::isfinite(val.num) || val.num < option->low ||
                val.num > option->high || (option->kind == Opt::Integer && std::floor(val.num) != val.num))
                bad("invalid numeric task option");
            break;
        case Opt::Choice:
            if (val.type != Type::String || !choice(option->choices, val.str)) bad("invalid task option value");
            break;
        }
    }
}

} // namespace jobs_detail

const char* task_kind_name(TaskKind kind) { return name(kind, kKinds); }

std::string encode_task(const TaskSpec& task) {
    validate_task(task);
    JsonWriter w(false);
    w.object().key("attempt"); write_attempt(w, task.attempt);
    w.field("kind", task_kind_name(task.kind)).key("manifest"); write_blob(w, task.manifest);
    w.key("probes");
    if (task.probes) write_blob(w, *task.probes); else w.raw("null");
    w.key("needs").object().field("disk_bytes", std::to_string(task.needs.disk_bytes))
        .field("ram_bytes", std::to_string(task.needs.ram_bytes))
        .field("vram_bytes", std::to_string(task.needs.vram_bytes))
        .field("cores", static_cast<int>(task.needs.cores)).field("gpu", task.needs.gpu).end().key("settings");
    json_write(w, task.settings);
    auto out = w.end().str();
    if (out.size() > kTaskBytes) bad("oversize encoded task");
    return out;
}
TaskSpec decode_task(std::string_view bytes) {
    auto value = parse_record(bytes, kTaskBytes);
    check_fields(value, {"attempt", "kind", "manifest", "probes", "needs", "settings"});
    const auto& needs = field(value, "needs", Type::Object);
    check_fields(needs, {"disk_bytes", "ram_bytes", "vram_bytes", "cores", "gpu"});
    TaskSpec task{read_attempt(field(value, "attempt", Type::Object)),
        named<TaskKind>(field(value, "kind", Type::String).str, kKinds),
        read_blob(field(value, "manifest", Type::Object)), optional_blob(required(value, "probes")),
        {decimal(field(needs, "disk_bytes", Type::String)), decimal(field(needs, "ram_bytes", Type::String)),
         decimal(field(needs, "vram_bytes", Type::String)), count(field(needs, "cores", Type::Number), 65535),
         field(needs, "gpu", Type::Bool).b}, std::move(*std::find_if(value.obj.begin(), value.obj.end(),
            [](const auto& item) { return item.first == "settings"; })).second};
    validate_task(task);
    return task;
}

std::string encode_result(const TaskResult& result) {
    validate_result(result);
    JsonWriter w(false);
    w.object().key("attempt"); write_attempt(w, result.attempt);
    w.field("outcome", name(result.outcome, kOutcomes)).key("manifest");
    if (result.manifest) write_blob(w, *result.manifest); else w.raw("null");
    auto out = w.field("detail", result.detail).end().str();
    if (out.size() > kTaskBytes) bad("oversize encoded result");
    return out;
}
TaskResult decode_result(std::string_view bytes) {
    const auto value = parse_record(bytes, kTaskBytes);
    check_fields(value, {"attempt", "outcome", "manifest", "detail"});
    TaskResult result{read_attempt(field(value, "attempt", Type::Object)),
        named<Outcome>(field(value, "outcome", Type::String).str, kOutcomes),
        optional_blob(required(value, "manifest")), field(value, "detail", Type::String).str};
    validate_result(result);
    return result;
}

} // namespace spirula::cluster
