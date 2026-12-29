#include "cluster/net/Wire.h"

#include <cstdio>
#include <future>
#include <stdexcept>
#include <thread>

namespace {
using namespace std::chrono_literals;
using namespace spirula::cluster;
using namespace spirula::cluster::net;
using namespace spirula::cluster::net::detail;
namespace fs = std::filesystem;

const Settings host_settings{"coordinator", "synthetic-revision"};
const char* stage = "create synthetic fixture";

void check(bool condition, const char* what) {
    if (!condition) throw std::runtime_error(what);
}

template <typename Operation>
void refuses(Operation operation, std::string_view contains = {}) {
    try { operation(); }
    catch (const std::runtime_error& e) {
        if (!contains.empty() && std::string_view(e.what()).find(contains) == std::string_view::npos) throw;
        return;
    }
    throw std::runtime_error("Unexpected cluster operation success");
}

struct Temp {
    fs::path path = fs::temp_directory_path() / ("spirula-net-test-" + random_token());
    ~Temp() { std::error_code ignored; fs::remove_all(path, ignored); }
    std::shared_ptr<Profile> profile(const char* name) const { return std::make_shared<Profile>(path / name); }
};

struct RawPeer {
    Identity identity;
    Settings settings;
    explicit RawPeer(const char* name) : settings{name, host_settings.revision} {
        Secret<32> generated;
        identity.generate(generated);
    }

    std::unique_ptr<Tls> open(const Endpoint& target, Clock::time_point deadline, const Cert* pin = nullptr,
                              const Identity* present = nullptr, bool use_own = true) {
        auto socket = std::make_shared<Socket>(Socket::connect(target, deadline));
        std::array<Byte, 5> preface{magic[0], magic[1], magic[2], magic[3], pin ? select_pin : select_pair};
        socket->write_exact(preface.data(), preface.size(), deadline);
        if (pin) {
            const auto selector = fingerprint(identity.cert->crt);
            socket->write_exact(selector.data(), selector.size(), deadline);
        }
        auto tls = std::make_unique<Tls>(std::move(socket), true, use_own ? &identity : present, pin);
        tls->handshake(deadline);
        return tls;
    }

    std::unique_ptr<Tls> begin(const Endpoint& target, Clock::time_point deadline, const Cert* pin = nullptr) {
        auto tls = open(target, deadline, pin);
        send_settings(*tls, settings, deadline, nullptr);
        check_version(settings, read_settings(*tls, deadline, nullptr));
        return tls;
    }
};

Byte get(Tls& tls, Clock::time_point deadline) {
    Byte value = 0;
    require_read(tls, &value, 1, deadline);
    return value;
}
void put(Tls& tls, Byte value, Clock::time_point deadline) { tls.write(&value, 1, deadline); }

void expect_closed(Tls& tls, Clock::time_point deadline) {
    refuses([&] {
        Byte unexpected = 0;
        tls.read(&unexpected, 1, deadline);
    });
}

std::unique_ptr<Pake> begin_proof(Tls& tls, std::string_view code, Clock::time_point deadline) {
    Secret<8> normalized;
    normalize(code, normalized);
    auto pake = std::make_unique<Pake>(normalized, true);
    pake->output(tls, deadline, nullptr, true);
    check(get(tls, deadline) == confirmed, "Coordinator refused J-PAKE round one");
    for (int i = 0; i < 2; ++i) pake->input(tls, deadline, nullptr);
    pake->output(tls, deadline, nullptr);
    pake->input(tls, deadline, nullptr);
    pake->finish();
    return pake;
}

std::string alternate_code(std::string code) {
    code[0] = code[0] == '0' ? '2' : '0';
    return code;
}

void expiry() {
    Enrollment enrollment;
    const auto start = Clock::now();
    const auto code = enrollment.issue(start);
    check(code.size() == 9 && code[4] == '-', "Display code format");
    Enrollment::Attempt old(enrollment);
    check(enrollment.begin(old, start + 10min - 1ms), "Code expired before ten minutes");
    Enrollment::Attempt late(enrollment);
    check(!enrollment.begin(late, start + 10min), "Expired code admitted round one");
    check(!enrollment.complete(old, start + 10min, [] { throw std::runtime_error("Expired code published a pin"); }),
          "An in-flight code completed after it expired");
    enrollment.issue(start + 10min);
    check(!enrollment.complete(old, start + 10min, [] { throw std::runtime_error("Replaced code published a pin"); }),
          "An attempt survived rotating a code");
}

void send_message(Channel& tx, Channel& rx, const Message& expected) {
    auto write = std::async(std::launch::async, [&] { tx.send(expected, 3s); });
    const auto received = rx.receive(3s);
    write.get();
    check(received && received->type == expected.type && received->id == expected.id &&
          received->payload == expected.payload, "Cluster frame did not round-trip");
}

void discovery_and_reconnect(const Temp& temp) {
    const Settings node{"node-one", host_settings.revision};
    auto host = temp.profile("host-persist");
    auto worker = temp.profile("node-persist");
    {
        Listener listener(host, host_settings, {"127.0.0.1", 0});
        const auto address = listener.endpoint();
        check(address.address == "127.0.0.1" && address.port != 0, "Loopback ephemeral binding failed");
        check(!Socket::allows({"8.8.8.8", address.port}) && !Socket::allows({"224.0.0.1", address.port}),
              "External or multicast address admitted");
        const auto found = discover(node.name, 250ms, address);
        check(found.size() == 1 && found[0].endpoint.address == address.address && found[0].endpoint.port == address.port &&
              found[0].protocol == kProtocolVersion && found[0].name == host_settings.name, "Discovery reply missing or incorrect");
        const auto seen = listener.discovered_nodes();
        check(seen.size() == 1 && seen[0].name == node.name && seen[0].endpoint.address == address.address &&
              seen[0].endpoint.port == 0, "Coordinator did not discover the dialing-only node");
        stage = "reject unpaired, incompatible and wrongly named peers";
        const auto code = listener.issue_code();
        refuses([&] { dial(worker, node, address, host_settings.name); }, "pair first");
        refuses([&] { dial(worker, {node.name, node.revision, kProtocolVersion + 1}, address, host_settings.name, code); },
                "protocol version mismatch");
        refuses([&] { dial(worker, {node.name, "different-revision"}, address, host_settings.name, code); }, "revision mismatch");
        refuses([&] { dial(worker, node, address, "different-name", code); }, "name does not match");
        refuses([&] { dial(worker, host_settings, address, {}, code); });
        check(host->peers().empty() && worker->peers().empty(), "Refused hello persisted pins");
        auto normalized = code;
        for (auto& c : normalized) {
            if (c == '0') c = 'o';
            else if (c == '1') c = 'l';
            else c = spirula::ascii_lower(c);
        }
        stage = "pair with Crockford normalization";
        auto client = dial(worker, node, address, {}, normalized);
        auto server = listener.accept(2s);
        check(server && server->peer_name() == node.name && client->peer_name() == host_settings.name,
              "Paired channel names were not preserved");
        check(!server->receive(15ms), "Idle receive did not time out");
        stage = "exchange Windows/POSIX path and empty frames";
        send_message(*client, *server, {MessageType::Fetch, 0xfedcba9876543210ULL, "C:\\test\\images\\frame.raw"});
        send_message(*server, *client, {MessageType::Publish, 0x0102030405060708ULL, u8"/images/é/frame.raw"});
        send_message(*server, *client, {MessageType::Heartbeat, 0, {}});
        stage = "exchange maximum payload and reject oversized or unknown outgoing types";
        send_message(*server, *client, {MessageType::Chunk, 9, std::string(kMaxPayloadBytes, '\xa5')});
        refuses([&] { client->send({MessageType::Chunk, 1, std::string(kMaxPayloadBytes + 1, 'x')}); }, "payload size");
        refuses([&] { client->send({static_cast<MessageType>(65535), 1, {}}); }, "message type");
        stage = "reject a reused code with an explicit refusal";
        const auto other = temp.profile("unused-node");
        refuses([&] { dial(other, {"node-two", node.revision}, address, host_settings.name, code); }, "expired");
        check(other->peers().empty(), "Reused code added a pin");
        listener.stop();
        refuses([&] { server->receive(500ms); });
    }
    stage = "reload identities and mutually pinned reconnect";
    host.reset();
    worker.reset();
    host = temp.profile("host-persist");
    worker = temp.profile("node-persist");
    check(host->peers() == std::vector<std::string>{node.name} &&
          worker->peers() == std::vector<std::string>{host_settings.name}, "Pins did not survive profile reopen");
    Listener listener(host, host_settings, {"127.0.0.1", 0});
    const auto address = listener.endpoint();
    auto client = dial(worker, node, address, host_settings.name);
    auto server = listener.accept(2s);
    check(static_cast<bool>(server), "Persisted identities did not reconnect");
    send_message(*client, *server, {MessageType::Limits, 17, "limits"});
    refuses([&] { dial(worker, {node.name, "new-revision"}, address, host_settings.name); }, "revision mismatch");
    stage = "remove persisted pin and drop live connection";
    check(host->remove(node.name) && !host->remove(node.name), "Pin removal did not update the profile");
    refuses([&] { client->receive(500ms); });
    refuses([&] { dial(worker, node, address, host_settings.name); });
    check(!listener.accept(25ms), "Revoked node reconnected");
    listener.stop();
    host.reset();
    check(temp.profile("host-persist")->peers().empty(), "Removed pin survived profile reopen");
}

void failures_and_stall(const Temp& temp) {
    const auto host = temp.profile("host-failures");
    const auto worker = temp.profile("wrong-node");
    const Settings settings{"wrong-node", host_settings.revision};
    Listener listener(host, host_settings, {"127.0.0.1", 0});
    const auto address = listener.endpoint();
    stage = "reject wrong codes and cancel after five failures";
    const auto wrong_test = listener.issue_code();
    for (int i = 0; i < 5; ++i)
        refuses([&] { dial(worker, settings, address, host_settings.name, alternate_code(wrong_test)); }, "did not match");
    refuses([&] { dial(worker, settings, address, host_settings.name, wrong_test); }, "too many attempts");
    check(host->peers().empty() && worker->peers().empty(), "Failed code added pins");
    stage = "reject manually cancelled code";
    const auto cancelled = listener.issue_code();
    listener.cancel_code();
    refuses([&] { dial(worker, settings, address, host_settings.name, cancelled); }, "cancelled");
    stage = "count malformed and truncated attempts";
    const auto attempts = listener.issue_code();
    RawPeer raw("malformed-node");
    {
        const auto deadline = Clock::now() + 2s;
        auto peer = raw.begin(address, deadline);
        put(*peer, 0, deadline);
        expect_closed(*peer, deadline);
    }
    {
        const auto deadline = Clock::now() + 2s;
        auto peer = raw.begin(address, deadline);
        const auto partial = begin_proof(*peer, attempts, deadline);
        put(*peer, 4, deadline); // Truncate the 32-byte authenticated confirmation.
        peer->socket->shutdown();
    }
    stage = "reject proof bound to another real TLS handshake";
    // An independent real TLS connection has a different exporter. No traffic
    // is forwarded: verify the coordinator refuses that other channel's proof.
    {
        const auto deadline = Clock::now() + 4s;
        auto peer = raw.begin(address, deadline);
        auto other_channel = raw.begin(address, deadline);
        auto pake = begin_proof(*peer, attempts, deadline);
        Binding other_binding(*other_channel, raw.identity, true);
        other_binding.send(*peer, pake->shared, true, deadline, nullptr);
        check(get(*peer, deadline) == 1, "A proof bound to a different TLS handshake was accepted");
        check(host->peers().empty(), "Cross-channel proof persisted a pin");
    }
    stage = "count abandoned attempt and reject exhausted code";
    refuses([&] { dial(worker, settings, address, host_settings.name, alternate_code(attempts)); }, "did not match");
    {
        auto peer = raw.begin(address, Clock::now() + 2s);
        const auto abandoned = begin_proof(*peer, attempts, Clock::now() + 2s);
        // Round one is known to have been counted; stop supplying confirmation.
        expect_closed(*peer, Clock::now() + 12s);
    }
    refuses([&] { dial(worker, settings, address, host_settings.name, attempts); }, "too many attempts");
    check(host->peers().empty() && worker->peers().empty(), "Malformed, truncated or abandoned exchanges added pins");

    stage = "concurrent reuse, independent stalled channel and cancellation";
    const auto fresh = listener.issue_code();
    auto stalled = Socket::connect(address, Clock::now() + 2s); // no TLS or preface
    const Settings other{"other-node", host_settings.revision};
    const auto worker2 = temp.profile("other-node");
    std::promise<void> start;
    auto ready = start.get_future().share();
    auto join = [&](auto profile, const Settings& name) {
        ready.wait();
        try { return dial(std::move(profile), name, address, host_settings.name, fresh, 4s); }
        catch (const std::runtime_error&) { return std::unique_ptr<Channel>{}; }
    };
    auto first = std::async(std::launch::async, join, worker, settings);
    auto second = std::async(std::launch::async, join, worker2, other);
    start.set_value();
    auto a = first.get();
    auto b = second.get();
    check(static_cast<bool>(a) != static_cast<bool>(b) && host->peers().size() == 1,
          "Simultaneous attempts did not use the code exactly once");
    auto server = listener.accept(2s);
    check(server && !listener.accept(25ms), "A stalled socket blocked admission or a second node was admitted");
    auto& first_client = *(a ? a : b);
    auto read = std::async(std::launch::async, [&] { refuses([&] { first_client.receive(7s); }); });
    auto second_client = dial(a ? worker2 : worker, a ? other : settings, address, host_settings.name, listener.issue_code());
    auto second_server = listener.accept(2s);
    check(static_cast<bool>(second_server), "Independent authenticated channel was not admitted");
    send_message(*second_client, *second_server, {MessageType::Heartbeat, 44, "after stall"});
    check(read.wait_for(25ms) == std::future_status::timeout, "Independent channel did not remain idle");
    std::atomic_bool cancelled_dial{true};
    refuses([&] { dial(worker, settings, address, host_settings.name, listener.issue_code(), 2s, &cancelled_dial); }, "cancelled");
    first_client.disconnect();
    read.get();
}

void enrollment_save_failures(const Temp& temp) {
    const Settings node{"transaction-node", host_settings.revision};
    const auto host = temp.profile("transaction-host");
    const auto worker = temp.profile("transaction-node");
    Listener listener(host, host_settings, {"127.0.0.1", 0});
    const auto address = listener.endpoint();
    const auto code = listener.issue_code();
    const auto join = [&] { return dial(worker, node, address, {}, code, 4s); };
    const auto check_empty = [&] {
        check(host->peers().empty() && worker->peers().empty(), "Failed publication left a live pin");
        check(temp.profile("transaction-host")->peers().empty() && temp.profile("transaction-node")->peers().empty(),
              "Failed publication left a durable pin");
    };

    stage = "worker cannot publish its pin";
    const auto worker_pins = temp.path / "transaction-node" / "security" / "pins";
    fs::create_directory(worker_pins);
    refuses([&] { join(); }, "Cannot persist cluster certificate pins");
    fs::remove(worker_pins);
    check_empty();

    stage = "coordinator cannot publish its pin";
    const auto host_pins = temp.path / "transaction-host" / "security" / "pins";
    fs::create_directory(host_pins);
    refuses([&] { join(); }, "Pairing was refused");
    fs::remove(host_pins);
    check_empty();

    stage = "same enrollment code still works after both storage failures";
    const auto client = join();
    const auto server = listener.accept(1s);
    check(server && server->peer_name() == node.name && client->peer_name() == host_settings.name,
          "Pin publication failure consumed the code");
}

void worker_enrollment_outcomes(const Temp& temp) {
    enum class Outcome { expired, zero, too_long, refused, rollback_failed, eof, timeout, cancelled, unknown };
    const Settings node{"outcome-node", host_settings.revision};
    const std::string_view code = "1234-5678";
    const auto coordinator = Socket::listen({"127.0.0.1", 0});
    const auto address = coordinator.endpoint();
    const RawPeer raw(host_settings.name.c_str());
    const auto exercise = [&](const char* label, Outcome outcome, std::string_view error) {
        stage = label;
        auto worker = temp.profile(label);
        const auto pins = temp.path / label / "security" / "pins";
        auto backup = pins;
        backup += ".backup";
        const bool before_ready = outcome == Outcome::expired || outcome == Outcome::zero || outcome == Outcome::too_long;
        const bool unconfirmed = outcome == Outcome::eof || outcome == Outcome::timeout ||
                                 outcome == Outcome::cancelled || outcome == Outcome::unknown;
        std::atomic_bool cancel{false};
        auto serve = std::async(std::launch::async, [&] {
            const auto deadline = Clock::now() + 5s;
            auto socket = std::make_shared<Socket>(coordinator.accept(deadline));
            check(static_cast<bool>(*socket), "Worker did not connect to pairing fixture");
            std::array<Byte, magic.size() + 1> preface{};
            check(socket->read_exact(preface.data(), preface.size(), deadline) && preface.back() == select_pair,
                  "Worker did not request pairing");
            Tls tls(socket, false, &raw.identity, nullptr);
            tls.handshake(deadline);
            send_settings(tls, raw.settings, deadline, nullptr);
            check_version(raw.settings, read_settings(tls, deadline, nullptr));

            Secret<8> normalized;
            normalize(code, normalized);
            Pake pake(normalized, false);
            const auto length = get(tls, deadline);
            check(length != 0, "Worker did not send J-PAKE round one");
            pake.input(tls, deadline, nullptr, length);
            pake.input(tls, deadline, nullptr);
            put(tls, confirmed, deadline);
            pake.output(tls, deadline, nullptr, true);
            pake.input(tls, deadline, nullptr);
            pake.output(tls, deadline, nullptr);
            pake.finish();
            Binding binding(tls, raw.identity, false);
            binding.verify(tls, pake.shared, true, deadline, nullptr);
            put(tls, confirmed, deadline);
            binding.send(tls, pake.shared, false, deadline, nullptr);
            if (outcome == Outcome::expired) std::this_thread::sleep_for(5ms);
            const auto lifetime_ms = outcome == Outcome::expired ? 1u : outcome == Outcome::zero ? 0u :
                                     outcome == Outcome::too_long ? 600001u : 600000u;
            std::array<Byte, 4> lifetime{};
            encode(lifetime.data(), lifetime.size(), lifetime_ms);
            tls.write(lifetime.data(), lifetime.size(), deadline);

            if (before_ready) {
                expect_closed(tls, deadline);
                return;
            }
            check(get(tls, deadline) == confirmed, "Worker did not send ready");
            check(temp.profile(label)->peers() == std::vector<std::string>{host_settings.name},
                  "Worker sent ready before publishing its pin");
            if (outcome == Outcome::rollback_failed) {
                fs::rename(pins, backup);
                fs::create_directory(pins);
            }
            if (outcome == Outcome::refused || outcome == Outcome::rollback_failed) put(tls, 2, deadline);
            if (outcome == Outcome::unknown) put(tls, 0xff, deadline);
            if (outcome == Outcome::cancelled) cancel.store(true);
            if (outcome == Outcome::timeout || outcome == Outcome::cancelled) expect_closed(tls, deadline);
        });

        bool failed = false;
        try {
            dial(worker, node, address, {}, code, outcome == Outcome::timeout ? 2s : 4s, &cancel);
        } catch (const PairingUnconfirmed& failure) {
            check(unconfirmed && failure.peer_name == host_settings.name &&
                  std::string_view(failure.what()).find("Reconnect without a code") != std::string_view::npos,
                  "Unexpected or non-actionable unconfirmed outcome");
            failed = true;
        } catch (const std::runtime_error& failure) {
            check(!unconfirmed && std::string_view(failure.what()).find(error) != std::string_view::npos,
                  "Worker reported the wrong pairing failure");
            failed = true;
        }
        serve.get();
        check(failed, "Worker admitted a channel without a commit confirmation");
        const auto expected = unconfirmed || outcome == Outcome::rollback_failed
            ? std::vector<std::string>{host_settings.name} : std::vector<std::string>{};
        check(worker->peers() == expected, "Worker kept or removed the wrong live pin");
        if (outcome == Outcome::rollback_failed) {
            fs::remove(pins);
            fs::rename(backup, pins);
        }
        worker.reset();
        check(temp.profile(label)->peers() == expected, "Wrong worker pin state after reopening");
    };

    exercise("short lifetime arrives too late", Outcome::expired, "expired");
    exercise("zero lifetime", Outcome::zero, "expired");
    exercise("lifetime beyond ten minutes", Outcome::too_long, "Invalid cluster pairing lifetime");
    exercise("explicit no code after ready", Outcome::refused, "expired");
    exercise("refusal with failed local rollback", Outcome::rollback_failed, "local pin could not be removed");
    exercise("final status EOF", Outcome::eof, {});
    exercise("final status timeout", Outcome::timeout, {});
    exercise("final status cancelled", Outcome::cancelled, {});
    exercise("unknown final status", Outcome::unknown, {});
}

void pinned_rejection_and_framing(const Temp& temp) {
    const auto host = temp.profile("host-frame");
    Listener listener(host, host_settings, {"127.0.0.1", 0});
    const auto address = listener.endpoint();
    RawPeer raw("frame-node");
    const auto deadline = Clock::now() + 5s;
    stage = "pair certificate fixture for pinned wire tests";
    const auto open_until_ready = [&](std::string_view code) {
        auto pair = raw.begin(address, deadline);
        const auto pake = begin_proof(*pair, code, deadline);
        Binding binding(*pair, raw.identity, true);
        binding.send(*pair, pake->shared, true, deadline, nullptr);
        check(get(*pair, deadline) == confirmed, "Valid node proof refused");
        binding.verify(*pair, pake->shared, false, deadline, nullptr);
        std::array<Byte, 4> lifetime{};
        require_read(*pair, lifetime.data(), lifetime.size(), deadline);
        const auto remaining = decode(lifetime.data(), lifetime.size());
        check(remaining > 0 && remaining <= 600000, "Coordinator sent an invalid remaining lifetime");
        return pair;
    };
    {
        auto pair = open_until_ready(listener.issue_code());
        listener.cancel_code();
        put(*pair, confirmed, deadline);
        check(get(*pair, deadline) == 2 && host->peers().empty(), "Cancelled enrollment committed after ready");
    }

    stage = "final status lost after ready does not revoke committed enrollment";
    const auto code = listener.issue_code();
    auto pair = open_until_ready(code);
    const Cert host_pin(der_of(pair->peer()));
    put(*pair, confirmed, deadline);
    pair->socket->shutdown();
    pair.reset(); // Drop the final status without reading it.
    listener.accept(1s); // The committed connection need not have been admitted.
    check(temp.profile("host-frame")->peers() == std::vector<std::string>{raw.settings.name},
          "Lost final status undid a committed coordinator pin");
    refuses([&] { dial(temp.profile("used-code"), {"used-code", host_settings.revision}, address, {}, code); }, "expired");
    {
        const auto reconnect_deadline = Clock::now() + 2s;
        auto wire = raw.begin(address, reconnect_deadline, &host_pin);
        check(get(*wire, reconnect_deadline) == confirmed && listener.accept(1s),
              "Committed node could not reconnect without the code");
    }

    stage = "reject changed, missing and unpaired leaves and unsupported mode";
    RawPeer wrong_leaf("changed-certificate");
    refuses([&] {
        auto wrong = raw.open(address, deadline, &host_pin, &wrong_leaf.identity, false);
        get(*wrong, deadline);
    });
    refuses([&] {
        auto absent = raw.open(address, deadline, &host_pin, nullptr, false);
        get(*absent, deadline);
    });
    refuses([&] { auto unpaired = wrong_leaf.open(address, deadline, &host_pin); });
    {
        auto weaker = Socket::connect(address, deadline);
        const std::array<Byte, 5> unsupported{magic[0], magic[1], magic[2], magic[3], 3};
        weaker.write_exact(unsupported.data(), unsupported.size(), deadline);
        Byte response = 0;
        refuses([&] { weaker.read_exact(&response, 1, deadline); });
    }
    check(!listener.accept(20ms), "Changed, missing or unpaired node leaf was admitted");

    const Cert wrong_host_pin(der_of(wrong_leaf.identity.cert->crt));
    refuses([&] { auto wrong = raw.open(address, deadline, &wrong_host_pin); }, "certificate verification");

    stage = "reject malformed or truncated frame over pinned TLS";
    for (int kind = 0; kind < 3; ++kind) {
        const auto frame_deadline = Clock::now() + 2s;
        auto wire = raw.begin(address, frame_deadline, &host_pin);
        check(get(*wire, frame_deadline) == confirmed, "Pinned node could not reconnect for frame test");
        auto server = listener.accept(1s);
        check(static_cast<bool>(server), "Pinned raw peer was not admitted");
        std::array<Byte, header_size> header{};
        encode(header.data(), 4, kind == 0 ? kMaxPayloadBytes + 1 : 4);
        encode(header.data() + 4, 2, kind == 1 ? 65535u : static_cast<unsigned>(MessageType::Fetch));
        wire->write(header.data(), header.size(), frame_deadline);
        if (kind == 2) { put(*wire, 'A', frame_deadline); wire->socket->shutdown(); }
        refuses([&] { server->receive(1s); }, kind == 2 ? "" : "Malformed cluster message frame");
    }
}
}  // namespace

int main() {
    try {
        const Temp temp;
        stage = "ten-minute expiration and rotation";
        expiry();
        stage = "UDP query/reply and discovered node";
        discovery_and_reconnect(temp);
        failures_and_stall(temp);
        enrollment_save_failures(temp);
        worker_enrollment_outcomes(temp);
        pinned_rejection_and_framing(temp);
        std::puts("PASS cluster LAN pairing, pinning, discovery and framing");
        return 0;
    } catch (const std::exception& failure) {
        std::fprintf(stderr, "cluster_net_transport_test [%s]: %s\n", stage, failure.what());
        return 1;
    }
}
