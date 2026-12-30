// Weight-file readers must refuse shapes, sizes and nesting the data cannot back.
// argv[2], when given, runs the one case of that name.

#include "external/miniz.h"
#include "nn/core/Error.h"
#include "nn/io/Onnx.h"
#include "nn/io/Safetensors.h"
#include "nn/io/TorchCheckpoint.h"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

constexpr int kDeep = 200000;

int failures = 0;
const char* only = nullptr;
fs::path dir;

void rejects(const char* name, const std::function<void()>& f) {
    if (only && std::string(only) != name) return;
    std::printf("RUN  %s\n", name);
    std::fflush(stdout);
    bool ok = false;
    try { f(); std::printf("     accepted\n"); }
    catch (const nn::Error& e) { ok = true; std::printf("     %s\n", e.what()); }
    catch (const std::exception& e) { std::printf("     wrong exception: %s\n", e.what()); }
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", name);
    failures += !ok;
}

void write_file(const fs::path& path, const std::string& bytes) {
    std::ofstream(path, std::ios::binary).write(bytes.data(), (std::streamsize)bytes.size());
}

// ---- pickle ----

void text(std::string& p, const std::string& s) {
    p += 'X';
    for (int i = 0; i < 4; ++i) p += (char)(s.size() >> (8 * i));
    p += s;
}

void integer(std::string& p, int v) {
    p += 'J';
    for (int i = 0; i < 4; ++i) p += (char)((unsigned)v >> (8 * i));
}

// A state-dict entry named "w": a float tensor over a storage of one element.
void tensor(std::string& p, const std::vector<int>& shape, const std::vector<int>& stride) {
    text(p, "w");
    p += "ctorch._utils\n_rebuild_tensor_v2\n((";
    text(p, "storage");
    p += "ctorch\nFloatStorage\n";
    text(p, "0");
    text(p, "cpu");
    integer(p, 1);
    p += "tQ";
    integer(p, 0);
    for (const std::vector<int>* dims : {&shape, &stride}) {
        p += '(';
        for (int d : *dims) integer(p, d);
        p += 't';
    }
    p += "\x89}tR";
}

// Opens `body` as the items of a torch ZIP's root dictionary.
void checkpoint(const std::string& body) {
    const std::string pickle = "\x80\x02}(" + body + "u.";
    const float one = 1.f;
    const fs::path path = dir / "c.pth";
    fs::remove(path);
    mz_zip_archive zip{};
    NN_CHECK(mz_zip_writer_init_file(&zip, path.string().c_str(), 0), "cannot create fixture");
    const bool ok =
        mz_zip_writer_add_mem(&zip, "m/data.pkl", pickle.data(), pickle.size(), 0) &&
        mz_zip_writer_add_mem(&zip, "m/data/0", &one, sizeof one, 0) &&
        mz_zip_writer_finalize_archive(&zip);
    mz_zip_writer_end(&zip);
    if (!ok) throw std::runtime_error("cannot write fixture");
    nn::TorchCheckpoint c(path.string());
}

// `body` beside a valid state dictionary, where it is read as configuration.
void config_checkpoint(const std::string& body) {
    std::string p;
    text(p, "state_dict");
    p += "}(";
    tensor(p, {1}, {1});
    p += 'u';
    text(p, "cfg");
    checkpoint(p + body);
}

// ---- safetensors ----

void safetensors(const std::string& header) {
    std::string bytes;
    for (int i = 0; i < 8; ++i) bytes += (char)((uint64_t)header.size() >> (8 * i));
    write_file(dir / "s.safetensors", bytes + header);
    nn::SafetensorsFile f((dir / "s.safetensors").string());
    f.read("t");
}

// ---- ONNX ----

void varint(std::string& p, uint64_t v) {
    for (; v >= 0x80; v >>= 7) p += (char)(v | 0x80);
    p += (char)v;
}

void field(std::string& p, int number, const std::string& bytes) {
    varint(p, (uint64_t)number << 3 | 2);
    varint(p, bytes.size());
    p += bytes;
}

void number(std::string& p, int n, uint64_t v) {
    varint(p, (uint64_t)n << 3);
    varint(p, v);
}

// One float initializer; external when `location` is set.
nn::OnnxFile onnx(const std::vector<uint64_t>& dims, const std::string& location = {},
                 uint64_t length = 4, bool bare_path = false) {
    std::string t;
    for (uint64_t d : dims) number(t, 1, d);
    number(t, 2, 1);
    field(t, 8, "weight_name");
    if (location.empty()) {
        field(t, 9, std::string());
    } else {
        for (const auto& [key, value] : {std::pair<std::string, std::string>{"location", location},
                                         {"length", std::to_string(length)}}) {
            std::string entry;
            field(entry, 1, key);
            field(entry, 2, value);
            field(t, 13, entry);
        }
        number(t, 14, 1);
    }
    std::string graph, model;
    field(graph, 5, t);
    field(model, 7, graph);
    write_file(dir / "sub" / "m.onnx", model);
    // A model named without a directory is where an absolute location would resolve.
    if (bare_path) fs::current_path(dir / "sub");
    return nn::read_onnx(bare_path ? "m.onnx" : (dir / "sub" / "m.onnx").string());
}

}  // namespace

int main(int argc, char** argv) try {
    only = argc > 2 ? argv[2] : nullptr;
    const auto nonce = std::chrono::steady_clock::now().time_since_epoch().count();
    dir = fs::temp_directory_path() / ("spirula-security-weight-bounds-" + std::to_string(nonce));
    fs::create_directories(dir / "sub");
    write_file(dir / "outside.bin", std::string(4, '\0'));
    write_file(dir / "sub" / "w.bin", std::string(4, '\0'));

    rejects("safetensors_deep", [] {
        std::string h = "{\"t\":{\"x\":";
        for (int i = 0; i < kDeep; ++i) h += "{\"a\":";
        safetensors(h);
    });
    rejects("safetensors_wrap", [] {
        safetensors(
            R"({"t":{"dtype":"F32","shape":[4611686018427387904],"data_offsets":[0,0]}})");
    });
    rejects("safetensors_wrap_product", [] {
        safetensors(
            R"({"t":{"dtype":"F32","shape":[4294967296,4294967296],"data_offsets":[0,0]}})");
    });

    rejects("pickle_deep_value", [] {
        std::string p;
        text(p, "w");
        p += std::string(kDeep, ']') + std::string(kDeep - 1, 'a');
        checkpoint(p);
    });
    rejects("pickle_deep_config", [] {
        std::string p = "}";
        for (int i = 0; i < kDeep; ++i) { text(p, "a"); p += '}'; }
        config_checkpoint(p + std::string(kDeep, 's'));
    });
    rejects("pickle_self_dict", [] {
        std::string p = "}q";
        p += '\0';
        text(p, "self");
        p += 'h';
        p += '\0';
        config_checkpoint(p + 's');
    });
    rejects("pickle_expanded_view", [] {
        std::string p;
        tensor(p, {20000, 20000}, {0, 0});
        checkpoint(p);
    });

    rejects("onnx_wrap", [] { onnx({1ull << 32, 1ull << 32}); });
    rejects("onnx_parent_location", [] { onnx({1}, "../outside.bin"); });
    rejects("onnx_rooted_location", [] { onnx({1}, (dir / "outside.bin").string(), 4, true); });
    rejects("onnx_huge_length", [] { onnx({1}, "w.bin", 1ull << 62); });

    if (!only || std::string(only).rfind("onnx_external_", 0) == 0) {
        fs::create_directory(dir / "sub" / "weights");
        write_file(dir / "sub" / "weights" / "w.bin", std::string(4, '\0'));
        const auto model = onnx({1}, "weights/w.bin");
        if (model.initializers.size() != 1 || model.initializers.front().data != std::vector<float>{0})
            throw std::runtime_error("ONNX did not read valid nested external weights");

        std::error_code file_link, directory_link, hard_link;
        fs::create_symlink(dir / "outside.bin", dir / "sub" / "link.bin", file_link);
        fs::create_directory_symlink(dir, dir / "sub" / "linked", directory_link);
        write_file(dir / "hard-source.bin", std::string(4, '\0'));
        fs::create_hard_link(dir / "hard-source.bin", dir / "sub" / "hard.bin", hard_link);
#ifndef _WIN32
        if (file_link || directory_link || hard_link) throw std::runtime_error("cannot create ONNX test links");
#endif
        if (!file_link) rejects("onnx_external_symlink", [] { onnx({1}, "link.bin"); });
        if (!directory_link) rejects("onnx_external_directory_symlink", [] { onnx({1}, "linked/outside.bin"); });
        if (!hard_link) rejects("onnx_external_hard_link", [] { onnx({1}, "hard.bin"); });
    }

    fs::current_path(dir.parent_path());
    fs::remove_all(dir);
    return failures != 0;
} catch (const std::exception& e) {
    std::fprintf(stderr, "%s\n", e.what());
    return 1;
}
