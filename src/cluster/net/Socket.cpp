#include "cluster/net/Socket.h"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <charconv>
#include <climits>
#include <stdexcept>
#include <utility>

namespace spirula::cluster::net {
namespace {
#ifdef _WIN32
using Native = SOCKET;
using Length = int;
constexpr Native bad = INVALID_SOCKET;
int error() { return WSAGetLastError(); }
bool pending(int e) { return e == WSAEWOULDBLOCK || e == WSAEINPROGRESS || e == WSAEALREADY; }
bool interrupted(int e) { return e == WSAEINTR; }
void close_socket(Native fd) { closesocket(fd); }
constexpr int shutdown_both = SD_BOTH;
void init() {
    static const struct Winsock {
        Winsock() {
            WSADATA data{};
            if (WSAStartup(MAKEWORD(2, 2), &data) != 0) throw std::runtime_error("Cannot start Winsock");
        }
        ~Winsock() { WSACleanup(); }
    } winsock;
}
#else
using Native = int;
using Length = socklen_t;
constexpr Native bad = -1;
int error() { return errno; }
bool pending(int e) { return e == EAGAIN || e == EWOULDBLOCK || e == EINPROGRESS || e == EALREADY; }
bool interrupted(int e) { return e == EINTR; }
void close_socket(Native fd) { ::close(fd); }
constexpr int shutdown_both = SHUT_RDWR;
void init() {}
#endif
#ifdef MSG_NOSIGNAL
constexpr int send_flags = MSG_NOSIGNAL;
#else
constexpr int send_flags = 0;
#endif

[[noreturn]] void fail(const char* what, int e = error()) {
    throw std::runtime_error(std::string(what) + " (socket error " + std::to_string(e) + ")");
}

struct Address {
    sockaddr_storage storage{};
    Length size = 0;
    sockaddr* ptr() { return reinterpret_cast<sockaddr*>(&storage); }
    const sockaddr* ptr() const { return reinterpret_cast<const sockaddr*>(&storage); }
};

bool local(const Address& a) {
    if (a.storage.ss_family == AF_INET) {
        const auto ip = ntohl(reinterpret_cast<const sockaddr_in*>(a.ptr())->sin_addr.s_addr);
        return (ip >> 24) == 127 || (ip >> 24) == 10 || (ip >> 20) == 0xac1 ||
               (ip >> 16) == 0xc0a8 || (ip >> 16) == 0xa9fe || (ip >> 22) == 0x191;
    }
    if (a.storage.ss_family == AF_INET6) {
        const auto& ip = reinterpret_cast<const sockaddr_in6*>(a.ptr())->sin6_addr;
        return IN6_IS_ADDR_LOOPBACK(&ip) || IN6_IS_ADDR_LINKLOCAL(&ip) || (ip.s6_addr[0] & 0xfe) == 0xfc;
    }
    return false;
}

Address address(const Endpoint& e, bool binding, bool broadcast = false) {
    if (e.address.find('\0') != std::string::npos) throw std::runtime_error("Invalid LAN address");
    Address a;
    auto& v4 = *reinterpret_cast<sockaddr_in*>(a.ptr());
    if (e.address.empty() || inet_pton(AF_INET, e.address.c_str(), &v4.sin_addr) == 1) {
        v4.sin_family = AF_INET;
        v4.sin_port = htons(e.port);
        a.size = sizeof(v4);
        if (local(a) || (binding && v4.sin_addr.s_addr == INADDR_ANY) ||
            (broadcast && v4.sin_addr.s_addr == INADDR_BROADCAST)) return a;
    } else {
        auto& v6 = *reinterpret_cast<sockaddr_in6*>(a.ptr());
        const auto percent = e.address.find('%');
        const auto host = e.address.substr(0, percent);
        if (percent != std::string::npos) {
            const auto* end = e.address.data() + e.address.size();
            const auto parsed = std::from_chars(e.address.data() + percent + 1, end, v6.sin6_scope_id);
            if (parsed.ec != std::errc{} || parsed.ptr != end || !v6.sin6_scope_id)
                throw std::runtime_error("Use a numeric IPv6 interface index");
        }
        if (inet_pton(AF_INET6, host.c_str(), &v6.sin6_addr) == 1) {
            v6.sin6_family = AF_INET6;
            v6.sin6_port = htons(e.port);
            a.size = sizeof(v6);
            if (local(a)) return a;
        }
    }
    throw std::runtime_error("Use a numeric private LAN, VPN or loopback address");
}

Endpoint endpoint_of(const Address& a) {
    char text[INET6_ADDRSTRLEN]{};
    if (a.storage.ss_family == AF_INET6) {
        const auto& v6 = *reinterpret_cast<const sockaddr_in6*>(a.ptr());
        if (!inet_ntop(AF_INET6, &v6.sin6_addr, text, sizeof(text))) fail("Cannot format IPv6 address");
        std::string result = text;
        if (v6.sin6_scope_id) result += '%' + std::to_string(v6.sin6_scope_id);
        return {std::move(result), ntohs(v6.sin6_port)};
    }
    const auto& v4 = *reinterpret_cast<const sockaddr_in*>(a.ptr());
    if (!inet_ntop(AF_INET, &v4.sin_addr, text, sizeof(text))) fail("Cannot format IPv4 address");
    return {text, ntohs(v4.sin_port)};
}

void option(Native fd, int key) {
    const int yes = 1;
    if (setsockopt(fd, SOL_SOCKET, key, reinterpret_cast<const char*>(&yes), sizeof(yes)))
        fail("Cannot configure LAN socket");
}
}  // namespace

Socket::Socket(std::uintptr_t fd) : fd_(fd) {
    try {
        const auto n = static_cast<Native>(fd_);
#ifdef _WIN32
        u_long on = 1;
        if (ioctlsocket(n, FIONBIO, &on)) fail("Cannot make LAN socket nonblocking");
#else
        if (fcntl(n, F_SETFL, O_NONBLOCK) || fcntl(n, F_SETFD, FD_CLOEXEC))
            fail("Cannot configure nonblocking LAN socket");
#ifdef SO_NOSIGPIPE
        option(n, SO_NOSIGPIPE);
#endif
#endif
    } catch (...) {
        close_socket(static_cast<Native>(fd_));
        throw;
    }
}
Socket::~Socket() { if (*this) close_socket(static_cast<Native>(fd_)); }
Socket::Socket(Socket&& other) noexcept : fd_(std::exchange(other.fd_, invalid)) {}
Socket& Socket::operator=(Socket&& other) noexcept {
    std::swap(fd_, other.fd_);
    return *this;
}
Socket Socket::create(int family, int kind) {
    init();
#ifdef _WIN32
    const auto fd = WSASocketW(family, kind, 0, nullptr, 0, WSA_FLAG_NO_HANDLE_INHERIT);
#else
    const auto fd = ::socket(family, kind, 0);
#endif
    if (fd == bad) fail("Cannot create LAN socket");
    return Socket(static_cast<std::uintptr_t>(fd));
}

bool Socket::allows(const Endpoint& endpoint) {
    try { init(); return endpoint.port != 0 && local(address(endpoint, false)); }
    catch (const std::runtime_error&) { return false; }
}

Socket Socket::listen(const Endpoint& bind) {
    init();
    const auto a = address(bind, true);
    auto out = create(a.storage.ss_family, SOCK_STREAM);
    const auto fd = static_cast<Native>(out.fd_);
#ifdef _WIN32
    option(fd, SO_EXCLUSIVEADDRUSE);
#else
    option(fd, SO_REUSEADDR);
#endif
    if (::bind(fd, a.ptr(), a.size) || ::listen(fd, 32)) fail("Cannot listen on LAN address");
    return out;
}

Socket Socket::connect(const Endpoint& endpoint, Clock::time_point deadline, const std::atomic_bool* cancel) {
    init();
    if (!endpoint.port) throw std::runtime_error("Invalid LAN port");
    const auto a = address(endpoint, false);
    auto out = create(a.storage.ss_family, SOCK_STREAM);
    const auto fd = static_cast<Native>(out.fd_);
    if (cancel && cancel->load()) throw std::runtime_error("Connection cancelled");
    if (::connect(fd, a.ptr(), a.size) == 0) return out;
    const auto e = error();
    if (!pending(e) && !interrupted(e)) fail("Cannot connect to LAN address", e);
    if (!out.wait(true, deadline, cancel)) throw std::runtime_error("Connection timed out");
    int status = 0;
    Length size = sizeof(status);
    if (getsockopt(fd, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&status), &size)) fail("Cannot check connection");
    if (status) fail("Cannot connect to LAN address", status);
    return out;
}

Socket Socket::accept(Clock::time_point deadline, const std::atomic_bool* cancel) const {
    while (wait(false, deadline, cancel)) {
        Address from;
        from.size = sizeof(from.storage);
        const auto fd = ::accept(static_cast<Native>(fd_), from.ptr(), &from.size);
        if (fd != bad) {
            Socket peer(static_cast<std::uintptr_t>(fd));
            if (local(from)) return peer;
        } else {
            const auto e = error();
            if (!pending(e) && !interrupted(e)) fail("Cannot accept LAN connection", e);
        }
        if (Clock::now() >= deadline) break;
    }
    return {};
}

Endpoint Socket::endpoint() const {
    Address a;
    a.size = sizeof(a.storage);
    if (getsockname(static_cast<Native>(fd_), a.ptr(), &a.size)) fail("Cannot read listening address");
    return endpoint_of(a);
}

bool Socket::wait(bool write, Clock::time_point deadline, const std::atomic_bool* cancel) const {
    for (;;) {
        if (cancel && cancel->load()) throw std::runtime_error("Connection cancelled");
        const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(deadline - Clock::now()).count();
        const auto ms = static_cast<int>(std::clamp<decltype(remaining)>(remaining, 0, cancel ? 25 : INT_MAX));
#ifdef _WIN32
        WSAPOLLFD pollfd{static_cast<Native>(fd_), write ? POLLWRNORM : POLLRDNORM, 0};
        const int rc = WSAPoll(&pollfd, 1, ms);
#else
        struct pollfd pollfd{static_cast<Native>(fd_), static_cast<short>(write ? POLLOUT : POLLIN), 0};
        const int rc = ::poll(&pollfd, 1, ms);
#endif
        if (rc > 0) return true;
        if (rc < 0 && !interrupted(error())) fail("Cannot wait for LAN socket");
        if (Clock::now() >= deadline) return false;
    }
}

int Socket::read_some(void* data, std::size_t size) const {
    const auto len = static_cast<int>(std::min(size, static_cast<std::size_t>(INT_MAX)));
    const auto n = ::recv(static_cast<Native>(fd_), static_cast<char*>(data), len, 0);
    if (n >= 0) return static_cast<int>(n);
    const auto e = error();
    if (pending(e) || interrupted(e)) return would_block;
    fail("Cannot read LAN socket", e);
}

int Socket::write_some(const void* data, std::size_t size) const {
    const auto len = static_cast<int>(std::min(size, static_cast<std::size_t>(INT_MAX)));
    const auto n = ::send(static_cast<Native>(fd_), static_cast<const char*>(data), len, send_flags);
    if (n >= 0) return static_cast<int>(n);
    const auto e = error();
    if (pending(e) || interrupted(e)) return would_block;
    fail("Cannot write LAN socket", e);
}

bool Socket::read_exact(void* data, std::size_t size, Clock::time_point deadline, const std::atomic_bool* cancel) const {
    auto* out = static_cast<char*>(data);
    while (size) {
        if (wait(false, deadline, cancel)) {
            const auto n = read_some(out, size);
            if (!n) throw std::runtime_error("LAN connection closed during read");
            if (n > 0) { out += n; size -= static_cast<std::size_t>(n); }
            if (!size) return true;
        }
        if (Clock::now() >= deadline) {
            if (out == data) return false;
            throw std::runtime_error("LAN read timed out after partial input");
        }
    }
    return true;
}

void Socket::write_exact(const void* data, std::size_t size, Clock::time_point deadline, const std::atomic_bool* cancel) const {
    auto* in = static_cast<const char*>(data);
    while (size) {
        if (wait(true, deadline, cancel)) {
            const auto n = write_some(in, size);
            if (!n) throw std::runtime_error("LAN connection closed during write");
            if (n > 0) { in += n; size -= static_cast<std::size_t>(n); }
            if (!size) return;
        }
        if (Clock::now() >= deadline) throw std::runtime_error("LAN write timed out");
    }
}

void Socket::shutdown() noexcept { if (*this) ::shutdown(static_cast<Native>(fd_), shutdown_both); }

Socket Socket::datagram(const Endpoint& bind, bool broadcast) {
    init();
    const auto a = address(bind, true);
    auto out = create(a.storage.ss_family, SOCK_DGRAM);
    const auto fd = static_cast<Native>(out.fd_);
    if (broadcast) option(fd, SO_BROADCAST);
#ifdef _WIN32
    option(fd, SO_EXCLUSIVEADDRUSE);
    // an unanswered unicast query must not disable this socket via ICMP.
    BOOL report_reset = FALSE;
    DWORD ignored = 0;
    if (WSAIoctl(fd, _WSAIOW(IOC_VENDOR, 12), &report_reset, sizeof(report_reset),
                 nullptr, 0, &ignored, nullptr, nullptr)) fail("Cannot configure LAN discovery");
#endif
    if (::bind(fd, a.ptr(), a.size)) fail("Cannot bind LAN discovery socket");
    return out;
}

int Socket::receive_from(void* data, std::size_t size, Endpoint& from) const {
    Address a;
    a.size = sizeof(a.storage);
    const auto n = ::recvfrom(static_cast<Native>(fd_), static_cast<char*>(data), static_cast<int>(size), 0, a.ptr(), &a.size);
    if (n >= 0) {
        if (!local(a)) return 0;
        from = endpoint_of(a);
        return static_cast<int>(n);
    }
    const auto e = error();
    if (pending(e) || interrupted(e)) return would_block;
#ifdef _WIN32
    if (e == WSAEMSGSIZE) return 0;
#endif
    fail("Cannot receive LAN discovery datagram", e);
}

void Socket::send_to(const void* data, std::size_t size, const Endpoint& target) const {
    const auto a = address(target, false, true);
    const auto n = ::sendto(static_cast<Native>(fd_), static_cast<const char*>(data), static_cast<int>(size), send_flags, a.ptr(), a.size);
    if (n >= 0) return;
    const auto e = error();
    if (!pending(e) && !interrupted(e)) fail("Cannot send LAN discovery datagram", e);
}
}  // namespace spirula::cluster::net
