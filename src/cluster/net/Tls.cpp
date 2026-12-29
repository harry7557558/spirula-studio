#include "cluster/net/Tls.h"

#include <psa/crypto_extra.h>

#include <algorithm>
#include <cstring>
#include <mutex>
#include <stdexcept>

namespace spirula::cluster::net::detail {
namespace {
// The pinned release defaults to non-threaded PSA. Hold this only for library
// calls; socket BIOs are nonblocking and no network wait runs under this lock.
std::mutex crypto;
constexpr auto sha = PSA_ALG_SHA_256;
constexpr auto jpake = PSA_ALG_JPAKE(sha);
constexpr auto hmac = PSA_ALG_HMAC(sha);
constexpr auto curve = PSA_ECC_FAMILY_SECP_R1;

void check(int status, const char* what) {
    if (status) throw std::runtime_error(std::string(what) + " (" + std::to_string(status) + ")");
}

void init() {
    // Caller holds crypto; the successful initialization lasts for the process.
    static const auto initialized = psa_crypto_init();
    check(initialized, "Cannot initialize cluster cryptography");
}

psa_key_attributes_t identity_attributes() {
    auto attrs = psa_key_attributes_init();
    psa_set_key_type(&attrs, PSA_KEY_TYPE_ECC_KEY_PAIR(curve));
    psa_set_key_bits(&attrs, 256);
    psa_set_key_algorithm(&attrs, PSA_ALG_ECDSA(sha));
    psa_set_key_usage_flags(&attrs, PSA_KEY_USAGE_SIGN_HASH | PSA_KEY_USAGE_EXPORT);
    return attrs;
}

int verify_pin(void* ctx, mbedtls_x509_crt* cert, int depth, std::uint32_t* flags) {
    const auto& pin = *static_cast<const mbedtls_x509_crt*>(ctx);
    if (depth != 0 || cert->raw.len != pin.raw.len || std::memcmp(cert->raw.p, pin.raw.p, pin.raw.len) != 0)
        *flags |= MBEDTLS_X509_BADCERT_OTHER;
    return 0;
}

constexpr psa_pake_step_t steps[] = {PSA_PAKE_STEP_KEY_SHARE, PSA_PAKE_STEP_ZK_PUBLIC, PSA_PAKE_STEP_ZK_PROOF};

void check_time(Clock::time_point deadline, const std::atomic_bool* cancel) {
    if (cancel && cancel->load()) throw std::runtime_error("Connection cancelled");
    if (Clock::now() >= deadline) throw std::runtime_error("LAN exchange timed out");
}

bool wait_tls(const Socket& socket, int rc, Clock::time_point deadline, const std::atomic_bool* cancel,
              const char* failure) {
    if (rc != MBEDTLS_ERR_SSL_WANT_READ && rc != MBEDTLS_ERR_SSL_WANT_WRITE) check(rc, failure);
    return socket.wait(rc == MBEDTLS_ERR_SSL_WANT_WRITE, deadline, cancel);
}
}  // namespace

void random_bytes(void* out, std::size_t size) {
    const std::lock_guard<std::mutex> lock(crypto);
    init();
    check(psa_generate_random(static_cast<Byte*>(out), size), "Cannot generate cluster random bytes");
}

Hash local_mac(std::string_view secret, std::string_view data) {
    if (secret.empty()) throw std::runtime_error("Missing local authentication secret");
    Key key;
    const std::lock_guard<std::mutex> lock(crypto);
    init();
    auto attrs = psa_key_attributes_init();
    psa_set_key_type(&attrs, PSA_KEY_TYPE_HMAC);
    psa_set_key_algorithm(&attrs, hmac);
    psa_set_key_usage_flags(&attrs, PSA_KEY_USAGE_SIGN_MESSAGE);
    check(psa_import_key(&attrs, reinterpret_cast<const Byte*>(secret.data()), secret.size(), &key.id),
          "Cannot load local authentication key");
    Hash tag{};
    std::size_t size = 0;
    check(psa_mac_compute(key.id, hmac, reinterpret_cast<const Byte*>(data.data()), data.size(),
                          tag.data(), tag.size(), &size), "Cannot authenticate local cluster control");
    if (size != tag.size()) throw std::runtime_error("Invalid local authentication tag size");
    return tag;
}

std::string hex(const void* data, std::size_t size) {
    constexpr char digits[] = "0123456789abcdef";
    auto* bytes = static_cast<const Byte*>(data);
    std::string result(size * 2, '\0');
    for (std::size_t i = 0; i < size; ++i) {
        result[2 * i] = digits[bytes[i] >> 4];
        result[2 * i + 1] = digits[bytes[i] & 15];
    }
    return result;
}

Hash fingerprint(const mbedtls_x509_crt& cert) {
    const std::lock_guard<std::mutex> lock(crypto);
    Hash hash{};
    std::size_t size = 0;
    check(psa_hash_compute(sha, cert.raw.p, cert.raw.len, hash.data(), hash.size(), &size), "Cannot hash cluster certificate");
    if (size != hash.size()) throw std::runtime_error("Invalid certificate fingerprint size");
    return hash;
}

std::string der_of(const mbedtls_x509_crt& cert) {
    return std::string(reinterpret_cast<const char*>(cert.raw.p), cert.raw.len);
}

Key::~Key() {
    const std::lock_guard<std::mutex> lock(crypto);
    if (!mbedtls_svc_key_id_is_null(id)) psa_destroy_key(id);
}

Cert::Cert(std::string_view der) {
    const std::lock_guard<std::mutex> lock(crypto);
    init();
    mbedtls_x509_crt_init(&crt);
    if (!der.empty()) {
        const int rc = mbedtls_x509_crt_parse_der(&crt, reinterpret_cast<const Byte*>(der.data()), der.size());
        if (rc) {
            mbedtls_x509_crt_free(&crt);
            check(rc, "Invalid cluster certificate");
        }
    }
}
Cert::~Cert() {
    const std::lock_guard<std::mutex> lock(crypto);
    mbedtls_x509_crt_free(&crt);
}

Identity::Identity() { mbedtls_pk_init(&pk); }
Identity::~Identity() {
    const std::lock_guard<std::mutex> lock(crypto);
    mbedtls_pk_free(&pk);
}

void Identity::load(const Secret<32>& private_key, std::string_view der) {
    cert = std::make_unique<Cert>(der);
    const std::lock_guard<std::mutex> lock(crypto);
    const auto attrs = identity_attributes();
    check(psa_import_key(&attrs, private_key.bytes.data(), private_key.bytes.size(), &key.id), "Invalid cluster identity key");
    check(mbedtls_pk_wrap_psa(&pk, key.id), "Cannot load cluster identity key");
    check(mbedtls_pk_check_pair(&cert->crt.pk, &pk), "Cluster identity certificate and key do not match");
}

std::string Identity::generate(Secret<32>& private_key) {
    std::array<Byte, 1024> der{};
    int length = 0;
    {
        const std::lock_guard<std::mutex> lock(crypto);
        init();
        const auto attrs = identity_attributes();
        check(psa_generate_key(&attrs, &key.id), "Cannot generate cluster identity");
        check(mbedtls_pk_wrap_psa(&pk, key.id), "Cannot wrap cluster identity key");
        std::size_t size = 0;
        check(psa_export_key(key.id, private_key.bytes.data(), private_key.bytes.size(), &size), "Cannot export cluster identity key");
        if (size != private_key.bytes.size()) throw std::runtime_error("Invalid cluster identity key size");

        struct Writer {
            mbedtls_x509write_cert value;
            Writer() { mbedtls_x509write_crt_init(&value); }
            ~Writer() { mbedtls_x509write_crt_free(&value); }
        } writer;
        auto& w = writer.value;
        std::array<Byte, 16> serial{};
        check(psa_generate_random(serial.data(), serial.size()), "Cannot generate certificate serial");
        serial[0] = static_cast<Byte>((serial[0] & 0x7f) | 1);
        mbedtls_x509write_crt_set_version(&w, MBEDTLS_X509_CRT_VERSION_3);
        mbedtls_x509write_crt_set_md_alg(&w, MBEDTLS_MD_SHA256);
        mbedtls_x509write_crt_set_subject_key(&w, &pk);
        mbedtls_x509write_crt_set_issuer_key(&w, &pk);
        check(mbedtls_x509write_crt_set_subject_name(&w, "CN=Spirula Cluster"), "Cannot set cluster certificate subject");
        check(mbedtls_x509write_crt_set_issuer_name(&w, "CN=Spirula Cluster"), "Cannot set cluster certificate issuer");
        check(mbedtls_x509write_crt_set_serial_raw(&w, serial.data(), serial.size()), "Cannot set cluster certificate serial");
        check(mbedtls_x509write_crt_set_validity(&w, "20200101000000", "20491231235959"), "Cannot set cluster certificate validity");
        check(mbedtls_x509write_crt_set_basic_constraints(&w, 0, -1), "Cannot set cluster certificate constraints");
        check(mbedtls_x509write_crt_set_key_usage(&w, MBEDTLS_X509_KU_DIGITAL_SIGNATURE), "Cannot set cluster certificate usage");
        length = mbedtls_x509write_crt_der(&w, der.data(), der.size());
        if (length <= 0) throw std::runtime_error("Cannot encode cluster certificate");
    }
    std::string result(reinterpret_cast<const char*>(der.data() + der.size() - static_cast<std::size_t>(length)),
                       static_cast<std::size_t>(length));
    cert = std::make_unique<Cert>(result);
    return result;
}

Tls::Tls(std::shared_ptr<Socket> connection, bool client, const Identity* own, const Cert* pin)
    : socket(std::move(connection)) {
    const std::lock_guard<std::mutex> lock(crypto);
    init();
    mbedtls_ssl_config_init(&config_);
    mbedtls_ssl_init(&tls_);
    try {
        check(mbedtls_ssl_config_defaults(&config_, client ? MBEDTLS_SSL_IS_CLIENT : MBEDTLS_SSL_IS_SERVER,
                                         MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT), "Cannot configure cluster TLS");
        mbedtls_ssl_conf_min_tls_version(&config_, MBEDTLS_SSL_VERSION_TLS1_3);
        mbedtls_ssl_conf_max_tls_version(&config_, MBEDTLS_SSL_VERSION_TLS1_3);
        mbedtls_ssl_conf_tls13_key_exchange_modes(&config_, MBEDTLS_SSL_TLS1_3_KEY_EXCHANGE_MODE_EPHEMERAL);
        static const std::uint16_t groups[] = {MBEDTLS_SSL_IANA_TLS_GROUP_SECP256R1, 0};
        mbedtls_ssl_conf_groups(&config_, groups);
#if defined(MBEDTLS_SSL_EARLY_DATA)
        mbedtls_ssl_conf_early_data(&config_, MBEDTLS_SSL_EARLY_DATA_DISABLED);
#endif
#if defined(MBEDTLS_SSL_SESSION_TICKETS)
        if (client) mbedtls_ssl_conf_session_tickets(&config_, MBEDTLS_SSL_SESSION_TICKETS_DISABLED);
        else {
            mbedtls_ssl_conf_session_tickets_cb(&config_, nullptr, nullptr, nullptr);
            mbedtls_ssl_conf_new_session_tickets(&config_, 0);
        }
#endif
        mbedtls_ssl_conf_authmode(&config_, pin ? MBEDTLS_SSL_VERIFY_REQUIRED : MBEDTLS_SSL_VERIFY_OPTIONAL);
        if (own) check(mbedtls_ssl_conf_own_cert(&config_, &own->cert->crt, const_cast<mbedtls_pk_context*>(&own->pk)),
                       "Cannot set cluster TLS certificate");
        if (pin) {
            auto* crt = const_cast<mbedtls_x509_crt*>(&pin->crt);
            mbedtls_ssl_conf_ca_chain(&config_, crt, nullptr);
            mbedtls_ssl_conf_verify(&config_, verify_pin, crt);
        }
        check(mbedtls_ssl_setup(&tls_, &config_), "Cannot set up cluster TLS");
        if (client) check(mbedtls_ssl_set_hostname(&tls_, nullptr), "Cannot set cluster TLS pin verification");
        mbedtls_ssl_set_bio(&tls_, this, send, receive, nullptr);
    } catch (...) {
        mbedtls_ssl_free(&tls_);
        mbedtls_ssl_config_free(&config_);
        throw;
    }
}

Tls::~Tls() {
    const std::lock_guard<std::mutex> lock(crypto);
    mbedtls_ssl_free(&tls_);
    mbedtls_ssl_config_free(&config_);
}

int Tls::send(void* ctx, const Byte* data, std::size_t size) noexcept {
    auto& self = *static_cast<Tls*>(ctx);
    try {
        const auto n = self.socket->write_some(data, size);
        return n == Socket::would_block ? MBEDTLS_ERR_SSL_WANT_WRITE : n;
    } catch (...) {
        self.io_error_ = std::current_exception();
        return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
    }
}

int Tls::receive(void* ctx, Byte* data, std::size_t size) noexcept {
    auto& self = *static_cast<Tls*>(ctx);
    try {
        const auto n = self.socket->read_some(data, size);
        return n == Socket::would_block ? MBEDTLS_ERR_SSL_WANT_READ : n;
    } catch (...) {
        self.io_error_ = std::current_exception();
        return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
    }
}

void Tls::handshake(Clock::time_point deadline, const std::atomic_bool* cancel) {
    for (;;) {
        check_time(deadline, cancel);
        int rc;
        {
            const std::lock_guard<std::mutex> lock(crypto);
            rc = mbedtls_ssl_handshake(&tls_);
            if (!rc && (mbedtls_ssl_get_verify_result(&tls_) & ~static_cast<std::uint32_t>(MBEDTLS_X509_BADCERT_NOT_TRUSTED)))
                throw std::runtime_error("Cluster peer certificate failed validation");
        }
        if (io_error_) std::rethrow_exception(io_error_);
        if (!rc) { peer(); return; }
        if (!wait_tls(*socket, rc, deadline, cancel, "Cluster TLS handshake or certificate verification failed"))
            throw std::runtime_error("Cluster TLS handshake timed out");
    }
}

bool Tls::read(void* buffer, std::size_t size, Clock::time_point deadline, const std::atomic_bool* cancel) {
    auto* out = static_cast<Byte*>(buffer);
    while (size) {
        if (cancel && cancel->load()) throw std::runtime_error("Connection cancelled");
        int rc;
        {
            const std::lock_guard<std::mutex> lock(crypto);
            rc = mbedtls_ssl_read(&tls_, out, size);
        }
        if (io_error_) std::rethrow_exception(io_error_);
        if (rc > 0) {
            out += rc;
            size -= static_cast<std::size_t>(rc);
            if (!size) return true;
            check_time(deadline, cancel);
        } else if (!rc || rc == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) {
            throw std::runtime_error("Cluster connection closed during read");
        } else if (!wait_tls(*socket, rc, deadline, cancel, "Cannot read cluster TLS")) {
            if (out == buffer) return false;
            throw std::runtime_error("Cluster TLS read timed out after partial input");
        } else if (Clock::now() >= deadline && out != buffer) {
            throw std::runtime_error("Cluster TLS read timed out after partial input");
        } else if (Clock::now() >= deadline) {
            return false;
        }
    }
    return true;
}

void Tls::write(const void* buffer, std::size_t size, Clock::time_point deadline, const std::atomic_bool* cancel) {
    auto* in = static_cast<const Byte*>(buffer);
    while (size) {
        check_time(deadline, cancel);
        int rc;
        {
            const std::lock_guard<std::mutex> lock(crypto);
            rc = mbedtls_ssl_write(&tls_, in, size);
        }
        if (io_error_) std::rethrow_exception(io_error_);
        if (rc > 0) {
            in += rc;
            size -= static_cast<std::size_t>(rc);
        } else if (!rc || !wait_tls(*socket, rc, deadline, cancel, "Cannot write cluster TLS")) {
            throw std::runtime_error("Cluster TLS write timed out");
        }
    }
}

const mbedtls_x509_crt& Tls::peer() const {
    const std::lock_guard<std::mutex> lock(crypto);
    const auto* cert = mbedtls_ssl_get_peer_cert(&tls_);
    if (!cert || cert->next) throw std::runtime_error("Cluster peer must present exactly one certificate");
    return *cert;
}

void Tls::exporter(Byte* result) {
    constexpr char label[] = "EXPORTER-spirula-pair-v1";
    const std::lock_guard<std::mutex> lock(crypto);
    check(mbedtls_ssl_export_keying_material(&tls_, result, 32, label, sizeof(label) - 1, nullptr, 0, 0),
          "Cannot derive cluster pairing channel binding");
}

void require_read(Tls& tls, void* result, std::size_t size, Clock::time_point deadline, const std::atomic_bool* cancel) {
    if (!size) return;
    check_time(deadline, cancel);
    if (!tls.read(result, size, deadline, cancel)) throw std::runtime_error("Cluster exchange timed out waiting for data");
    check_time(deadline, cancel);
}

Pake::Pake(const Secret<8>& code, bool client) {
    const std::lock_guard<std::mutex> lock(crypto);
    try {
        auto attrs = psa_key_attributes_init();
        psa_set_key_type(&attrs, PSA_KEY_TYPE_PASSWORD);
        psa_set_key_algorithm(&attrs, jpake);
        psa_set_key_usage_flags(&attrs, PSA_KEY_USAGE_DERIVE);
        check(psa_import_key(&attrs, code.bytes.data(), code.bytes.size(), &password.id), "Cannot import pairing code");
        auto suite = psa_pake_cipher_suite_init();
        psa_pake_cs_set_algorithm(&suite, jpake);
        psa_pake_cs_set_primitive(&suite, PSA_PAKE_PRIMITIVE(PSA_PAKE_PRIMITIVE_TYPE_ECC, curve, 256));
        check(psa_pake_setup(&op, password.id, &suite), "Cannot start cluster pairing");
        check(psa_pake_set_user(&op, reinterpret_cast<const Byte*>(client ? "client" : "server"), 6), "Cannot set J-PAKE user");
        check(psa_pake_set_peer(&op, reinterpret_cast<const Byte*>(client ? "server" : "client"), 6), "Cannot set J-PAKE peer");
    } catch (...) {
        psa_pake_abort(&op);
        throw;
    }
}
Pake::~Pake() {
    const std::lock_guard<std::mutex> lock(crypto);
    psa_pake_abort(&op);
}

void Pake::output(Tls& tls, Clock::time_point deadline, const std::atomic_bool* cancel, bool round_one) {
    constexpr std::size_t max_flight = 6 * (PSA_PAKE_OUTPUT_MAX_SIZE + 1);
    static_assert(max_flight <= MBEDTLS_SSL_OUT_CONTENT_LEN);
    std::array<Byte, max_flight> data{};
    std::size_t used = 0;
    {
        const std::lock_guard<std::mutex> lock(crypto);
        for (int i = 0; i < (round_one ? 2 : 1); ++i) {
            for (const auto step : steps) {
                std::size_t size = 0;
                check(psa_pake_output(&op, step, data.data() + used + 1, PSA_PAKE_OUTPUT_MAX_SIZE, &size),
                      "Cannot produce J-PAKE step");
                if (!size || size > 255) throw std::runtime_error("Invalid J-PAKE step length");
                data[used] = static_cast<Byte>(size);
                used += size + 1;
            }
        }
    }
    tls.write(data.data(), used, deadline, cancel);
}

void Pake::input(Tls& tls, Clock::time_point deadline, const std::atomic_bool* cancel, Byte first_length) {
    for (const auto step : steps) {
        Byte length = first_length;
        first_length = 0;
        if (!length) require_read(tls, &length, 1, deadline, cancel);
        std::array<Byte, PSA_PAKE_OUTPUT_MAX_SIZE> data{};
        if (!length || length > data.size()) throw std::runtime_error("Malformed J-PAKE step length");
        require_read(tls, data.data(), length, deadline, cancel);
        const std::lock_guard<std::mutex> lock(crypto);
        check(psa_pake_input(&op, step, data.data(), length), "Malformed J-PAKE step");
    }
}

void Pake::finish() {
    const std::lock_guard<std::mutex> lock(crypto);
    auto attrs = psa_key_attributes_init();
    psa_set_key_type(&attrs, PSA_KEY_TYPE_HMAC);
    psa_set_key_algorithm(&attrs, hmac);
    psa_set_key_usage_flags(&attrs, PSA_KEY_USAGE_SIGN_MESSAGE | PSA_KEY_USAGE_VERIFY_MESSAGE);
    check(psa_pake_get_shared_key(&op, &attrs, &shared.id), "Cannot finish cluster pairing");
}

Binding::Binding(Tls& tls, const Identity& own, bool client) {
    tls.exporter(data.bytes.data() + 6);
    const auto& peer = tls.peer();
    const auto node = fingerprint(client ? own.cert->crt : peer);
    const auto coordinator = fingerprint(client ? peer : own.cert->crt);
    std::copy(node.begin(), node.end(), data.bytes.begin() + 38);
    std::copy(coordinator.begin(), coordinator.end(), data.bytes.begin() + 70);
}

void Binding::send(Tls& tls, const Key& key, bool client, Clock::time_point deadline, const std::atomic_bool* cancel) {
    std::memcpy(data.bytes.data(), client ? "client" : "server", 6);
    Secret<32> tag;
    std::size_t size = 0;
    {
        const std::lock_guard<std::mutex> lock(crypto);
        check(psa_mac_compute(key.id, hmac, data.bytes.data(), data.bytes.size(), tag.bytes.data(), tag.bytes.size(), &size),
              "Cannot create cluster pairing confirmation");
    }
    if (size != tag.bytes.size()) throw std::runtime_error("Invalid cluster pairing confirmation size");
    tls.write(tag.bytes.data(), size, deadline, cancel);
}

void Binding::verify(Tls& tls, const Key& key, bool client, Clock::time_point deadline, const std::atomic_bool* cancel) {
    std::memcpy(data.bytes.data(), client ? "client" : "server", 6);
    Secret<32> received;
    require_read(tls, received.bytes.data(), received.bytes.size(), deadline, cancel);
    const std::lock_guard<std::mutex> lock(crypto);
    check(psa_mac_verify(key.id, hmac, data.bytes.data(), data.bytes.size(), received.bytes.data(), received.bytes.size()),
          "Pairing code or channel binding did not match");
}
}  // namespace spirula::cluster::net::detail
