#pragma once

// ROS bag containers: a ROS 1 .bag (v2.0; chunks uncompressed, bz2 or lz4),
// an MCAP file (zstd, lz4 or plain chunks, with or without a summary), and a
// rosbag2 recording -- its folder or metadata.yaml, or one .db3 / .mcap --
// split files read in order, messages compressed one by one undone.
//
// open() reads only the index, summary or topic table; read() then walks
// messages in storage order. Message bytes are as serialized (RosMessages.h
// decodes them). docs/notes/rosbag.md describes the formats and the samples.

#include "core/MappedFile.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <list>
#include <memory>
#include <string>
#include <vector>

namespace spirula::rosbag {

enum class Format { Ros1, Mcap, Sqlite };
enum class Serialization { Ros1, Cdr, Other };

// "sensor_msgs/Image" and "sensor_msgs/msg/Image" both -> the latter.
std::string normalize_type(const std::string& type);

struct Connection {
    std::string topic;
    std::string type;         // normalize_type'd
    std::string definition;   // the message definition the bag stored; "" none
    std::string encoding;     // "ros1", "cdr", or what the file says
    Serialization serialization = Serialization::Other;
    uint64_t count = 0;       // from the index, summary or table; 0 unknown
    int64_t first_ns = 0, last_ns = 0;   // log time; 0 unknown
};

// Where a message's bytes are, to read one again (Bag::fetch).
struct MessageRef {
    uint32_t file = 0;     // a split rosbag2's file
    uint64_t block = 0;    // chunk record offset, or a .db3 rowid
    uint64_t offset = 0;   // in the chunk's records, or the file when block is 0
    uint32_t size = 0;
};

struct Message {
    uint32_t conn = 0;     // index into Bag::connections()
    int64_t log_ns = 0;    // when the recorder received it
    const uint8_t* data = nullptr;
    size_t size = 0;
    MessageRef ref;
};

class FetchCache {
public:
    explicit FetchCache(size_t limit) : limit_(limit) {}

private:
    struct Chunk {
        uint32_t file;
        uint64_t block;
        std::vector<uint8_t> bytes;
    };
    std::list<Chunk> chunks_;
    size_t limit_, used_ = 0;
    friend class Bag;
};

struct BagInfo {
    Format format = Format::Ros1;
    bool rosbag2 = false;             // a rosbag2 recording, whatever its storage
    std::vector<std::string> files;   // in reading order
    std::string compression;          // chunk / message codecs seen, "none" when plain
    uint64_t bytes = 0;
    int64_t start_ns = 0, end_ns = 0; // log time; 0 unknown
    uint64_t messages = 0;            // 0 unknown
    bool counted = false;             // per-connection counts are known
    std::string ros_distro;           // rosbag2 only, when it says
    std::vector<std::string> notes;   // what was odd about the file, in English
};

struct ReadOptions {
    unsigned threads = 0;             // chunk decompression workers; 0 = hardware's
    const std::atomic<bool>* cancel = nullptr;
    // (bytes of the bag behind the cursor, bytes in all)
    std::function<void(uint64_t, uint64_t)> progress;
};

class Bag {
public:
    Bag();
    ~Bag();
    Bag(const Bag&) = delete;
    Bag& operator=(const Bag&) = delete;

    // Whether `path` is a bag by its content (or a rosbag2 folder): cheap.
    static bool probe(const std::string& path);

    static bool source_files(const std::string& path, std::vector<std::string>& files,
                             std::string& error);
    bool open(const std::string& path, std::string& error);
    const BagInfo& info() const { return info_; }
    const std::vector<Connection>& connections() const { return conns_; }
    const std::string& path() const { return path_; }

    // Every message of the connections `want` marks (empty: all) in storage
    // order; `fn` false stops quietly. Per-connection counts are known after
    // a complete read with an empty `want`.
    bool read(const std::vector<bool>& want, const std::function<bool(const Message&)>& fn,
              std::string& error, const ReadOptions& opt = {});
    // One message's bytes again, by what read() said of it.
    bool fetch(const MessageRef& ref, std::vector<uint8_t>& out, std::string& error,
               FetchCache* cache = nullptr) const;

    struct Impl;

private:
    std::string path_;
    BagInfo info_;
    std::vector<Connection> conns_;
    std::unique_ptr<Impl> impl_;
};

}  // namespace spirula::rosbag
