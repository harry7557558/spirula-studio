#include "cluster/LocalControl.h"

#include "cluster/net/Net.h"
#include "cluster/net/Tls.h"

#include <mbedtls/constant_time.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <stdexcept>
#include <thread>

namespace spirula::cluster {
namespace {
using namespace std::chrono_literals;
using net::Clock;
using net::Socket;
using net::detail::Hash;
using net::detail::local_mac;

void read(const Socket& s, void* out, std::size_t size, Clock::time_point deadline) {
    if (!s.read_exact(out, size, deadline)) throw std::runtime_error("local command timed out");
}

void verify(const Socket& s, const Hash& expected, Clock::time_point deadline) {
    Hash proof;
    read(s, proof.data(), proof.size(), deadline);
    if (mbedtls_ct_memcmp(proof.data(), expected.data(), expected.size()) != 0)
        throw std::runtime_error("local authentication failed");
}

void authenticate(const Socket& s, const std::string& key, bool client, Clock::time_point deadline) {
    const auto nonce = net::random_token();
    std::string peer(nonce.size(), '\0');
    s.write_exact(nonce.data(), nonce.size(), deadline);
    read(s, peer.data(), peer.size(), deadline);
    const auto context = client ? peer + nonce : nonce + peer;
    const auto proof = local_mac(key, (client ? "client:" : "server:") + context);
    if (!client) verify(s, local_mac(key, "client:" + context), deadline);
    s.write_exact(proof.data(), proof.size(), deadline);
    if (client) verify(s, local_mac(key, "server:" + context), deadline);
}

void send_frame(const Socket& s, std::string_view data, Clock::time_point deadline) {
    if (data.size() > kMaxPayloadBytes) throw std::length_error("local message too large");
    const auto size = static_cast<std::uint32_t>(data.size());
    s.write_exact(&size, sizeof size, deadline);
    s.write_exact(data.data(), data.size(), deadline);
}

std::string read_frame(const Socket& s, Clock::time_point deadline) {
    std::uint32_t size;
    read(s, &size, sizeof size, deadline);
    if (size > kMaxPayloadBytes) throw std::length_error("local message too large");
    std::string data(size, '\0');
    read(s, data.data(), size, deadline);
    return data;
}

}  // namespace

struct LocalServer::Impl {
    Socket listener = Socket::listen({"127.0.0.1", 0});
    LocalAddress address{listener.endpoint().port, net::random_token()};
    Handler handler;
    std::atomic_bool stop{false};
    std::array<std::thread, 4> workers;

    explicit Impl(Handler handle) : handler(std::move(handle)) {
        try {
            for (auto& worker : workers) worker = std::thread([this] { serve(); });
        } catch (...) {
            close();
            throw;
        }
    }
    ~Impl() { close(); }
    void close() {
        stop = true;
        for (auto& worker : workers) if (worker.joinable()) worker.join();
        mbedtls_platform_zeroize(address.secret.data(), address.secret.size());
    }
    void serve() {
        while (!stop.load()) {
            try {
                auto s = listener.accept(Clock::now() + 1s, &stop);
                if (!s) continue;
                const auto deadline = Clock::now() + 2s;
                authenticate(s, address.secret, false, deadline);
                const auto reply = handler(read_frame(s, deadline));
                send_frame(s, reply, Clock::now() + 5s);
            } catch (const std::exception&) {
                // One request per connection. Never reply to an unauthenticated client.
            }
        }
    }
};

LocalServer::LocalServer(Handler handler) : impl_(std::make_unique<Impl>(std::move(handler))) {}
LocalServer::~LocalServer() = default;
const LocalAddress& LocalServer::address() const { return impl_->address; }

std::string local_call(const LocalAddress& address, std::string_view request, std::chrono::milliseconds timeout) {
    const auto deadline = Clock::now() + timeout;
    const auto setup = std::min(deadline, Clock::now() + 2s);
    auto s = Socket::connect({"127.0.0.1", address.port}, setup);
    authenticate(s, address.secret, true, setup);
    send_frame(s, request, setup);
    return read_frame(s, deadline);
}

}  // namespace spirula::cluster
