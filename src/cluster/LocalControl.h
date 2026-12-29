#pragma once

#include "cluster/Controller.h"

#include <chrono>
#include <functional>

namespace spirula::cluster {

std::string encode_control(const Request& request);
Request decode_control(std::string_view record);

struct LocalAddress {
    std::uint16_t port;
    std::string secret;
};

// Loopback only. Each service has a fresh key; no request body is sent before mutual authentication.
class LocalServer {
public:
    using Handler = std::function<std::string(std::string_view)>;
    explicit LocalServer(Handler handler);
    ~LocalServer();
    LocalServer(const LocalServer&) = delete;
    LocalServer& operator=(const LocalServer&) = delete;
    const LocalAddress& address() const;
    void publish(const std::filesystem::path& profile) const;
    static LocalAddress locate(const std::filesystem::path& profile);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

std::string local_call(const LocalAddress& address, std::string_view request,
                       std::chrono::milliseconds timeout = std::chrono::seconds(30));

class LocalControl {
public:
    LocalControl(const std::filesystem::path& profile, std::function<Reply(const Request&)> execute);
    ~LocalControl();
    LocalControl(const LocalControl&) = delete;
    LocalControl& operator=(const LocalControl&) = delete;

    // nullopt means no owner. A rejected or interrupted command is never silently reissued.
    static std::optional<Reply> forward(const std::filesystem::path& profile, const Request& request);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace spirula::cluster
