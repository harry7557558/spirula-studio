#include "nn/io/WeightPack.h"

#include "core/Sha256.h"
#include "external/zstd/zstd.h"
#include "nn/core/Half.h"
#include "nn/io/OwnWeights.h"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <vector>

namespace {

using Bytes = std::vector<uint8_t>;
int failures = 0;

void check(bool ok, const char* name) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", name);
    failures += !ok;
}

void rejects(const std::function<void()>& f, const char* name) {
    bool threw = false;
    try { f(); } catch (const std::exception&) { threw = true; }
    check(threw, name);
}

Bytes frame(const Bytes& raw, size_t elem, bool checksum = true) {
    Bytes grouped(raw.size());
    const size_t n = raw.size() / elem;
    for (size_t i = 0; i < n; ++i)
        for (size_t b = 0; b < elem; ++b) grouped[b * n + i] = raw[i * elem + b];
    ZSTD_CCtx* z = ZSTD_createCCtx();
    ZSTD_CCtx_setParameter(z, ZSTD_c_checksumFlag, checksum ? 1 : 0);
    Bytes out(ZSTD_compressBound(grouped.size()));
    const size_t got = ZSTD_compress2(z, out.data(), out.size(), grouped.data(), grouped.size());
    ZSTD_freeCCtx(z);
    out.resize(ZSTD_isError(got) ? 0 : got);
    return out;
}

struct Fixture {
    std::vector<std::string> lines{"@task test", "@outputs a:3 b:1"};
    std::vector<Bytes> frames;
    uint64_t next = 0;
    uint32_t version = 1;
    int count_delta = 0;

    void tensor(const std::string& name, const char* dtype, const std::string& shape, const Bytes& f,
                int64_t shift = 0) {
        lines.push_back(name + " " + dtype + " " + shape + " " + std::to_string(next + shift) + " " +
                        std::to_string(f.size()));
        frames.push_back(f);
        next += f.size();
    }
    void write(const std::filesystem::path& path, size_t trim = 0) const {
        std::string toc;
        for (const std::string& l : lines) toc += l + "\n";
        Bytes file = {'S', 'S', 'W', 'P'};
        for (uint32_t v : {version, (uint32_t)toc.size(), (uint32_t)(frames.size() + count_delta)})
            for (int i = 0; i < 4; ++i) file.push_back((uint8_t)(v >> (8 * i)));
        file.insert(file.end(), toc.begin(), toc.end());
        for (const Bytes& f : frames) file.insert(file.end(), f.begin(), f.end());
        file.resize(file.size() - trim);
        std::ofstream(path, std::ios::binary).write((const char*)file.data(), (std::streamsize)file.size());
    }
};

template<class T> Bytes bytes_of(const std::vector<T>& v) {
    Bytes b(v.size() * sizeof(T));
    std::memcpy(b.data(), v.data(), b.size());
    return b;
}

const std::vector<float> kF32 = {1.5f, -2.25f, 0.0f, 3.0e-41f, 1.0e30f, -7.0f};
const std::vector<uint16_t> kF16 = {0x3c00, 0xc000, 0x0001, 0x7bff, 0x8000, 0x3555, 0x0400, 0xfbff};

Fixture good() {
    Fixture f;
    f.tensor("block.0.weight", "f16", "2x2x2", frame(bytes_of(kF16), 2));
    f.tensor("block.0.bias", "f32", "6", frame(bytes_of(kF32), 4));
    f.tensor("scale", "f32", "-", frame(bytes_of(std::vector<float>{0.5f}), 4));
    return f;
}

void fixtures(const std::filesystem::path& path) {
    good().write(path);
    check(nn::weight_format(path.string()) == nn::WeightFormat::Pack, "pack recognised by its magic");
    {
        // Scoped: the mapping must be gone before the file is rewritten (Windows refuses).
        nn::WeightPack pack(path.string());
        check(pack.names() == std::vector<std::string>({"block.0.weight", "block.0.bias", "scale"}), "TOC order kept");
        check(pack.meta("task") == "test" && pack.meta("outputs") == "a:3 b:1" && pack.meta("none").empty(),
              "metadata lines");
        check(pack.entry("block.0.weight").shape == std::vector<int64_t>({2, 2, 2}) && pack.entry("block.0.weight").f16,
              "f16 entry shape");
        check(pack.read_f16("block.0.weight") == kF16, "f16 halves regrouped bit for bit");
        const nn::OnnxTensor h = pack.read("block.0.weight");
        bool same = h.was_f16 && h.data.size() == kF16.size();
        for (size_t i = 0; same && i < kF16.size(); ++i) same = h.data[i] == nn::half_to_float(kF16[i]);
        check(same, "f16 converted to f32");
        const nn::OnnxTensor b = pack.read("block.0.bias");
        check(!b.was_f16 && std::memcmp(b.data.data(), kF32.data(), kF32.size() * 4) == 0, "f32 bit for bit");
        check(pack.entry("scale").shape.empty() && pack.read("scale").data == std::vector<float>{0.5f}, "0-d tensor");
        rejects([&] { pack.read_f16("block.0.bias"); }, "read_f16 of an f32 tensor rejected");
        rejects([&] { pack.read("missing"); }, "missing tensor rejected");
    }

    auto reject_file = [&](const Fixture& f, const char* name, size_t trim = 0) {
        f.write(path, trim);
        rejects([&] { nn::WeightPack p(path.string()); for (auto& n : p.names()) p.read(n); }, name);
    };
    reject_file(good(), "truncated file rejected", 1);
    Fixture f = good(); f.version = 2;
    reject_file(f, "unknown version rejected");
    f = good(); f.count_delta = 1;
    reject_file(f, "tensor count mismatch rejected");
    f = good(); f.tensor("block.0.bias", "f32", "6", frame(bytes_of(kF32), 4));
    reject_file(f, "duplicate name rejected");
    f = good(); f.tensor("extra", "bf16", "1", frame(Bytes{0, 0}, 2));
    reject_file(f, "unsupported dtype rejected");
    f = good(); f.tensor("extra", "f32", "7", frame(bytes_of(kF32), 4));
    reject_file(f, "shape that disagrees with the frame rejected");
    f = good(); f.tensor("extra", "f32", "2x0x3", frame(Bytes{}, 4));
    reject_file(f, "zero dimension rejected");
    f = good(); f.tensor("extra", "f32", "6", frame(bytes_of(kF32), 4, false));
    reject_file(f, "frame without checksum rejected");
    f = good(); f.tensor("extra", "f32", "6", frame(bytes_of(kF32), 4), 1);
    reject_file(f, "gap between frames rejected");
    Bytes two = frame(bytes_of(kF32), 4), half = frame(Bytes(kF32.size() * 2), 4);
    two.insert(two.end(), half.begin(), half.end());
    f = good(); f.tensor("extra", "f32", "6", two);
    reject_file(f, "trailing frame inside an entry rejected");
    Bytes flipped = frame(bytes_of(kF32), 4);
    flipped[flipped.size() - 1] ^= 0xff;
    f = good(); f.tensor("extra", "f32", "6", flipped);
    reject_file(f, "corrupt checksum rejected");
}

// A real pack: every frame decodes. --digests prints the SHA-256 of each tensor's decoded bytes.
void real(const char* path, bool digests) {
    const auto t0 = std::chrono::steady_clock::now();
    nn::WeightPack pack(path);
    uint64_t values = 0;
    for (const std::string& name : pack.names()) {
        const nn::WeightPack::Entry& e = pack.entry(name);
        const Bytes raw = pack.read_bytes(name);
        values += (uint64_t)e.numel();
        if (!digests) continue;
        std::string shape;
        for (int64_t d : e.shape) shape += (shape.empty() ? "" : "x") + std::to_string(d);
        spirula::Sha256 sha;
        sha.update(raw.data(), raw.size());
        std::printf("%s %s %s %s\n", name.c_str(), e.f16 ? "f16" : "f32", shape.empty() ? "-" : shape.c_str(),
                    sha.hex().c_str());
    }
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::fprintf(stderr, "%s: %zu tensors, %llu values decoded in %.0f ms\n", path, pack.names().size(),
                 (unsigned long long)values, ms);
    check(values > 0, "real pack decodes");
}

}  // namespace

int main(int argc, char** argv) {
    const auto nonce = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto path = std::filesystem::temp_directory_path() / ("spirula-pack-" + std::to_string(nonce) + ".sswp");
    const bool digests = argc > 2 && std::strcmp(argv[2], "--digests") == 0;
    try { fixtures(path); if (argc > 1) real(argv[1], digests); }
    catch (const std::exception& e) { std::printf("FAIL %s\n", e.what()); ++failures; }
    std::error_code ec;
    std::filesystem::remove(path, ec);
    return failures ? 1 : 0;
}
