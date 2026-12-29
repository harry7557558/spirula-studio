#pragma once

#include "cluster/Protocol.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace spirula::cluster::net {

// 32 bytes from the library CSPRNG, encoded as 64 lowercase hexadecimal characters.
std::string random_token();

struct Settings {
    std::string name;
    std::string revision;
    std::uint16_t protocol = kProtocolVersion;
};

class Profile {
public:
    explicit Profile(const std::filesystem::path& directory);
    ~Profile();
    Profile(const Profile&) = delete;
    Profile& operator=(const Profile&) = delete;
    std::vector<std::string> peers() const;
    bool remove(const std::string& name);
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    friend struct Access;
};

class Channel {
public:
    ~Channel();
    Channel(const Channel&) = delete;
    Channel& operator=(const Channel&) = delete;
    const std::string& peer_name() const;
    // One owner serializes send/receive; disconnect can be called by another thread.
    // Idle receive returns nullopt. A truncated frame or other I/O failure closes the channel.
    void send(const Message& message, std::chrono::milliseconds timeout = std::chrono::seconds(10));
    std::optional<Message> receive(std::chrono::milliseconds timeout);
    void disconnect() noexcept;
private:
    struct Impl;
    explicit Channel(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
    friend struct Access;
};

class Listener {
public:
    Listener(std::shared_ptr<Profile> profile, Settings settings, Endpoint bind = {"", kDefaultPort});
    ~Listener();
    Listener(const Listener&) = delete;
    Listener& operator=(const Listener&) = delete;
    Endpoint endpoint() const;
    std::string issue_code();
    void cancel_code();
    std::unique_ptr<Channel> accept(std::chrono::milliseconds timeout);
    std::vector<Announcement> discovered_nodes() const;
    void stop();
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

class PairingUnconfirmed : public std::runtime_error {
public:
    explicit PairingUnconfirmed(const std::string& name);
    const std::string peer_name;
};

// An empty code is pinned-only. During pairing an empty peer name accepts the
// authenticated name returned by the coordinator. Addresses are numeric LAN/loopback IPs.
std::unique_ptr<Channel> dial(std::shared_ptr<Profile> profile, const Settings& settings,
    const Endpoint& endpoint, const std::string& peer_name, std::string_view code = {},
    std::chrono::milliseconds timeout = std::chrono::seconds(10), const std::atomic_bool* cancel = nullptr);

// Discovery is advisory, IPv4 local-segment only. Always use dial to authenticate.
std::vector<Announcement> discover(const std::string& node_name,
    std::chrono::milliseconds timeout = std::chrono::milliseconds(750),
    const Endpoint& target = {"255.255.255.255", kDefaultPort});

}  // namespace spirula::cluster::net
