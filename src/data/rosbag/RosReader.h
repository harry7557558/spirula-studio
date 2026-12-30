#pragma once

// A message's fields read one by one from either serialization, for the
// decoders of this folder (RosMessages.cpp, RosLidar.cpp).

#include "data/rosbag/RosMessages.h"

#include <cstring>

namespace spirula::rosbag {

// Field by field over either serialization. CDR aligns each primitive to its
// size from the end of the 4-byte encapsulation header and may be big-endian;
// ROS 1 packs little-endian and gives the header a sequence number.
class MsgReader {
public:
    MsgReader(const Connection& c, const uint8_t* d, size_t n) : p_(d), end_(d + n) {
        if (c.serialization == Serialization::Cdr) {
            cdr_ = true;
            if (n < 4 || d[0] != 0 || d[1] > 1) {
                ok_ = false;
                return;
            }
            big_ = d[1] == 0;
            base_ = p_ = d + 4;
        } else if (c.serialization != Serialization::Ros1) {
            ok_ = false;
        }
    }
    bool ok() const { return ok_; }
    bool cdr() const { return cdr_; }
    bool big() const { return big_; }
    size_t left() const { return ok_ ? (size_t)(end_ - p_) : 0; }

    void align(size_t n) {
        if (!cdr_) return;
        const size_t at = (size_t)(p_ - base_);
        const size_t pad = (n - at % n) % n;
        if (!need(pad)) return;
        p_ += pad;
    }
    uint8_t u8() { return need(1) ? *p_++ : 0; }
    uint16_t u16() { return (uint16_t)uint_n(2); }
    uint32_t u32() { return (uint32_t)uint_n(4); }
    int32_t i32() { return (int32_t)u32(); }
    double f64() {
        const uint64_t u = uint_n(8);
        double d;
        std::memcpy(&d, &u, 8);
        return d;
    }
    std::string str() {
        uint32_t n = u32();
        if (!need(n)) return {};
        std::string s((const char*)p_, n);
        p_ += n;
        if (cdr_ && !s.empty() && s.back() == '\0') s.pop_back();
        return s;
    }
    const uint8_t* bytes(uint32_t n) {
        if (!need(n)) return nullptr;
        const uint8_t* q = p_;
        p_ += n;
        return q;
    }
    int64_t time() {
        if (cdr_) {
            const int64_t s = i32();
            const uint32_t ns = u32();
            return s * 1000000000LL + ns;
        }
        const uint32_t s = u32(), ns = u32();
        return (int64_t)s * 1000000000LL + ns;
    }
    void header(Header& h) {
        if (!cdr_) u32();   // seq
        h.stamp_ns = time();
        h.frame_id = str();
    }
    void f64s(double* out, size_t n) {
        for (size_t i = 0; i < n; i++) out[i] = f64();
    }
    void skip_f64(size_t n) {
        for (size_t i = 0; i < n; i++) f64();
    }

private:
    bool need(size_t n) {
        if (!ok_ || (size_t)(end_ - p_) < n) ok_ = false;
        return ok_;
    }
    uint64_t uint_n(size_t n) {
        align(n);
        if (!need(n)) return 0;
        uint64_t v = 0;
        if (big_)
            for (size_t i = 0; i < n; i++) v = v << 8 | p_[i];
        else
            for (size_t i = n; i-- > 0;) v = v << 8 | p_[i];
        p_ += n;
        return v;
    }

    const uint8_t* p_;
    const uint8_t* end_;
    const uint8_t* base_ = nullptr;
    bool cdr_ = false, big_ = false, ok_ = true;
};

}  // namespace spirula::rosbag
