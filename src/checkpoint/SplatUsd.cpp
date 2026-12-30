// OpenUSD ParticleField3DGaussianSplat in binary Crate (.usdc, v0.8.0) and
// uncompressed, 64-byte-aligned .usdz packages. Stores linear scales, sigmoid
// opacities, xyzw GfQuatf orientations, and SH coefficients per particle
// ([dc, rest_0, ...]). Readers also accept half-precision attribute variants.

#include "checkpoint/SplatCodecs.h"
#include "core/AtomicFile.h"
#include "external/miniz.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace fs = std::filesystem;

namespace spirula {
namespace codec {
namespace {

constexpr uint8_t kCrateIdent[8] = {'P', 'X', 'R', '-', 'U', 'S', 'D', 'C'};
constexpr uint8_t kCrateVersion[8] = {0, 8, 0, 0, 0, 0, 0, 0};
constexpr size_t kBootstrapSize = 88;
constexpr size_t kSectionSize = 32;
constexpr size_t kMaxLz4Chunk = 0x7e000000u;
constexpr size_t kMaxMetaBytes = 256u << 20;
constexpr size_t kStreamChunkRows = 65536;
constexpr uint16_t kUsdzAlignExtraId = 0x1986u;
constexpr uint64_t kUsdzLimit = 1ull << 32;
constexpr uint64_t kUsdzOverhead = 1u << 16;  // more than the headers and metadata take
constexpr size_t kMinCompressedArray = 16;
constexpr int kFallbackShDegree = 3;

constexpr uint64_t kRepArray = 1ull << 63;
constexpr uint64_t kRepInlined = 1ull << 62;
constexpr uint64_t kRepCompressed = 1ull << 61;
constexpr uint64_t kRepPayloadMask = 0x0000ffffffffffffull;

constexpr uint8_t kTypeBool = 1;
constexpr uint8_t kTypeInt = 3;
constexpr uint8_t kTypeHalf = 7;
constexpr uint8_t kTypeFloat = 8;
constexpr uint8_t kTypeDouble = 9;
constexpr uint8_t kTypeToken = 11;
constexpr uint8_t kTypeMatrix4d = 15;
constexpr uint8_t kTypeQuatd = 16;
constexpr uint8_t kTypeQuatf = 17;
constexpr uint8_t kTypeQuath = 18;
constexpr uint8_t kTypeVec3d = 23;
constexpr uint8_t kTypeVec3f = 24;
constexpr uint8_t kTypeVec3h = 25;
constexpr uint8_t kTypeTokenVector = 41;
constexpr uint8_t kTypeSpecifier = 42;
constexpr uint8_t kTypeVariability = 44;

constexpr uint32_t kSpecAttribute = 1;
constexpr uint32_t kSpecPrim = 6;
constexpr uint32_t kSpecPseudoRoot = 7;

constexpr uint32_t kSpecifierDef = 0;
constexpr uint32_t kVariabilityVarying = 0;
constexpr uint32_t kVariabilityUniform = 1;

constexpr float kFallbackLogScale = -30.0f;
constexpr const char* kSplatSchema = "ParticleField3DGaussianSplat";
constexpr const char* kDefaultPrim = "GaussianSplat";

std::string lower(std::string s) {
    for (char& c : s) c = char(std::tolower((unsigned char)c));
    return s;
}

bool ends_with(const std::string& s, const std::string& tail) {
    return s.size() >= tail.size() && s.compare(s.size() - tail.size(), tail.size(), tail) == 0;
}

uint16_t le16(const uint8_t* p) {
    uint16_t v;
    std::memcpy(&v, p, 2);
    return v;
}

uint32_t le32(const uint8_t* p) {
    uint32_t v;
    std::memcpy(&v, p, 4);
    return v;
}

int32_t le32s(const uint8_t* p) {
    int32_t v;
    std::memcpy(&v, p, 4);
    return v;
}

uint64_t le64(const uint8_t* p) {
    uint64_t v;
    std::memcpy(&v, p, 8);
    return v;
}

void put16(std::vector<uint8_t>& out, uint16_t v) {
    for (int k = 0; k < 2; ++k) out.push_back(uint8_t(v >> (8 * k)));
}

void put32(std::vector<uint8_t>& out, uint32_t v) {
    for (int k = 0; k < 4; ++k) out.push_back(uint8_t(v >> (8 * k)));
}

void put64(std::vector<uint8_t>& out, uint64_t v) {
    for (int k = 0; k < 8; ++k) out.push_back(uint8_t(v >> (8 * k)));
}

void put_rep(std::vector<uint8_t>& out, uint64_t rep) { put64(out, rep); }

uint64_t make_rep(uint8_t type, uint64_t payload, uint64_t flags = 0) {
    return flags | (uint64_t(type) << 48) | (payload & kRepPayloadMask);
}

uint8_t rep_type(uint64_t rep) { return uint8_t((rep >> 48) & 0xffu); }
uint64_t rep_payload(uint64_t rep) { return rep & kRepPayloadMask; }
bool rep_is_array(uint64_t rep) { return (rep & kRepArray) != 0; }
bool rep_is_inlined(uint64_t rep) { return (rep & kRepInlined) != 0; }
bool rep_is_compressed(uint64_t rep) { return (rep & kRepCompressed) != 0; }

float half_to_float(uint16_t h) {
    const uint32_t sign = uint32_t(h & 0x8000u) << 16;
    int exponent = (h >> 10) & 31;
    uint32_t mantissa = h & 1023u, bits;
    if (exponent == 31) {
        bits = sign | 0x7f800000u | (mantissa << 13);
    } else if (exponent == 0) {
        if (!mantissa) {
            bits = sign;
        } else {
            exponent = 1;
            while (!(mantissa & 1024u)) {
                mantissa <<= 1;
                --exponent;
            }
            bits = sign | (uint32_t(exponent + 112) << 23) | ((mantissa & 1023u) << 13);
        }
    } else {
        bits = sign | (uint32_t(exponent + 112) << 23) | (mantissa << 13);
    }
    float f;
    std::memcpy(&f, &bits, 4);
    return f;
}

bool checked_add(uint64_t a, uint64_t b, uint64_t& out) {
    if (b > std::numeric_limits<uint64_t>::max() - a) return false;
    out = a + b;
    return true;
}

bool checked_mul(uint64_t a, uint64_t b, uint64_t& out) {
    if (a != 0 && b > std::numeric_limits<uint64_t>::max() / a) return false;
    out = a * b;
    return true;
}

// ---- LZ4 block codec + OpenUSD TfFastCompression framing ----

void lz4_write_len(std::vector<uint8_t>& out, size_t len) {
    while (len >= 255) {
        out.push_back(255);
        len -= 255;
    }
    out.push_back(uint8_t(len));
}

std::vector<uint8_t> lz4_compress_block(const uint8_t* src, size_t size) {
    std::vector<uint8_t> out;
    out.reserve(size + size / 255 + 16);
    if (size < 13) {
        const uint8_t tok = uint8_t(std::min<size_t>(size, 15) << 4);
        out.push_back(tok);
        if (size >= 15) lz4_write_len(out, size - 15);
        out.insert(out.end(), src, src + size);
        return out;
    }

    constexpr size_t kTableSize = 4096;
    constexpr size_t kLastLiterals = 5;
    constexpr size_t kMfLimit = 12;
    std::vector<int32_t> table(kTableSize, -1);
    auto hash4 = [](const uint8_t* p) -> uint32_t {
        const uint32_t v = le32(p);
        return (v * 2654435761u) >> 20;
    };

    const size_t limit = size - kMfLimit;
    const size_t match_end = size - kLastLiterals;
    size_t anchor = 0;
    size_t pos = 0;
    while (pos <= limit) {
        const uint32_t h = hash4(src + pos);
        const int32_t ref = table[h];
        table[h] = int32_t(pos);
        if (ref < 0 || pos - size_t(ref) > 65535u || pos == size_t(ref) ||
            std::memcmp(src + ref, src + pos, 4) != 0) {
            ++pos;
            continue;
        }
        size_t match_pos = pos + 4;
        size_t ref_pos = size_t(ref) + 4;
        while (match_pos < match_end && src[match_pos] == src[ref_pos]) {
            ++match_pos;
            ++ref_pos;
        }
        const size_t lit_len = pos - anchor;
        const size_t match_len = match_pos - pos - 4;
        const uint8_t tok = uint8_t((std::min<size_t>(lit_len, 15) << 4) | std::min<size_t>(match_len, 15));
        out.push_back(tok);
        if (lit_len >= 15) lz4_write_len(out, lit_len - 15);
        out.insert(out.end(), src + anchor, src + pos);
        put16(out, uint16_t(pos - size_t(ref)));
        if (match_len >= 15) lz4_write_len(out, match_len - 15);
        anchor = match_pos;
        pos = match_pos;
    }

    const size_t lit_len = size - anchor;
    out.push_back(uint8_t(std::min<size_t>(lit_len, 15) << 4));
    if (lit_len >= 15) lz4_write_len(out, lit_len - 15);
    out.insert(out.end(), src + anchor, src + size);
    return out;
}

size_t lz4_decompress_block(const uint8_t* src, size_t src_size, uint8_t* dst, size_t dst_cap,
                            const std::string& path) {
    auto fail = [&] { return std::runtime_error(path + ": damaged USD LZ4 block"); };
    size_t sp = 0, dp = 0;
    while (sp < src_size) {
        const uint8_t tok = src[sp++];
        size_t lit_len = tok >> 4;
        if (lit_len == 15) {
            uint8_t b = 255;
            while (b == 255) {
                if (sp >= src_size) throw fail();
                b = src[sp++];
                if (b > std::numeric_limits<size_t>::max() - lit_len) throw fail();
                lit_len += b;
            }
        }
        if (lit_len > src_size - sp || lit_len > dst_cap - dp) throw fail();
        if (lit_len) {
            std::memcpy(dst + dp, src + sp, lit_len);
            sp += lit_len;
            dp += lit_len;
        }
        if (sp == src_size) break;
        if (src_size - sp < 2) throw fail();
        const size_t offset = le16(src + sp);
        sp += 2;
        if (offset == 0 || offset > dp) throw fail();
        size_t match_len = (tok & 0x0fu);
        if (match_len == 15) {
            uint8_t b = 255;
            while (b == 255) {
                if (sp >= src_size) throw fail();
                b = src[sp++];
                if (b > std::numeric_limits<size_t>::max() - match_len) throw fail();
                match_len += b;
            }
        }
        if (match_len > std::numeric_limits<size_t>::max() - 4) throw fail();
        match_len += 4;
        if (match_len > dst_cap - dp) throw fail();
        size_t ref = dp - offset;
        for (size_t k = 0; k < match_len; ++k) dst[dp++] = dst[ref++];
    }
    return dp;
}

std::vector<uint8_t> tf_fast_compress(const uint8_t* src, size_t size) {
    if (size > kMaxLz4Chunk) throw std::runtime_error("USD metadata block exceeds single LZ4 chunk limit");
    const std::vector<uint8_t> block = lz4_compress_block(src, size);
    std::vector<uint8_t> out;
    out.reserve(1 + block.size());
    out.push_back(0);
    out.insert(out.end(), block.begin(), block.end());
    return out;
}

std::vector<uint8_t> tf_fast_decompress(const uint8_t* src, size_t src_size, size_t dst_cap,
                                        const std::string& path, size_t limit = kMaxMetaBytes) {
    auto fail = [&] { return std::runtime_error(path + ": damaged USD compressed block"); };
    if (dst_cap > limit) throw std::runtime_error(path + ": USD metadata block exceeds size limit");
    if (src_size == 0) {
        if (dst_cap == 0) return {};
        throw fail();
    }
    std::vector<uint8_t> dst(dst_cap);
    const uint8_t chunks = src[0];
    if (chunks == 0) {
        const size_t got = lz4_decompress_block(src + 1, src_size - 1, dst.data(), dst_cap, path);
        dst.resize(got);
        return dst;
    }
    if (chunks > 127) throw fail();
    size_t sp = 1, dp = 0;
    for (uint8_t c = 0; c < chunks; ++c) {
        if (src_size - sp < 4) throw fail();
        const int32_t packed_i = le32s(src + sp);
        sp += 4;
        if (packed_i < 0 || size_t(packed_i) > src_size - sp) throw fail();
        const size_t packed = size_t(packed_i);
        const size_t chunk_cap = std::min(dst_cap - dp, kMaxLz4Chunk);
        const size_t got = lz4_decompress_block(src + sp, packed, dst.data() + dp, chunk_cap, path);
        sp += packed;
        dp += got;
    }
    if (sp != src_size) throw fail();
    dst.resize(dp);
    return dst;
}

// ---- OpenUSD Crate delta + 2-bit code integer compression ----

std::vector<uint8_t> encode_ints(const int32_t* values, size_t n) {
    if (n == 0) return {};
    std::vector<int32_t> deltas(n);
    std::unordered_map<int32_t, size_t> counts;
    uint32_t prev = 0;
    for (size_t i = 0; i < n; ++i) {
        const uint32_t cur = uint32_t(values[i]);
        const int32_t d = int32_t(cur - prev);
        prev = cur;
        deltas[i] = d;
        ++counts[d];
    }
    int32_t common = deltas[0];
    size_t best = 0;
    for (const auto& [val, count] : counts) {
        if (count > best || (count == best && val > common)) {
            common = val;
            best = count;
        }
    }
    const size_t code_bytes = (n * 2 + 7) / 8;
    std::vector<uint8_t> raw;
    raw.reserve(4 + code_bytes + n * 2);
    put32(raw, uint32_t(common));
    raw.resize(4 + code_bytes, 0);
    for (size_t i = 0; i < n; ++i) {
        const int32_t d = deltas[i];
        uint8_t code = 0;
        if (d == common) {
            code = 0;
        } else if (d >= -128 && d <= 127) {
            code = 1;
            raw.push_back(uint8_t(int8_t(d)));
        } else if (d >= -32768 && d <= 32767) {
            code = 2;
            put16(raw, uint16_t(int16_t(d)));
        } else {
            code = 3;
            put32(raw, uint32_t(d));
        }
        raw[4 + (i >> 2)] |= uint8_t(code << ((i & 3) * 2));
    }
    return tf_fast_compress(raw.data(), raw.size());
}

std::vector<int32_t> decode_ints(const uint8_t* src, size_t src_size, size_t n, const std::string& path,
                                 size_t limit = kMaxMetaBytes) {
    if (n == 0) return {};
    const uint64_t code_bytes64 = (uint64_t(n) * 2 + 7) / 8;
    uint64_t max_raw = 0;
    uint64_t data_max = 0;
    if (!checked_mul(uint64_t(n), 4, data_max) || !checked_add(4 + code_bytes64, data_max, max_raw) ||
        max_raw > limit)
        throw std::runtime_error(path + ": USD integer array exceeds size limit");
    const std::vector<uint8_t> raw = tf_fast_decompress(src, src_size, size_t(max_raw), path, limit);
    const size_t code_bytes = size_t(code_bytes64);
    if (raw.size() < 4 + code_bytes) throw std::runtime_error(path + ": truncated USD integer array");
    const int32_t common = le32s(raw.data());
    size_t vp = 4 + code_bytes;
    uint32_t prev = 0;
    std::vector<int32_t> out(n);
    for (size_t i = 0; i < n; ++i) {
        const uint8_t code = (raw[4 + (i >> 2)] >> ((i & 3) * 2)) & 3u;
        int32_t d = common;
        if (code == 1) {
            if (raw.size() - vp < 1) throw std::runtime_error(path + ": truncated USD int8 stream");
            d = int8_t(raw[vp++]);
        } else if (code == 2) {
            if (raw.size() - vp < 2) throw std::runtime_error(path + ": truncated USD int16 stream");
            d = int16_t(le16(raw.data() + vp));
            vp += 2;
        } else if (code == 3) {
            if (raw.size() - vp < 4) throw std::runtime_error(path + ": truncated USD int32 stream");
            d = le32s(raw.data() + vp);
            vp += 4;
        }
        prev += uint32_t(d);
        out[i] = int32_t(prev);
    }
    if (vp != raw.size()) throw std::runtime_error(path + ": trailing bytes in USD integer array");
    return out;
}

// ---- Minimal USDZ (STORE + 64-byte aligned payload) entry locator ----

struct UsdzSlice {
    bool is_usdz = false;
    uint64_t offset = 0;
    uint64_t size = 0;
};

void read_exact(std::ifstream& f, uint64_t offset, void* dst, size_t size, const std::string& path) {
    if (offset > uint64_t(std::numeric_limits<std::streamoff>::max()))
        throw std::runtime_error(path + ": USD file offset out of range");
    f.clear();
    f.seekg(std::streamoff(offset), std::ios::beg);
    if (!f || (size > 0 && !f.read(reinterpret_cast<char*>(dst), std::streamsize(size))))
        throw std::runtime_error(path + ": truncated USD data");
}

uint64_t file_size_of(std::ifstream& f, const std::string& path) {
    f.clear();
    f.seekg(0, std::ios::end);
    const std::streamoff end = f.tellg();
    if (end < 0) throw std::runtime_error(path + ": cannot determine file size");
    return uint64_t(end);
}

bool is_usd_entry_name(const std::string& name) {
    const std::string low = lower(name);
    return ends_with(low, ".usdc") || ends_with(low, ".usd");
}

bool locate_crate_slice(const std::string& path, std::ifstream& file, UsdzSlice& slice, std::string& err) {
    file.open(path, std::ios::binary);
    if (!file) {
        err = "cannot open " + path;
        return false;
    }
    const uint64_t total = file_size_of(file, path);
    if (total < 8) {
        err = "not a USD file";
        return false;
    }
    uint8_t magic[8];
    read_exact(file, 0, magic, 8, path);
    if (std::memcmp(magic, kCrateIdent, 8) == 0) {
        slice = {false, 0, total};
        return true;
    }
    if (magic[0] != 'P' || magic[1] != 'K') {
        err = "not a binary Crate (.usdc) or USDZ file";
        return false;
    }
    mz_zip_archive zip{};
    if (!mz_zip_reader_init_file(&zip, path.c_str(), 0)) {
        err = "not a valid USDZ archive";
        return false;
    }
    const mz_uint num_files = mz_zip_reader_get_num_files(&zip);
    mz_zip_archive_file_stat found{};
    bool ok = false;
    for (mz_uint i = 0; i < num_files; ++i) {
        mz_zip_archive_file_stat st{};
        if (!mz_zip_reader_file_stat(&zip, i, &st)) continue;
        if (st.m_is_directory || !is_usd_entry_name(st.m_filename)) continue;
        if (st.m_is_encrypted) {
            err = "encrypted USDZ entries are not supported";
            break;
        }
        if (st.m_method != 0) {
            err = "compressed USDZ entries are not supported";
            break;
        }
        if (st.m_comp_size != st.m_uncomp_size) {
            err = "inconsistent USDZ entry size";
            break;
        }
        found = st;
        ok = true;
        break;
    }
    mz_zip_reader_end(&zip);
    if (!ok) {
        if (err.empty()) err = "USDZ archive contains no .usdc layer";
        return false;
    }
    uint8_t lfh[30];
    uint64_t lfh_end = 0;
    if (!checked_add(found.m_local_header_ofs, 30, lfh_end) || lfh_end > total) {
        err = "damaged USDZ local header";
        return false;
    }
    read_exact(file, found.m_local_header_ofs, lfh, 30, path);
    if (le32(lfh) != 0x04034b50u) {
        err = "invalid USDZ local header signature";
        return false;
    }
    const uint64_t data_ofs = found.m_local_header_ofs + 30 + le16(lfh + 26) + le16(lfh + 28);
    uint64_t data_end = 0;
    if (!checked_add(data_ofs, found.m_uncomp_size, data_end) || data_end > total || found.m_uncomp_size < 8) {
        err = "USDZ layer lies outside the archive";
        return false;
    }
    read_exact(file, data_ofs, magic, 8, path);
    if (std::memcmp(magic, kCrateIdent, 8) != 0) {
        err = "USDZ root layer is not binary Crate (.usdc)";
        return false;
    }
    slice = {true, data_ofs, found.m_uncomp_size};
    return true;
}

// ---- Crate reader ----

struct CrateSection {
    std::string name;
    uint64_t start = 0;
    uint64_t size = 0;
};

struct AttrSource {
    uint64_t rep = 0;
    bool present = false;
};

struct CrateMeta {
    std::vector<std::string> tokens;
    std::vector<std::pair<uint32_t, uint64_t>> fields;
    std::vector<int32_t> fieldsets;
    std::map<std::string, std::map<std::string, uint64_t>> prim_fields;
    std::map<std::string, std::map<std::string, std::map<std::string, uint64_t>>> prim_attrs;
    std::string default_prim;
    std::string splat_prim;
    int splat_prims = 0;
    std::string up_axis = "Y";  // OpenUSD's fallback
    uint64_t meters_per_unit = 0;  // a rep; 0 when not authored
};

std::vector<uint8_t> read_section_bytes(std::ifstream& f, const UsdzSlice& slice, const CrateSection& sec,
                                        const std::string& path) {
    if (sec.size > kMaxMetaBytes) throw std::runtime_error(path + ": USD section exceeds size limit");
    std::vector<uint8_t> buf(size_t(sec.size));
    read_exact(f, slice.offset + sec.start, buf.data(), buf.size(), path);
    return buf;
}

const CrateSection* find_section(const std::vector<CrateSection>& secs, const char* name) {
    for (const CrateSection& s : secs)
        if (s.name == name) return &s;
    return nullptr;
}

void read_compressed_int_chunk(const std::vector<uint8_t>& buf, size_t& pos, size_t n,
                               std::vector<int32_t>& out, const std::string& path) {
    if (buf.size() - pos < 8) throw std::runtime_error(path + ": truncated USD section header");
    const uint64_t comp = le64(buf.data() + pos);
    pos += 8;
    if (comp > buf.size() - pos) throw std::runtime_error(path + ": truncated USD compressed ints");
    out = decode_ints(buf.data() + pos, size_t(comp), n, path);
    pos += size_t(comp);
}

CrateMeta parse_crate_meta(std::ifstream& f, const UsdzSlice& slice, const std::string& path) {
    auto fail = [&](const std::string& why) { return std::runtime_error(path + ": " + why); };
    if (slice.size < kBootstrapSize) throw fail("truncated USD Crate header");
    uint8_t boot[kBootstrapSize];
    read_exact(f, slice.offset, boot, kBootstrapSize, path);
    if (std::memcmp(boot, kCrateIdent, 8) != 0) throw fail("not a binary Crate (.usdc) file");
    const uint8_t major = boot[8], minor = boot[9];
    if (major != 0 || minor < 7 || minor > 12)
        throw fail("unsupported USD Crate version " + std::to_string(major) + "." + std::to_string(minor));
    const int64_t toc_off_s = int64_t(le64(boot + 16));
    if (toc_off_s < int64_t(kBootstrapSize) || uint64_t(toc_off_s) > slice.size - 8)
        throw fail("invalid USD Crate TOC offset");
    const uint64_t toc_off = uint64_t(toc_off_s);

    uint8_t num_sec_buf[8];
    read_exact(f, slice.offset + toc_off, num_sec_buf, 8, path);
    const uint64_t num_sec = le64(num_sec_buf);
    uint64_t sec_bytes = 0, toc_end = 0;
    if (num_sec > 64 || !checked_mul(num_sec, kSectionSize, sec_bytes) ||
        !checked_add(toc_off + 8, sec_bytes, toc_end) || toc_end > slice.size)
        throw fail("invalid USD Crate table of contents");
    std::vector<uint8_t> sec_raw(static_cast<size_t>(sec_bytes));
    read_exact(f, slice.offset + toc_off + 8, sec_raw.data(), sec_raw.size(), path);
    std::vector<CrateSection> sections;
    sections.reserve(size_t(num_sec));
    for (uint64_t i = 0; i < num_sec; ++i) {
        const uint8_t* p = sec_raw.data() + size_t(i) * kSectionSize;
        size_t len = 0;
        while (len < 16 && p[len] != '\0') ++len;
        const int64_t start_s = int64_t(le64(p + 16));
        const int64_t size_s = int64_t(le64(p + 24));
        uint64_t end = 0;
        if (start_s < 0 || size_s < 0 || !checked_add(uint64_t(start_s), uint64_t(size_s), end) || end > slice.size)
            throw fail("USD section lies outside the file");
        sections.push_back({std::string(reinterpret_cast<const char*>(p), len), uint64_t(start_s), uint64_t(size_s)});
    }

    const CrateSection* tok_sec = find_section(sections, "TOKENS");
    const CrateSection* fld_sec = find_section(sections, "FIELDS");
    const CrateSection* fs_sec = find_section(sections, "FIELDSETS");
    const CrateSection* pth_sec = find_section(sections, "PATHS");
    const CrateSection* spc_sec = find_section(sections, "SPECS");
    if (!tok_sec || !fld_sec || !fs_sec || !pth_sec || !spc_sec)
        throw fail("USD file is missing required Crate sections");

    CrateMeta meta;
    {
        const std::vector<uint8_t> buf = read_section_bytes(f, slice, *tok_sec, path);
        if (buf.size() < 24) throw fail("truncated USD TOKENS section");
        const uint64_t num_tokens = le64(buf.data());
        const uint64_t uncomp = le64(buf.data() + 8);
        const uint64_t comp = le64(buf.data() + 16);
        if (comp > buf.size() - 24 || uncomp > kMaxMetaBytes) throw fail("invalid USD TOKENS sizes");
        const std::vector<uint8_t> raw = tf_fast_decompress(buf.data() + 24, size_t(comp), size_t(uncomp), path);
        if (raw.size() != uncomp) throw fail("USD TOKENS size mismatch");
        size_t at = 0;
        meta.tokens.reserve(size_t(std::min<uint64_t>(num_tokens, raw.size() + 1)));
        for (uint64_t i = 0; i < num_tokens; ++i) {
            const void* nul = at < raw.size() ? std::memchr(raw.data() + at, 0, raw.size() - at) : nullptr;
            if (!nul) throw fail("truncated USD token string");
            const size_t end = size_t(static_cast<const uint8_t*>(nul) - raw.data());
            meta.tokens.emplace_back(reinterpret_cast<const char*>(raw.data() + at), end - at);
            at = end + 1;
        }
        if (at != raw.size()) throw fail("trailing bytes in USD TOKENS");
    }

    auto token_at = [&](int64_t idx) -> const std::string& {
        if (idx < 0 || uint64_t(idx) >= meta.tokens.size()) throw fail("USD token index out of range");
        return meta.tokens[size_t(idx)];
    };

    {
        const std::vector<uint8_t> buf = read_section_bytes(f, slice, *fld_sec, path);
        if (buf.size() < 8) throw fail("truncated USD FIELDS section");
        const uint64_t num_fields = le64(buf.data());
        if (num_fields > kMaxMetaBytes / 8) throw fail("USD FIELDS count out of range");
        size_t pos = 8;
        std::vector<int32_t> tok_idx;
        read_compressed_int_chunk(buf, pos, size_t(num_fields), tok_idx, path);
        if (buf.size() - pos < 8) throw fail("truncated USD FIELDS reps header");
        const uint64_t reps_comp = le64(buf.data() + pos);
        pos += 8;
        if (reps_comp > buf.size() - pos) throw fail("truncated USD FIELDS reps payload");
        const size_t reps_raw_len = size_t(num_fields) * 8;
        const std::vector<uint8_t> reps_raw =
            tf_fast_decompress(buf.data() + pos, size_t(reps_comp), reps_raw_len, path);
        if (reps_raw.size() != reps_raw_len) throw fail("USD FIELDS reps size mismatch");
        meta.fields.resize(size_t(num_fields));
        for (size_t i = 0; i < size_t(num_fields); ++i) {
            const uint32_t ti = uint32_t(tok_idx[i]);
            if (ti >= meta.tokens.size()) throw fail("USD field token index out of range");
            meta.fields[i] = {ti, le64(reps_raw.data() + i * 8)};
        }
    }

    {
        const std::vector<uint8_t> buf = read_section_bytes(f, slice, *fs_sec, path);
        if (buf.size() < 8) throw fail("truncated USD FIELDSETS section");
        const uint64_t num_fs = le64(buf.data());
        if (num_fs > kMaxMetaBytes / 4) throw fail("USD FIELDSETS count out of range");
        size_t pos = 8;
        read_compressed_int_chunk(buf, pos, size_t(num_fs), meta.fieldsets, path);
    }

    std::vector<std::string> path_table;
    {
        const std::vector<uint8_t> buf = read_section_bytes(f, slice, *pth_sec, path);
        if (buf.size() < 16) throw fail("truncated USD PATHS section");
        const uint64_t num_paths = le64(buf.data());
        const uint64_t num_enc = le64(buf.data() + 8);
        if (num_paths > kMaxMetaBytes / 16 || num_enc > kMaxMetaBytes / 16) throw fail("USD PATHS count out of range");
        size_t pos = 16;
        std::vector<int32_t> path_idx, elem_tok, jumps;
        read_compressed_int_chunk(buf, pos, size_t(num_enc), path_idx, path);
        read_compressed_int_chunk(buf, pos, size_t(num_enc), elem_tok, path);
        read_compressed_int_chunk(buf, pos, size_t(num_enc), jumps, path);
        path_table.resize(size_t(num_paths));
        struct Frame {
            std::string parent;
            size_t idx;
        };
        std::vector<Frame> stack;
        std::vector<uint8_t> path_seen(size_t(num_paths), 0);
        if (num_enc > 0) stack.push_back({"", 0});
        size_t visited = 0;
        while (!stack.empty()) {
            if (++visited > size_t(num_enc) * 2 + 8 || stack.size() > 1024) throw fail("invalid USD PATHS tree");
            Frame cur = std::move(stack.back());
            stack.pop_back();
            if (cur.idx >= size_t(num_enc)) throw fail("USD PATHS index out of range");
            const uint32_t pi = uint32_t(path_idx[cur.idx]);
            if (pi >= size_t(num_paths)) throw fail("USD path index out of range");
            const int32_t raw_tok = elem_tok[cur.idx];
            const int64_t abs_tok = raw_tok < 0 ? -int64_t(raw_tok) : int64_t(raw_tok);
            const std::string& elem = token_at(abs_tok);
            std::string full;
            if (cur.parent.empty()) {
                full = "/";
            } else if (raw_tok < 0) {
                full = cur.parent + "." + elem;
            } else {
                full = cur.parent == "/" ? ("/" + elem) : (cur.parent + "/" + elem);
            }
            path_table[pi] = full;
            path_seen[pi] = 1;
            const int32_t jump = jumps[cur.idx];
            if (jump < -2) throw fail("invalid USD PATHS jump");
            const bool has_child = jump == -1 || jump > 0;
            const bool has_sibling = jump == 0 || jump > 0;
            if (cur.parent.empty() && has_sibling) throw fail("USD root path cannot have siblings");
            if (has_sibling) {
                const size_t sib = jump == 0 ? cur.idx + 1 : cur.idx + size_t(jump);
                if (sib <= cur.idx || sib >= size_t(num_enc)) throw fail("USD PATHS sibling jump out of range");
                stack.push_back({cur.parent, sib});
            }
            if (has_child) {
                if (cur.idx + 1 >= size_t(num_enc)) throw fail("USD PATHS child index out of range");
                stack.push_back({full, cur.idx + 1});
            }
        }
        // Reject specs referencing holes in the path table below.
        for (size_t i = 0; i < path_seen.size(); ++i)
            if (!path_seen[i]) path_table[i].clear();
    }

    {
        const std::vector<uint8_t> buf = read_section_bytes(f, slice, *spc_sec, path);
        if (buf.size() < 8) throw fail("truncated USD SPECS section");
        const uint64_t num_specs = le64(buf.data());
        if (num_specs > kMaxMetaBytes / 16) throw fail("USD SPECS count out of range");
        size_t pos = 8;
        std::vector<int32_t> path_idx, fs_idx, spec_types;
        read_compressed_int_chunk(buf, pos, size_t(num_specs), path_idx, path);
        read_compressed_int_chunk(buf, pos, size_t(num_specs), fs_idx, path);
        read_compressed_int_chunk(buf, pos, size_t(num_specs), spec_types, path);
        for (size_t i = 0; i < size_t(num_specs); ++i) {
            const uint32_t pi = uint32_t(path_idx[i]);
            const uint32_t fi = uint32_t(fs_idx[i]);
            const uint32_t st = uint32_t(spec_types[i]);
            if (pi >= path_table.size() || path_table[pi].empty() || fi >= meta.fieldsets.size())
                throw fail("USD spec index out of range");
            const std::string& p = path_table[pi];
            std::map<std::string, uint64_t> kv;
            for (size_t k = fi; k < meta.fieldsets.size() && meta.fieldsets[k] != -1; ++k) {
                const uint32_t fld = uint32_t(meta.fieldsets[k]);
                if (fld >= meta.fields.size()) throw fail("USD fieldset index out of range");
                kv[meta.tokens[meta.fields[fld].first]] = meta.fields[fld].second;
            }
            if (st == kSpecPseudoRoot) {
                const auto it = kv.find("defaultPrim");
                if (it != kv.end() && rep_is_inlined(it->second) && rep_type(it->second) == kTypeToken)
                    meta.default_prim = token_at(int64_t(uint32_t(rep_payload(it->second))));
                const auto up = kv.find("upAxis");
                if (up != kv.end() && rep_is_inlined(up->second) && rep_type(up->second) == kTypeToken)
                    meta.up_axis = token_at(int64_t(uint32_t(rep_payload(up->second))));
                const auto unit = kv.find("metersPerUnit");
                if (unit != kv.end()) meta.meters_per_unit = unit->second;
            } else if (st == kSpecPrim) {
                meta.prim_fields[p] = std::move(kv);
            } else if (st == kSpecAttribute) {
                const size_t dot = p.rfind('.');
                if (dot != std::string::npos) meta.prim_attrs[p.substr(0, dot)][p.substr(dot + 1)] = std::move(kv);
            }
        }
    }

    auto is_splat_prim = [&](const std::map<std::string, uint64_t>& fields) {
        const auto it = fields.find("typeName");
        if (it == fields.end() || !rep_is_inlined(it->second) || rep_type(it->second) != kTypeToken) return false;
        const uint32_t ti = uint32_t(rep_payload(it->second));
        return ti < meta.tokens.size() && meta.tokens[ti] == kSplatSchema;
    };
    if (!meta.default_prim.empty()) {
        const std::string dp = "/" + meta.default_prim;
        const auto it = meta.prim_fields.find(dp);
        if (it != meta.prim_fields.end() && is_splat_prim(it->second)) meta.splat_prim = dp;
    }
    for (const auto& [p, fields] : meta.prim_fields) {
        if (!is_splat_prim(fields)) continue;
        ++meta.splat_prims;
        if (meta.splat_prim.empty()) meta.splat_prim = p;
    }
    return meta;
}

std::vector<uint8_t> read_array_bytes(std::ifstream& f, const UsdzSlice& slice, uint64_t rep, size_t elem_bytes,
                                      uint64_t& out_count, const std::string& path, const char* attr) {
    if (!rep_is_array(rep) || rep_is_inlined(rep))
        throw std::runtime_error(path + ": USD attribute " + attr + " is not an array");
    if (rep_is_compressed(rep))
        throw std::runtime_error(path + ": compressed USD array for " + attr + " is not supported");
    const uint64_t off = rep_payload(rep);
    uint64_t header_end = 0;
    if (off < kBootstrapSize || !checked_add(off, 8, header_end) || header_end > slice.size)
        throw std::runtime_error(path + ": USD attribute " + attr + " offset out of range");
    uint8_t count_buf[8];
    read_exact(f, slice.offset + off, count_buf, 8, path);
    const uint64_t count = le64(count_buf);
    uint64_t bytes = 0, data_end = 0;
    if (!checked_mul(count, uint64_t(elem_bytes), bytes) || !checked_add(header_end, bytes, data_end) ||
        data_end > slice.size)
        throw std::runtime_error(path + ": USD attribute " + attr + " lies outside the file");
    if (bytes > uint64_t(std::numeric_limits<size_t>::max()))
        throw std::runtime_error(path + ": USD attribute " + attr + " is too large");
    std::vector<uint8_t> data(static_cast<size_t>(bytes));
    if (bytes > 0) read_exact(f, slice.offset + header_end, data.data(), data.size(), path);
    out_count = count;
    return data;
}

// OpenUSD packs a scalar array of 16 or more as integers ('i') or as indexes
// into a table of its values ('t') when either is smaller.
std::vector<float> read_packed_scalars(std::ifstream& f, const UsdzSlice& slice, uint64_t rep, uint64_t expected,
                                       const std::string& path, const char* attr) {
    auto fail = [&] { return std::runtime_error(path + ": damaged compressed USD array for " + attr); };
    uint64_t at = rep_payload(rep);
    auto take = [&](void* dst, uint64_t size) {
        uint64_t end = 0;
        if (!checked_add(at, size, end) || end > slice.size) throw fail();
        read_exact(f, slice.offset + at, dst, size_t(size), path);
        at = end;
    };
    uint64_t count = 0;
    take(&count, 8);
    // The packed size says little about the count, so nothing is sized from it alone.
    if (count != expected) throw std::runtime_error(path + ": USD attribute counts do not match positions");
    const bool half = rep_type(rep) == kTypeHalf;
    const size_t elem = half ? 2 : 4;
    auto unpack = [&](const std::vector<uint8_t>& raw) {
        std::vector<float> out(raw.size() / elem);
        if (half) for (size_t i = 0; i < out.size(); ++i) out[i] = half_to_float(le16(raw.data() + i * 2));
        else if (!raw.empty()) std::memcpy(out.data(), raw.data(), raw.size());
        return out;
    };
    if (count < kMinCompressedArray) {
        std::vector<uint8_t> raw(size_t(count) * elem);
        take(raw.data(), raw.size());
        return unpack(raw);
    }
    char code = 0;
    take(&code, 1);
    if (code != 'i' && code != 't') throw fail();
    std::vector<float> table;
    if (code == 't') {
        uint32_t entries = 0;
        take(&entries, 4);
        if (entries > count) throw fail();
        std::vector<uint8_t> raw(size_t(entries) * elem);
        take(raw.data(), raw.size());
        table = unpack(raw);
    }
    uint64_t packed_size = 0;
    take(&packed_size, 8);
    if (packed_size > slice.size - at) throw fail();
    std::vector<uint8_t> packed(static_cast<size_t>(packed_size));
    take(packed.data(), packed_size);
    const std::vector<int32_t> ints =
        decode_ints(packed.data(), packed.size(), size_t(count), path, std::numeric_limits<size_t>::max());
    std::vector<float> out(ints.size());
    for (size_t i = 0; i < out.size(); ++i) {
        if (code == 't' && uint32_t(ints[i]) >= table.size()) throw fail();
        out[i] = code == 't' ? table[uint32_t(ints[i])] : float(ints[i]);
    }
    return out;
}

std::vector<float> read_scalar_array(std::ifstream& f, const UsdzSlice& slice, uint64_t rep, uint64_t expected,
                                     uint64_t& count, const std::string& path, const char* attr) {
    const uint8_t type = rep_type(rep);
    if ((type == kTypeFloat || type == kTypeHalf) && rep_is_array(rep) && !rep_is_inlined(rep) &&
        rep_is_compressed(rep)) {
        std::vector<float> out = read_packed_scalars(f, slice, rep, expected, path, attr);
        count = out.size();
        return out;
    }
    if (type == kTypeFloat) {
        const std::vector<uint8_t> raw = read_array_bytes(f, slice, rep, 4, count, path, attr);
        std::vector<float> out(static_cast<size_t>(count));
        if (!raw.empty()) std::memcpy(out.data(), raw.data(), raw.size());
        return out;
    }
    if (type == kTypeHalf) {
        const std::vector<uint8_t> raw = read_array_bytes(f, slice, rep, 2, count, path, attr);
        std::vector<float> out(static_cast<size_t>(count));
        for (size_t i = 0; i < size_t(count); ++i) out[i] = half_to_float(le16(raw.data() + i * 2));
        return out;
    }
    throw std::runtime_error(path + ": unsupported USD scalar type for " + attr);
}

std::vector<float> read_vec3_array(std::ifstream& f, const UsdzSlice& slice, uint64_t rep, uint64_t& count,
                                   const std::string& path, const char* attr) {
    const uint8_t type = rep_type(rep);
    if (type == kTypeVec3f) {
        const std::vector<uint8_t> raw = read_array_bytes(f, slice, rep, 12, count, path, attr);
        std::vector<float> out(size_t(count) * 3);
        if (!raw.empty()) std::memcpy(out.data(), raw.data(), raw.size());
        return out;
    }
    if (type == kTypeVec3h) {
        const std::vector<uint8_t> raw = read_array_bytes(f, slice, rep, 6, count, path, attr);
        std::vector<float> out(size_t(count) * 3);
        for (size_t i = 0; i < size_t(count) * 3; ++i) out[i] = half_to_float(le16(raw.data() + i * 2));
        return out;
    }
    throw std::runtime_error(path + ": unsupported USD vec3 type for " + attr);
}

std::vector<float> read_quat_array(std::ifstream& f, const UsdzSlice& slice, uint64_t rep, uint64_t& count,
                                   const std::string& path, const char* attr) {
    const uint8_t type = rep_type(rep);
    if (type == kTypeQuatf) {
        const std::vector<uint8_t> raw = read_array_bytes(f, slice, rep, 16, count, path, attr);
        std::vector<float> out(size_t(count) * 4);
        if (!raw.empty()) std::memcpy(out.data(), raw.data(), raw.size());
        return out;
    }
    if (type == kTypeQuath) {
        const std::vector<uint8_t> raw = read_array_bytes(f, slice, rep, 8, count, path, attr);
        std::vector<float> out(size_t(count) * 4);
        for (size_t i = 0; i < size_t(count) * 4; ++i) out[i] = half_to_float(le16(raw.data() + i * 2));
        return out;
    }
    throw std::runtime_error(path + ": unsupported USD quat type for " + attr);
}

// A numeric value as doubles, a quaternion's real part last; empty for a type
// no transform op or stage unit uses.
std::vector<double> read_value(std::ifstream& f, const UsdzSlice& slice, uint64_t rep, const std::string& path) {
    if (rep_is_array(rep)) return {};
    size_t n = 0, elem = 0;
    switch (rep_type(rep)) {
    case kTypeHalf: n = 1, elem = 2; break;
    case kTypeFloat: n = 1, elem = 4; break;
    case kTypeDouble: n = 1, elem = 8; break;
    case kTypeVec3h: n = 3, elem = 2; break;
    case kTypeVec3f: n = 3, elem = 4; break;
    case kTypeVec3d: n = 3, elem = 8; break;
    case kTypeQuath: n = 4, elem = 2; break;
    case kTypeQuatf: n = 4, elem = 4; break;
    case kTypeQuatd: n = 4, elem = 8; break;
    case kTypeMatrix4d: n = 16, elem = 8; break;
    default: return {};
    }
    std::vector<double> out(n, 0.0);
    uint8_t raw[128];
    if (rep_is_inlined(rep)) {
        // Vectors and a matrix's diagonal inline as int8, a double as float.
        for (int k = 0; k < 8; ++k) raw[k] = uint8_t(rep_payload(rep) >> (8 * k));
        if (n == 4) return {};
        if (n == 3) for (size_t k = 0; k < 3; ++k) out[k] = int8_t(raw[k]);
        if (n == 16) for (size_t k = 0; k < 4; ++k) out[k * 5] = int8_t(raw[k]);
        if (n != 1) return out;
        elem = std::min<size_t>(elem, 4);
    } else {
        const uint64_t at = rep_payload(rep);
        if (at > slice.size || n * elem > slice.size - at) throw std::runtime_error(path + ": USD value lies outside the file");
        read_exact(f, slice.offset + at, raw, n * elem, path);
    }
    for (size_t k = 0; k < n; ++k) {
        if (elem == 2) out[k] = half_to_float(le16(raw + k * 2));
        if (elem == 8) std::memcpy(&out[k], raw + k * 8, 8);
        if (elem == 4) {
            float v;
            std::memcpy(&v, raw + k * 4, 4);
            out[k] = v;
        }
    }
    return out;
}

// Whether a transform op moves nothing. One that cannot be evaluated does move.
bool identity_op(std::ifstream& f, const UsdzSlice& slice, const std::string& op,
                 const std::map<std::string, uint64_t>& fields, const std::string& path) {
    const auto it = fields.find("default");
    if (it == fields.end() || fields.count("timeSamples")) return false;
    const std::vector<double> v = read_value(f, slice, it->second, path);
    auto is = [&](const char* kind) { return op.rfind(std::string("xformOp:") + kind, 0) == 0; };
    auto all = [&](double want) { return std::all_of(v.begin(), v.end(), [&](double x) { return x == want; }); };
    if (v.empty()) return false;
    if (is("translate") || is("rotate")) return all(0);
    if (is("scale")) return all(1);
    if (is("orient") && v.size() == 4) return v[0] == 0 && v[1] == 0 && v[2] == 0;
    if (is("transform") && v.size() == 16) {
        for (size_t k = 0; k < 16; ++k)
            if (v[k] != (k % 5 == 0 ? 1.0 : 0.0)) return false;
        return true;
    }
    return false;
}

// Whether the splat prim or a parent has a transform, which read_row leaves out.
bool has_transform(std::ifstream& f, const UsdzSlice& slice, const CrateMeta& meta, const std::string& path) {
    for (std::string prim = meta.splat_prim; !prim.empty(); prim.resize(prim.rfind('/'))) {
        const auto attrs = meta.prim_attrs.find(prim);
        if (attrs == meta.prim_attrs.end()) continue;
        const auto order = attrs->second.find("xformOpOrder");
        if (order == attrs->second.end()) continue;
        const auto rep = order->second.find("default");
        if (rep == order->second.end() || rep_payload(rep->second) == 0) continue;
        if (rep_type(rep->second) != kTypeToken) return true;
        uint64_t count = 0;
        const std::vector<uint8_t> raw = read_array_bytes(f, slice, rep->second, 4, count, path, "xformOpOrder");
        bool reset = false;
        for (size_t k = 0; k < size_t(count); ++k) {
            const uint32_t token = le32(raw.data() + k * 4);
            if (token >= meta.tokens.size()) throw std::runtime_error(path + ": USD token index out of range");
            std::string op = meta.tokens[token];
            if (op == "!resetXformStack!") {
                reset = true;
                continue;
            }
            if (op.rfind("!invert!", 0) == 0) op.erase(0, 8);
            const auto fields = attrs->second.find(op);
            if (fields == attrs->second.end() || !identity_op(f, slice, op, fields->second, path)) return true;
        }
        if (reset) return false;
    }
    return false;
}

// The splat prim's attributes and what the file says of them, before any array is read.
struct UsdSource {
    std::ifstream file;
    UsdzSlice slice;
    AttrSource positions, orientations, scales, opacities, sh;
    SplatFileInfo info;

    explicit UsdSource(const std::string& path) {
        std::string err;
        if (!locate_crate_slice(path, file, slice, err)) throw std::runtime_error(path + ": " + err);
        const CrateMeta meta = parse_crate_meta(file, slice, path);
        if (meta.splat_prim.empty())
            throw std::runtime_error(path + ": USD file has no " + std::string(kSplatSchema) + " prim");
        const auto attrs_it = meta.prim_attrs.find(meta.splat_prim);
        if (attrs_it == meta.prim_attrs.end())
            throw std::runtime_error(path + ": USD splat prim has no attributes");
        const auto& attrs = attrs_it->second;

        auto find_default = [&](const char* name, const char* alt) -> AttrSource {
            for (const char* key : {name, alt}) {
                if (!key) continue;
                const auto ait = attrs.find(key);
                if (ait == attrs.end()) continue;
                const auto dit = ait->second.find("default");
                if (dit != ait->second.end()) return {dit->second, true};
            }
            return {};
        };
        positions = find_default("positions", "positionsh");
        orientations = find_default("orientations", "orientationsh");
        scales = find_default("scales", "scalesh");
        opacities = find_default("opacities", "opacitiesh");
        sh = find_default("radiance:sphericalHarmonicsCoefficients", "radiance:sphericalHarmonicsCoefficientsh");
        if (!positions.present || !orientations.present || !scales.present || !opacities.present)
            throw std::runtime_error(path + ": USD splat prim is missing required attributes");

        info.format = SplatFormat::Usd;
        const uint64_t at = rep_payload(positions.rep);
        if (!rep_is_array(positions.rep) || rep_is_inlined(positions.rep) || at > slice.size - 8)
            throw std::runtime_error(path + ": USD attribute positions is not an array");
        uint8_t count[8];
        read_exact(file, slice.offset + at, count, 8, path);
        // Twelve or six bytes each, so a count past the file's size is damage.
        if (le64(count) > slice.size) throw std::runtime_error(path + ": USD attribute positions lies outside the file");
        info.num = int64_t(le64(count));

        const AttrSource degree = find_default("radiance:sphericalHarmonicsDegree", nullptr);
        if (sh.present) info.sh_degree = kFallbackShDegree;
        if (degree.present) {
            if (!rep_is_inlined(degree.rep) || rep_type(degree.rep) != kTypeInt)
                throw std::runtime_error(path + ": invalid USD spherical harmonics degree");
            const int authored = int32_t(uint32_t(rep_payload(degree.rep)));
            if (authored < 0 || authored > ColorBasis::kMaxShDegree)
                throw std::runtime_error(path + ": unsupported USD SH degree " + std::to_string(authored));
            if (sh.present) info.sh_degree = authored;
        }

        info.usd.splat_prims = meta.splat_prims;
        info.usd.prim = meta.splat_prim;
        info.usd.up_axis_y = meta.up_axis == "Y";
        info.usd.transform = has_transform(file, slice, meta, path);
        if (meta.meters_per_unit) {
            const std::vector<double> unit = read_value(file, slice, meta.meters_per_unit, path);
            if (unit.size() == 1) info.usd.meters_per_unit = unit[0];
        }
    }
};

class UsdDecoder : public Decoder {
public:
    explicit UsdDecoder(const std::string& path) {
        UsdSource source(path);
        info = source.info;
        std::ifstream& file = source.file;
        const UsdzSlice& slice = source.slice;
        uint64_t n_pos = 0, n_rot = 0, n_scl = 0, n_opa = 0;
        _positions = read_vec3_array(file, slice, source.positions.rep, n_pos, path, "positions");
        _orientations = read_quat_array(file, slice, source.orientations.rep, n_rot, path, "orientations");
        _scales = read_vec3_array(file, slice, source.scales.rep, n_scl, path, "scales");
        _opacities = read_scalar_array(file, slice, source.opacities.rep, n_pos, n_opa, path, "opacities");
        if (n_pos == 0) throw std::runtime_error(path + ": USD splat prim has zero particles");
        if (n_rot != n_pos || n_scl != n_pos || n_opa != n_pos)
            throw std::runtime_error(path + ": USD attribute counts do not match positions");
        if (!source.sh.present) return;
        uint64_t n_sh = 0, expected = 0;
        _sh = read_vec3_array(file, slice, source.sh.rep, n_sh, path, "radiance:sphericalHarmonicsCoefficients");
        _sh_stride = size_t(info.sh_degree + 1) * size_t(info.sh_degree + 1);
        if (!checked_mul(n_pos, _sh_stride, expected) || n_sh != expected)
            throw std::runtime_error(path + ": USD SH coefficient count does not match degree and positions");
    }

    void read_row(int64_t i, SplatCloud& dst, int64_t at, bool want_sh) const override {
        const size_t r = size_t(i), o = size_t(at);
        for (int a = 0; a < 3; ++a) {
            dst.means[o * 3 + size_t(a)] = _positions[r * 3 + size_t(a)];
            const float s = _scales[r * 3 + size_t(a)];
            dst.scales[o * 3 + size_t(a)] = s > 0.0f ? std::log(s) : kFallbackLogScale;
        }
        // GfQuatf stores (imag_x, imag_y, imag_z, real); SplatCloud stores (w, x, y, z).
        dst.quats[o * 4 + 0] = _orientations[r * 4 + 3];
        dst.quats[o * 4 + 1] = _orientations[r * 4 + 0];
        dst.quats[o * 4 + 2] = _orientations[r * 4 + 1];
        dst.quats[o * 4 + 3] = _orientations[r * 4 + 2];
        dst.opacities[o] = logit(_opacities[r]);

        if (_sh_stride == 0) {
            dst.features_dc[o * 3 + 0] = 0.0f;
            dst.features_dc[o * 3 + 1] = 0.0f;
            dst.features_dc[o * 3 + 2] = 0.0f;
            return;
        }
        const size_t base = r * _sh_stride * 3;
        dst.features_dc[o * 3 + 0] = _sh[base + 0];
        dst.features_dc[o * 3 + 1] = _sh[base + 1];
        dst.features_dc[o * 3 + 2] = _sh[base + 2];
        if (!want_sh || _sh_stride <= 1) return;
        const size_t rest = _sh_stride - 1;
        std::memcpy(&dst.features_sh[o * rest * 3], &_sh[base + 3], rest * 3 * sizeof(float));
    }

private:
    std::vector<float> _positions;
    std::vector<float> _orientations;
    std::vector<float> _scales;
    std::vector<float> _opacities;
    std::vector<float> _sh;
    size_t _sh_stride = 0;
};

// ---- Crate + USDZ writer ----

class TokenTable {
public:
    TokenTable() { intern(""); }

    uint32_t intern(const std::string& s) {
        const auto it = _index.find(s);
        if (it != _index.end()) return it->second;
        const uint32_t id = uint32_t(_tokens.size());
        _tokens.push_back(s);
        _index.emplace(s, id);
        return id;
    }

    const std::vector<std::string>& tokens() const { return _tokens; }

private:
    std::vector<std::string> _tokens;
    std::unordered_map<std::string, uint32_t> _index;
};

struct FieldEntry {
    uint32_t token = 0;
    uint64_t rep = 0;
};

struct SectionData {
    const char* name;
    std::vector<uint8_t> bytes;
};

std::string usdz_entry_name(const std::string& path) {
    const std::string stem = fs::u8path(path).stem().u8string();
    std::string clean;
    for (char c : stem) {
        if (clean.size() >= 128) break;
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-')
            clean.push_back(c);
    }
    if (clean.empty()) clean = "model";
    return clean + ".usdc";
}

class StreamSink {
public:
    StreamSink(BufferedOutputFile& out, bool crc) : _out(out), _crc_enabled(crc) {}

    void write(const void* data, size_t size) {
        if (!size) return;
        if (_crc_enabled) {
            const auto* p = static_cast<const uint8_t*>(data);
            size_t left = size;
            while (left > 0) {
                const size_t take = std::min<size_t>(left, size_t(1u) << 30);
                _crc = uint32_t(mz_crc32(_crc, p, take));
                p += take;
                left -= take;
            }
        }
        _out.write(static_cast<const char*>(data), std::streamsize(size));
        if (!_out) throw std::runtime_error("USD write failed");
        _written += size;
    }

    void write_u64(uint64_t v) {
        uint8_t b[8];
        for (int k = 0; k < 8; ++k) b[k] = uint8_t(v >> (8 * k));
        write(b, 8);
    }

    void write_u32(uint32_t v) {
        uint8_t b[4];
        for (int k = 0; k < 4; ++k) b[k] = uint8_t(v >> (8 * k));
        write(b, 4);
    }

    void write_f64(double v) {
        uint64_t bits;
        std::memcpy(&bits, &v, 8);
        write_u64(bits);
    }

    void align8() {
        const size_t pad = size_t((8 - (_written & 7u)) & 7u);
        if (pad) {
            static constexpr uint8_t kZero[8] = {};
            write(kZero, pad);
        }
    }

    uint32_t crc() const { return _crc; }
    uint64_t written() const { return _written; }

private:
    BufferedOutputFile& _out;
    bool _crc_enabled = false;
    uint32_t _crc = MZ_CRC32_INIT;
    uint64_t _written = 0;
};

struct UsdzHeaderPlan {
    std::vector<uint8_t> lfh;
    std::string entry_name;
};

UsdzHeaderPlan build_usdz_lfh(const std::string& path, uint32_t usdc_size) {
    UsdzHeaderPlan plan;
    plan.entry_name = usdz_entry_name(path);
    const size_t name_len = plan.entry_name.size();
    const size_t rem = (30 + name_len) % 64;
    size_t pad = rem ? (64 - rem) : 0;
    if (pad > 0 && pad < 4) pad += 64;

    auto& h = plan.lfh;
    put32(h, 0x04034b50u);
    put16(h, 20);
    put16(h, 0);
    put16(h, 0);
    put16(h, 0);
    put16(h, 0);
    put32(h, 0);  // CRC-32 patched once the stream finishes
    put32(h, usdc_size);
    put32(h, usdc_size);
    put16(h, uint16_t(name_len));
    put16(h, uint16_t(pad));
    h.insert(h.end(), plan.entry_name.begin(), plan.entry_name.end());
    if (pad >= 4) {
        put16(h, kUsdzAlignExtraId);
        put16(h, uint16_t(pad - 4));
        h.resize(h.size() + (pad - 4), 0);
    }
    return plan;
}

std::vector<uint8_t> build_usdz_tail(const UsdzHeaderPlan& plan, uint32_t usdc_size, uint32_t crc) {
    std::vector<uint8_t> tail;
    put32(tail, 0x02014b50u);
    put16(tail, 20);
    put16(tail, 20);
    put16(tail, 0);
    put16(tail, 0);
    put16(tail, 0);
    put16(tail, 0);
    put32(tail, crc);
    put32(tail, usdc_size);
    put32(tail, usdc_size);
    put16(tail, uint16_t(plan.entry_name.size()));
    put16(tail, 0);
    put16(tail, 0);
    put16(tail, 0);
    put16(tail, 0);
    put32(tail, 0);
    put32(tail, 0);
    tail.insert(tail.end(), plan.entry_name.begin(), plan.entry_name.end());

    const uint32_t cd_size = uint32_t(tail.size());
    put32(tail, 0x06054b50u);
    put16(tail, 0);
    put16(tail, 0);
    put16(tail, 1);
    put16(tail, 1);
    put32(tail, cd_size);
    put32(tail, uint32_t(plan.lfh.size()) + usdc_size);
    put16(tail, 0);
    return tail;
}

std::vector<uint8_t> build_tokens_section(const TokenTable& tokens) {
    std::vector<uint8_t> raw;
    for (const std::string& t : tokens.tokens()) {
        raw.insert(raw.end(), t.begin(), t.end());
        raw.push_back(0);
    }
    const std::vector<uint8_t> comp = tf_fast_compress(raw.data(), raw.size());
    std::vector<uint8_t> out;
    put64(out, tokens.tokens().size());
    put64(out, raw.size());
    put64(out, comp.size());
    out.insert(out.end(), comp.begin(), comp.end());
    return out;
}

std::vector<uint8_t> build_int_chunk(const std::vector<int32_t>& vals) {
    const std::vector<uint8_t> comp = encode_ints(vals.data(), vals.size());
    std::vector<uint8_t> out;
    put64(out, comp.size());
    out.insert(out.end(), comp.begin(), comp.end());
    return out;
}

}  // namespace

bool usd_has_gaussian_splat(const std::string& path) {
    try {
        std::ifstream file;
        UsdzSlice slice;
        std::string err;
        if (!locate_crate_slice(path, file, slice, err)) return false;
        const CrateMeta meta = parse_crate_meta(file, slice, path);
        return !meta.splat_prim.empty();
    } catch (const std::exception&) {
        return false;
    }
}

std::unique_ptr<Decoder> open_usd(const std::string& path) { return std::make_unique<UsdDecoder>(path); }

SplatFileInfo usd_file_info(const std::string& path) { return UsdSource(path).info; }

void write_usd(const SplatCloud& c, const std::string& path, const SplatWriteOptions& o) {
    if (c.num <= 0) throw std::runtime_error("a USD file cannot hold zero splats");
    if (c.sh_degree < 0 || c.sh_degree > ColorBasis::kMaxShDegree)
        throw std::runtime_error("USD SH degree out of range");

    const uint64_t n = uint64_t(c.num);
    const size_t sh_stride = size_t(c.sh_degree + 1) * size_t(c.sh_degree + 1);
    const size_t sh_rest = sh_stride - 1;
    const size_t kc = size_t(c.coeffs());
    const bool is_usdz = ends_with(lower(path), ".usdz");
    if (is_usdz && usdz_too_large(c.num, c.sh_degree))
        throw std::runtime_error("a USDZ file cannot reach 4 GiB; write a .usdc instead");

    uint64_t cursor = kBootstrapSize;
    auto align8_val = [](uint64_t v) -> uint64_t {
        uint64_t out = v;
        if (!checked_add(v, 7, out)) throw std::runtime_error("USD file exceeds Crate offset limit");
        return out & ~uint64_t(7);
    };
    auto reserve_arr = [&](uint64_t count, uint64_t elem_bytes) -> uint64_t {
        uint64_t payload = 0, total = 0;
        if (!checked_mul(count, elem_bytes, payload) || !checked_add(8, payload, total))
            throw std::runtime_error("USD file exceeds Crate offset limit");
        cursor = align8_val(cursor);
        const uint64_t off = cursor;
        if (!checked_add(cursor, total, cursor) || cursor > kRepPayloadMask)
            throw std::runtime_error("USD file exceeds Crate offset limit");
        return off;
    };
    auto reserve_bytes = [&](uint64_t bytes) -> uint64_t {
        cursor = align8_val(cursor);
        const uint64_t off = cursor;
        if (!checked_add(cursor, bytes, cursor) || cursor > kRepPayloadMask)
            throw std::runtime_error("USD file exceeds Crate offset limit");
        return off;
    };

    const uint64_t off_positions = reserve_arr(n, 12);
    const uint64_t off_orientations = reserve_arr(n, 16);
    const uint64_t off_scales = reserve_arr(n, 12);
    const uint64_t off_opacities = reserve_arr(n, 4);
    uint64_t sh_count = 0;
    if (!checked_mul(n, uint64_t(sh_stride), sh_count))
        throw std::runtime_error("USD file exceeds Crate offset limit");
    const uint64_t off_sh = reserve_arr(sh_count, 12);
    const uint64_t off_extent = reserve_bytes(8 + 24);
    const uint64_t off_meters = reserve_bytes(8);
    const uint64_t off_prim_children = reserve_bytes(8 + 4);

    const std::array<const char*, 9> prop_names = {
        "extent",
        "opacities",
        "orientations",
        "positions",
        "projectionModeHint",
        "radiance:sphericalHarmonicsCoefficients",
        "radiance:sphericalHarmonicsDegree",
        "scales",
        "sortingModeHint",
    };
    const uint64_t off_props = reserve_bytes(8 + uint64_t(prop_names.size()) * 4);

    TokenTable tokens;
    const uint32_t tok_prim = tokens.intern(kDefaultPrim);
    std::vector<uint32_t> prop_tokens;
    prop_tokens.reserve(prop_names.size());
    for (const char* name : prop_names) prop_tokens.push_back(tokens.intern(name));

    std::vector<FieldEntry> fields;
    auto add_field = [&](const char* key, uint64_t rep) -> int32_t {
        const uint32_t ti = tokens.intern(key);
        for (size_t i = 0; i < fields.size(); ++i)
            if (fields[i].token == ti && fields[i].rep == rep) return int32_t(i);
        fields.push_back({ti, rep});
        return int32_t(fields.size() - 1);
    };

    auto tok_rep = [&](const char* value) { return make_rep(kTypeToken, tokens.intern(value), kRepInlined); };

    std::vector<int32_t> fieldsets;
    auto add_fieldset = [&](std::initializer_list<int32_t> ids) -> int32_t {
        const int32_t start = int32_t(fieldsets.size());
        for (int32_t id : ids) fieldsets.push_back(id);
        fieldsets.push_back(-1);
        return start;
    };

    const int32_t fs_root = add_fieldset({
        add_field("defaultPrim", make_rep(kTypeToken, tok_prim, kRepInlined)),
        add_field("metersPerUnit", make_rep(kTypeDouble, off_meters)),
        add_field("upAxis", tok_rep(o.y_up ? "Y" : "Z")),
        add_field("primChildren", make_rep(kTypeTokenVector, off_prim_children)),
    });
    const int32_t fs_prim = add_fieldset({
        add_field("specifier", make_rep(kTypeSpecifier, kSpecifierDef, kRepInlined)),
        add_field("typeName", tok_rep(kSplatSchema)),
        add_field("properties", make_rep(kTypeTokenVector, off_props)),
    });

    const int32_t f_custom = add_field("custom", make_rep(kTypeBool, 0, kRepInlined));
    const int32_t f_varying = add_field("variability", make_rep(kTypeVariability, kVariabilityVarying, kRepInlined));
    const int32_t f_uniform = add_field("variability", make_rep(kTypeVariability, kVariabilityUniform, kRepInlined));
    const int32_t f_t_point3f_arr = add_field("typeName", tok_rep("point3f[]"));
    const int32_t f_t_float3_arr = add_field("typeName", tok_rep("float3[]"));
    const int32_t f_t_quatf_arr = add_field("typeName", tok_rep("quatf[]"));
    const int32_t f_t_float_arr = add_field("typeName", tok_rep("float[]"));
    const int32_t f_t_int = add_field("typeName", tok_rep("int"));
    const int32_t f_t_token = add_field("typeName", tok_rep("token"));

    const std::array<int32_t, 9> attr_fs = {
        add_fieldset({f_custom, f_varying, f_t_float3_arr,
                      add_field("default", make_rep(kTypeVec3f, off_extent, kRepArray))}),
        add_fieldset({f_custom, f_varying, f_t_float_arr,
                      add_field("default", make_rep(kTypeFloat, off_opacities, kRepArray))}),
        add_fieldset({f_custom, f_varying, f_t_quatf_arr,
                      add_field("default", make_rep(kTypeQuatf, off_orientations, kRepArray))}),
        add_fieldset({f_custom, f_varying, f_t_point3f_arr,
                      add_field("default", make_rep(kTypeVec3f, off_positions, kRepArray))}),
        add_fieldset({f_custom, f_uniform, f_t_token, add_field("default", tok_rep("perspective"))}),
        add_fieldset({f_custom, f_varying, f_t_float3_arr,
                      add_field("default", make_rep(kTypeVec3f, off_sh, kRepArray))}),
        add_fieldset({f_custom, f_uniform, f_t_int,
                      add_field("default", make_rep(kTypeInt, uint32_t(c.sh_degree), kRepInlined))}),
        add_fieldset({f_custom, f_varying, f_t_float3_arr,
                      add_field("default", make_rep(kTypeVec3f, off_scales, kRepArray))}),
        add_fieldset({f_custom, f_uniform, f_t_token, add_field("default", tok_rep("zDepth"))}),
    };

    const size_t num_paths = 2 + prop_names.size();
    std::vector<int32_t> path_idx(num_paths), elem_tok(num_paths), jumps(num_paths), spec_fs(num_paths),
        spec_type(num_paths);
    path_idx[0] = 0;
    elem_tok[0] = 0;
    jumps[0] = -1;
    spec_fs[0] = fs_root;
    spec_type[0] = int32_t(kSpecPseudoRoot);

    path_idx[1] = 1;
    elem_tok[1] = int32_t(tok_prim);
    jumps[1] = -1;
    spec_fs[1] = fs_prim;
    spec_type[1] = int32_t(kSpecPrim);

    for (size_t i = 0; i < prop_names.size(); ++i) {
        const size_t row = 2 + i;
        path_idx[row] = int32_t(row);
        elem_tok[row] = -int32_t(prop_tokens[i]);
        jumps[row] = i + 1 == prop_names.size() ? -2 : 0;
        spec_fs[row] = attr_fs[i];
        spec_type[row] = int32_t(kSpecAttribute);
    }

    std::vector<int32_t> field_tokens(fields.size());
    std::vector<uint8_t> field_reps;
    field_reps.reserve(fields.size() * 8);
    for (size_t i = 0; i < fields.size(); ++i) {
        field_tokens[i] = int32_t(fields[i].token);
        put_rep(field_reps, fields[i].rep);
    }

    std::vector<uint8_t> fields_bytes;
    put64(fields_bytes, fields.size());
    {
        const std::vector<uint8_t> tok_c = build_int_chunk(field_tokens);
        const std::vector<uint8_t> rep_c = tf_fast_compress(field_reps.data(), field_reps.size());
        fields_bytes.insert(fields_bytes.end(), tok_c.begin(), tok_c.end());
        put64(fields_bytes, rep_c.size());
        fields_bytes.insert(fields_bytes.end(), rep_c.begin(), rep_c.end());
    }

    std::vector<uint8_t> fs_bytes;
    put64(fs_bytes, fieldsets.size());
    {
        const std::vector<uint8_t> c_fs = build_int_chunk(fieldsets);
        fs_bytes.insert(fs_bytes.end(), c_fs.begin(), c_fs.end());
    }

    std::vector<uint8_t> paths_bytes;
    put64(paths_bytes, num_paths);
    put64(paths_bytes, num_paths);
    for (const auto* arr : {&path_idx, &elem_tok, &jumps}) {
        const std::vector<uint8_t> chunk = build_int_chunk(*arr);
        paths_bytes.insert(paths_bytes.end(), chunk.begin(), chunk.end());
    }

    std::vector<uint8_t> specs_bytes;
    put64(specs_bytes, num_paths);
    for (const auto* arr : {&path_idx, &spec_fs, &spec_type}) {
        const std::vector<uint8_t> chunk = build_int_chunk(*arr);
        specs_bytes.insert(specs_bytes.end(), chunk.begin(), chunk.end());
    }

    std::vector<uint8_t> strings_bytes;
    put64(strings_bytes, 0);

    const std::array<SectionData, 6> sections = {{
        {"TOKENS", build_tokens_section(tokens)},
        {"STRINGS", std::move(strings_bytes)},
        {"FIELDS", std::move(fields_bytes)},
        {"FIELDSETS", std::move(fs_bytes)},
        {"PATHS", std::move(paths_bytes)},
        {"SPECS", std::move(specs_bytes)},
    }};

    uint64_t sec_cursor = align8_val(cursor);
    std::vector<uint8_t> toc;
    put64(toc, sections.size());
    for (const SectionData& sec : sections) {
        char name16[16] = {};
        std::memcpy(name16, sec.name, std::strlen(sec.name));
        toc.insert(toc.end(), name16, name16 + 16);
        put64(toc, sec_cursor);
        put64(toc, sec.bytes.size());
        sec_cursor += sec.bytes.size();
    }
    const uint64_t toc_offset = sec_cursor;
    const uint64_t usdc_size = toc_offset + toc.size();

    AtomicOutputFile file(path, kFileBufferBytes);
    UsdzHeaderPlan zip_plan;
    if (is_usdz) {
        zip_plan = build_usdz_lfh(path, uint32_t(usdc_size));
        file.stream().write(reinterpret_cast<const char*>(zip_plan.lfh.data()),
                            std::streamsize(zip_plan.lfh.size()));
    }

    StreamSink sink(file.stream(), is_usdz);
    uint8_t boot[kBootstrapSize] = {};
    std::memcpy(boot, kCrateIdent, 8);
    std::memcpy(boot + 8, kCrateVersion, 8);
    for (int k = 0; k < 8; ++k) boot[16 + k] = uint8_t(toc_offset >> (8 * k));
    sink.write(boot, sizeof boot);

    sink.align8();
    float lo[3] = {0, 0, 0}, hi[3] = {0, 0, 0};
    bool any = false;
    sink.write_u64(n);
    // SplatYUp's frame has Y down until GLB's half turn; upAxis promises Y up.
    const float turn = o.y_up ? -1.0f : 1.0f;
    for (uint64_t i = 0; i < n; ++i) {
        const float* at = &c.means[size_t(i) * 3];
        const float m[3] = {turn * at[0], turn * at[1], at[2]};
        if (std::isfinite(m[0]) && std::isfinite(m[1]) && std::isfinite(m[2])) {
            for (int a = 0; a < 3; ++a) {
                lo[a] = any ? std::min(lo[a], m[a]) : m[a];
                hi[a] = any ? std::max(hi[a], m[a]) : m[a];
            }
            any = true;
        }
    }
    std::vector<float> buf(std::min<size_t>(size_t(n), kStreamChunkRows) * 3);
    for (uint64_t first = 0; first < n; first += kStreamChunkRows) {
        const size_t rows = size_t(std::min<uint64_t>(kStreamChunkRows, n - first));
        for (size_t j = 0; j < rows; ++j) {
            const float* at = &c.means[(size_t(first) + j) * 3];
            buf[j * 3 + 0] = turn * at[0];
            buf[j * 3 + 1] = turn * at[1];
            buf[j * 3 + 2] = at[2];
        }
        sink.write(buf.data(), rows * 3 * sizeof(float));
        check_cancel(o);
    }
    report(o, 0.15);

    sink.align8();
    sink.write_u64(n);
    buf.resize(std::min<size_t>(size_t(n), kStreamChunkRows) * 4);
    for (uint64_t first = 0; first < n; first += kStreamChunkRows) {
        const size_t rows = size_t(std::min<uint64_t>(kStreamChunkRows, n - first));
        for (size_t j = 0; j < rows; ++j) {
            float q[4];
            normalize_quat(&c.quats[(size_t(first) + j) * 4], q);
            if (o.y_up) half_turn(q);
            buf[j * 4 + 0] = q[1];
            buf[j * 4 + 1] = q[2];
            buf[j * 4 + 2] = q[3];
            buf[j * 4 + 3] = q[0];
        }
        sink.write(buf.data(), rows * 4 * sizeof(float));
        check_cancel(o);
    }
    report(o, 0.35);

    sink.align8();
    sink.write_u64(n);
    buf.resize(std::min<size_t>(size_t(n), kStreamChunkRows) * 3);
    for (uint64_t first = 0; first < n; first += kStreamChunkRows) {
        const size_t rows = size_t(std::min<uint64_t>(kStreamChunkRows, n - first));
        for (size_t j = 0; j < rows; ++j) {
            const size_t base = (size_t(first) + j) * 3;
            for (int a = 0; a < 3; ++a) buf[j * 3 + size_t(a)] = std::exp(c.scales[base + size_t(a)]);
        }
        sink.write(buf.data(), rows * 3 * sizeof(float));
        check_cancel(o);
    }
    report(o, 0.5);

    sink.align8();
    sink.write_u64(n);
    buf.resize(std::min<size_t>(size_t(n), kStreamChunkRows));
    for (uint64_t first = 0; first < n; first += kStreamChunkRows) {
        const size_t rows = size_t(std::min<uint64_t>(kStreamChunkRows, n - first));
        for (size_t j = 0; j < rows; ++j) buf[j] = sigmoid(c.opacities[size_t(first) + j]);
        sink.write(buf.data(), rows * sizeof(float));
        check_cancel(o);
    }
    report(o, 0.6);

    sink.align8();
    sink.write_u64(sh_count);
    const size_t sh_chunk_rows = std::max<size_t>(1, kStreamChunkRows / std::max<size_t>(1, sh_stride));
    buf.resize(std::min<size_t>(size_t(n), sh_chunk_rows) * sh_stride * 3);
    for (uint64_t first = 0; first < n; first += sh_chunk_rows) {
        const size_t rows = size_t(std::min<uint64_t>(sh_chunk_rows, n - first));
        for (size_t j = 0; j < rows; ++j) {
            const size_t src_i = size_t(first) + j;
            const size_t dst = j * sh_stride * 3;
            buf[dst + 0] = c.features_dc[src_i * 3 + 0];
            buf[dst + 1] = c.features_dc[src_i * 3 + 1];
            buf[dst + 2] = c.features_dc[src_i * 3 + 2];
            if (sh_rest > 0)
                std::memcpy(&buf[dst + 3], &c.features_sh[src_i * kc * 3], sh_rest * 3 * sizeof(float));
            for (size_t k = 0; o.y_up && k < sh_rest; ++k)
                if (odd_m(int(k)))
                    for (size_t ch = 0; ch < 3; ++ch) buf[dst + 3 + k * 3 + ch] *= -1.0f;
        }
        sink.write(buf.data(), rows * sh_stride * 3 * sizeof(float));
        check_cancel(o);
    }
    report(o, 0.9);

    sink.align8();
    sink.write_u64(2);
    sink.write(lo, 12);
    sink.write(hi, 12);
    sink.align8();
    sink.write_f64(1.0);
    sink.align8();
    sink.write_u64(1);
    sink.write_u32(tok_prim);
    sink.align8();
    sink.write_u64(prop_tokens.size());
    for (uint32_t ti : prop_tokens) sink.write_u32(ti);

    sink.align8();
    for (const SectionData& sec : sections) sink.write(sec.bytes.data(), sec.bytes.size());
    sink.write(toc.data(), toc.size());

    if (sink.written() != usdc_size) throw std::logic_error("USD Crate byte count mismatch");
    if (is_usdz) {
        const std::vector<uint8_t> tail = build_usdz_tail(zip_plan, uint32_t(usdc_size), sink.crc());
        file.stream().write(reinterpret_cast<const char*>(tail.data()), std::streamsize(tail.size()));
        uint8_t crc_bytes[4];
        for (int k = 0; k < 4; ++k) crc_bytes[k] = uint8_t(sink.crc() >> (8 * k));
        file.stream().seekp(14, std::ios::beg);
        file.stream().write(reinterpret_cast<const char*>(crc_bytes), 4);
        if (!file.stream()) throw std::runtime_error("USDZ header update failed");
    }
    file.close_checked();
    file.commit();
    report(o, 1.0);
}

}  // namespace codec

bool usdz_too_large(int64_t num, int sh_degree) {
    const uint64_t row = 44 + 12 * uint64_t(sh_degree + 1) * uint64_t(sh_degree + 1);
    const uint64_t rows = (codec::kUsdzLimit - codec::kUsdzOverhead) / row;
    return num > 0 && uint64_t(num) > rows;
}

}  // namespace spirula
