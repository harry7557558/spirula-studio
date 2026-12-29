#pragma once

#include "cluster/Protocol.h"

#include <atomic>
#include <chrono>

namespace spirula::cluster::net {

using Clock = std::chrono::steady_clock;

class Socket {
public:
    Socket() = default;
    ~Socket();
    Socket(Socket&& other) noexcept;
    Socket& operator=(Socket&& other) noexcept;
    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;
    explicit operator bool() const noexcept { return fd_ != invalid; }

    static Socket listen(const Endpoint& bind);
    static Socket connect(const Endpoint& endpoint, Clock::time_point deadline,
                          const std::atomic_bool* cancel = nullptr);
    Socket accept(Clock::time_point deadline, const std::atomic_bool* cancel = nullptr) const;
    Endpoint endpoint() const;
    bool read_exact(void* data, std::size_t size, Clock::time_point deadline,
                    const std::atomic_bool* cancel = nullptr) const;
    void write_exact(const void* data, std::size_t size, Clock::time_point deadline,
                     const std::atomic_bool* cancel = nullptr) const;
    void shutdown() noexcept;

    // Nonblocking primitives used by the TLS BIO and local discovery.
    static Socket datagram(const Endpoint& bind, bool broadcast = false);
    int receive_from(void* data, std::size_t size, Endpoint& from) const;
    void send_to(const void* data, std::size_t size, const Endpoint& target) const;
    static bool allows(const Endpoint& endpoint);
    static constexpr int would_block = -1;
    int read_some(void* data, std::size_t size) const;
    int write_some(const void* data, std::size_t size) const;
    bool wait(bool write, Clock::time_point deadline, const std::atomic_bool* cancel = nullptr) const;

private:
    static constexpr std::uintptr_t invalid = static_cast<std::uintptr_t>(-1);
    explicit Socket(std::uintptr_t fd);
    static Socket create(int family, int kind);
    std::uintptr_t fd_ = invalid;
};

}  // namespace spirula::cluster::net
