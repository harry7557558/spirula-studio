#include "data/rosbag/Decompress.h"

#include "external/zstd/zstd.h"

#include <algorithm>
#include <cstring>

namespace spirula::rosbag {

namespace {

uint32_t le32(const uint8_t* p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

// One LZ4 block onto the end of `out`; earlier output is the window, so
// linked blocks of a frame resolve their matches against it.
bool lz4_block(const uint8_t* src, size_t n, std::vector<uint8_t>& out, std::string& error) {
    size_t i = 0;
    auto length = [&](size_t base, size_t& len) {
        len = base;
        if (base != 15) return true;
        for (;;) {
            if (i >= n) return false;
            const uint8_t b = src[i++];
            len += b;
            if (b != 255) return true;
        }
    };
    while (i < n) {
        const uint8_t token = src[i++];
        size_t lit = 0;
        if (!length(token >> 4, lit) || lit > n - i) {
            error = "LZ4 literals run past the block";
            return false;
        }
        out.insert(out.end(), src + i, src + i + lit);
        i += lit;
        if (i == n) return true;   // the last sequence has no match
        if (n - i < 2) {
            error = "LZ4 block cut inside a match offset";
            return false;
        }
        const size_t off = (size_t)src[i] | (size_t)src[i + 1] << 8;
        i += 2;
        size_t len = 0;
        if (!length(token & 15, len)) {
            error = "LZ4 match length runs past the block";
            return false;
        }
        len += 4;
        if (off == 0 || off > out.size()) {
            error = "LZ4 match offset before the start of the output";
            return false;
        }
        size_t from = out.size() - off;
        out.resize(out.size() + len);
        uint8_t* d = out.data() + out.size() - len;
        const uint8_t* s = out.data() + from;
        if (off >= len) std::memcpy(d, s, len);
        else for (size_t k = 0; k < len; k++) d[k] = s[k];   // overlapping copy repeats
    }
    return true;
}

}  // namespace

bool lz4_decompress(const uint8_t* src, size_t n, std::vector<uint8_t>& out, size_t expected,
                    std::string& error) {
    if (expected) out.reserve(out.size() + expected);
    size_t i = 0;
    bool any = false;
    while (i + 4 <= n) {
        const uint32_t magic = le32(src + i);
        if ((magic & 0xFFFFFFF0u) == 0x184D2A50u) {   // skippable frame
            if (i + 8 > n) break;
            const size_t len = le32(src + i + 4);
            if (len > n - i - 8) break;
            i += 8 + len;
            continue;
        }
        if (magic == 0x184C2102u) {   // legacy: compressed blocks of 8 MiB output
            i += 4;
            while (i + 4 <= n) {
                const uint32_t len = le32(src + i);
                if (len == 0x184C2102u || len == 0x184D2204u) break;
                if (len > n - i - 4) {
                    error = "LZ4 legacy block runs past the data";
                    return false;
                }
                if (!lz4_block(src + i + 4, len, out, error)) return false;
                i += 4 + len;
            }
            any = true;
            continue;
        }
        if (magic != 0x184D2204u) {
            if (any) break;   // trailing bytes after the last frame
            error = "not an LZ4 frame";
            return false;
        }
        i += 4;
        if (i + 3 > n) break;
        const uint8_t flg = src[i];
        if ((flg >> 6) != 1) {
            error = "unsupported LZ4 frame version";
            return false;
        }
        const bool block_sum = flg & 0x10, content_size = flg & 0x08, content_sum = flg & 0x04,
                   dict = flg & 0x01;
        i += 2 + (content_size ? 8 : 0) + (dict ? 4 : 0) + 1;   // FLG BD [size] [dict] HC
        for (;;) {
            if (i + 4 > n) {
                error = "LZ4 frame cut short";
                return false;
            }
            const uint32_t word = le32(src + i);
            i += 4;
            if (word == 0) break;
            const size_t len = word & 0x7FFFFFFFu;
            if (len > n - i) {
                error = "LZ4 block runs past the data";
                return false;
            }
            if (word & 0x80000000u) out.insert(out.end(), src + i, src + i + len);
            else if (!lz4_block(src + i, len, out, error)) return false;
            i += len + (block_sum ? 4 : 0);
        }
        if (content_sum) i += 4;
        any = true;
    }
    if (!any) {
        error = "not an LZ4 frame";
        return false;
    }
    return true;
}

bool zstd_decompress(const uint8_t* src, size_t n, std::vector<uint8_t>& out, size_t expected,
                     std::string& error) {
    const size_t base = out.size();
    unsigned long long size = ZSTD_getFrameContentSize(src, n);
    if (size != ZSTD_CONTENTSIZE_UNKNOWN && size != ZSTD_CONTENTSIZE_ERROR &&
        ZSTD_findFrameCompressedSize(src, n) == n) {
        out.resize(base + (size_t)size);
        const size_t r = ZSTD_decompress(out.data() + base, (size_t)size, src, n);
        if (!ZSTD_isError(r)) {
            out.resize(base + r);
            return true;
        }
        out.resize(base);
    }
    // No size in the header, or several frames: stream it.
    ZSTD_DStream* ds = ZSTD_createDStream();
    ZSTD_initDStream(ds);
    ZSTD_inBuffer in{src, n, 0};
    size_t step = expected ? expected : std::max<size_t>(n * 2, 1 << 16);
    size_t r = 1;
    while (in.pos < in.size || r != 0) {
        const size_t at = out.size();
        out.resize(at + step);
        ZSTD_outBuffer ob{out.data() + at, step, 0};
        r = ZSTD_decompressStream(ds, &ob, &in);
        out.resize(at + ob.pos);
        if (ZSTD_isError(r)) {
            error = std::string("zstd: ") + ZSTD_getErrorName(r);
            ZSTD_freeDStream(ds);
            out.resize(base);
            return false;
        }
        if (in.pos == in.size && ob.pos == 0 && r != 0) {
            error = "zstd stream cut short";
            ZSTD_freeDStream(ds);
            out.resize(base);
            return false;
        }
        if (r == 0 && in.pos == in.size) break;
    }
    ZSTD_freeDStream(ds);
    return true;
}

bool decompress(const std::string& codec, const uint8_t* src, size_t n, std::vector<uint8_t>& out,
                size_t expected, std::string& error) {
    if (codec.empty() || codec == "none") {
        out.insert(out.end(), src, src + n);
        return true;
    }
    if (codec == "bz2") return bzip2_decompress(src, n, out, expected, error);
    if (codec == "lz4") return lz4_decompress(src, n, out, expected, error);
    if (codec == "zstd") return zstd_decompress(src, n, out, expected, error);
    error = "unknown compression '" + codec + "'";
    return false;
}

}  // namespace spirula::rosbag
