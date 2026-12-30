// Compiles the Slang shaders and embeds the SPIR-V, natively.
//
// A self-contained C++17 host tool, so the Vulkan build needs no Python. CMake
// compiles it once at configure time (try_compile + COPY_FILE). Modes:
//   discover -I <dir>... <source.slang>...   one tab-separated line per blob:
//       <name> <source> <entry> <defines> <dep>...  (tabs, so paths may
//       contain spaces; <defines> is space-separated, "-" when empty)
//   embed [--nn <tag> | --sfm] [--pin-loads] <out.cpp> --list <listfile>
//   nocontract <in.spv> <out.spv>   pinloads <in.spv> <out.spv>
// backend/vulkan/README.md ("spirv_tool modes") documents each mode and the
// blob naming, feature variants and capability audit.

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace {

// ---- feature variants (canonical suffix order must match kFeatureSuffixes in
// src/backend/vulkan/VulkanPipelines.cpp) --------------------------------
struct Feature { const char* suffix; const char* define; };
const Feature ATOMIC{".atomicadd", "-DSS_NATIVE_F32_ATOMIC_ADD"};
const Feature XCHG{".xchg", "-DSS_XCHG_FLOAT_ADD"};
const Feature INT8{".int8", "-DSS_NATIVE_INT8"};
const Feature NOINT64{".noint64", "-DSS_EMULATE_INT64"};

// SPIR-V capability operands (OpCapability = opcode 17).
constexpr uint32_t CAP_INT64 = 11;
constexpr uint32_t CAP_INT8 = 39;
constexpr uint32_t CAP_8BIT_STORAGE = 4437;  // StorageBuffer8BitAccess
// Capabilities VulkanContext never enables, so a module declaring one is invalid.
struct Cap { uint32_t id; const char* name; };
const Cap kNeverEnabled[] = {
    {9, "Float16"}, {10, "Float64"}, {22, "Int16"},
    {4433, "StorageBuffer16BitAccess"}, {4434, "UniformAndStorageBuffer16BitAccess"},
    {4435, "StoragePushConstant16"}};

bool is_ident(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '_';
}

std::string read_file(const std::string& path, bool* ok = nullptr) {
    std::ifstream f(path, std::ios::binary);
    if (!f) { if (ok) *ok = false; return {}; }
    if (ok) *ok = true;
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

std::string basename_of(const std::string& p) {
    size_t s = p.find_last_of("/\\");
    return s == std::string::npos ? p : p.substr(s + 1);
}
std::string dirname_of(const std::string& p) {
    size_t s = p.find_last_of("/\\");
    return s == std::string::npos ? std::string(".") : p.substr(0, s);
}
bool file_exists(const std::string& p) {
    std::ifstream f(p);
    return static_cast<bool>(f);
}

// ---- shader source scanning ---------------------------------------------

// `[shader("compute")]` ... `void <name>(`, allowing attribute/comment lines in
// between: take the first `void <name>(` after each compute marker.
bool parse_void_name(const std::string& s, size_t from, std::string* name) {
    const std::string kw = "void";
    while (true) {
        size_t v = s.find(kw, from);
        if (v == std::string::npos) return false;
        // must be a whole word
        bool lok = (v == 0) || !is_ident(s[v - 1]);
        size_t p = v + kw.size();
        if (!lok || p >= s.size() || is_ident(s[p])) { from = v + 1; continue; }
        while (p < s.size() && (s[p] == ' ' || s[p] == '\t' || s[p] == '\n' ||
                                s[p] == '\r')) p++;
        size_t ns = p;
        while (p < s.size() && is_ident(s[p])) p++;
        if (p == ns) { from = v + 1; continue; }  // no identifier
        std::string id = s.substr(ns, p - ns);
        while (p < s.size() && (s[p] == ' ' || s[p] == '\t' || s[p] == '\n' ||
                                s[p] == '\r')) p++;
        if (p < s.size() && s[p] == '(') { *name = id; return true; }
        from = v + 1;
    }
}

// Discover entry points: `[shader("compute")]`-marked functions and line-initial
// `DEF_<macro>(<entry>, ...)` instantiations (the literal macro parameter NAME
// is skipped).
std::vector<std::string> find_entries(const std::string& src) {
    std::vector<std::string> out;
    std::set<std::string> seen;
    auto add = [&](const std::string& n) {
        if (n != "NAME" && seen.insert(n).second) out.push_back(n);
    };
    // [shader("compute")] ... void NAME(
    const std::string marker = "[shader(\"compute\")]";
    size_t pos = 0;
    std::vector<std::string> shader_names;
    while ((pos = src.find(marker, pos)) != std::string::npos) {
        pos += marker.size();
        std::string n;
        if (parse_void_name(src, pos, &n)) shader_names.push_back(n);
    }
    // line-initial DEF_...(entry, ...)
    std::vector<std::string> macro_names;
    size_t line_start = 0;
    while (line_start <= src.size()) {
        size_t nl = src.find('\n', line_start);
        size_t end = (nl == std::string::npos) ? src.size() : nl;
        // line begins with "DEF_"
        if (end - line_start > 4 && src.compare(line_start, 4, "DEF_") == 0) {
            size_t p = line_start + 4;
            while (p < end && is_ident(src[p])) p++;  // rest of macro name
            if (p < end && src[p] == '(') {
                p++;
                while (p < end && (src[p] == ' ' || src[p] == '\t')) p++;
                size_t ns = p;
                while (p < end && is_ident(src[p])) p++;
                if (p > ns) macro_names.push_back(src.substr(ns, p - ns));
            }
        }
        if (nl == std::string::npos) break;
        line_start = nl + 1;
    }
    for (auto& n : shader_names) add(n);
    for (auto& n : macro_names) add(n);
    return out;
}

// Extract `#include "..."` targets (leading whitespace allowed).
std::vector<std::string> parse_includes(const std::string& src) {
    std::vector<std::string> out;
    size_t line_start = 0;
    while (line_start <= src.size()) {
        size_t nl = src.find('\n', line_start);
        size_t end = (nl == std::string::npos) ? src.size() : nl;
        size_t p = line_start;
        while (p < end && (src[p] == ' ' || src[p] == '\t')) p++;
        const std::string inc = "#include";
        if (end - p >= inc.size() && src.compare(p, inc.size(), inc) == 0) {
            p += inc.size();
            while (p < end && (src[p] == ' ' || src[p] == '\t')) p++;
            if (p < end && src[p] == '"') {
                size_t q = src.find('"', p + 1);
                if (q != std::string::npos && q <= end)
                    out.push_back(src.substr(p + 1, q - p - 1));
            }
        }
        if (nl == std::string::npos) break;
        line_start = nl + 1;
    }
    return out;
}

std::string resolve_include(const std::string& inc, const std::string& from_dir,
                            const std::vector<std::string>& incdirs) {
    std::vector<std::string> bases;
    bases.push_back(from_dir);
    for (auto& d : incdirs) bases.push_back(d);
    for (auto& b : bases) {
        std::string cand = b + "/" + inc;
        if (file_exists(cand)) return cand;
    }
    return {};
}

// Transitive #include closure (the source itself first), resolved against the
// including file's directory and the include dirs.
void include_closure(const std::string& path,
                     const std::vector<std::string>& incdirs,
                     std::vector<std::string>& seen) {
    if (std::find(seen.begin(), seen.end(), path) != seen.end()) return;
    bool ok = false;
    std::string src = read_file(path, &ok);
    if (!ok) return;
    seen.push_back(path);
    for (auto& inc : parse_includes(src)) {
        std::string r = resolve_include(inc, dirname_of(path), incdirs);
        if (!r.empty()) include_closure(r, incdirs, seen);
    }
}

// True when a whole-word `token` immediately followed by `(` (whitespace
// permitted) occurs in `text`.
bool calls_token(const std::string& text, const std::string& token) {
    size_t pos = 0;
    while ((pos = text.find(token, pos)) != std::string::npos) {
        bool lok = (pos == 0) || !is_ident(text[pos - 1]);
        size_t p = pos + token.size();
        while (p < text.size() && (text[p] == ' ' || text[p] == '\t' ||
                                   text[p] == '\n' || text[p] == '\r')) p++;
        if (lok && p < text.size() && text[p] == '(') return true;
        pos += token.size();
    }
    return false;
}

// Does the source's include closure call any of `tokens` from `header` (the
// header's own definitions do not count)?
bool closure_calls(const std::vector<std::string>& closure,
                   const std::string& header_base,
                   const std::vector<std::string>& tokens) {
    bool has_header = false;
    for (auto& f : closure)
        if (basename_of(f) == header_base) has_header = true;
    if (!has_header) return false;
    for (auto& f : closure) {
        if (basename_of(f) == header_base) continue;
        std::string t = read_file(f);
        for (auto& tok : tokens)
            if (calls_token(t, tok)) return true;
    }
    return false;
}

bool closure_has(const std::vector<std::string>& closure,
                 const std::string& header_base) {
    for (auto& f : closure)
        if (basename_of(f) == header_base) return true;
    return false;
}

// All subsets of `feats` in canonical order, empty subset first.
std::vector<std::pair<std::string, std::vector<std::string>>>
variant_subsets(const std::vector<Feature>& feats) {
    std::vector<std::pair<std::string, std::vector<std::string>>> out;
    size_t n = feats.size();
    // Ordered by subset size then canonical index order.
    for (size_t r = 0; r <= n; r++) {
        // iterate combinations of size r preserving index order
        std::vector<size_t> idx(r);
        for (size_t i = 0; i < r; i++) idx[i] = i;
        if (r == 0) { out.push_back({"", {}}); continue; }
        while (true) {
            std::string suffix;
            std::vector<std::string> defs;
            for (size_t i = 0; i < r; i++) {
                suffix += feats[idx[i]].suffix;
                defs.push_back(feats[idx[i]].define);
            }
            out.push_back({suffix, defs});
            // next combination
            long i = (long)r - 1;
            while (i >= 0 && idx[i] == n - r + (size_t)i) i--;
            if (i < 0) break;
            idx[i]++;
            for (size_t j = i + 1; j < r; j++) idx[j] = idx[j - 1] + 1;
        }
    }
    return out;
}

// ---- SPIR-V capability inspection ---------------------------------------
std::set<uint32_t> spirv_capabilities(const std::string& bytes) {
    std::set<uint32_t> caps;
    if (bytes.size() < 24) return caps;
    auto w = [&](size_t off) {
        return (uint32_t)(uint8_t)bytes[off] |
               ((uint32_t)(uint8_t)bytes[off + 1] << 8) |
               ((uint32_t)(uint8_t)bytes[off + 2] << 16) |
               ((uint32_t)(uint8_t)bytes[off + 3] << 24);
    };
    if (w(0) != 0x07230203u) return caps;
    size_t i = 20;
    while (i + 4 <= bytes.size()) {
        uint32_t word = w(i);
        uint32_t opcode = word & 0xffff, count = word >> 16;
        if (count == 0) break;
        if (opcode == 17 && i + 8 <= bytes.size()) {
            caps.insert(w(i + 4));  // OpCapability
        } else if (opcode != 17) {
            break;  // capabilities lead the module
        }
        i += (size_t)count * 4;
    }
    return caps;
}

// ---- nocontract mode -----------------------------------------------------
// SPIR-V opcodes and enums used only here (see the SPIR-V specification).
enum : uint32_t {
    OpExtInstImport = 11,
    OpExtInst = 12,
    OpDecorate = 71,
    OpMemberDecorate = 72,
    OpDecorationGroup = 73,
    OpGroupDecorate = 74,
    OpGroupMemberDecorate = 75,
    OpFNegate = 127,
    OpFAdd = 129,
    OpFSub = 131,
    OpFMul = 133,
    OpFDiv = 136,
    OpDecorateId = 332,
    OpDecorateString = 5632,
    OpMemberDecorateString = 5633,
    OpTypeVoid = 19,
    OpTypeForwardPointer = 39,
    kDecorationNoContraction = 42,
    kGlslStd450Fma = 50,
};

bool is_annotation(uint32_t op) {
    return op == OpDecorate || op == OpMemberDecorate || op == OpDecorationGroup ||
           op == OpGroupDecorate || op == OpGroupMemberDecorate || op == OpDecorateId ||
           op == OpDecorateString || op == OpMemberDecorateString;
}

// Types, constants and global variables: everything the annotations section
// must precede. Only used as a fallback when a module has no annotations.
bool is_type_decl(uint32_t op) { return op >= OpTypeVoid && op <= OpTypeForwardPointer; }

int run_nocontract(const std::string& in, const std::string& out) {
    bool ok = false;
    std::string bytes = read_file(in, &ok);
    if (!ok || bytes.size() % 4) {
        std::fprintf(stderr, "nocontract: cannot read %s as a word-aligned module\n",
                     in.c_str());
        return 1;
    }
    std::vector<uint32_t> w(bytes.size() / 4);
    std::memcpy(w.data(), bytes.data(), bytes.size());
    if (w.size() < 5 || w[0] != 0x07230203u) {
        // A byte-swapped module would need swapping on read and write; slangc
        // emits host order, so treat this as a corrupt input instead.
        std::fprintf(stderr, "nocontract: %s is not a host-order SPIR-V module\n",
                     in.c_str());
        return 1;
    }

    // GLSL.std.450 import id, so OpExtInst Fma can be recognized. Modules
    // importing several sets are handled: only this one's Fma is matched.
    uint32_t glsl_set = 0;
    std::vector<uint32_t> targets;
    size_t annot_end = 0;    // one past the last annotation instruction
    size_t types_begin = 0;  // first type declaration
    bool have_types_begin = false;

    for (size_t i = 5; i < w.size();) {
        uint32_t len = w[i] >> 16, op = w[i] & 0xffffu;
        if (len == 0 || i + len > w.size()) {
            std::fprintf(stderr, "nocontract: malformed instruction in %s\n", in.c_str());
            return 1;
        }
        if (op == OpExtInstImport && len >= 3) {
            if (std::strcmp((const char*)&w[i + 2], "GLSL.std.450") == 0) glsl_set = w[i + 1];
        } else if (op == OpFAdd || op == OpFSub || op == OpFMul || op == OpFDiv ||
                   op == OpFNegate) {
            targets.push_back(w[i + 2]);  // 1 = result type, 2 = result id
        } else if (op == OpExtInst && len >= 5 && w[i + 3] == glsl_set &&
                   w[i + 4] == kGlslStd450Fma) {
            targets.push_back(w[i + 2]);
        }
        if (is_annotation(op)) annot_end = i + len;
        if (!have_types_begin && is_type_decl(op)) {
            types_begin = i;
            have_types_begin = true;
        }
        i += len;
    }

    size_t pos = annot_end ? annot_end : types_begin;
    if (!pos) {
        std::fprintf(stderr, "nocontract: no annotation or type section in %s\n", in.c_str());
        return 1;
    }

    std::vector<uint32_t> outw;
    outw.reserve(w.size() + targets.size() * 3);
    outw.insert(outw.end(), w.begin(), w.begin() + (long)pos);
    for (uint32_t t : targets) {
        outw.push_back((3u << 16) | OpDecorate);
        outw.push_back(t);
        outw.push_back(kDecorationNoContraction);
    }
    outw.insert(outw.end(), w.begin() + (long)pos, w.end());

    std::ofstream f(out, std::ios::binary | std::ios::trunc);
    if (!f) {
        std::fprintf(stderr, "nocontract: cannot write %s\n", out.c_str());
        return 1;
    }
    f.write((const char*)outw.data(), (std::streamsize)outw.size() * 4);
    return 0;
}

// ---- pinloads mode -------------------------------------------------------
enum : uint32_t {
    OpTypeInt = 21,
    OpTypeFloat = 22,
    OpTypeVector = 23,
    OpTypePointer = 32,
    OpFunction = 54,
    OpFunctionEnd = 56,
    OpFunctionCall = 57,
    OpLoad = 61,
    OpStore = 62,
    OpCopyMemory = 63,
    OpCopyMemorySized = 64,
    OpControlBarrier = 224,
    OpMemoryBarrier = 225,
    OpAtomicStore = 228,
    OpAtomicXor = 242,
    OpPhi = 245,
    OpLabel = 248,
    OpBranch = 249,
    OpUnreachable = 255,
    OpAtomicFMinEXT = 5614,
    OpAtomicFMaxEXT = 5615,
    OpAtomicFAddEXT = 6035,
    kStoragePhysicalBuffer = 5349,
    kMemoryAccessVolatile = 1,
};

// Marks Volatile every scalar or vector load from a physical pointer whose value
// is still used after a later write. SPIRV-Cross then keeps it in a temporary
// instead of reading memory again (README "MoltenVK", rule 1).
bool pin_loads(std::string& bytes, size_t* pinned) {
    *pinned = 0;
    std::vector<uint32_t> w(bytes.size() / 4);
    std::memcpy(w.data(), bytes.data(), w.size() * 4);
    if (bytes.size() % 4 || w.size() < 5 || w[0] != 0x07230203u) return false;

    // Tables are indexed by id: fpbo alone has thousands of loads to follow.
    const uint32_t bound = w[3];
    if (bound > w.size() * 4) return false;
    struct Block {
        std::vector<size_t> ins;
        std::vector<int> succ;
        size_t first_write = SIZE_MAX;
    };
    struct Use { int block; size_t at; uint32_t result; };
    enum : uint8_t { kType = 1, kValue = 2, kPhysical = 4 };  // kPhysical: a pointer type
    std::vector<uint8_t> kind(bound, 0);
    std::vector<uint32_t> type_of(bound, 0);  // result id -> type id
    std::vector<std::vector<Use>> uses(bound);
    std::vector<int> block_of(bound, -1);     // label id -> index in the function
    std::vector<uint32_t> seen(bound, 0);     // the last search that reached an id
    uint32_t search = 0;
    std::vector<size_t> pin;                  // offsets of loads to mark

    auto has = [&](uint32_t id, uint8_t k) { return id < bound && (kind[id] & k); };
    auto is_physical = [&](uint32_t id) { return id < bound && has(type_of[id], kPhysical); };
    auto is_candidate = [&](size_t i) {
        return (w[i] & 0xffffu) == OpLoad && has(w[i + 1], kValue) && is_physical(w[i + 3]);
    };
    auto writes = [&](size_t i) {
        const uint32_t op = w[i] & 0xffffu;
        if (op == OpStore || op == OpCopyMemory || op == OpCopyMemorySized)
            return is_physical(w[i + 1]);
        return op == OpFunctionCall || op == OpControlBarrier || op == OpMemoryBarrier ||
               (op >= OpAtomicStore && op <= OpAtomicXor) || op == OpAtomicFMinEXT ||
               op == OpAtomicFMaxEXT || op == OpAtomicFAddEXT;
    };

    auto run_function = [&](size_t begin, size_t end) {
        std::vector<Block> blocks;
        std::vector<uint32_t> labels, used;
        for (size_t i = begin; i < end; i += w[i] >> 16)
            if ((w[i] & 0xffffu) == OpLabel && w[i + 1] < bound) {
                block_of[w[i + 1]] = int(labels.size());
                labels.push_back(w[i + 1]);
            }
        blocks.resize(labels.size());
        // An operand equal to an id counts as a use of it. A literal that happens
        // to match only pins one load more.
        auto add_use = [&](uint32_t id, const Use& u) {
            if (id >= bound || kind[id]) return;
            if (uses[id].empty()) used.push_back(id);
            uses[id].push_back(u);
        };
        int cur = -1;
        for (size_t i = begin; i < end; i += w[i] >> 16) {
            const uint32_t len = w[i] >> 16, op = w[i] & 0xffffu;
            if (op == OpLabel) { cur = block_of[w[i + 1]]; continue; }
            if (cur < 0) continue;
            Block& b = blocks[size_t(cur)];
            b.ins.push_back(i);
            if (op >= OpBranch && op <= OpUnreachable)
                for (uint32_t k = 1; k < len; k++)
                    if (w[i + k] < bound && block_of[w[i + k]] >= 0)
                        b.succ.push_back(block_of[w[i + k]]);
            if (b.first_write == SIZE_MAX && writes(i)) b.first_write = i;
            if (op == OpPhi) {  // read on the edge, so at the end of the parent
                for (uint32_t k = 3; k + 1 < len; k += 2)
                    if (w[i + k + 1] < bound && block_of[w[i + k + 1]] >= 0)
                        add_use(w[i + k], {block_of[w[i + k + 1]], SIZE_MAX - 1, 0});
                continue;
            }
            const bool has_result = len >= 3 && has(w[i + 1], kType);
            const uint32_t result = has_result && !is_candidate(i) ? w[i + 2] : 0;
            for (uint32_t k = has_result ? 3 : 1; k < len; k++)
                add_use(w[i + k], {cur, i, result});
        }

        std::vector<size_t> after(blocks.size());  // a use past this offset follows a write
        std::vector<std::pair<int, bool>> walk;
        std::vector<uint32_t> todo;
        for (size_t home = 0; home < blocks.size(); home++) {
            const std::vector<size_t>& ins = blocks[home].ins;
            // Loads of a block differ only in the first write that follows them.
            size_t next_write = SIZE_MAX, known_write = 0;
            bool any = false;
            for (size_t n = ins.size(); n-- > 0;) {
                const size_t load = ins[n];
                if (writes(load)) next_write = load;
                if (!is_candidate(load)) continue;
                if (next_write != known_write) {
                    known_write = next_write;
                    std::fill(after.begin(), after.end(), SIZE_MAX);
                    std::vector<uint8_t> visited(blocks.size(), 0);
                    after[home] = next_write;
                    any = next_write != SIZE_MAX;
                    for (int q : blocks[home].succ) walk.push_back({q, any});
                    while (!walk.empty()) {
                        const auto [at, written] = walk.back();
                        walk.pop_back();
                        const uint8_t bit = written ? 2 : 1;
                        // Back in its own block the load runs again.
                        if (size_t(at) == home || (visited[size_t(at)] & bit)) continue;
                        visited[size_t(at)] |= bit;
                        const Block& b = blocks[size_t(at)];
                        const bool out = written || b.first_write != SIZE_MAX;
                        after[size_t(at)] =
                            std::min(after[size_t(at)], written ? 0 : b.first_write);
                        any |= out;
                        for (int q : b.succ) walk.push_back({q, out});
                    }
                }
                if (!any) continue;
                // Follow the value, and what is computed from it, to such a use.
                bool hit = false;
                seen[w[load + 2]] = ++search;
                todo.assign(1, w[load + 2]);
                while (!hit && !todo.empty()) {
                    const uint32_t id = todo.back();
                    todo.pop_back();
                    for (const Use& u : uses[id]) {
                        if (u.at > after[size_t(u.block)]) { hit = true; break; }
                        if (u.result && u.result < bound && seen[u.result] != search) {
                            seen[u.result] = search;
                            todo.push_back(u.result);
                        }
                    }
                }
                if (hit) pin.push_back(load);
            }
        }
        for (uint32_t id : used) uses[id].clear();
        for (uint32_t id : labels) block_of[id] = -1;
    };

    size_t function = 0;
    for (size_t i = 5; i < w.size();) {
        const uint32_t len = w[i] >> 16, op = w[i] & 0xffffu;
        if (!len || i + len > w.size()) return false;
        if (op >= OpTypeVoid && op < OpTypeForwardPointer && len >= 2 && w[i + 1] < bound) {
            uint8_t& k = kind[w[i + 1]];
            k = kType;
            if (op == OpTypeInt || op == OpTypeFloat || op == OpTypeVector) k |= kValue;
            if (op == OpTypePointer && w[i + 2] == kStoragePhysicalBuffer) k |= kPhysical;
        } else if (len >= 3 && has(w[i + 1], kType) && w[i + 2] < bound) {
            type_of[w[i + 2]] = w[i + 1];
        }
        if (op == OpFunction) function = i;
        if (op == OpFunctionEnd) run_function(function, i);
        i += len;
    }
    if (pin.empty()) return true;

    const std::set<size_t> marked(pin.begin(), pin.end());
    std::vector<uint32_t> out(w.begin(), w.begin() + 5);
    out.reserve(w.size() + marked.size());
    for (size_t i = 5; i < w.size(); i += w[i] >> 16) {
        const uint32_t len = w[i] >> 16;
        const size_t at = out.size();
        out.insert(out.end(), w.begin() + (long)i, w.begin() + (long)(i + len));
        if (!marked.count(i)) continue;
        if (len > 4) {
            out[at + 4] |= kMemoryAccessVolatile;
        } else {
            out[at] += 1u << 16;
            out.push_back(kMemoryAccessVolatile);
        }
    }
    bytes.assign((const char*)out.data(), out.size() * 4);
    *pinned = marked.size();
    return true;
}

int run_pinloads(const std::string& in, const std::string& out) {
    bool ok = false;
    std::string bytes = read_file(in, &ok);
    size_t pinned = 0;
    if (!ok || !pin_loads(bytes, &pinned)) {
        std::fprintf(stderr, "pinloads: cannot read %s as a SPIR-V module\n", in.c_str());
        return 1;
    }
    std::ofstream f(out, std::ios::binary | std::ios::trunc);
    f.write(bytes.data(), (std::streamsize)bytes.size());
    f.close();
    if (f.fail()) {
        std::fprintf(stderr, "pinloads: cannot write %s\n", out.c_str());
        return 1;
    }
    std::printf("%zu loads pinned\n", pinned);
    return 0;
}

// ---- discover mode -------------------------------------------------------
int run_discover(const std::vector<std::string>& args) {
    std::vector<std::string> incdirs, sources;
    bool float_exchange = false;
    for (size_t i = 0; i < args.size(); i++) {
        if (args[i] == "-I" && i + 1 < args.size())
            incdirs.push_back(args[++i]);            // "-I" "dir"
        else if (args[i].rfind("-I", 0) == 0)
            incdirs.push_back(args[i].substr(2));    // "-Idir"
        else if (args[i] == "--float-exchange")
            float_exchange = true;
        else
            sources.push_back(args[i]);
    }

    // Files pulled in as headers by some source; an entry-less source is only
    // worth a warning when nothing includes it.
    std::set<std::string> included;
    std::map<std::string, std::vector<std::string>> closures;
    for (auto& s : sources) {
        std::vector<std::string> cl;
        include_closure(s, incdirs, cl);
        closures[s] = cl;
        for (auto& f : cl) if (f != s) included.insert(f);
    }

    std::ostringstream out;
    for (auto& source : sources) {
        std::string stem = basename_of(source);
        if (stem.size() > 6 && stem.compare(stem.size() - 6, 6, ".slang") == 0)
            stem = stem.substr(0, stem.size() - 6);
        const auto& closure = closures[source];
        std::vector<std::string> entries = find_entries(read_file(source));
        if (entries.empty() && !included.count(source))
            std::fprintf(stderr, "warning: no compute entry points in %s\n",
                         source.c_str());

        std::vector<Feature> feats;
        if (closure_calls(closure, "atomic_float.slang", {"atomic_add_f32"})) {
            feats.push_back(ATOMIC);
            if (float_exchange) feats.push_back(XCHG);
        }
        if (closure_calls(closure, "int8_compat.slang",
                          {"u8_load", "s8_load", "u8_store"}))
            feats.push_back(INT8);
        // noint64 candidate: the source can route 64-bit integers through
        // int64_compat.slang. An over-approximation; the embed step drops
        // variants whose base turns out to have no Int64.
        bool noint64_cand = closure_has(closure, "int64_compat.slang");

        std::string deps;
        for (size_t i = 0; i < closure.size(); i++)
            deps += (i ? "\t" : "") + closure[i];

        auto emit = [&](const std::string& entry, const std::string& suffix,
                        const std::vector<std::string>& defs) {
            std::string name = stem + "." + entry + suffix;
            std::string defstr;  // "-" placeholder keeps the field non-empty
            for (size_t i = 0; i < defs.size(); i++)
                defstr += (i ? " " : "") + defs[i];
            if (defstr.empty()) defstr = "-";
            out << name << '\t' << source << '\t' << entry << '\t' << defstr
                << '\t' << deps << '\n';
        };

        auto base_subsets = variant_subsets(feats);
        if (float_exchange) {
            base_subsets.erase(std::remove_if(base_subsets.begin(), base_subsets.end(),
                [](const auto& variant) {
                    return variant.first.find(ATOMIC.suffix) != std::string::npos &&
                           variant.first.find(XCHG.suffix) != std::string::npos;
                }), base_subsets.end());
        }
        for (auto& entry : entries) {
            for (auto& [suffix, defs] : base_subsets) emit(entry, suffix, defs);
            if (noint64_cand) {
                for (auto& [suffix, defs] : base_subsets) {
                    std::vector<std::string> d = defs;
                    d.push_back(NOINT64.define);
                    emit(entry, suffix + NOINT64.suffix, d);
                }
            }
        }
    }
    std::fputs(out.str().c_str(), stdout);
    return 0;
}

// ---- embed mode ----------------------------------------------------------
std::string strip_feature_suffixes(std::string name) {
    const char* sfx[] = {NOINT64.suffix, INT8.suffix, XCHG.suffix, ATOMIC.suffix};
    bool changed = true;
    while (changed) {
        changed = false;
        for (const char* s : sfx) {
            size_t n = std::strlen(s);
            if (name.size() > n && name.compare(name.size() - n, n, s) == 0) {
                name.resize(name.size() - n);
                changed = true;
            }
        }
    }
    return name;
}

// The entry names of engine/StepTimingTable.h's rows: X("<entry>", ...).
bool read_timing_table(const std::string& path, std::set<std::string>& out) {
    bool ok = false;
    const std::string text = read_file(path, &ok);
    if (!ok) return false;
    const std::string key = "X(\"";
    for (size_t at = text.find(key); at != std::string::npos; at = text.find(key, at)) {
        at += key.size();
        const size_t end = text.find('"', at);
        if (end == std::string::npos) break;
        out.insert(text.substr(at, end - at));
    }
    return true;
}

uint64_t fnv1a64(const std::string& s) {
    uint64_t h = 1469598103934665603ull;
    for (unsigned char c : s) h = (h ^ c) * 1099511628211ull;
    return h;
}

void put16(std::string& s, uint16_t v) {
    s += char(v & 0xff);
    s += char(v >> 8);
}
void put32(std::string& s, uint32_t v) {
    put16(s, uint16_t(v & 0xffff));
    put16(s, uint16_t(v >> 16));
}

// One 18-byte COFF symbol record; a name over 8 bytes goes to the string table.
void coff_symbol(std::string& tab, std::string& strtab, const std::string& name,
                 int16_t section, uint8_t storage_class, uint8_t aux_count) {
    if (name.size() <= 8) {
        tab += name;
        tab.append(8 - name.size(), '\0');
    } else {
        put32(tab, 0);
        put32(tab, uint32_t(4 + strtab.size()));
        strtab += name;
        strtab += '\0';
    }
    put32(tab, 0);  // value: offset in the section
    put16(tab, uint16_t(section));
    put16(tab, 0);  // type
    tab += char(storage_class);
    tab += char(aux_count);
}

// A COFF object with `data` in one read-only section, exported as `sym`: what
// MSVC links in place of the .incbin the other compilers assemble.
std::string coff_object(const std::string& data, const std::string& sym, uint16_t machine) {
    std::string symtab, strtab;
    coff_symbol(symtab, strtab, ".rdata", 1, 3 /* static */, 1);
    put32(symtab, uint32_t(data.size()));  // aux: section length, then 14 zero bytes
    symtab.append(14, '\0');
    coff_symbol(symtab, strtab, sym, 1, 2 /* external */, 0);

    std::string o;
    put16(o, machine);
    put16(o, 1);                                // sections
    put32(o, 0);                                // timestamp, 0 keeps the file reproducible
    put32(o, uint32_t(20 + 40 + data.size()));  // symbol table offset
    put32(o, 3);                                // symbol records, aux included
    put16(o, 0);                                // optional header size
    put16(o, 0);                                // characteristics
    o.append(".rdata\0\0", 8);
    put32(o, 0);                                // virtual size and address
    put32(o, 0);
    put32(o, uint32_t(data.size()));
    put32(o, data.empty() ? 0 : 60);            // raw data offset
    put32(o, 0);                                // relocations, line numbers
    put32(o, 0);
    put32(o, 0);
    put32(o, 0x40000040u | 0x00500000u);        // initialized data, read-only, 16-byte aligned
    o += data;
    o += symtab;
    put32(o, uint32_t(4 + strtab.size()));
    o += strtab;
    return o;
}

bool write_binary(const std::string& path, const std::string& bytes) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    f.write(bytes.data(), std::streamsize(bytes.size()));
    f.close();
    if (f.fail()) std::fprintf(stderr, "embed: cannot write %s\n", path.c_str());
    return !f.fail();
}

int run_embed(const std::vector<std::string>& args) {
    std::string out_cpp, listfile, nn_tag, timing_table, coff_arch;
    bool sfm = false, nn = false, pin = false;
    for (size_t i = 0; i < args.size(); i++) {
        if (args[i] == "--list" && i + 1 < args.size()) listfile = args[++i];
        else if (args[i] == "--timing-table" && i + 1 < args.size()) timing_table = args[++i];
        else if (args[i] == "--coff" && i + 1 < args.size()) coff_arch = args[++i];
        else if (args[i] == "--sfm") sfm = true;
        else if (args[i] == "--pin-loads") pin = true;
        else if (args[i] == "--nn" && i + 1 < args.size()) {
            nn = true;
            nn_tag = args[++i];
        } else if (out_cpp.empty()) out_cpp = args[i];
    }
    if (out_cpp.empty() || listfile.empty()) {
        std::fprintf(stderr, "embed: usage: embed <out.cpp> --list <file>\n");
        return 2;
    }
    const uint16_t coff_machine = coff_arch == "x64" ? 0x8664
                                : coff_arch == "arm64" ? 0xaa64 : 0;
    if (!coff_arch.empty() && !coff_machine) {
        std::fprintf(stderr, "embed: --coff takes x64 or arm64, not %s\n", coff_arch.c_str());
        return 2;
    }
    // The two module-registry flavours skip the engine's variant gate and
    // capability audit -- both are statements about the engine's kernels.
    const bool plain = sfm || nn;

    std::vector<std::string> paths;
    {
        std::ifstream lf(listfile);
        std::string line;
        while (std::getline(lf, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (!line.empty()) paths.push_back(line);
        }
    }

    // name -> bytes, name -> capabilities
    std::map<std::string, std::string> blob_bytes;
    std::map<std::string, std::set<uint32_t>> blob_caps;
    for (auto& p : paths) {
        std::string name = basename_of(p);
        if (name.size() > 4 && name.compare(name.size() - 4, 4, ".spv") == 0)
            name.resize(name.size() - 4);
        bool ok = false;
        std::string data = read_file(p, &ok);
        if (!ok) {
            std::fprintf(stderr, "embed: missing blob %s\n", p.c_str());
            return 1;
        }
        size_t pinned = 0;
        if (pin && !pin_loads(data, &pinned)) {
            std::fprintf(stderr, "embed: %s is not a SPIR-V module\n", p.c_str());
            return 1;
        }
        blob_bytes[name] = data;
        blob_caps[name] = spirv_capabilities(data);
    }

    // Keep every base/feature blob; keep a .noint64 variant only when its base
    // actually declares Int64. The SfM blobs have no feature variants, so the
    // gate has nothing to say about them.
    std::vector<std::string> kept;
    for (auto& [name, bytes] : blob_bytes) {
        (void)bytes;
        if (plain) { kept.push_back(name); continue; }
        size_t n = std::strlen(NOINT64.suffix);
        bool is_noint64 = name.size() > n &&
            name.compare(name.size() - n, n, NOINT64.suffix) == 0;
        if (is_noint64) {
            std::string base = strip_feature_suffixes(name);
            auto it = blob_caps.find(base);
            if (it == blob_caps.end() || !it->second.count(CAP_INT64))
                continue;  // base has no Int64 -> no dedicated variant needed
        }
        kept.push_back(name);
    }
    // Sort by the ".spv" filename (not the bare name) so the emitted order is
    // stable and independent of which variant suffixes exist.
    std::sort(kept.begin(), kept.end(),
              [](const std::string& a, const std::string& b) {
                  return a + ".spv" < b + ".spv";
              });

    // Capability audit. It checks the engine's variant invariants, which the
    // SfM blobs do not participate in.
    bool failed = false;
    for (auto& name : plain ? std::vector<std::string>{} : kept) {
        const auto& caps = blob_caps[name];
        size_t n = std::strlen(NOINT64.suffix);
        bool is_noint64 = name.size() > n &&
            name.compare(name.size() - n, n, NOINT64.suffix) == 0;
        if (is_noint64 && caps.count(CAP_INT64)) {
            std::fprintf(stderr, "  CAPABILITY LEAK: %s still declares Int64 "
                "(unguarded 64-bit integer use; route it through "
                "vulkan/int64_compat.slang)\n", name.c_str());
            failed = true;
        }
        if (name.find(INT8.suffix) == std::string::npos &&
            (caps.count(CAP_INT8) || caps.count(CAP_8BIT_STORAGE))) {
            std::fprintf(stderr, "  CAPABILITY LEAK: %s declares 8-bit "
                "capabilities outside the .int8 variant (route byte access "
                "through vulkan/int8_compat.slang)\n", name.c_str());
            failed = true;
        }
        for (const Cap& c : kNeverEnabled)
            if (caps.count(c.id)) {
                std::fprintf(stderr, "  CAPABILITY LEAK: %s declares %s, which the "
                    "engine's device does not enable (for half floats use "
                    "pack_half2 / unpack_half2 in vulkan/rgb_format.slang)\n",
                    name.c_str(), c.name);
                failed = true;
            }
    }
    // Every engine kernel says what it is for in the step breakdown, and every
    // row there names a kernel that exists.
    if (!timing_table.empty()) {
        std::set<std::string> rows, entries;
        if (!read_timing_table(timing_table, rows)) {
            std::fprintf(stderr, "embed: cannot read %s\n", timing_table.c_str());
            return 1;
        }
        for (const std::string& name : kept) entries.insert(strip_feature_suffixes(name));
        for (const std::string& e : entries)
            if (!rows.count(e)) {
                std::fprintf(stderr, "  NO TIMING CLASS: %s has no row in %s\n",
                             e.c_str(), timing_table.c_str());
                failed = true;
            }
        for (const std::string& r : rows)
            if (r[0] != '@' && !entries.count(r)) {
                std::fprintf(stderr, "  STALE TIMING ROW: %s in %s names no kernel\n",
                             r.c_str(), timing_table.c_str());
                failed = true;
            }
    }
    if (failed) return 1;

    // Identical blobs (a variant whose feature its entry never uses) share one
    // copy. SPIR-V is whole words, so every offset stays word-aligned.
    std::string pack;
    std::map<uint64_t, std::vector<size_t>> at_hash;  // content hash -> byte offsets
    std::vector<std::string> refs(kept.size());
    std::vector<size_t> words(kept.size());
    const std::string base = out_cpp.size() > 4 &&
        out_cpp.compare(out_cpp.size() - 4, 4, ".cpp") == 0
        ? out_cpp.substr(0, out_cpp.size() - 4) : out_cpp;
    std::string sym = "ss_spirv_" + basename_of(base);
    for (char& c : sym)
        if (!is_ident(c)) c = '_';
    for (size_t i = 0; i < kept.size(); i++) {
        const std::string& data = blob_bytes[kept[i]];
        if (data.size() % 4) {
            std::fprintf(stderr, "embed: %s is not whole 32-bit words\n", kept[i].c_str());
            return 1;
        }
        std::vector<size_t>& same = at_hash[fnv1a64(data)];
        size_t at = pack.size();
        for (size_t s : same)
            if (pack.compare(s, data.size(), data) == 0) at = s;
        if (at == pack.size()) {
            same.push_back(at);
            pack += data;
        }
        refs[i] = sym + " + " + std::to_string(at / 4);
        words[i] = data.size() / 4;
    }
    if (pack.size() > 0xf0000000u) {
        std::fprintf(stderr, "embed: %zu bytes of SPIR-V do not fit one object\n", pack.size());
        return 1;
    }

    // Emit the translation unit: the name table, and the pack's symbol.
    std::ostringstream o;
    o << "// GENERATED by shaders/spirv_tool.cpp -- DO NOT EDIT.\n"
         "#include <cstddef>\n#include <cstdint>\n";
    if (sfm)
        o << "#include <cstring>\n";
    else if (nn)
        o << "#include \"nn/vk/EmbeddedSpirv.h\"\n";
    // A compiler cache keys on this text, which the pack's bytes do not reach.
    char hash[24];
    std::snprintf(hash, sizeof(hash), "%016llx", (unsigned long long)fnv1a64(pack));
    o << "\nstatic_assert(sizeof(uint32_t) == 4, \"pack " << hash << "\");\n";
    // With its length, `sym + offset` is an address constant: no table needs
    // a dynamic initializer.
    const std::string decl = "const uint32_t " + sym + "[" +
                             std::to_string(std::max<size_t>(pack.size() / 4, 1)) + "]";
    std::string pack_file;
    if (coff_machine) {
        pack_file = base + ".obj";
        o << "extern \"C\" " << decl << ";  // in " << basename_of(pack_file) << "\n";
    } else {
        pack_file = base + ".bin";
        std::string path = pack_file;
        std::replace(path.begin(), path.end(), '\\', '/');
        if (path.find_first_of("\"\n") != std::string::npos) {
            std::fprintf(stderr, "embed: cannot .incbin %s\n", path.c_str());
            return 1;
        }
        auto emit_asm = [&](const std::vector<std::string>& lines) {
            o << "__asm__(";
            for (const std::string& l : lines) o << "\n    \"" << l << "\\n\"";
            o << ");\n";
        };
        const std::string incbin = ".incbin \\\"" + path + "\\\"";
        o << "extern \"C\" __attribute__((visibility(\"hidden\"))) " << decl
          << ";\n#if defined(__APPLE__)\n";
        emit_asm({".section __TEXT,__const", ".balign 16", ".globl _" + sym,
                  ".private_extern _" + sym, "_" + sym + ":", incbin, ".text"});
        o << "#else\n";
        emit_asm({".pushsection .rodata", ".balign 16", ".globl " + sym,
                  ".hidden " + sym, sym + ":", incbin, ".popsection"});
        o << "#endif\n";
    }
    if (sfm)
        o << "\nnamespace sfm {\n\n";
    else if (nn)
        o << "\nnamespace nn {\nnamespace vk {\n\n";
    else
        o << "\nnamespace backend {\nnamespace vk {\n\n"
             "struct SpirvBlob { const char* name; const uint32_t* data;"
             " size_t size_bytes; };\n\n";
    if (sfm) {
        o << "struct SpirvBlob { const char* name; const uint32_t* code;"
             " size_t words; };\n"
             "static const SpirvBlob kBlobs[] = {\n";
        for (size_t i = 0; i < kept.size(); i++)
            o << "    {\"" << kept[i] << "\", " << refs[i] << ", " << words[i] << "},\n";
        if (kept.empty())
            o << "    {nullptr, nullptr, 0},  // keep the array non-empty\n";
        o << "};\n\n"
             "const uint32_t* findSpirv(const char* name, size_t* words) {\n"
             "    for (const SpirvBlob& b : kBlobs)\n"
             "        if (b.name && std::strcmp(b.name, name) == 0) {\n"
             "            if (words) *words = b.words;\n"
             "            return b.code;\n"
             "        }\n"
             "    return nullptr;\n"
             "}\n\n"
             "const char* spirvBlobName(size_t i) {\n"
             "    return i < " << kept.size() << " ? kBlobs[i].name : nullptr;\n"
             "}\n\n"
             "}  // namespace sfm\n";
    } else if (nn) {
        // One table per library; the library registers it itself, so the names
        // have external linkage and the tag keeps two generated TUs in the
        // same binary apart. See nn/vk/EmbeddedSpirv.h.
        o << "extern const EmbeddedModule kEmbeddedModules_" << nn_tag << "[];\n"
             "const EmbeddedModule kEmbeddedModules_" << nn_tag << "[] = {\n";
        for (size_t i = 0; i < kept.size(); i++)
            o << "    {\"" << kept[i] << "\", " << refs[i] << ", " << words[i] << "},\n";
        if (kept.empty())
            o << "    {nullptr, nullptr, 0},  // keep the array non-empty\n";
        o << "};\n"
             "extern const size_t kEmbeddedModuleCount_" << nn_tag << ";\n"
             "const size_t kEmbeddedModuleCount_" << nn_tag << " = "
          << kept.size() << ";\n\n"
             "}  // namespace vk\n}  // namespace nn\n";
    } else {
        o << "extern const SpirvBlob g_spirv_blobs[];\n"
             "extern const size_t g_spirv_blob_count;\n"
             "const SpirvBlob g_spirv_blobs[] = {\n";
        for (size_t i = 0; i < kept.size(); i++)
            o << "    {\"" << kept[i] << "\", " << refs[i] << ", " << words[i] * 4 << "},\n";
        if (kept.empty())
            o << "    {nullptr, nullptr, 0},  // keep the array non-empty\n";
        o << "};\nconst size_t g_spirv_blob_count = " << kept.size() << ";\n\n"
             "}  // namespace vk\n}  // namespace backend\n";
    }

    // Always (re)write: the embed edge only runs when a .spv changed, so the
    // fresh mtimes are what keep Ninja's output-newer-than-inputs check happy.
    const std::string pack_bytes =
        coff_machine ? coff_object(pack, sym, coff_machine) : std::move(pack);
    return write_binary(pack_file, pack_bytes) && write_binary(out_cpp, o.str()) ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s discover|embed|nocontract|pinloads ...\n", argv[0]);
        return 2;
    }
    std::vector<std::string> args(argv + 2, argv + argc);
    std::string mode = argv[1];
    if (mode == "discover") return run_discover(args);
    if (mode == "embed") return run_embed(args);
    if (mode == "nocontract" || mode == "pinloads") {
        if (args.size() < 2) {
            std::fprintf(stderr, "%s: usage: %s <in.spv> <out.spv>\n", argv[1], argv[1]);
            return 2;
        }
        return mode == "pinloads" ? run_pinloads(args[0], args[1])
                                  : run_nocontract(args[0], args[1]);
    }
    std::fprintf(stderr, "unknown mode: %s\n", mode.c_str());
    return 2;
}
