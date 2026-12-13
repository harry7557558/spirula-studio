#include "core/WebpReader.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

namespace spirula {
namespace {

// VP8L: RFC 9649 section 3, whose names the code below follows.
struct Invalid : std::runtime_error {
    using std::runtime_error::runtime_error;
};

class BitReader {
public:
    BitReader(const uint8_t* data, size_t size) : data_(data), size_(size) { refill(); }

    // Past the end the buffer reads as zeros, which a peek may see but a skip may not consume.
    uint32_t peek() const { return uint32_t(bits_); }
    void skip(int count) {
        if (count > used_) throw Invalid("truncated image data");
        bits_ >>= count;
        used_ -= count;
        if (used_ < 32) refill();
    }
    uint32_t read(int count) {
        const uint32_t v = uint32_t(bits_) & ((1u << count) - 1);
        skip(count);
        return v;
    }

private:
    void refill() {
        for (; used_ <= 56 && pos_ < size_; used_ += 8) bits_ |= uint64_t(data_[pos_++]) << used_;
    }

    const uint8_t* data_;
    size_t size_, pos_ = 0;
    uint64_t bits_ = 0;
    int used_ = 0;
};

// Canonical prefix code read LSB first: an 8-bit root table with subtables.
class Prefix {
public:
    void build(const std::vector<uint8_t>& lengths) {
        table_.assign(256, {});
        int count = 0, only = 0;
        for (int s = 0; s < int(lengths.size()); ++s)
            if (lengths[s]) { ++count; only = s; }
        if (count == 0) throw Invalid("empty prefix code");
        if (count == 1) {
            std::fill(table_.begin(), table_.end(), Entry{uint16_t(only), 0, 0});
            return;
        }
        std::array<int, 16> per_length{};
        for (uint8_t n : lengths) ++per_length[n];
        per_length[0] = 0;
        int open = 1;
        for (int n = 1; n < 16; ++n) {
            open = 2 * open - per_length[n];
            if (open < 0) throw Invalid("over-subscribed prefix code");
        }
        if (open != 0) throw Invalid("incomplete prefix code");
        std::array<uint32_t, 16> next{};
        for (int n = 1; n < 16; ++n) next[n] = (next[n - 1] + per_length[n - 1]) << 1;

        // Each root slot holding a long code gets a subtable as deep as its longest code.
        std::array<int, 256> deepest{};
        std::vector<uint32_t> code(lengths.size());
        for (int s = 0; s < int(lengths.size()); ++s) {
            const int n = lengths[s];
            if (!n) continue;
            uint32_t c = next[n]++, r = 0;
            for (int i = 0; i < n; ++i) r |= ((c >> i) & 1) << (n - 1 - i);
            code[s] = r;
            if (n > 8) deepest[r & 255] = std::max(deepest[r & 255], n - 8);
        }
        for (int slot = 0; slot < 256; ++slot) {
            if (!deepest[slot]) continue;
            table_[slot] = {uint16_t(table_.size()), uint8_t(deepest[slot]), 1};
            table_.resize(table_.size() + (size_t(1) << deepest[slot]));
        }
        for (int s = 0; s < int(lengths.size()); ++s) {
            const int n = lengths[s];
            if (!n) continue;
            if (n <= 8) {
                for (uint32_t i = code[s]; i < 256; i += 1u << n)
                    table_[i] = {uint16_t(s), uint8_t(n), 0};
            } else {
                const Entry& link = table_[code[s] & 255];
                for (uint32_t i = code[s] >> 8; i < (1u << link.bits); i += 1u << (n - 8))
                    table_[link.symbol + i] = {uint16_t(s), uint8_t(n), 0};
            }
        }
    }

    int read(BitReader& in) const {
        const uint32_t v = in.peek();
        const Entry* e = &table_[v & 255];
        if (e->link) {
            const Entry* sub = &table_[e->symbol + ((v >> 8) & ((1u << e->bits) - 1))];
            in.skip(sub->bits);
            return sub->symbol;
        }
        in.skip(e->bits);
        return e->symbol;
    }

private:
    struct Entry {
        uint16_t symbol = 0;  // subtable offset for a link
        uint8_t bits = 0;     // code length, or subtable index bits for a link
        uint8_t link = 0;
    };
    std::vector<Entry> table_;
};

void read_prefix(BitReader& in, int alphabet, Prefix& out) {
    std::vector<uint8_t> lengths(size_t(alphabet), 0);
    if (in.read(1)) {
        const int symbols = int(in.read(1)) + 1;
        const int first_bits = in.read(1) ? 8 : 1;
        const int s0 = int(in.read(first_bits));
        if (s0 >= alphabet) throw Invalid("prefix symbol out of range");
        lengths[size_t(s0)] = 1;
        if (symbols == 2) {
            const int s1 = int(in.read(8));
            if (s1 >= alphabet) throw Invalid("prefix symbol out of range");
            lengths[size_t(s1)] = 1;
        }
        out.build(lengths);
        return;
    }
    constexpr int order[19] = {17, 18, 0, 1, 2, 3, 4, 5, 16, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
    std::vector<uint8_t> code_lengths(19, 0);
    const int count = 4 + int(in.read(4));
    for (int i = 0; i < count; ++i) code_lengths[size_t(order[i])] = uint8_t(in.read(3));
    Prefix lengths_code;
    lengths_code.build(code_lengths);

    int max_symbol = alphabet;
    if (in.read(1)) {
        const int nbits = 2 + 2 * int(in.read(3));
        max_symbol = 2 + int(in.read(nbits));
        if (max_symbol > alphabet) throw Invalid("too many prefix code lengths");
    }
    int symbol = 0;
    uint8_t previous = 8;
    while (symbol < alphabet) {
        if (max_symbol-- == 0) break;
        const int c = lengths_code.read(in);
        if (c < 16) {
            lengths[size_t(symbol++)] = uint8_t(c);
            if (c) previous = uint8_t(c);
            continue;
        }
        const int repeat = c == 16 ? 3 + int(in.read(2)) : c == 17 ? 3 + int(in.read(3))
                                                                   : 11 + int(in.read(7));
        if (symbol + repeat > alphabet) throw Invalid("prefix code lengths overrun");
        std::fill_n(lengths.begin() + symbol, repeat, c == 16 ? previous : uint8_t(0));
        symbol += repeat;
    }
    out.build(lengths);
}

constexpr int8_t kDistanceMap[120][2] = {
    {0, 1},  {1, 0},  {1, 1},  {-1, 1}, {0, 2},  {2, 0},  {1, 2},  {-1, 2}, {2, 1},  {-2, 1},
    {2, 2},  {-2, 2}, {0, 3},  {3, 0},  {1, 3},  {-1, 3}, {3, 1},  {-3, 1}, {2, 3},  {-2, 3},
    {3, 2},  {-3, 2}, {0, 4},  {4, 0},  {1, 4},  {-1, 4}, {4, 1},  {-4, 1}, {3, 3},  {-3, 3},
    {2, 4},  {-2, 4}, {4, 2},  {-4, 2}, {0, 5},  {3, 4},  {-3, 4}, {4, 3},  {-4, 3}, {5, 0},
    {1, 5},  {-1, 5}, {5, 1},  {-5, 1}, {2, 5},  {-2, 5}, {5, 2},  {-5, 2}, {4, 4},  {-4, 4},
    {3, 5},  {-3, 5}, {5, 3},  {-5, 3}, {0, 6},  {6, 0},  {1, 6},  {-1, 6}, {6, 1},  {-6, 1},
    {2, 6},  {-2, 6}, {6, 2},  {-6, 2}, {4, 5},  {-4, 5}, {5, 4},  {-5, 4}, {3, 6},  {-3, 6},
    {6, 3},  {-6, 3}, {0, 7},  {7, 0},  {1, 7},  {-1, 7}, {5, 5},  {-5, 5}, {7, 1},  {-7, 1},
    {4, 6},  {-4, 6}, {6, 4},  {-6, 4}, {2, 7},  {-2, 7}, {7, 2},  {-7, 2}, {3, 7},  {-3, 7},
    {7, 3},  {-7, 3}, {5, 6},  {-5, 6}, {6, 5},  {-6, 5}, {8, 0},  {4, 7},  {-4, 7}, {7, 4},
    {-7, 4}, {8, 1},  {8, 2},  {6, 6},  {-6, 6}, {8, 3},  {5, 7},  {-5, 7}, {7, 5},  {-7, 5},
    {8, 4},  {6, 7},  {-6, 7}, {7, 6},  {-7, 6}, {8, 5},  {7, 7},  {-7, 7}, {8, 6},  {8, 7}};

uint32_t prefix_value(BitReader& in, int code) {
    if (code < 4) return uint32_t(code) + 1;
    const int extra = (code - 2) >> 1;
    return ((2u + uint32_t(code & 1)) << extra) + in.read(extra) + 1;
}

int sub_size(int size, int bits) { return (size + (1 << bits) - 1) >> bits; }

struct Group {
    Prefix green, red, blue, alpha, distance;
};

// An entropy-coded image; `main` is the one spatially coded image that may
// carry an entropy image of per-block prefix code groups.
std::vector<uint32_t> read_image(BitReader& in, int width, int height, bool main) {
    int cache_bits = 0;
    if (in.read(1)) {
        cache_bits = int(in.read(4));
        if (cache_bits < 1 || cache_bits > 11) throw Invalid("bad color cache size");
    }
    int group_bits = 0, group_width = 1;
    std::vector<uint32_t> group_of;
    int groups = 1;
    if (main && in.read(1)) {
        group_bits = int(in.read(3)) + 2;
        group_width = sub_size(width, group_bits);
        group_of = read_image(in, group_width, sub_size(height, group_bits), false);
        for (uint32_t& g : group_of) {
            g = (g >> 8) & 0xffff;
            groups = std::max(groups, int(g) + 1);
        }
    }
    std::vector<Group> table((size_t)groups);
    const int cache_size = cache_bits ? 1 << cache_bits : 0;
    for (Group& g : table) {
        read_prefix(in, 256 + 24 + cache_size, g.green);
        read_prefix(in, 256, g.red);
        read_prefix(in, 256, g.blue);
        read_prefix(in, 256, g.alpha);
        read_prefix(in, 40, g.distance);
    }

    std::vector<uint32_t> pixels(size_t(width) * height);
    std::vector<uint32_t> cache(size_t(cache_size), 0);
    const int shift = 32 - cache_bits;
    auto group_at = [&](size_t i) -> const Group& {
        if (group_of.empty()) return table[0];
        const int x = int(i % size_t(width)), y = int(i / size_t(width));
        return table[group_of[size_t(y >> group_bits) * group_width + size_t(x >> group_bits)]];
    };
    size_t cached = 0;  // the cache is filled lazily, up to the pixel that reads it
    auto fill_cache = [&](size_t end) {
        if (cache_size)
            for (; cached < end; ++cached)
                cache[(0x1e35a7bdu * pixels[cached]) >> shift] = pixels[cached];
    };
    const size_t total = pixels.size();
    for (size_t i = 0; i < total;) {
        const Group& g = group_at(i);
        const int x0 = int(i % size_t(width));
        // A block's group holds until the row leaves it or a copy moves past it.
        const size_t run_end = group_of.empty()
            ? total : std::min(total, i + size_t(std::min(width, ((x0 >> group_bits) + 1) << group_bits) - x0));
        while (i < run_end) {
            const int s = g.green.read(in);
            if (s < 256) {
                const uint32_t r = uint32_t(g.red.read(in)), b = uint32_t(g.blue.read(in));
                const uint32_t a = uint32_t(g.alpha.read(in));
                pixels[i++] = (a << 24) | (r << 16) | (uint32_t(s) << 8) | b;
            } else if (s < 256 + 24) {
                const uint32_t length = prefix_value(in, s - 256);
                const uint32_t code = prefix_value(in, g.distance.read(in));
                int64_t distance;
                if (code > 120) {
                    distance = int64_t(code) - 120;
                } else {
                    const int8_t* d = kDistanceMap[code - 1];
                    distance = std::max<int64_t>(1, d[0] + int64_t(d[1]) * width);
                }
                if (int64_t(i) < distance || i + length > total) throw Invalid("bad backward reference");
                for (uint32_t k = 0; k < length; ++k, ++i) pixels[i] = pixels[i - size_t(distance)];
                break;
            } else {
                const int index = s - 280;
                if (index >= cache_size) throw Invalid("color cache index out of range");
                fill_cache(i);
                pixels[i++] = cache[size_t(index)];
            }
        }
    }
    return pixels;
}

uint32_t add_pixels(uint32_t a, uint32_t b) {
    return (((a & 0xff00ff00u) + (b & 0xff00ff00u)) & 0xff00ff00u) |
           (((a & 0x00ff00ffu) + (b & 0x00ff00ffu)) & 0x00ff00ffu);
}

uint32_t average2(uint32_t a, uint32_t b) {
    return (((a ^ b) & 0xfefefefeu) >> 1) + (a & b);
}

int channel(uint32_t p, int shift) { return int((p >> shift) & 255); }

uint32_t predict(int mode, uint32_t l, uint32_t t, uint32_t tr, uint32_t tl) {
    switch (mode) {
    case 1: return l;
    case 2: return t;
    case 3: return tr;
    case 4: return tl;
    case 5: return average2(average2(l, tr), t);
    case 6: return average2(l, tl);
    case 7: return average2(l, t);
    case 8: return average2(tl, t);
    case 9: return average2(t, tr);
    case 10: return average2(average2(l, tl), average2(t, tr));
    case 11: {
        int to_l = 0, to_t = 0;
        for (int s = 0; s < 32; s += 8) {
            to_l += std::abs(channel(t, s) - channel(tl, s));
            to_t += std::abs(channel(l, s) - channel(tl, s));
        }
        return to_l < to_t ? l : t;
    }
    case 12: {
        uint32_t r = 0;
        for (int s = 0; s < 32; s += 8)
            r |= uint32_t(std::clamp(channel(l, s) + channel(t, s) - channel(tl, s), 0, 255)) << s;
        return r;
    }
    case 13: {
        const uint32_t a = average2(l, t);
        uint32_t r = 0;
        for (int s = 0; s < 32; s += 8) {
            const int ca = channel(a, s);
            r |= uint32_t(std::clamp(ca + (ca - channel(tl, s)) / 2, 0, 255)) << s;
        }
        return r;
    }
    default: return 0xff000000u;
    }
}

struct Transform {
    int type = 0, bits = 0, width = 0;
    std::vector<uint32_t> data;
};

void undo_predictor(const Transform& t, std::vector<uint32_t>& p, int width, int height) {
    const int blocks = sub_size(width, t.bits);
    p[0] = add_pixels(p[0], 0xff000000u);
    for (int x = 1; x < width; ++x) p[size_t(x)] = add_pixels(p[size_t(x)], p[size_t(x) - 1]);
    for (int y = 1; y < height; ++y) {
        uint32_t* row = p.data() + size_t(y) * width;
        const uint32_t* up = row - width;
        const uint32_t* modes = t.data.data() + size_t(y >> t.bits) * blocks;
        row[0] = add_pixels(row[0], up[0]);
        for (int x = 1; x < width; ++x) {
            const int mode = int((modes[x >> t.bits] >> 8) & 15);
            // up[x + 1] on the last column is this row's first pixel, as the format asks.
            row[x] = add_pixels(row[x], predict(mode, row[x - 1], up[x], up[x + 1], up[x - 1]));
        }
    }
}

void undo_cross_color(const Transform& t, std::vector<uint32_t>& p, int width, int height) {
    const int blocks = sub_size(width, t.bits);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const uint32_t m = t.data[size_t(y >> t.bits) * blocks + size_t(x >> t.bits)];
            const int g2r = int8_t(m & 255), g2b = int8_t((m >> 8) & 255), r2b = int8_t((m >> 16) & 255);
            uint32_t& px = p[size_t(y) * width + x];
            const int green = int8_t((px >> 8) & 255);
            int red = int((px >> 16) & 255) + ((g2r * green) >> 5);
            const int red_signed = int8_t(red & 255);
            const int blue = int(px & 255) + ((g2b * green) >> 5) + ((r2b * red_signed) >> 5);
            px = (px & 0xff00ff00u) | (uint32_t(red & 255) << 16) | uint32_t(blue & 255);
        }
    }
}

std::vector<uint32_t> undo_color_index(const Transform& t, const std::vector<uint32_t>& packed,
                                       int width, int height) {
    const int packed_width = sub_size(width, t.bits);
    const int per = 1 << t.bits, bits = 8 >> t.bits;
    const uint32_t mask = (1u << bits) - 1;
    std::vector<uint32_t> out(size_t(width) * height);
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x) {
            const uint32_t g = (packed[size_t(y) * packed_width + size_t(x / per)] >> 8) & 255;
            const uint32_t index = (g >> (bits * (x % per))) & mask;
            out[size_t(y) * width + x] = index < t.data.size() ? t.data[index] : 0;
        }
    return out;
}

bool decode_vp8l(const uint8_t* data, size_t size, std::vector<uint8_t>& rgba, int& width,
                 int& height) {
    BitReader in(data, size);
    if (in.read(8) != 0x2f) throw Invalid("not a VP8L stream");
    width = int(in.read(14)) + 1;
    height = int(in.read(14)) + 1;
    in.read(1);  // alpha hint
    if (in.read(3) != 0) throw Invalid("unknown VP8L version");

    std::vector<Transform> transforms;
    int seen = 0, coded_width = width;
    while (in.read(1)) {
        Transform t;
        t.type = int(in.read(2));
        if (seen & (1 << t.type)) throw Invalid("transform repeated");
        seen |= 1 << t.type;
        t.width = coded_width;
        if (t.type == 0 || t.type == 1) {
            t.bits = int(in.read(3)) + 2;
            t.data = read_image(in, sub_size(coded_width, t.bits), sub_size(height, t.bits), false);
        } else if (t.type == 3) {
            const int colors = int(in.read(8)) + 1;
            t.data = read_image(in, colors, 1, false);
            for (size_t i = 1; i < t.data.size(); ++i) t.data[i] = add_pixels(t.data[i], t.data[i - 1]);
            t.bits = colors <= 2 ? 3 : colors <= 4 ? 2 : colors <= 16 ? 1 : 0;
            coded_width = sub_size(coded_width, t.bits);
        }
        transforms.push_back(std::move(t));
    }
    std::vector<uint32_t> p = read_image(in, coded_width, height, true);
    for (auto t = transforms.rbegin(); t != transforms.rend(); ++t) {
        if (t->type == 0) undo_predictor(*t, p, t->width, height);
        else if (t->type == 1) undo_cross_color(*t, p, t->width, height);
        else if (t->type == 2)
            for (uint32_t& px : p) {
                const uint32_t g = (px >> 8) & 255;
                px = (px & 0xff00ff00u) | ((((px >> 16) + g) & 255) << 16) | ((px + g) & 255);
            }
        else p = undo_color_index(*t, p, t->width, height);
    }
    rgba.resize(size_t(width) * height * 4);
    for (size_t i = 0; i < p.size(); ++i) {
        rgba[4 * i + 0] = uint8_t(p[i] >> 16);
        rgba[4 * i + 1] = uint8_t(p[i] >> 8);
        rgba[4 * i + 2] = uint8_t(p[i]);
        rgba[4 * i + 3] = uint8_t(p[i] >> 24);
    }
    return true;
}

uint32_t le32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (uint32_t(p[3]) << 24); }

}  // namespace

bool decode_webp_lossless(const uint8_t* data, size_t size, std::vector<uint8_t>& rgba,
                          int& width, int& height, std::string* error) {
    auto fail = [&](const char* why) {
        if (error) *error = why;
        return false;
    };
    if (!data || size < 20 || std::memcmp(data, "RIFF", 4) || std::memcmp(data + 8, "WEBP", 4))
        return fail("not a WebP file");
    const size_t end = std::min(size, size_t(le32(data + 4)) + 8);
    for (size_t at = 12; at + 8 <= end;) {
        const uint32_t length = le32(data + at + 4);
        const uint8_t* payload = data + at + 8;
        if (length > end - at - 8) return fail("truncated WebP chunk");
        if (!std::memcmp(data + at, "VP8L", 4)) {
            try {
                return decode_vp8l(payload, length, rgba, width, height);
            } catch (const Invalid& e) {
                return fail(e.what());
            } catch (const std::bad_alloc&) {
                return fail("out of memory");
            }
        }
        if (!std::memcmp(data + at, "VP8 ", 4) || !std::memcmp(data + at, "ANMF", 4))
            return fail("lossy or animated WebP is not supported");
        at += 8 + size_t(length) + (length & 1);
    }
    return fail("no VP8L image in WebP file");
}

bool find_webp_chunk(const uint8_t* data, size_t size, const char tag[4], std::string& payload) {
    if (!data || size < 12 || std::memcmp(data, "RIFF", 4) || std::memcmp(data + 8, "WEBP", 4))
        return false;
    const size_t end = std::min(size, size_t(le32(data + 4)) + 8);
    for (size_t at = 12; at + 8 <= end;) {
        const uint32_t length = le32(data + at + 4);
        if (length > end - at - 8) return false;
        if (!std::memcmp(data + at, tag, 4)) {
            payload.assign(reinterpret_cast<const char*>(data + at + 8), length);
            return true;
        }
        at += 8 + size_t(length) + (length & 1);
    }
    return false;
}

}  // namespace spirula
