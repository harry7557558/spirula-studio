#pragma once

#include "cluster/net/Net.h"
#include "cluster/net/Tls.h"
#include "core/Ascii.h"

#include <algorithm>
#include <limits>
#include <mutex>
#include <stdexcept>

namespace spirula::cluster::net::detail {

inline constexpr std::size_t max_name = 128, max_revision = 128, max_der = 4096, max_peers = 128;
inline constexpr auto exchange_timeout = std::chrono::seconds(10);
inline constexpr auto code_lifetime = std::chrono::minutes(10);
inline constexpr Byte select_pair = 1, select_pin = 2;
inline constexpr std::array<Byte, 4> magic{'S', 'P', 'C', 1};
inline constexpr Byte confirmed = 0xa5;

inline bool label_valid(std::string_view text, std::size_t max) {
    return !text.empty() && text.size() <= max && spirula::valid_utf8(text) &&
           std::none_of(text.begin(), text.end(), [](unsigned char c) { return c < 32 || c == 127; });
}

inline void check_settings(const Settings& settings) {
    if (!label_valid(settings.name, max_name) || !label_valid(settings.revision, max_revision) || !settings.protocol)
        throw std::runtime_error("Invalid cluster machine name, protocol version or Spirula revision");
}

inline void encode(Byte* out, std::size_t length, std::uint64_t value) {
    while (length) {
        out[--length] = static_cast<Byte>(value);
        value >>= 8;
    }
}
inline std::uint64_t decode(const Byte* in, std::size_t length) {
    std::uint64_t n = 0;
    while (length--) n = (n << 8) | *in++;
    return n;
}

inline constexpr std::size_t header_size = 14;
inline bool valid_type(std::uint64_t n) {
    return n >= static_cast<unsigned>(MessageType::Hello) && n <= static_cast<unsigned>(MessageType::Forget);
}

inline void send_settings(Tls& tls, const Settings& settings, Clock::time_point deadline, const std::atomic_bool* cancel) {
    std::array<Byte, 4 + max_name + max_revision> bytes{};
    encode(bytes.data(), 2, settings.protocol);
    bytes[2] = static_cast<Byte>(settings.name.size());
    bytes[3] = static_cast<Byte>(settings.revision.size());
    auto out = std::copy(settings.name.begin(), settings.name.end(), bytes.begin() + 4);
    out = std::copy(settings.revision.begin(), settings.revision.end(), out);
    tls.write(bytes.data(), static_cast<std::size_t>(out - bytes.begin()), deadline, cancel);
}

inline Settings read_settings(Tls& tls, Clock::time_point deadline, const std::atomic_bool* cancel) {
    std::array<Byte, 4> bytes{};
    require_read(tls, bytes.data(), bytes.size(), deadline, cancel);
    if (!bytes[2] || bytes[2] > max_name || !bytes[3] || bytes[3] > max_revision)
        throw std::runtime_error("Malformed cluster machine name or Spirula revision");
    Settings peer;
    peer.protocol = static_cast<std::uint16_t>(decode(bytes.data(), 2));
    peer.name.resize(bytes[2]);
    peer.revision.resize(bytes[3]);
    require_read(tls, peer.name.data(), peer.name.size(), deadline, cancel);
    require_read(tls, peer.revision.data(), peer.revision.size(), deadline, cancel);
    check_settings(peer);
    return peer;
}

inline void check_version(const Settings& own, const Settings& peer) {
    if (own.protocol != peer.protocol)
        throw std::runtime_error("Cluster protocol version mismatch: local " + std::to_string(own.protocol) +
                                 ", peer " + std::to_string(peer.protocol));
    if (own.revision != peer.revision)
        throw std::runtime_error("Spirula revision mismatch: local " + own.revision + ", peer " + peer.revision);
}

inline constexpr std::string_view alphabet = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";
inline void normalize(std::string_view input, Secret<8>& output) {
    if (input.size() != 8 && (input.size() != 9 || input[4] != '-'))
        throw std::runtime_error("Enter the 8-character pairing code (XXXX-XXXX)");
    std::size_t size = 0;
    for (std::size_t i = 0; i < input.size(); ++i) {
        if (input.size() == 9 && i == 4) continue;
        auto c = input[i];
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
        if (c == 'O') c = '0';
        if (c == 'I' || c == 'L') c = '1';
        if (alphabet.find(c) == std::string_view::npos) throw std::runtime_error("Invalid pairing code character");
        output.bytes[size++] = static_cast<Byte>(c);
    }
}

class Enrollment {
public:
    class Attempt {
    public:
        explicit Attempt(Enrollment& value) : owner(value) {}
        Attempt(const Attempt&) = delete;
        ~Attempt() { if (generation) owner.failed(generation); }
        Secret<8> code;
        Clock::time_point expires{};
    private:
        friend class Enrollment;
        Enrollment& owner;
        std::uint64_t generation = 0;
    };

    std::string issue(Clock::time_point now) {
        Secret<5> random;
        random_bytes(random.bytes.data(), random.bytes.size());
        auto bits = decode(random.bytes.data(), random.bytes.size());
        std::string result(9, '-');
        const std::lock_guard<std::mutex> guard(mutex_);
        clear();
        for (std::size_t i = 0; i < code_.bytes.size(); ++i) {
            const auto c = alphabet[static_cast<std::size_t>((bits >> (35 - 5 * i)) & 31)];
            code_.bytes[i] = static_cast<Byte>(c);
            result[i + (i >= 4 ? 1u : 0u)] = c;
        }
        mbedtls_platform_zeroize(&bits, sizeof(bits));
        expires_ = now + code_lifetime;
        return result;
    }

    void expire(Clock::time_point now) {
        const std::lock_guard<std::mutex> guard(mutex_);
        if (expires_ != Clock::time_point{} && now >= expires_) clear();
    }

    void cancel() {
        const std::lock_guard<std::mutex> guard(mutex_);
        clear();
    }

    bool begin(Attempt& attempt, Clock::time_point now) {
        const std::lock_guard<std::mutex> guard(mutex_);
        if (expires_ == Clock::time_point{} || now >= expires_ || failed_ + pending_ >= 5) return false;
        ++pending_;
        attempt.generation = generation_;
        attempt.code.bytes = code_.bytes;
        attempt.expires = expires_;
        return true;
    }

    template <typename Publish> bool complete(Attempt& attempt, Clock::time_point now, Publish publish) {
        const std::lock_guard<std::mutex> guard(mutex_);
        if (!attempt.generation || attempt.generation != generation_ || now >= expires_) return false;
        publish();
        clear();
        return true;
    }

private:
    void failed(std::uint64_t generation) {
        const std::lock_guard<std::mutex> guard(mutex_);
        if (generation != generation_) return;
        --pending_;
        if (++failed_ == 5) clear();
    }
    void clear() {
        ++generation_;
        expires_ = {};
        failed_ = pending_ = 0;
        mbedtls_platform_zeroize(code_.bytes.data(), code_.bytes.size());
    }
    std::mutex mutex_;
    Secret<8> code_;
    Clock::time_point expires_{};
    std::uint64_t generation_ = 0;
    int failed_ = 0, pending_ = 0;
};

}  // namespace spirula::cluster::net::detail
