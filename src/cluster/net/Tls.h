#pragma once

#include "cluster/net/Socket.h"

#include <mbedtls/platform_util.h>
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>
#include <psa/crypto.h>

#include <array>
#include <exception>
#include <memory>
#include <string_view>

namespace spirula::cluster::net::detail {

using Byte = unsigned char;
using Hash = std::array<Byte, 32>;

void random_bytes(void* out, std::size_t size);
Hash local_mac(std::string_view secret, std::string_view data);
Hash fingerprint(const mbedtls_x509_crt& cert);
std::string hex(const void* data, std::size_t size);

template <std::size_t N> struct Secret {
    std::array<Byte, N> bytes{};
    ~Secret() { mbedtls_platform_zeroize(bytes.data(), bytes.size()); }
};

struct Key {
    mbedtls_svc_key_id_t id = MBEDTLS_SVC_KEY_ID_INIT;
    Key() = default;
    Key(const Key&) = delete;
    ~Key();
};

struct Cert {
    mbedtls_x509_crt crt;
    explicit Cert(std::string_view der = {});
    Cert(const Cert&) = delete;
    ~Cert();
};

struct Identity {
    Key key;
    std::unique_ptr<Cert> cert;
    mbedtls_pk_context pk;
    Identity();
    ~Identity();
    // A 32-byte private key followed by the DER certificate in the profile file.
    void load(const Secret<32>& private_key, std::string_view der);
    std::string generate(Secret<32>& private_key);
};

class Tls {
public:
    Tls(std::shared_ptr<Socket> socket, bool client, const Identity* own, const Cert* pin);
    ~Tls();
    Tls(const Tls&) = delete;
    void handshake(Clock::time_point deadline, const std::atomic_bool* cancel = nullptr);
    bool read(void* buffer, std::size_t size, Clock::time_point deadline, const std::atomic_bool* cancel = nullptr);
    void write(const void* buffer, std::size_t size, Clock::time_point deadline, const std::atomic_bool* cancel = nullptr);
    const mbedtls_x509_crt& peer() const;
    void exporter(Byte* result);
    const std::shared_ptr<Socket> socket;
private:
    static int send(void* ctx, const Byte* data, std::size_t size) noexcept;
    static int receive(void* ctx, Byte* data, std::size_t size) noexcept;
    mbedtls_ssl_config config_;
    mbedtls_ssl_context tls_;
    std::exception_ptr io_error_;
};

struct Pake {
    Key password, shared;
    psa_pake_operation_t op = PSA_PAKE_OPERATION_INIT;
    Pake(const Secret<8>& code, bool client);
    ~Pake();
    // Keep the complete flight in one TLS record so its reply (including a
    // rejection) cannot be lost to a TCP reset from closing with unread records.
    void output(Tls& tls, Clock::time_point deadline, const std::atomic_bool* cancel, bool round_one = false);
    void input(Tls& tls, Clock::time_point deadline, const std::atomic_bool* cancel, Byte first_length = 0);
    void finish();
};

struct Binding {
    Secret<6 + 3 * 32> data;
    Binding(Tls& tls, const Identity& own, bool client);
    void send(Tls& tls, const Key& key, bool client, Clock::time_point deadline, const std::atomic_bool* cancel);
    void verify(Tls& tls, const Key& key, bool client, Clock::time_point deadline, const std::atomic_bool* cancel);
};

void require_read(Tls& tls, void* result, std::size_t size, Clock::time_point deadline,
                  const std::atomic_bool* cancel = nullptr);
std::string der_of(const mbedtls_x509_crt& cert);

}  // namespace spirula::cluster::net::detail
