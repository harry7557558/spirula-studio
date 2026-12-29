#include "cluster/net/Wire.h"
#include "core/AtomicFile.h"

#include <condition_variable>
#include <deque>
#include <fstream>
#include <future>
#include <map>
#include <thread>
#ifndef _WIN32
#include <cerrno>
#include <sys/stat.h>
#endif

namespace spirula::cluster::net {
namespace {
using namespace detail;
namespace fs = std::filesystem;
constexpr std::string_view identity_magic = "SSCI1";
constexpr std::string_view pins_magic = "SSCP1";
constexpr std::size_t pin_file_limit = pins_magic.size() + max_peers * (4 + max_name + max_der);

void private_directory(const fs::path& dir) {
    fs::create_directories(dir.parent_path());
#ifdef _WIN32
    // The owning application selects a per-user profile with an inherited user ACL.
    fs::create_directory(dir);
    if (GetFileAttributesW(dir.c_str()) & FILE_ATTRIBUTE_REPARSE_POINT)
        throw std::runtime_error("Cluster security state cannot use a reparse point");
#else
    if (::mkdir(dir.c_str(), 0700) != 0 && errno != EEXIST)
        throw std::runtime_error("Cannot create private cluster security directory");
    struct stat st{};
    if (::lstat(dir.c_str(), &st) != 0 || !S_ISDIR(st.st_mode) || (st.st_mode & 0077) || st.st_uid != geteuid())
        throw std::runtime_error("Cluster security directory must be private to this user");
#endif
}

std::size_t file_size(const fs::path& path, std::size_t max) {
    const auto state = fs::symlink_status(path);
    if (!fs::exists(state)) return 0;
    if (!fs::is_regular_file(state)) throw std::runtime_error("Cluster security state is not a regular file");
    const auto size = fs::file_size(path);
    if (!size || size > max) throw std::runtime_error("Invalid cluster security file size");
    return static_cast<std::size_t>(size);
}

void read_file(std::ifstream& file, void* out, std::size_t bytes) {
    if (!file.read(static_cast<char*>(out), static_cast<std::streamsize>(bytes)))
        throw std::runtime_error("Cannot read cluster security state");
}

void put_byte(Tls& tls, Byte byte, Clock::time_point deadline, const std::atomic_bool* cancel) {
    tls.write(&byte, 1, deadline, cancel);
}
Byte get_byte(Tls& tls, Clock::time_point deadline, const std::atomic_bool* cancel) {
    Byte byte = 0;
    require_read(tls, &byte, 1, deadline, cancel);
    return byte;
}

constexpr Byte rejected = 0, code_mismatch = 1, no_code = 2;
constexpr std::uint64_t max_lifetime_ms = std::chrono::duration_cast<std::chrono::milliseconds>(code_lifetime).count();

struct PairingExpired : std::runtime_error {
    PairingExpired() : std::runtime_error("Pairing code expired") {}
};

void check_pairing_status(Byte status) {
    switch (status) {
    case confirmed: return;
    case no_code: throw std::runtime_error("Pairing code expired, was used or cancelled, or has too many attempts");
    case code_mismatch: throw std::runtime_error("Pairing code or channel binding did not match");
    case rejected: throw std::runtime_error("Pairing was refused; check existing machine names and pins");
    default: throw std::runtime_error("Malformed cluster pairing response");
    }
}

constexpr std::array<Byte, 4> discovery_magic{'S', 'P', 'D', 1};
constexpr std::size_t discovery_header = 18; // magic, kind, nonce, protocol, TCP port, name length
constexpr std::size_t discovery_size = discovery_header + max_name;
using Datagram = std::array<Byte, discovery_size + 1>;

Datagram make_announcement(Byte kind, const Byte* nonce, const Announcement& a) {
    Datagram bytes{};
    std::copy(discovery_magic.begin(), discovery_magic.end(), bytes.begin());
    bytes[4] = kind;
    std::copy_n(nonce, 8, bytes.begin() + 5);
    encode(bytes.data() + 13, 2, a.protocol);
    encode(bytes.data() + 15, 2, a.endpoint.port);
    bytes[17] = static_cast<Byte>(a.name.size());
    std::copy(a.name.begin(), a.name.end(), bytes.begin() + discovery_header);
    return bytes;
}

std::optional<Announcement> announcement(const Datagram& bytes, int size, Byte kind, Endpoint source) {
    if (size != static_cast<int>(discovery_size) || bytes[4] != kind ||
        !std::equal(discovery_magic.begin(), discovery_magic.end(), bytes.begin()) || bytes[17] > max_name)
        return std::nullopt;
    std::string name(reinterpret_cast<const char*>(bytes.data() + discovery_header), bytes[17]);
    if (!label_valid(name, max_name)) return std::nullopt;
    const auto port = static_cast<std::uint16_t>(decode(bytes.data() + 15, 2));
    const auto version = static_cast<std::uint16_t>(decode(bytes.data() + 13, 2));
    if (!version || (kind == 1 ? port != 0 : !port || port != source.port)) return std::nullopt;
    source.port = port;
    return Announcement{std::move(source), std::move(name), version};
}
}  // namespace

struct Profile::Impl {
    struct Pin {
        std::string der;
        Hash hash;
        std::vector<std::weak_ptr<Socket>> connections;
    };
    using Pins = std::map<std::string, std::shared_ptr<Pin>>;
    const fs::path dir;
    Identity identity;
    Hash hash;
    mutable std::mutex mutex;
    Pins pins;

    explicit Impl(const fs::path& profile) : dir(fs::absolute(profile) / "security") {
        private_directory(dir);
        const auto path = dir / "identity";
        Secret<32> key;
        const auto size = file_size(path, identity_magic.size() + key.bytes.size() + max_der);
        if (size) {
            if (size <= identity_magic.size() + key.bytes.size()) throw std::runtime_error("Incomplete cluster identity");
            std::ifstream file(path, std::ios::binary);
            std::string magic_bytes(identity_magic.size(), '\0');
            std::string der(size - magic_bytes.size() - key.bytes.size(), '\0');
            read_file(file, magic_bytes.data(), magic_bytes.size());
            read_file(file, key.bytes.data(), key.bytes.size());
            read_file(file, der.data(), der.size());
            if (magic_bytes != identity_magic) throw std::runtime_error("Unknown cluster identity format");
            identity.load(key, der);
        } else {
            const auto der = identity.generate(key);
            AtomicOutputFile file(path, 0);
            auto& out = file.stream();
            out.write(identity_magic.data(), static_cast<std::streamsize>(identity_magic.size()));
            out.write(reinterpret_cast<const char*>(key.bytes.data()), static_cast<std::streamsize>(key.bytes.size()));
            out.write(der.data(), static_cast<std::streamsize>(der.size()));
            file.close_checked();
            file.commit(FileSync::BeforePublish);
        }
        hash = fingerprint(identity.cert->crt);
        load_pins();
    }

    void load_pins() {
        const auto path = dir / "pins";
        auto bytes = file_size(path, pin_file_limit);
        if (!bytes) return;
        std::ifstream file(path, std::ios::binary);
        std::string marker(pins_magic.size(), '\0');
        read_file(file, marker.data(), marker.size());
        if (marker != pins_magic) throw std::runtime_error("Unknown cluster pin format");
        bytes -= marker.size();
        while (bytes) {
            std::array<Byte, 4> lengths{};
            read_file(file, lengths.data(), lengths.size());
            const auto name_size = static_cast<std::size_t>(decode(lengths.data(), 2));
            const auto cert_size = static_cast<std::size_t>(decode(lengths.data() + 2, 2));
            if (!name_size || name_size > max_name || !cert_size || cert_size > max_der ||
                name_size + cert_size + lengths.size() > bytes || pins.size() == max_peers)
                throw std::runtime_error("Invalid cluster pin size");
            std::string name(name_size, '\0');
            std::string der(cert_size, '\0');
            read_file(file, name.data(), name.size());
            read_file(file, der.data(), der.size());
            if (!label_valid(name, max_name)) throw std::runtime_error("Invalid pinned machine name");
            const Cert cert(der);
            const auto id = fingerprint(cert.crt);
            if (cert.crt.raw.len != der.size() || id == hash || find(id) || pins.count(name))
                throw std::runtime_error("Invalid or duplicate cluster certificate pin");
            pins.emplace(std::move(name), std::make_shared<Pin>(Pin{std::move(der), id, {}}));
            bytes -= name_size + cert_size + lengths.size();
        }
    }

    void save(const Pins& next) const {
        std::string data(pins_magic);
        for (const auto& item : next) {
            std::array<Byte, 4> lengths{};
            encode(lengths.data(), 2, item.first.size());
            encode(lengths.data() + 2, 2, item.second->der.size());
            data.append(reinterpret_cast<const char*>(lengths.data()), lengths.size());
            data += item.first;
            data += item.second->der;
        }
        if (!write_file_atomic(dir / "pins", data.data(), data.size(), {}, FileSync::BeforePublish))
            throw std::runtime_error("Cannot persist cluster certificate pins");
    }

    std::shared_ptr<Pin> find(const Hash& id) const {
        for (const auto& item : pins) if (item.second->hash == id) return item.second;
        return {};
    }

    void check_new(const std::string& name, const Hash& id) const {
        if (id == hash) throw std::runtime_error("Cannot pair this profile with itself");
        if (pins.count(name) || find(id)) throw std::runtime_error("Machine or certificate already pinned; remove it before pairing again");
        if (pins.size() == max_peers) throw std::runtime_error("Cluster pin limit reached");
    }

    void prepare(const std::string& name, const mbedtls_x509_crt& cert) const {
        const auto id = fingerprint(cert);
        const std::lock_guard<std::mutex> guard(mutex);
        check_new(name, id);
        if (!cert.raw.len || cert.raw.len > max_der) throw std::runtime_error("Invalid peer certificate size");
    }

    std::shared_ptr<Pin> pair(const std::string& name, const mbedtls_x509_crt& cert,
                              const std::shared_ptr<Socket>& socket, Clock::time_point expires) {
        auto der = der_of(cert);
        const auto id = fingerprint(cert);
        auto pin = std::make_shared<Pin>(Pin{std::move(der), id, {socket}});
        const std::lock_guard<std::mutex> guard(mutex);
        check_new(name, id);
        auto next = pins;
        next.emplace(name, pin);
        if (Clock::now() >= expires) throw PairingExpired();
        save(next);
        pins.swap(next);
        return pin;
    }

    bool remove(const std::string& name, const std::shared_ptr<Pin>& expected = {}) {
        const std::lock_guard<std::mutex> guard(mutex);
        const auto it = pins.find(name);
        if (it == pins.end() || (expected && it->second != expected)) return false;
        auto next = pins;
        next.erase(name);
        save(next);
        for (const auto& socket : it->second->connections) if (const auto live = socket.lock()) live->shutdown();
        pins.swap(next);
        return true;
    }

    void attach(const std::string& name, const std::shared_ptr<Pin>& pin, const std::shared_ptr<Socket>& socket) {
        const std::lock_guard<std::mutex> guard(mutex);
        const auto it = pins.find(name);
        if (it == pins.end() || it->second != pin) throw std::runtime_error("Cluster peer was removed or renamed");
        auto& live = pin->connections;
        live.erase(std::remove_if(live.begin(), live.end(), [](const auto& old) { return old.expired(); }), live.end());
        live.push_back(socket);
    }
};

Profile::Profile(const fs::path& directory) : impl_(std::make_unique<Impl>(directory)) {}
Profile::~Profile() = default;

std::vector<std::string> Profile::peers() const {
    const std::lock_guard<std::mutex> guard(impl_->mutex);
    std::vector<std::string> result;
    result.reserve(impl_->pins.size());
    for (const auto& item : impl_->pins) result.push_back(item.first);
    return result;
}

bool Profile::remove(const std::string& name) { return impl_->remove(name); }

PairingUnconfirmed::PairingUnconfirmed(const std::string& name)
    : std::runtime_error("Pairing unconfirmed. Reconnect without a code; if refused, remove the machine on both PCs and pair again."),
      peer_name(name) {}

struct Channel::Impl {
    std::shared_ptr<Profile> profile;
    std::unique_ptr<Cert> pin;
    std::unique_ptr<Tls> tls;
    std::string name;
    std::atomic_bool closed{false};
};

Channel::Channel(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
Channel::~Channel() { disconnect(); }
const std::string& Channel::peer_name() const { return impl_->name; }
void Channel::disconnect() noexcept {
    if (!impl_->closed.exchange(true)) impl_->tls->socket->shutdown();
}

void Channel::send(const Message& message, std::chrono::milliseconds timeout) {
    if (!valid_type(static_cast<unsigned>(message.type)) || message.payload.size() > kMaxPayloadBytes)
        throw std::runtime_error("Invalid cluster message type or payload size");
    std::array<Byte, header_size> header{};
    encode(header.data(), 4, message.payload.size());
    encode(header.data() + 4, 2, static_cast<unsigned>(message.type));
    encode(header.data() + 6, 8, message.id);
    const auto deadline = Clock::now() + timeout;
    try {
        impl_->tls->write(header.data(), header.size(), deadline, &impl_->closed);
        impl_->tls->write(message.payload.data(), message.payload.size(), deadline, &impl_->closed);
    } catch (...) { disconnect(); throw; }
}

std::optional<Message> Channel::receive(std::chrono::milliseconds timeout) {
    std::array<Byte, header_size> header{};
    const auto deadline = Clock::now() + timeout;
    try {
        if (!impl_->tls->read(header.data(), header.size(), deadline, &impl_->closed)) return std::nullopt;
        const auto size = decode(header.data(), 4);
        const auto type = decode(header.data() + 4, 2);
        if (size > kMaxPayloadBytes || !valid_type(type)) throw std::runtime_error("Malformed cluster message frame");
        Message message{static_cast<MessageType>(type), decode(header.data() + 6, 8), {}};
        message.payload.resize(static_cast<std::size_t>(size));
        require_read(*impl_->tls, message.payload.data(), message.payload.size(), deadline, &impl_->closed);
        return message;
    } catch (...) { disconnect(); throw; }
}

struct Access {
    static std::unique_ptr<Channel> authenticate(const std::shared_ptr<Profile>& profile, const Settings& settings,
        const std::shared_ptr<Socket>& socket, Clock::time_point deadline, const std::atomic_bool* cancel,
        Enrollment* enrollment, const std::string& expected, const Secret<8>* code) {
        auto channel = std::make_unique<Channel::Impl>();
        channel->profile = profile;
        const auto client = enrollment == nullptr;
        auto& state = *profile->impl_;
        bool pairing = code != nullptr;
        std::shared_ptr<Profile::Impl::Pin> pin;
        std::array<Byte, magic.size() + 1> preface{};
        if (client) {
            if (!pairing) {
                const std::lock_guard<std::mutex> guard(state.mutex);
                const auto it = state.pins.find(expected);
                if (it == state.pins.end()) throw std::runtime_error("No certificate pin for that coordinator; pair first");
                pin = it->second;
            }
            std::copy(magic.begin(), magic.end(), preface.begin());
            preface.back() = pairing ? select_pair : select_pin;
            socket->write_exact(preface.data(), preface.size(), deadline, cancel);
            if (pin) socket->write_exact(state.hash.data(), state.hash.size(), deadline, cancel);
        } else {
            if (!socket->read_exact(preface.data(), preface.size(), deadline, cancel) ||
                !std::equal(magic.begin(), magic.end(), preface.begin())) throw std::runtime_error("Invalid cluster preface");
            pairing = preface.back() == select_pair;
            if (!pairing) {
                if (preface.back() != select_pin) throw std::runtime_error("Unsupported cluster authentication method");
                Hash selector{};
                if (!socket->read_exact(selector.data(), selector.size(), deadline, cancel))
                    throw std::runtime_error("Missing certificate pin selector");
                const std::lock_guard<std::mutex> guard(state.mutex);
                pin = state.find(selector);
                if (!pin) throw std::runtime_error("Unknown cluster certificate pin");
            }
        }
        if (pin) channel->pin = std::make_unique<Cert>(pin->der);
        channel->tls = std::make_unique<Tls>(socket, client, &state.identity, channel->pin.get());
        auto& tls = *channel->tls;
        tls.handshake(deadline, cancel);
        send_settings(tls, settings, deadline, cancel);
        const auto peer = read_settings(tls, deadline, cancel);
        check_version(settings, peer);
        if (peer.name == settings.name) throw std::runtime_error("Cluster machine names must be distinct");
        if (!expected.empty() && peer.name != expected) throw std::runtime_error("Coordinator name does not match");
        channel->name = peer.name;
        if (!pairing) {
            state.attach(peer.name, pin, socket);
            if (client) check_pairing_status(get_byte(tls, deadline, cancel));
            else put_byte(tls, confirmed, deadline, cancel);
        } else if (client) {
            state.prepare(peer.name, tls.peer());
            Pake pake(*code, true);
            pake.output(tls, deadline, cancel, true);
            check_pairing_status(get_byte(tls, deadline, cancel));
            for (int i = 0; i < 2; ++i) pake.input(tls, deadline, cancel);
            pake.output(tls, deadline, cancel);
            pake.input(tls, deadline, cancel);
            pake.finish();
            Binding binding(tls, state.identity, true);
            const auto proof_start = Clock::now();
            binding.send(tls, pake.shared, true, deadline, cancel);
            check_pairing_status(get_byte(tls, deadline, cancel));
            binding.verify(tls, pake.shared, false, deadline, cancel);
            std::array<Byte, 4> lifetime{};
            require_read(tls, lifetime.data(), lifetime.size(), deadline, cancel);
            const auto remaining = decode(lifetime.data(), lifetime.size());
            if (!remaining) throw PairingExpired();
            if (remaining > max_lifetime_ms) throw std::runtime_error("Invalid cluster pairing lifetime");
            // Anchor the remaining lifetime before the coordinator measures it.
            const auto expires = proof_start + std::chrono::milliseconds(static_cast<std::chrono::milliseconds::rep>(remaining));
            const auto added = state.pair(peer.name, tls.peer(), socket, expires);
            const auto rollback = [&] {
                try { state.remove(peer.name, added); }
                catch (const std::runtime_error&) {
                    throw std::runtime_error("Pairing did not commit and the local pin could not be removed; remove the coordinator before pairing again");
                }
            };
            if (Clock::now() >= expires) {
                rollback();
                throw PairingExpired();
            }

            Byte status;
            try {
                put_byte(tls, confirmed, deadline, cancel);
                status = get_byte(tls, deadline, cancel);
            } catch (const std::runtime_error&) {
                throw PairingUnconfirmed(peer.name);
            }
            if (status == no_code || status == rejected) {
                rollback();
                check_pairing_status(status);
            }
            if (status != confirmed) throw PairingUnconfirmed(peer.name);
        } else {
            const Byte length = get_byte(tls, deadline, cancel);
            Enrollment::Attempt attempt(*enrollment);
            if (!enrollment->begin(attempt, Clock::now())) {
                put_byte(tls, no_code, deadline, cancel);
                throw std::runtime_error("Cluster pairing code is unavailable");
            }
            const auto proof_deadline = (std::min)(deadline, attempt.expires);
            try { state.prepare(peer.name, tls.peer()); }
            catch (...) { put_byte(tls, rejected, proof_deadline, cancel); throw; }
            if (!length) throw std::runtime_error("Malformed first J-PAKE step length");
            Pake pake(attempt.code, false);
            pake.input(tls, proof_deadline, cancel, length);
            pake.input(tls, proof_deadline, cancel);
            put_byte(tls, confirmed, proof_deadline, cancel);
            pake.output(tls, proof_deadline, cancel, true);
            pake.input(tls, proof_deadline, cancel);
            pake.output(tls, proof_deadline, cancel);
            pake.finish();
            Binding binding(tls, state.identity, false);
            try { binding.verify(tls, pake.shared, true, proof_deadline, cancel); }
            catch (...) { put_byte(tls, code_mismatch, proof_deadline, cancel); throw; }
            put_byte(tls, confirmed, proof_deadline, cancel);
            binding.send(tls, pake.shared, false, proof_deadline, cancel);
            std::array<Byte, 4> lifetime{};
            const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(attempt.expires - Clock::now());
            encode(lifetime.data(), lifetime.size(), remaining.count() > 0 ? remaining.count() : 0);
            tls.write(lifetime.data(), lifetime.size(), proof_deadline, cancel);

            // An expired attempt can still receive ready and reply with a refusal.
            if (get_byte(tls, deadline, cancel) != confirmed) throw std::runtime_error("Peer did not confirm pairing");
            bool committed = false;
            try {
                committed = enrollment->complete(attempt, Clock::now(), [&] {
                    state.pair(peer.name, tls.peer(), socket, attempt.expires);
                });
            } catch (const PairingExpired&) {
                // The expiry can pass while waiting for the profile lock.
            } catch (...) {
                put_byte(tls, rejected, deadline, cancel);
                throw;
            }
            if (!committed) {
                put_byte(tls, no_code, deadline, cancel);
                throw std::runtime_error("Pairing code expired, was cancelled or has already been used");
            }
            // Publication consumed the code; a lost final status cannot undo it.
            put_byte(tls, confirmed, deadline, cancel);
        }
        return std::unique_ptr<Channel>(new Channel(std::move(channel)));
    }
};

std::unique_ptr<Channel> dial(std::shared_ptr<Profile> profile, const Settings& settings,
    const Endpoint& endpoint, const std::string& peer_name, std::string_view code,
    std::chrono::milliseconds timeout, const std::atomic_bool* cancel) {
    check_settings(settings);
    if (!profile) throw std::runtime_error("Cluster profile is required");
    if (!peer_name.empty() && !label_valid(peer_name, max_name)) throw std::runtime_error("Invalid coordinator name");
    Secret<8> password;
    if (!code.empty()) normalize(code, password);
    else if (peer_name.empty()) throw std::runtime_error("A pinned coordinator name is required");
    const auto deadline = Clock::now() + (std::min)(timeout, std::chrono::duration_cast<std::chrono::milliseconds>(exchange_timeout));
    auto socket = std::make_shared<Socket>(Socket::connect(endpoint, deadline, cancel));
    return Access::authenticate(profile, settings, socket, deadline, cancel, nullptr, peer_name,
                                code.empty() ? nullptr : &password);
}

struct Listener::Impl {
    static constexpr std::size_t max_admitting = 8, max_connections = 32;
    const std::shared_ptr<Profile> profile;
    const Settings settings;
    Socket tcp;
    const Endpoint bound;
    Socket udp;
    Enrollment enrollment;
    std::atomic_bool stopping{false};
    mutable std::mutex mutex;
    std::condition_variable ready;
    std::vector<std::weak_ptr<Socket>> sockets;
    std::deque<std::unique_ptr<Channel>> channels;
    std::vector<std::future<void>> workers;
    std::map<std::pair<std::string, std::string>, std::pair<Announcement, Clock::time_point>> nodes;
    std::exception_ptr error;
    std::thread owner;

    Impl(std::shared_ptr<Profile> p, Settings s, const Endpoint& bind)
        : profile(std::move(p)), settings(std::move(s)), tcp(Socket::listen(bind)), bound(tcp.endpoint()) {
        if (!profile) throw std::runtime_error("Cluster profile is required");
        check_settings(settings);
        if (bound.address.find(':') == std::string::npos) udp = Socket::datagram(bound);
        owner = std::thread([this] { run(); });
    }

    void discover_nodes() {
        if (!udp) return;
        for (int i = 0; i < 16; ++i) {
            Datagram data{};
            Endpoint source;
            const auto count = udp.receive_from(data.data(), data.size(), source);
            if (count == Socket::would_block) break;
            auto node = announcement(data, count, 1, source);
            if (!node) continue;
            auto reply = make_announcement(2, data.data() + 5, {bound, settings.name, settings.protocol});
            try { udp.send_to(reply.data(), discovery_size, source); }
            catch (const std::runtime_error&) { continue; }  // A vanished discovery peer does not stop TCP.
            const auto now = Clock::now();
            const std::lock_guard<std::mutex> guard(mutex);
            for (auto it = nodes.begin(); it != nodes.end();) {
                if (it->second.second <= now) it = nodes.erase(it);
                else ++it;
            }
            auto key = std::make_pair(node->endpoint.address, node->name);
            if (nodes.size() < max_peers || nodes.count(key))
                nodes.insert_or_assign(std::move(key), std::make_pair(std::move(*node), now + std::chrono::seconds(30)));
        }
    }

    void run() {
        try {
            while (!stopping.load()) {
                enrollment.expire(Clock::now());
                discover_nodes();
                workers.erase(std::remove_if(workers.begin(), workers.end(), [](auto& worker) {
                    return worker.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
                }), workers.end());
                auto next = tcp.accept(Clock::now() + std::chrono::milliseconds(20), &stopping);
                if (!next || workers.size() == max_admitting) continue;
                auto socket = std::make_shared<Socket>(std::move(next));
                {
                    const std::lock_guard<std::mutex> guard(mutex);
                    if (stopping.load()) break;
                    sockets.erase(std::remove_if(sockets.begin(), sockets.end(), [](const auto& old) { return old.expired(); }), sockets.end());
                    if (sockets.size() == max_connections) continue;
                    sockets.push_back(socket);
                }
                workers.push_back(std::async(std::launch::async, [this, socket = std::move(socket)] {
                    try {
                        auto channel = Access::authenticate(profile, settings, socket, Clock::now() + exchange_timeout,
                                                            &stopping, &enrollment, {}, nullptr);
                        const std::lock_guard<std::mutex> guard(mutex);
                        if (!stopping.load()) {
                            channels.push_back(std::move(channel));
                            ready.notify_one();
                        }
                    } catch (const std::runtime_error&) { socket->shutdown(); }
                }));
            }
        } catch (...) {
            const std::lock_guard<std::mutex> guard(mutex);
            if (!stopping.load()) error = std::current_exception();
            ready.notify_all();
        }
        workers.clear(); // async future destruction joins the outstanding admissions
    }
};

Listener::Listener(std::shared_ptr<Profile> profile, Settings settings, Endpoint bind)
    : impl_(std::make_unique<Impl>(std::move(profile), std::move(settings), bind)) {}
Listener::~Listener() { stop(); }
Endpoint Listener::endpoint() const { return impl_->bound; }
std::string Listener::issue_code() {
    const std::lock_guard<std::mutex> guard(impl_->mutex);
    if (impl_->stopping.load() || impl_->error) throw std::runtime_error("Cluster listener is not running");
    return impl_->enrollment.issue(Clock::now());
}
void Listener::cancel_code() { impl_->enrollment.cancel(); }

std::unique_ptr<Channel> Listener::accept(std::chrono::milliseconds timeout) {
    std::unique_lock<std::mutex> lock(impl_->mutex);
    impl_->ready.wait_for(lock, timeout, [&] { return !impl_->channels.empty() || impl_->stopping.load() || impl_->error; });
    if (impl_->error) std::rethrow_exception(impl_->error);
    if (impl_->channels.empty()) return {};
    auto result = std::move(impl_->channels.front());
    impl_->channels.pop_front();
    return result;
}

std::vector<Announcement> Listener::discovered_nodes() const {
    const auto now = Clock::now();
    const std::lock_guard<std::mutex> guard(impl_->mutex);
    std::vector<Announcement> result;
    for (const auto& item : impl_->nodes) if (item.second.second > now) result.push_back(item.second.first);
    return result;
}

void Listener::stop() {
    {
        const std::lock_guard<std::mutex> guard(impl_->mutex);
        if (impl_->stopping.exchange(true)) return;
        for (const auto& ref : impl_->sockets) if (const auto socket = ref.lock()) socket->shutdown();
        impl_->channels.clear();
        impl_->nodes.clear();
        impl_->ready.notify_all();
    }
    impl_->enrollment.cancel();
    impl_->owner.join();
    impl_->tcp = {};
    impl_->udp = {};
}

std::vector<Announcement> discover(const std::string& node_name, std::chrono::milliseconds timeout, const Endpoint& target) {
    if (!label_valid(node_name, max_name) || !target.port) throw std::runtime_error("Invalid LAN discovery name or port");
    auto socket = Socket::datagram({"", 0}, true);
    std::array<Byte, 8> nonce{};
    random_bytes(nonce.data(), nonce.size());
    const auto query = make_announcement(1, nonce.data(), {{"", 0}, node_name, kProtocolVersion});
    const auto deadline = Clock::now() + timeout;
    socket.send_to(query.data(), discovery_size, target);
    std::vector<Announcement> result;
    while (Clock::now() < deadline && result.size() < max_peers && socket.wait(false, deadline)) {
        Datagram data{};
        Endpoint from;
        const auto n = socket.receive_from(data.data(), data.size(), from);
        if (from.port != target.port || !std::equal(nonce.begin(), nonce.end(), data.begin() + 5)) continue;
        auto reply = announcement(data, n, 2, std::move(from));
        if (reply && std::none_of(result.begin(), result.end(), [&](const auto& old) {
            return old.endpoint.address == reply->endpoint.address && old.endpoint.port == reply->endpoint.port;
        })) result.push_back(std::move(*reply));
    }
    return result;
}

std::string random_token() {
    Secret<32> token;
    random_bytes(token.bytes.data(), token.bytes.size());
    return hex(token.bytes.data(), token.bytes.size());
}
}  // namespace spirula::cluster::net
