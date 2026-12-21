#pragma once
// Protobuf wire format without a schema: the field walk the DJI, Insta360 and
// VideoIMUCapture readers share. A PbField points into the buffer it was
// parsed from, so a sub-message must not outlive that buffer.

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

namespace sfm {

struct PbField {
    uint32_t number = 0;
    uint32_t wire = 0;
    uint64_t varint = 0;
    const uint8_t* data = nullptr;  // wire 1, 2 and 5
    size_t len = 0;
    double f32() const {
        if (wire != 5 || len < 4) return 0.0;
        const uint32_t u = (uint32_t)data[0] | (uint32_t)data[1] << 8 | (uint32_t)data[2] << 16 |
                           (uint32_t)data[3] << 24;
        float f;
        std::memcpy(&f, &u, 4);
        return (double)f;
    }
    double f64() const {
        if (wire != 1 || len < 8) return 0.0;
        uint64_t u = 0;
        for (int i = 7; i >= 0; i--) u = u << 8 | data[i];
        double d;
        std::memcpy(&d, &u, 8);
        return d;
    }
};

inline bool pb_varint(const uint8_t*& p, const uint8_t* end, uint64_t& v) {
    v = 0;
    for (int shift = 0; shift < 64 && p < end; shift += 7) {
        const uint8_t b = *p++;
        v |= (uint64_t)(b & 0x7f) << shift;
        if (!(b & 0x80)) return true;
    }
    return false;
}

// Calls `fn` for each field; false when the bytes are not a message.
inline bool pb_each(const uint8_t* p, size_t n, const std::function<void(const PbField&)>& fn) {
    const uint8_t* end = p + n;
    while (p < end) {
        uint64_t tag;
        if (!pb_varint(p, end, tag)) return false;
        PbField f;
        f.number = (uint32_t)(tag >> 3);
        f.wire = (uint32_t)(tag & 7);
        if (f.number == 0) return false;
        switch (f.wire) {
            case 0: if (!pb_varint(p, end, f.varint)) return false; break;
            case 1: if (end - p < 8) return false; f.data = p; f.len = 8; p += 8; break;
            case 5: if (end - p < 4) return false; f.data = p; f.len = 4; p += 4; break;
            case 2: {
                uint64_t len;
                if (!pb_varint(p, end, len) || len > (uint64_t)(end - p)) return false;
                f.data = p; f.len = (size_t)len; p += len;
                break;
            }
            default: return false;
        }
        fn(f);
    }
    return true;
}

inline const PbField* pb_find(const std::vector<PbField>& fs, uint32_t number) {
    for (const PbField& f : fs) if (f.number == number) return &f;
    return nullptr;
}

inline std::vector<PbField> pb_fields(const uint8_t* p, size_t n) {
    std::vector<PbField> out;
    if (!pb_each(p, n, [&](const PbField& f) { out.push_back(f); })) out.clear();
    return out;
}

inline std::vector<PbField> pb_sub(const PbField* f) {
    return f && f->wire == 2 ? pb_fields(f->data, f->len) : std::vector<PbField>{};
}

inline std::string pb_string(const PbField* f) {
    return f && f->wire == 2 ? std::string((const char*)f->data, f->len) : std::string();
}

// A repeated float, packed (proto3's default) or written one field at a time.
inline void pb_append_floats(const PbField& f, std::vector<float>& out) {
    if (f.wire == 5) {
        out.push_back((float)f.f32());
    } else if (f.wire == 2) {
        for (size_t i = 0; i + 4 <= f.len; i += 4) {
            const PbField one{f.number, 5, 0, f.data + i, 4};
            out.push_back((float)one.f32());
        }
    }
}

}  // namespace sfm
