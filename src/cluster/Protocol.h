#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace spirula::cluster {

inline constexpr std::uint16_t kProtocolVersion = 2;
inline constexpr std::uint16_t kDefaultPort = 47821;
inline constexpr std::size_t kChunkBytes = 4u * 1024 * 1024;
inline constexpr std::size_t kMaxPayloadBytes = kChunkBytes + 4096;

enum class MessageType : std::uint16_t {
    Hello = 1, Welcome, Error, Heartbeat, Inventory, Limits,
    Offer, Accepted, Refused, Progress, Stop, Stopped, Failed, Completed,
    Fetch, Chunk, Publish, Published, Forget
};

// A request and its reply share an id. Bulk tables travel as content, not in a frame.
struct Message {
    MessageType type;
    std::uint64_t id = 0;
    std::string payload;
};

struct Endpoint {
    std::string address;
    std::uint16_t port = kDefaultPort;
};

struct Announcement {
    Endpoint endpoint;
    std::string name;
    std::uint16_t protocol = kProtocolVersion;
};

}  // namespace spirula::cluster
