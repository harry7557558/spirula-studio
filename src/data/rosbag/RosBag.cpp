#include "data/rosbag/RosBag.h"

#include "core/HardwareThreads.h"
#include "core/HostMemory.h"
#include "data/Yaml.h"
#include "data/rosbag/Decompress.h"
#include "data/rosbag/Sqlite.h"
#include "i18n/catalog/Rosbag.h"

#include <algorithm>
#include <condition_variable>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <thread>

namespace fs = std::filesystem;

namespace spirula::rosbag {

namespace rmsg = spirula::i18n::msg::rosbag;
using spirula::i18n::format;

namespace {

constexpr char kRos1Magic[] = "#ROSBAG V2.0\n";
constexpr uint8_t kMcapMagic[8] = {0x89, 'M', 'C', 'A', 'P', '0', '\r', '\n'};

uint16_t le16(const uint8_t* p) { return (uint16_t)(p[0] | p[1] << 8); }
uint32_t le32(const uint8_t* p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
uint64_t le64(const uint8_t* p) { return (uint64_t)le32(p) | (uint64_t)le32(p + 4) << 32; }

int64_t ros1_time(const uint8_t* p) { return (int64_t)le32(p) * 1000000000LL + le32(p + 4); }

bool starts(const uint8_t* p, size_t n, const void* magic, size_t m) {
    return n >= m && std::memcmp(p, magic, m) == 0;
}

// A bounded little-endian cursor over one record.
struct Cursor {
    const uint8_t* p;
    const uint8_t* end;
    bool ok = true;
    bool need(uint64_t n) {
        if (!ok || (uint64_t)(end - p) < n) ok = false;
        return ok;
    }
    uint8_t u8() { return need(1) ? *p++ : 0; }
    uint16_t u16() {
        if (!need(2)) return 0;
        const uint16_t v = le16(p);
        p += 2;
        return v;
    }
    uint32_t u32() {
        if (!need(4)) return 0;
        const uint32_t v = le32(p);
        p += 4;
        return v;
    }
    uint64_t u64() {
        if (!need(8)) return 0;
        const uint64_t v = le64(p);
        p += 8;
        return v;
    }
    std::string str() {
        const uint32_t n = u32();
        if (!need(n)) return {};
        std::string s((const char*)p, n);
        p += n;
        return s;
    }
    const uint8_t* bytes(uint64_t n) {
        if (!need(n)) return nullptr;
        const uint8_t* q = p;
        p += n;
        return q;
    }
};

// ROS 1 record header: "name=value" fields, each prefixed by its length.
struct Ros1Header {
    std::map<std::string, std::pair<const uint8_t*, uint32_t>> f;
    bool parse(const uint8_t* p, uint32_t n) {
        const uint8_t* end = p + n;
        while (p < end) {
            if (end - p < 4) return false;
            const uint32_t len = le32(p);
            p += 4;
            if (len > (uint64_t)(end - p)) return false;
            const uint8_t* eq = (const uint8_t*)std::memchr(p, '=', len);
            if (!eq) return false;
            f[std::string((const char*)p, (size_t)(eq - p))] = {eq + 1, (uint32_t)(p + len - eq - 1)};
            p += len;
        }
        return true;
    }
    bool has(const char* k) const { return f.count(k) > 0; }
    std::string str(const char* k) const {
        auto it = f.find(k);
        return it == f.end() ? std::string() : std::string((const char*)it->second.first, it->second.second);
    }
    uint64_t u(const char* k) const {
        auto it = f.find(k);
        if (it == f.end()) return 0;
        const uint8_t* p = it->second.first;
        switch (it->second.second) {
            case 1: return p[0];
            case 2: return le16(p);
            case 4: return le32(p);
            case 8: return le64(p);
            default: return 0;
        }
    }
    int64_t time(const char* k) const {
        auto it = f.find(k);
        return it == f.end() || it->second.second != 8 ? 0 : ros1_time(it->second.first);
    }
    int op() const { return has("op") ? (int)u("op") : -1; }
};

// One ROS 1 record at `p`: its header and data. False when it runs past `end`.
bool ros1_record(const uint8_t*& p, const uint8_t* end, Ros1Header& h, const uint8_t*& data,
                 uint32_t& data_len) {
    if (end - p < 4) return false;
    const uint32_t hl = le32(p);
    if (hl > (uint64_t)(end - p - 4)) return false;
    h.f.clear();
    if (!h.parse(p + 4, hl)) return false;
    const uint8_t* q = p + 4 + hl;
    if (end - q < 4) return false;
    data_len = le32(q);
    if (data_len > (uint64_t)(end - q - 4)) return false;
    data = q + 4;
    p = data + data_len;
    return true;
}

// Work spread over `threads` workers, visited in order: what a chunk
// decompresses into, handed over while the next ones are being decompressed.
struct Block {
    const uint8_t* data = nullptr;
    size_t size = 0;
    std::vector<uint8_t> owned;
    std::string error;
    bool ok = true;
};

unsigned chunk_workers(unsigned threads, size_t largest) {
    if (largest == 0) return 1;
    constexpr size_t MiB = size_t{1} << 20;
    const auto mem = hostMemory();
    const size_t available = mem.commit ? std::min(mem.available, mem.commit) : mem.available;
    const size_t budget = available ? std::min(256 * MiB, available / 8) : 64 * MiB;
    // Two slots per worker, the current visitor, and codec scratch.
    const size_t count = (budget / std::max(largest, 4 * MiB)) / 3;
    return (unsigned)std::clamp<size_t>(count, 1, threads);
}

bool ordered(size_t n, unsigned threads, const std::function<void(size_t, Block&)>& work,
             const std::function<bool(size_t, Block&)>& visit, const std::atomic<bool>* cancel,
             std::string& error) {
    threads = (unsigned)std::min<size_t>(threads, n);
    if (threads <= 1 || n <= 1) {
        for (size_t i = 0; i < n; i++) {
            if (cancel && cancel->load()) {
                error = "cancelled";
                return false;
            }
            Block b;
            work(i, b);
            if (!b.ok) {
                error = b.error;
                return false;
            }
            if (!visit(i, b)) return true;
        }
        return true;
    }
    const size_t window = (size_t)threads * 2;
    std::vector<Block> slots(window);
    std::vector<char> done(window, 0);
    std::mutex mu;
    std::condition_variable cv;
    size_t next = 0, visited = 0;
    bool stop = false;
    std::vector<std::thread> pool;
    for (unsigned t = 0; t < threads; t++)
        pool.emplace_back([&] {
            for (;;) {
                size_t i;
                {
                    std::unique_lock<std::mutex> lk(mu);
                    cv.wait(lk, [&] { return stop || next >= n || next < visited + window; });
                    if (stop || next >= n) return;
                    i = next++;
                }
                Block b;
                work(i, b);
                std::lock_guard<std::mutex> lk(mu);
                slots[i % window] = std::move(b);
                done[i % window] = 1;
                cv.notify_all();
            }
        });
    bool ok = true;
    for (size_t i = 0; i < n; i++) {
        Block b;
        {
            std::unique_lock<std::mutex> lk(mu);
            cv.wait(lk, [&] { return done[i % window] != 0; });
            b = std::move(slots[i % window]);
            done[i % window] = 0;
        }
        bool go = true;
        if (cancel && cancel->load()) {
            error = "cancelled";
            ok = go = false;
        } else if (!b.ok) {
            error = b.error;
            ok = go = false;
        } else {
            go = visit(i, b);
        }
        {
            std::lock_guard<std::mutex> lk(mu);
            visited = i + 1;
            if (!go) stop = true;
            cv.notify_all();
        }
        if (!go) break;
    }
    {
        std::lock_guard<std::mutex> lk(mu);
        stop = true;
        cv.notify_all();
    }
    for (std::thread& t : pool) t.join();
    return ok;
}

std::string lower(std::string s) {
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

}  // namespace

std::string normalize_type(const std::string& type) {
    const size_t a = type.find('/');
    if (a == std::string::npos) return type;
    const size_t b = type.find('/', a + 1);
    if (b != std::string::npos) return type;
    return type.substr(0, a) + "/msg/" + type.substr(a + 1);
}

// ---------------------------------------------------------------------------

struct Bag::Impl {
    std::vector<std::unique_ptr<MappedFile>> maps;

    // ROS 1
    struct Ros1Chunk {
        uint64_t pos = 0;
        std::string codec;
        uint32_t size = 0;   // uncompressed
        std::vector<uint32_t> conns;   // the merged connections it holds
    };
    std::vector<Ros1Chunk> chunks;
    std::map<uint32_t, uint32_t> ros1_conn;   // the file's conn id -> ours
    bool ros1_indexed = false;

    // MCAP: per file
    struct McapSchema {
        std::string name, encoding, data;
    };
    struct McapFile {
        uint64_t data_end = 0;   // where the data section stops
        std::map<uint16_t, McapSchema> schemas;
        std::map<uint16_t, uint32_t> chan;           // channel id -> ours
        std::map<uint64_t, std::vector<uint16_t>> chunk_chans;   // chunk offset -> channels
        bool summary = false;
        std::string profile;
    };
    std::vector<McapFile> mcap;

    // sqlite
    std::vector<std::unique_ptr<SqliteFile>> dbs;
    std::vector<std::map<int64_t, uint32_t>> db_topic;   // per file: topic_id -> ours
    bool message_zstd = false;

    std::set<std::string> codecs;
};

Bag::Bag() : impl_(std::make_unique<Impl>()) {}
Bag::~Bag() = default;

namespace {

uint32_t add_conn(std::vector<Connection>& conns, const std::string& topic, const std::string& type,
                  const std::string& encoding, const std::string& definition) {
    const std::string t = normalize_type(type);
    for (size_t i = 0; i < conns.size(); i++)
        if (conns[i].topic == topic && conns[i].type == t) {
            if (conns[i].definition.empty()) conns[i].definition = definition;
            return (uint32_t)i;
        }
    Connection c;
    c.topic = topic;
    c.type = t;
    c.encoding = lower(encoding);
    c.definition = definition;
    c.serialization = c.encoding == "ros1"  ? Serialization::Ros1
                      : c.encoding == "cdr" ? Serialization::Cdr
                                            : Serialization::Other;
    conns.push_back(c);
    return (uint32_t)conns.size() - 1;
}

void note_time(Connection& c, int64_t t) {
    if (t <= 0) return;
    if (c.first_ns == 0 || t < c.first_ns) c.first_ns = t;
    if (t > c.last_ns) c.last_ns = t;
}

// The ROS 1 connection record's data: its own header-format fields.
uint32_t ros1_connection(std::vector<Connection>& conns, const Ros1Header& h, const uint8_t* data,
                         uint32_t n) {
    Ros1Header d;
    d.parse(data, n);
    std::string topic = h.str("topic");
    if (topic.empty()) topic = d.str("topic");
    return add_conn(conns, topic, d.str("type"), "ros1", d.str("message_definition"));
}

// rosbag2's metadata.yaml: the files, the storage, and per-message compression.
struct Rosbag2Meta {
    std::vector<std::string> files;
    std::string storage, compression_format, compression_mode, distro;
    bool ok = false;
};

Rosbag2Meta read_metadata(const fs::path& yaml) {
    Rosbag2Meta m;
    std::ifstream in(yaml, std::ios::binary);
    if (!in) return m;
    std::stringstream ss;
    ss << in.rdbuf();
    const std::string text = ss.str();
    try {
        const JsonValue root = yaml_parse(text);
        const JsonValue* info = root.find("rosbag2_bagfile_information");
        if (!info) return m;
        if (const JsonValue* v = info->find("storage_identifier")) m.storage = v->str;
        if (const JsonValue* v = info->find("compression_format")) m.compression_format = v->str;
        if (const JsonValue* v = info->find("compression_mode")) m.compression_mode = v->str;
        if (const JsonValue* v = info->find("ros_distro")) m.distro = v->str;
        if (const JsonValue* v = info->find("relative_file_paths"))
            for (const JsonValue& f : v->arr) m.files.push_back(f.str);
        m.ok = true;
        return m;
    } catch (const std::exception&) {
    }
    // A YAML this subset does not take: the few keys wanted, line by line.
    std::istringstream lines(text);
    std::string line;
    bool in_files = false;
    auto value = [](const std::string& l) {
        std::string v = l.substr(l.find(':') + 1);
        v.erase(0, v.find_first_not_of(" \t\"'"));
        v.erase(v.find_last_not_of(" \t\"'\r") + 1);
        return v;
    };
    while (std::getline(lines, line)) {
        const size_t s = line.find_first_not_of(' ');
        if (s == std::string::npos) continue;
        const std::string t = line.substr(s);
        if (in_files && t.rfind("- ", 0) == 0) {
            std::string f = t.substr(2);
            f.erase(0, f.find_first_not_of(" \t\"'"));
            f.erase(f.find_last_not_of(" \t\"'\r") + 1);
            m.files.push_back(f);
            continue;
        }
        in_files = false;
        if (t.rfind("relative_file_paths:", 0) == 0) in_files = true;
        else if (t.rfind("storage_identifier:", 0) == 0) m.storage = value(t);
        else if (t.rfind("compression_format:", 0) == 0) m.compression_format = value(t);
        else if (t.rfind("compression_mode:", 0) == 0) m.compression_mode = value(t);
        else if (t.rfind("ros_distro:", 0) == 0) m.distro = value(t);
    }
    m.ok = !m.files.empty() || !m.storage.empty();
    return m;
}

struct BagFiles {
    fs::path input, metadata;
    std::vector<fs::path> storage;
    Rosbag2Meta meta;
    bool joined = false;
};

bool resolve_files(const std::string& path, BagFiles& out, std::string& error) {
    std::error_code ec;
    out.input = fs::path(path);
    if (out.input.filename() == "metadata.yaml") {
        out.input = out.input.parent_path();
        if (out.input.empty()) out.input = ".";
    }
    const fs::path& p = out.input;
    if (fs::is_directory(p, ec)) {
        out.metadata = p / "metadata.yaml";
        out.meta = read_metadata(out.metadata);
        if (!out.meta.ok) {
            error = format(rmsg::no_metadata, {p.string()});
            return false;
        }
        for (const std::string& f : out.meta.files) out.storage.push_back(p / f);
        if (out.storage.empty()) {
            for (fs::directory_iterator it(p, ec), end; !ec && it != end; it.increment(ec)) {
                const std::string ext = lower(it->path().extension().string());
                if (ext == ".db3" || ext == ".mcap") out.storage.push_back(it->path());
            }
            if (ec) {
                error = p.string() + ": " + ec.message();
                return false;
            }
            std::sort(out.storage.begin(), out.storage.end());
        }
    } else {
        const fs::path metadata = p.parent_path() / "metadata.yaml";
        Rosbag2Meta beside = read_metadata(metadata);
        const bool listed = std::any_of(beside.files.begin(), beside.files.end(), [&](const std::string& f) {
            return fs::path(f).filename() == p.filename();
        });
        if (listed) {
            out.metadata = metadata;
            out.meta = std::move(beside);
        }
        out.joined = listed && out.meta.files.size() > 1;
        if (out.joined)
            for (const std::string& f : out.meta.files) out.storage.push_back(p.parent_path() / f);
        else
            out.storage.push_back(p);
    }
    if (!out.storage.empty()) return true;
    error = p.string() + ": no bag files";
    return false;
}

}  // namespace

bool Bag::probe(const std::string& path) {
    std::error_code ec;
    if (fs::is_directory(path, ec)) return fs::exists(fs::path(path) / "metadata.yaml", ec);
    if (fs::path(path).filename() == "metadata.yaml") return true;
    std::ifstream in(path, std::ios::binary);
    char head[16] = {};
    in.read(head, sizeof head);
    const size_t n = (size_t)in.gcount();
    if (starts((const uint8_t*)head, n, kRos1Magic, 13) || starts((const uint8_t*)head, n, kMcapMagic, 8))
        return true;
    // A .db3 is a bag only with a messages table; the extension is the cheap test.
    const std::string ext = lower(fs::path(path).extension().string());
    return ext == ".db3" && starts((const uint8_t*)head, n, "SQLite format 3", 16);
}

bool Bag::source_files(const std::string& path, std::vector<std::string>& files, std::string& error) {
    files.clear();
    BagFiles sources;
    if (!resolve_files(path, sources, error)) return false;
    if (!sources.metadata.empty()) files.push_back(sources.metadata.string());
    for (const fs::path& f : sources.storage) {
        files.push_back(f.string());
        if (lower(f.extension().string()) != ".db3") continue;
        const std::string wal = f.string() + "-wal";
        std::error_code ec;
        if (fs::is_regular_file(wal, ec)) files.push_back(wal);
    }
    return true;
}

bool Bag::open(const std::string& path_in, std::string& error) {
    path_ = path_in;
    info_ = BagInfo();
    conns_.clear();
    impl_ = std::make_unique<Impl>();
    Impl& I = *impl_;

    BagFiles sources;
    if (!resolve_files(path_in, sources, error)) return false;
    const Rosbag2Meta& meta = sources.meta;
    const fs::path& p = sources.input;
    info_.rosbag2 = !sources.metadata.empty();
    if (sources.joined)
        info_.notes.push_back(format(rmsg::joined_files, {(long long)sources.storage.size()}));
    if (meta.compression_mode == "FILE" || meta.compression_mode == "file") {
        error = format(rmsg::file_compressed, {p.string()});
        return false;
    }
    I.message_zstd = lower(meta.compression_mode) == "message" && !meta.compression_format.empty();
    if (I.message_zstd) I.codecs.insert(meta.compression_format);
    info_.ros_distro = meta.distro;

    for (const fs::path& f : sources.storage) {
        auto m = std::make_unique<MappedFile>();
        const std::string e = m->open(f.string());
        if (!e.empty()) {
            error = e;
            return false;
        }
        info_.bytes += m->size();
        info_.files.push_back(f.string());
        I.maps.push_back(std::move(m));
    }

    const uint8_t* h0 = I.maps[0]->data();
    const size_t n0 = I.maps[0]->size();
    bool ok = false;
    if (starts(h0, n0, kRos1Magic, 13)) {
        info_.format = Format::Ros1;
        if (I.maps.size() > 1) {
            error = "a ROS 1 bag is one file";
            return false;
        }
        // Bag header record, then the index at index_pos.
        const uint8_t* q = h0 + 13;
        const uint8_t* end = h0 + n0;
        Ros1Header h;
        const uint8_t* data = nullptr;
        uint32_t dn = 0;
        if (!ros1_record(q, end, h, data, dn) || h.op() != 0x03) {
            error = path_in + ": the bag header is missing";
            return false;
        }
        const uint64_t index_pos = h.u("index_pos");
        const uint32_t chunk_count = (uint32_t)h.u("chunk_count");
        std::map<uint64_t, Impl::Ros1Chunk> chunks;
        if (index_pos >= 13 && index_pos < n0 && chunk_count > 0) {
            const uint8_t* r = h0 + index_pos;
            while (r < end) {
                if (!ros1_record(r, end, h, data, dn)) break;
                if (h.op() == 0x07) {
                    I.ros1_conn[(uint32_t)h.u("conn")] = ros1_connection(conns_, h, data, dn);
                } else if (h.op() == 0x06) {
                    Impl::Ros1Chunk c;
                    c.pos = h.u("chunk_pos");
                    Cursor cur{data, data + dn};
                    const uint32_t count = (uint32_t)h.u("count");
                    std::vector<std::pair<uint32_t, uint32_t>> per;
                    for (uint32_t k = 0; k < count && cur.ok; k++) {
                        const uint32_t conn = cur.u32(), cnt = cur.u32();
                        per.push_back({conn, cnt});
                    }
                    for (auto& [conn, cnt] : per) {
                        auto it = I.ros1_conn.find(conn);
                        if (it == I.ros1_conn.end()) continue;
                        conns_[it->second].count += cnt;
                        c.conns.push_back(it->second);
                    }
                    const int64_t t0 = h.time("start_time"), t1 = h.time("end_time");
                    for (uint32_t ci : c.conns) {
                        note_time(conns_[ci], t0);
                        note_time(conns_[ci], t1);
                    }
                    chunks[c.pos] = c;
                }
            }
        }
        if (!chunks.empty() && !conns_.empty()) {
            I.ros1_indexed = true;
            info_.counted = true;
            for (auto& [pos, c] : chunks) {
                const uint8_t* r = h0 + pos;
                if (pos >= n0 || !ros1_record(r, end, h, data, dn) || h.op() != 0x05) {
                    error = path_in + ": a chunk the index names is missing";
                    return false;
                }
                c.codec = h.str("compression");
                c.size = (uint32_t)h.u("size");
                I.codecs.insert(c.codec.empty() ? "none" : c.codec);
                I.chunks.push_back(c);
            }
        } else {
            // No index: a recording that did not close. Walk every record.
            info_.notes.push_back(rmsg::no_index.get());
            conns_.clear();
            I.ros1_conn.clear();
            const uint8_t* r = h0 + 13;
            while (r < end) {
                const uint8_t* at = r;
                if (!ros1_record(r, end, h, data, dn)) break;
                if (h.op() == 0x07) I.ros1_conn[(uint32_t)h.u("conn")] = ros1_connection(conns_, h, data, dn);
                if (h.op() != 0x05) continue;
                Impl::Ros1Chunk c;
                c.pos = (uint64_t)(at - h0);
                c.codec = h.str("compression");
                c.size = (uint32_t)h.u("size");
                I.codecs.insert(c.codec.empty() ? "none" : c.codec);
                std::vector<uint8_t> buf;
                std::string err;
                if (!decompress(c.codec, data, dn, buf, c.size, err)) continue;
                const uint8_t* s = buf.data();
                const uint8_t* se = s + buf.size();
                Ros1Header ih;
                const uint8_t* idata = nullptr;
                uint32_t idn = 0;
                std::set<uint32_t> here;
                while (s < se && ros1_record(s, se, ih, idata, idn)) {
                    if (ih.op() == 0x07)
                        I.ros1_conn[(uint32_t)ih.u("conn")] = ros1_connection(conns_, ih, idata, idn);
                    else if (ih.op() == 0x02) {
                        auto it = I.ros1_conn.find((uint32_t)ih.u("conn"));
                        if (it == I.ros1_conn.end()) continue;
                        here.insert(it->second);
                        conns_[it->second].count++;
                        note_time(conns_[it->second], ih.time("time"));
                    }
                }
                c.conns.assign(here.begin(), here.end());
                I.chunks.push_back(c);
            }
            info_.counted = true;
        }
        ok = true;
    } else if (starts(h0, n0, kMcapMagic, 8)) {
        info_.format = Format::Mcap;
        I.mcap.resize(I.maps.size());
        for (size_t fi = 0; fi < I.maps.size(); fi++) {
            const uint8_t* b = I.maps[fi]->data();
            const size_t n = I.maps[fi]->size();
            Impl::McapFile& mf = I.mcap[fi];
            if (!starts(b, n, kMcapMagic, 8)) {
                error = info_.files[fi] + " is not an MCAP file";
                return false;
            }
            mf.data_end = n;
            std::map<uint16_t, uint64_t> stat_counts;
            bool have_stats = false, summary_channels = false;
            auto channel = [&](Cursor& c) {
                const uint16_t id = c.u16(), schema = c.u16();
                const std::string topic = c.str(), enc = c.str();
                if (!c.ok) return;
                const Impl::McapSchema& s = mf.schemas[schema];
                const bool text = s.encoding == "ros1msg" || s.encoding == "ros2msg" || s.encoding == "ros2idl";
                const std::string type = s.name.empty() ? std::string("?") : s.name;
                mf.chan[id] = add_conn(conns_, topic, type, enc, text ? s.data : std::string());
            };
            auto schema = [&](Cursor& c) {
                const uint16_t id = c.u16();
                Impl::McapSchema s;
                s.name = c.str();
                s.encoding = c.str();
                s.data = c.str();
                if (c.ok) mf.schemas[id] = s;
            };
            // The summary, where the footer points to one.
            if (n >= 8 + 37 && starts(b + n - 8, 8, kMcapMagic, 8) && b[n - 37] == 0x02) {
                const uint64_t summary = le64(b + n - 37 + 9);
                if (summary > 8 && summary < n - 37) {
                    mf.data_end = summary;
                    mf.summary = true;
                    Cursor c{b + summary, b + n - 37};
                    while (c.ok && c.p < c.end) {
                        const uint8_t op = c.u8();
                        const uint64_t len = c.u64();
                        const uint8_t* body = c.bytes(len);
                        if (!body) break;
                        Cursor r{body, body + len};
                        if (op == 0x03) schema(r);
                        else if (op == 0x04) {
                            channel(r);
                            summary_channels = true;
                        } else if (op == 0x08) {
                            r.u64();
                            r.u64();
                            const uint64_t at = r.u64();
                            r.u64();
                            const uint32_t mlen = r.u32();
                            const uint8_t* m = r.bytes(mlen);
                            std::vector<uint16_t>& ch = mf.chunk_chans[at];
                            for (uint32_t k = 0; m && k + 10 <= mlen; k += 10) ch.push_back(le16(m + k));
                            r.u64();
                            const std::string codec = r.str();
                            I.codecs.insert(codec.empty() ? "none" : codec);
                        } else if (op == 0x0B) {
                            r.u64();
                            r.u16();
                            r.u32();
                            r.u32();
                            r.u32();
                            r.u32();
                            const uint64_t t0 = r.u64(), t1 = r.u64();
                            const uint32_t mlen = r.u32();
                            const uint8_t* m = r.bytes(mlen);
                            for (uint32_t k = 0; m && k + 10 <= mlen; k += 10)
                                stat_counts[le16(m + k)] += le64(m + k + 2);
                            if (r.ok) {
                                have_stats = true;
                                if (!info_.start_ns || (int64_t)t0 < info_.start_ns) info_.start_ns = (int64_t)t0;
                                info_.end_ns = std::max(info_.end_ns, (int64_t)t1);
                            }
                        }
                    }
                }
            }
            // The header's profile, and the whole data section where the
            // summary does not list the channels (or there is none).
            const bool scan_all = !mf.summary || !summary_channels;
            if (scan_all) {
                mf.chan.clear();
                mf.chunk_chans.clear();
            }
            Cursor c{b + 8, b + mf.data_end};
            while (c.ok && c.p < c.end) {
                const uint64_t at = (uint64_t)(c.p - b);
                const uint8_t op = c.u8();
                const uint64_t len = c.u64();
                const uint8_t* body = c.bytes(len);
                if (!body) break;
                Cursor r{body, body + len};
                if (op == 0x01) {
                    mf.profile = r.str();
                    if (!scan_all) break;
                    continue;
                }
                if (!scan_all) break;
                if (op == 0x0F || op == 0x02) break;   // data end, footer
                if (op == 0x03) schema(r);
                else if (op == 0x04) channel(r);
                else if (op == 0x05) {
                    const uint16_t ch = r.u16();
                    r.u32();
                    const uint64_t t = r.u64();
                    auto it = mf.chan.find(ch);
                    if (it != mf.chan.end()) {
                        conns_[it->second].count++;
                        note_time(conns_[it->second], (int64_t)t);
                    }
                } else if (op == 0x06) {
                    r.u64();
                    r.u64();
                    const uint64_t usize = r.u64();
                    r.u32();
                    const std::string codec = r.str();
                    const uint64_t rlen = r.u64();
                    const uint8_t* recs = r.bytes(rlen);
                    I.codecs.insert(codec.empty() ? "none" : codec);
                    std::vector<uint8_t> buf;
                    std::string err;
                    if (!recs || !decompress(codec, recs, rlen, buf, usize, err)) {
                        info_.notes.push_back("a chunk at " + std::to_string(at) + " is unreadable: " + err);
                        continue;
                    }
                    Cursor in{buf.data(), buf.data() + buf.size()};
                    std::set<uint16_t> here;
                    while (in.ok && in.p < in.end) {
                        const uint8_t iop = in.u8();
                        const uint64_t ilen = in.u64();
                        const uint8_t* ib = in.bytes(ilen);
                        if (!ib) break;
                        Cursor ir{ib, ib + ilen};
                        if (iop == 0x03) schema(ir);
                        else if (iop == 0x04) channel(ir);
                        else if (iop == 0x05) {
                            const uint16_t ch = ir.u16();
                            ir.u32();
                            const uint64_t t = ir.u64();
                            here.insert(ch);
                            auto it = mf.chan.find(ch);
                            if (it != mf.chan.end()) {
                                conns_[it->second].count++;
                                note_time(conns_[it->second], (int64_t)t);
                            }
                        }
                    }
                    mf.chunk_chans[at].assign(here.begin(), here.end());
                }
            }
            if (!scan_all && have_stats)
                for (auto& [ch, cnt] : stat_counts) {
                    auto it = mf.chan.find(ch);
                    if (it != mf.chan.end()) conns_[it->second].count += cnt;
                }
            if (!mf.summary) info_.notes.push_back(format(rmsg::no_summary, {info_.files[fi]}));
            info_.counted = info_.counted || have_stats || scan_all;
        }
        ok = true;
    } else if (starts(h0, n0, "SQLite format 3", 16)) {
        info_.format = Format::Sqlite;
        for (size_t fi = 0; fi < I.maps.size(); fi++) {
            auto db = std::make_unique<SqliteFile>();
            if (!db->open(info_.files[fi], error)) return false;
            const SqliteFile::Table* topics = db->table("topics");
            const SqliteFile::Table* msgs = db->table("messages");
            if (!topics || !msgs) {
                error = info_.files[fi] + " has no rosbag2 topics and messages tables";
                return false;
            }
            std::map<std::string, std::string> defs;   // type -> definition
            if (const SqliteFile::Table* md = db->table("message_definitions")) {
                const int ct = md->column("topic_type"), cd = md->column("encoded_message_definition");
                db->scan(*md, [&](const SqliteFile::Row& r) {
                    defs[normalize_type(r.text(ct))] = r.text(cd);
                    return true;
                }, error);
            }
            if (const SqliteFile::Table* sc = db->table("schema")) {
                const int cd = sc->column("ros_distro");
                db->scan(*sc, [&](const SqliteFile::Row& r) {
                    if (info_.ros_distro.empty()) info_.ros_distro = r.text(cd);
                    return true;
                }, error);
            }
            std::map<int64_t, uint32_t> ids;
            const int cid = topics->column("id"), cname = topics->column("name"), ctype = topics->column("type"),
                      cser = topics->column("serialization_format");
            if (cid < 0 || cname < 0 || ctype < 0) {
                error = info_.files[fi] + ": unexpected topics table";
                return false;
            }
            if (!db->scan(*topics, [&](const SqliteFile::Row& r) {
                    const std::string type = r.text(ctype);
                    ids[r.integer(cid)] =
                        add_conn(conns_, r.text(cname), type, cser >= 0 ? r.text(cser) : "cdr",
                                 defs.count(normalize_type(type)) ? defs[normalize_type(type)] : "");
                    return true;
                }, error))
                return false;
            I.db_topic.push_back(ids);
            I.dbs.push_back(std::move(db));
        }
        // Counts and times from the messages table, blobs left unread.
        for (size_t fi = 0; fi < I.dbs.size(); fi++) {
            const SqliteFile::Table* msgs = I.dbs[fi]->table("messages");
            const int ct = msgs->column("topic_id"), cs = msgs->column("timestamp");
            if (!I.dbs[fi]->scan(*msgs, [&](const SqliteFile::Row& r) {
                    auto it = I.db_topic[fi].find(r.integer(ct));
                    if (it == I.db_topic[fi].end()) return true;
                    conns_[it->second].count++;
                    note_time(conns_[it->second], r.integer(cs));
                    return true;
                }, error))
                return false;
        }
        info_.counted = true;
        if (I.codecs.empty()) I.codecs.insert("none");
        ok = true;
    } else {
        error = format(rmsg::not_a_bag, {path_in});
        return false;
    }
    if (!ok) return false;

    for (const Connection& c : conns_) {
        info_.messages += c.count;
        if (c.first_ns && (!info_.start_ns || c.first_ns < info_.start_ns)) info_.start_ns = c.first_ns;
        info_.end_ns = std::max(info_.end_ns, c.last_ns);
    }
    std::string codecs;
    for (const std::string& c : I.codecs) codecs += (codecs.empty() ? "" : ", ") + c;
    info_.compression = codecs.empty() ? "none" : codecs;
    return true;
}

bool Bag::read(const std::vector<bool>& want, const std::function<bool(const Message&)>& fn,
               std::string& error, const ReadOptions& opt) {
    Impl& I = *impl_;
    const unsigned cores = std::max(1u, spirula::hardware_threads());
    const unsigned threads = opt.threads ? std::min(opt.threads, cores) : cores;
    auto wanted = [&](uint32_t c) { return want.empty() || (c < want.size() && want[c]); };
    const bool counting = want.empty();
    if (counting)
        for (Connection& c : conns_) c.count = 0;
    uint64_t done_bytes = 0;
    auto progress = [&](uint64_t at) {
        if (opt.progress) opt.progress(done_bytes + at, info_.bytes);
    };
    bool stopped = false;
    auto visit = [&](Message& m) {
        if (counting) {
            conns_[m.conn].count++;
            note_time(conns_[m.conn], m.log_ns);
        }
        if (!fn(m)) stopped = true;
        return !stopped;
    };

    if (info_.format == Format::Ros1) {
        const uint8_t* b = I.maps[0]->data();
        const uint8_t* end = b + I.maps[0]->size();
        std::vector<size_t> todo;
        size_t largest = 0;
        for (size_t i = 0; i < I.chunks.size(); i++) {
            bool any = false;
            for (uint32_t c : I.chunks[i].conns) any = any || wanted(c);
            if (!any) continue;
            todo.push_back(i);
            const auto& chunk = I.chunks[i];
            if (!chunk.codec.empty() && chunk.codec != "none")
                largest = std::max(largest, (size_t)chunk.size);
        }
        const bool ok = ordered(
            todo.size(), chunk_workers(threads, largest),
            [&](size_t k, Block& blk) {
                const Impl::Ros1Chunk& c = I.chunks[todo[k]];
                const uint8_t* r = b + c.pos;
                Ros1Header h;
                const uint8_t* data = nullptr;
                uint32_t dn = 0;
                if (!ros1_record(r, end, h, data, dn)) {
                    blk.ok = false;
                    blk.error = "chunk at " + std::to_string(c.pos) + " runs past the file";
                    return;
                }
                if (c.codec.empty() || c.codec == "none") {
                    blk.data = data;
                    blk.size = dn;
                    return;
                }
                blk.ok = decompress(c.codec, data, dn, blk.owned, c.size, blk.error);
                if (!blk.ok) blk.error = "chunk at " + std::to_string(c.pos) + ": " + blk.error;
                blk.data = blk.owned.data();
                blk.size = blk.owned.size();
            },
            [&](size_t k, Block& blk) {
                const Impl::Ros1Chunk& c = I.chunks[todo[k]];
                const uint8_t* s = blk.data;
                const uint8_t* se = s + blk.size;
                Ros1Header h;
                const uint8_t* data = nullptr;
                uint32_t dn = 0;
                while (s < se && ros1_record(s, se, h, data, dn)) {
                    if (h.op() != 0x02) continue;
                    auto it = I.ros1_conn.find((uint32_t)h.u("conn"));
                    if (it == I.ros1_conn.end() || !wanted(it->second)) continue;
                    Message m;
                    m.conn = it->second;
                    m.log_ns = h.time("time");
                    m.data = data;
                    m.size = dn;
                    m.ref = {0, c.pos, (uint64_t)(data - blk.data), dn};
                    if (!visit(m)) return false;
                }
                progress(c.pos);
                return true;
            },
            opt.cancel, error);
        return ok;
    }

    if (info_.format == Format::Mcap) {
        for (size_t fi = 0; fi < I.maps.size() && !stopped; fi++) {
            const uint8_t* b = I.maps[fi]->data();
            Impl::McapFile& mf = I.mcap[fi];
            struct Task {
                uint64_t at;      // record offset
                uint8_t op;
                const uint8_t* body;
                uint64_t len;
            };
            std::vector<Task> tasks;
            size_t largest = 0;
            Cursor c{b + 8, b + mf.data_end};
            while (c.ok && c.p < c.end) {
                const uint64_t at = (uint64_t)(c.p - b);
                const uint8_t op = c.u8();
                const uint64_t len = c.u64();
                const uint8_t* body = c.bytes(len);
                if (!body || op == 0x0F || op == 0x02) break;
                if (op == 0x06) {
                    auto it = mf.chunk_chans.find(at);
                    bool any = it == mf.chunk_chans.end() || it->second.empty();
                    if (!any)
                        for (uint16_t ch : it->second) {
                            auto ci = mf.chan.find(ch);
                            any = any || (ci != mf.chan.end() && wanted(ci->second));
                        }
                    if (!any) continue;
                    if (len >= 32 && le32(body + 28) != 0)
                        largest = std::max(largest, (size_t)std::min<uint64_t>(le64(body + 16), SIZE_MAX));
                }
                if (op == 0x05 || op == 0x06) tasks.push_back({at, op, body, len});
            }
            // Channels are all known from open(): one first met here is skipped.
            auto message = [&](Cursor& r, const uint8_t* base, uint64_t block) {
                const uint16_t ch = r.u16();
                r.u32();
                const uint64_t t = r.u64();
                r.u64();
                if (!r.ok) return true;
                auto it = mf.chan.find(ch);
                if (it == mf.chan.end() || !wanted(it->second)) return true;
                Message m;
                m.conn = it->second;
                m.log_ns = (int64_t)t;
                m.data = r.p;
                m.size = (size_t)(r.end - r.p);
                m.ref = {(uint32_t)fi, block, (uint64_t)(r.p - base), (uint32_t)m.size};
                return visit(m);
            };
            const bool ok = ordered(
                tasks.size(), chunk_workers(threads, largest),
                [&](size_t k, Block& blk) {
                    const Task& t = tasks[k];
                    if (t.op != 0x06) return;
                    Cursor r{t.body, t.body + t.len};
                    r.u64();
                    r.u64();
                    const uint64_t usize = r.u64();
                    r.u32();
                    const std::string codec = r.str();
                    const uint64_t rlen = r.u64();
                    const uint8_t* recs = r.bytes(rlen);
                    if (!recs) {
                        blk.ok = false;
                        blk.error = "chunk at " + std::to_string(t.at) + " runs past its record";
                        return;
                    }
                    if (codec.empty()) {
                        blk.data = recs;
                        blk.size = (size_t)rlen;
                        return;
                    }
                    blk.ok = decompress(codec, recs, (size_t)rlen, blk.owned, (size_t)usize, blk.error);
                    if (!blk.ok) blk.error = "chunk at " + std::to_string(t.at) + ": " + blk.error;
                    blk.data = blk.owned.data();
                    blk.size = blk.owned.size();
                },
                [&](size_t k, Block& blk) {
                    const Task& t = tasks[k];
                    Cursor r{t.body, t.body + t.len};
                    if (t.op == 0x05) {
                        if (!message(r, b, 0)) return false;
                    } else {
                        Cursor in{blk.data, blk.data + blk.size};
                        while (in.ok && in.p < in.end) {
                            const uint8_t op = in.u8();
                            const uint64_t len = in.u64();
                            const uint8_t* body = in.bytes(len);
                            if (!body) break;
                            Cursor ir{body, body + len};
                            if (op == 0x05 && !message(ir, blk.data, t.at)) return false;
                        }
                    }
                    progress(t.at);
                    return true;
                },
                opt.cancel, error);
            if (!ok) return false;
            done_bytes += I.maps[fi]->size();
        }
        return true;
    }

    // rosbag2 sqlite: rows in id order, blobs read only for wanted topics.
    std::vector<uint8_t> blob, plain;
    for (size_t fi = 0; fi < I.dbs.size() && !stopped; fi++) {
        const SqliteFile& db = *I.dbs[fi];
        const SqliteFile::Table* msgs = db.table("messages");
        const int ct = msgs->column("topic_id"), cs = msgs->column("timestamp"), cd = msgs->column("data");
        uint64_t rows = 0;
        std::string err;
        const bool ok = db.scan(*msgs, [&](const SqliteFile::Row& r) {
            if ((++rows & 1023) == 0) progress((uint64_t)((double)rows / std::max<uint64_t>(1, info_.messages) * I.maps[fi]->size()));
            auto it = I.db_topic[fi].find(r.integer(ct));
            if (it == I.db_topic[fi].end() || !wanted(it->second)) return true;
            if (!r.bytes(cd, blob)) {
                err = "message " + std::to_string(r.rowid) + " is unreadable";
                return false;
            }
            Message m;
            m.conn = it->second;
            m.log_ns = r.integer(cs);
            m.data = blob.data();
            m.size = blob.size();
            if (I.message_zstd) {
                plain.clear();
                if (!zstd_decompress(blob.data(), blob.size(), plain, 0, err)) return false;
                m.data = plain.data();
                m.size = plain.size();
            }
            m.ref = {(uint32_t)fi, (uint64_t)r.rowid, 0, (uint32_t)m.size};
            return visit(m);
        }, error, opt.cancel);
        if (!ok) return false;
        if (!err.empty()) {
            error = err;
            return false;
        }
        done_bytes += I.maps[fi]->size();
    }
    return true;
}

bool Bag::fetch(const MessageRef& ref, std::vector<uint8_t>& out, std::string& error,
                FetchCache* cache) const {
    const Impl& I = *impl_;
    out.clear();
    if (ref.file >= I.maps.size()) {
        error = "no such file";
        return false;
    }
    const uint8_t* b = I.maps[ref.file]->data();
    const size_t n = I.maps[ref.file]->size();
    auto slice = [&](const uint8_t* data, size_t size) {
        if (ref.offset > size || ref.size > size - ref.offset) {
            error = "message outside its chunk";
            return false;
        }
        out.assign(data + ref.offset, data + ref.offset + ref.size);
        return true;
    };
    auto unpack = [&](const std::string& codec, const uint8_t* data, size_t size, size_t expected) {
        std::vector<uint8_t> scratch;
        auto evict = [&](size_t needed) {
            while (!cache->chunks_.empty() &&
                   (needed > cache->limit_ - cache->used_ || cache->chunks_.size() >= 8)) {
                cache->used_ -= cache->chunks_.back().bytes.capacity();
                cache->chunks_.pop_back();
            }
        };
        if (cache) {
            for (auto it = cache->chunks_.begin(); it != cache->chunks_.end(); ++it)
                if (it->file == ref.file && it->block == ref.block) {
                    cache->chunks_.splice(cache->chunks_.begin(), cache->chunks_, it);
                    return slice(it->bytes.data(), it->bytes.size());
                }
            evict(expected);
        }
        if (!decompress(codec, data, size, scratch, expected, error)) return false;
        if (cache && scratch.capacity() <= cache->limit_) {
            evict(scratch.capacity());
            cache->used_ += scratch.capacity();
            cache->chunks_.push_front({ref.file, ref.block, std::move(scratch)});
            const auto& bytes = cache->chunks_.front().bytes;
            return slice(bytes.data(), bytes.size());
        }
        return slice(scratch.data(), scratch.size());
    };
    if (info_.format == Format::Ros1) {
        if (ref.block >= n) {
            error = "no chunk at " + std::to_string(ref.block);
            return false;
        }
        const uint8_t* r = b + ref.block;
        Ros1Header h;
        const uint8_t* data = nullptr;
        uint32_t dn = 0;
        if (!ros1_record(r, b + n, h, data, dn) || h.op() != 0x05) {
            error = "no chunk at " + std::to_string(ref.block);
            return false;
        }
        const std::string codec = h.str("compression");
        if (codec.empty() || codec == "none") return slice(data, dn);
        return unpack(codec, data, dn, (size_t)h.u("size"));
    }
    if (info_.format == Format::Mcap) {
        if (ref.block == 0) return slice(b, n);
        if (ref.block > n || n - ref.block < 9 || b[ref.block] != 0x06) {
            error = "no chunk at " + std::to_string(ref.block);
            return false;
        }
        Cursor r{b + ref.block + 9, b + n};
        r.u64();
        r.u64();
        const uint64_t usize = r.u64();
        r.u32();
        const std::string codec = r.str();
        const uint64_t rlen = r.u64();
        const uint8_t* recs = r.bytes(rlen);
        if (!recs) {
            error = "chunk runs past the file";
            return false;
        }
        if (codec.empty()) return slice(recs, (size_t)rlen);
        return unpack(codec, recs, (size_t)rlen, (size_t)usize);
    }
    const SqliteFile& db = *I.dbs[ref.file];
    const SqliteFile::Table* msgs = db.table("messages");
    const int cd = msgs->column("data");
    bool got = false;
    std::vector<uint8_t> blob;
    if (!db.find(*msgs, (int64_t)ref.block, [&](const SqliteFile::Row& r) { got = r.bytes(cd, blob); }, error) ||
        !got) {
        if (error.empty()) error = "message " + std::to_string(ref.block) + " is missing";
        return false;
    }
    if (I.message_zstd) return zstd_decompress(blob.data(), blob.size(), out, 0, error);
    out = std::move(blob);
    return true;
}

}  // namespace spirula::rosbag
