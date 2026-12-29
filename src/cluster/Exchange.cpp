#include "cluster/exchange/Records.h"
#include "cluster/jobs/JobFiles.h"
#include "data/JsonWrite.h"

#include <condition_variable>
#include <fstream>
#include <future>
#include <list>
#include <mutex>
#include <thread>

namespace spirula::cluster {
namespace {
using namespace exchange_detail;
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
constexpr auto kIdlePoll = 100ms;
constexpr auto kInventoryPeriod = 500ms;
constexpr auto kIoTimeout = 10s;

// Background jobs request ranges but never touch the connection. The owner
// borrows one request at a time. A lost connection leaves a worker request in
// place for the next owner, without renewing the original wait deadline.
class Ranges {
public:
    struct Pending {
        Range range;
        void* dest;
        Clock::time_point deadline;
        bool done = false;
        std::size_t size = 0;
    };

    Fetch fetch(const Attempt& attempt) {
        return [this, attempt](const Blob& blob, std::uint64_t offset, void* dst, std::size_t cap) {
            const auto deadline = Clock::now() + kFetchTimeout;
            Range r{attempt, blob, offset, cap};
            validate_range(r);
            require(dst != nullptr, "missing cluster fetch destination");
            std::unique_lock<std::mutex> lock(mutex_);
            if (closed_) return std::size_t{0};
            auto pending = std::make_shared<Pending>(Pending{std::move(r), dst, deadline});
            const auto entry = waiting_.insert(waiting_.end(), pending);
            cv_.notify_all();
            cv_.wait_until(lock, deadline, [&] { return pending->done || closed_; });
            pending->done = true;
            waiting_.erase(entry);
            return pending->size;
        };
    }

    std::shared_ptr<Pending> front() {
        const std::lock_guard<std::mutex> lock(mutex_);
        const auto it = std::find_if(waiting_.begin(), waiting_.end(), [](const auto& p) { return !p->done; });
        return it == waiting_.end() ? nullptr : *it;
    }

    void complete(const std::shared_ptr<Pending>& pending, std::string_view bytes) {
        require(bytes.size() <= pending->range.capacity, "cluster chunk exceeds requested range");
        const std::lock_guard<std::mutex> lock(mutex_);
        if (!pending->done && !closed_) {
            if (Clock::now() < pending->deadline) {
                if (!bytes.empty()) std::memcpy(pending->dest, bytes.data(), bytes.size());
                pending->size = bytes.size();
            }
            pending->done = true;
            cv_.notify_all();
        }
    }

    void idle(const std::atomic_bool& quit) {
        std::unique_lock<std::mutex> lock(mutex_);
        cv_.wait_for(lock, kIdlePoll, [&] {
            return quit.load() || std::any_of(waiting_.begin(), waiting_.end(), [](const auto& p) { return !p->done; });
        });
    }

    void close() {
        const std::lock_guard<std::mutex> lock(mutex_);
        closed_ = true;
        cv_.notify_all();
    }

private:
    std::mutex mutex_;
    std::condition_variable cv_;
    std::list<std::shared_ptr<Pending>> waiting_;
    bool closed_ = false;
};

// A failed/denied source read is a zero-byte chunk, not a connection failure.
// The store turns it into an infrastructure error for that task only.
template<class Source>
std::string read_range(const Range& r, Source source) {
    std::string data;
    try {
        const auto fetch = source();
        if (!fetch) return {};
        data.resize(r.capacity);
        const auto n = fetch(r.blob, r.offset, data.data(), data.size());
        require(n <= data.size(), "cluster source exceeded requested range");
        data.resize(n);
    } catch (const std::exception&) {
        return {};
    }
    return data;
}

class HostExchange {
public:
    explicit HostExchange(const HostHooks& hooks) : hooks_(hooks) {}
    ~HostExchange() { output.close(); }  // Wake fetches before futures join.

    Commands update(const Inventory& inventory) {
        auto commands = hooks_.update(inventory);
        validate_commands(commands, inventory.resources);
        active_.clear();
        for (const auto& a : inventory.active) active_.insert(a.attempt);
        for (const auto& a : commands.offers) active_.insert(a.task.attempt);
        for (auto it = announced_.begin(); it != announced_.end();) {
            if (!active_.count(*it) && !publishing_.count(*it)) it = announced_.erase(it);
            else ++it;
        }
        return commands;
    }

    std::string input(const Range& r) const {
        require(active_.count(r.attempt) != 0, "cluster fetch for unannounced attempt");
        return read_range(r, [&] { return hooks_.source(r.attempt); });
    }

    void publish(TaskResult result) {
        const Attempt a = result.attempt;
        require(active_.count(a) && publishing_.size() < kSlots && announced_.insert(a).second,
            "duplicate or unannounced cluster result");
        publishing_.emplace(a, std::async(std::launch::async, [this, result = std::move(result)] {
            return hooks_.publish(result, output.fetch(result.attempt));
        }));
    }

    std::optional<std::pair<Attempt, Receipt>> receipt() {
        for (auto it = publishing_.begin(); it != publishing_.end(); ++it) {
            if (it->second.wait_for(0ms) != std::future_status::ready) continue;
            const auto receipt = it->second.get();
            require(static_cast<unsigned>(receipt) <= static_cast<unsigned>(Receipt::Stale), "invalid cluster receipt");
            auto entry = publishing_.extract(it);
            return std::make_pair(std::move(entry.key()), receipt);
        }
        return std::nullopt;
    }

    Ranges output;
private:
    const HostHooks& hooks_;
    Attempts active_, announced_;
    std::map<Attempt, std::future<Receipt>, AttemptLess> publishing_;
};

// A frame may legitimately take longer than the idle poll to transfer. Interrupt
// the blocking TLS operation from here instead of imposing a short frame deadline.
class QuitChannel {
public:
    QuitChannel(net::Channel& channel, const std::atomic_bool& quit)
        : channel_(channel), watcher_([this, &quit] {
            std::unique_lock<std::mutex> lock(mutex_);
            while (!done_ && !quit.load()) cv_.wait_for(lock, kIdlePoll);
            if (quit.load()) channel_.disconnect();
        }) {}
    ~QuitChannel() {
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            done_ = true;
        }
        cv_.notify_one();
        channel_.disconnect();
        watcher_.join();
    }
private:
    net::Channel& channel_;
    std::mutex mutex_;
    std::condition_variable cv_;
    bool done_ = false;
    std::thread watcher_;
};

Message receive(net::Channel& channel) {
    auto msg = channel.receive(kIoTimeout);
    require(msg.has_value(), "cluster exchange heartbeat timed out");
    return std::move(*msg);
}

Message reply(net::Channel& channel, std::uint64_t id) {
    auto msg = receive(channel);
    require(msg.id == id, "unexpected cluster exchange reply ID");
    return msg;
}

void expect(const Message& msg, MessageType type, bool empty = false) {
    require(msg.type == type && (!empty || msg.payload.empty()), "unexpected cluster exchange reply");
}

// One owner on each end, with the worker initiating every turn. In particular,
// two peers cannot both be blocked writing a full chunk to each other.
void serve(net::Channel& ch, const HostHooks& host, const std::atomic_bool& quit) {
    HostExchange session(host);
    std::uint64_t id = 0;
    std::optional<Clock::time_point> last_inventory;
    while (!quit.load()) {
        const auto msg = receive(ch);
        require(++id != 0 && msg.id == id, "unexpected cluster exchange request ID");
        require(msg.type == MessageType::Inventory ||
            (last_inventory && Clock::now() - *last_inventory < kAttemptTimeout),
            "missing cluster inventory");
        switch (msg.type) {
        case MessageType::Inventory: {
            const auto c = session.update(decode_inventory(msg.payload, ch.peer_name()));
            last_inventory = Clock::now();
            ch.send({MessageType::Limits, id, encode_controls(c)});
            for (const auto& a : c.stop) {
                Writer w;
                w.attempt(a);
                ch.send({MessageType::Stop, id, std::move(w.bytes)});
            }
            for (const auto& a : c.offers) ch.send({MessageType::Offer, id, encode_offer(a)});
            ch.send({MessageType::Heartbeat, id, {}});
            break;
        }
        case MessageType::Fetch:
            ch.send({MessageType::Chunk, id, session.input(decode_range(msg.payload))});
            break;
        case MessageType::Publish:
            session.publish(decode_result(msg.payload));
            ch.send({MessageType::Heartbeat, id, {}});
            break;
        case MessageType::Heartbeat:
            expect(msg, MessageType::Heartbeat, true);
            if (const auto receipt = session.receipt()) {
                ch.send({MessageType::Published, id, encode_receipt(receipt->first, receipt->second)});
            } else if (const auto request = session.output.front()) {
                ch.send({MessageType::Fetch, id, encode_range(request->range)});
                const auto chunk = reply(ch, id);
                expect(chunk, MessageType::Chunk);
                session.output.complete(request, chunk.payload);
            } else {
                ch.send({MessageType::Heartbeat, id, {}});
            }
            break;
        default:
            throw std::runtime_error("unexpected cluster exchange request type");
        }
    }
}
} // namespace

Fetch file_fetch(const BlobFiles& files) {
    return [&files](const Blob& blob, std::uint64_t offset, void* dst, std::size_t capacity) {
        validate_blob(blob);
        const auto file = files.find(blob.sha256);
        require(file != files.end(), "cluster blob is not authorized for this attempt");
        require(offset <= blob.size && blob.size <= static_cast<std::uint64_t>(std::numeric_limits<std::streamoff>::max()),
            "invalid cluster file range");
        const auto bytes = static_cast<std::size_t>(std::min<std::uint64_t>({capacity, kChunkBytes, blob.size - offset}));
        if (!bytes) return std::size_t{0};
        require(dst && std::filesystem::is_regular_file(file->second), "invalid cluster blob source");
        std::ifstream stream(file->second, std::ios::binary | std::ios::ate);
        require(stream && stream.tellg() == static_cast<std::streamoff>(blob.size), "cluster blob source size changed");
        stream.seekg(static_cast<std::streamoff>(offset));
        stream.read(static_cast<char*>(dst), static_cast<std::streamsize>(bytes));
        require(static_cast<bool>(stream), "cannot read cluster blob source");
        return bytes;
    };
}

void serve_peer(net::Channel& channel, const HostHooks& host, const std::atomic_bool& quit) {
    QuitChannel guard(channel, quit);
    try { serve(channel, host, quit); }
    catch (...) { if (!quit.load()) throw; }
}

struct Worker::Impl {
    struct Run {
        std::atomic_bool stop{false};
        std::mutex mutex;
        std::string progress;
        std::optional<Produced> produced;
        std::future<Produced> job;
    };

    WorkerHooks hooks;
    Ranges input;
    std::map<Attempt, std::unique_ptr<Run>, AttemptLess> runs;
    std::map<std::pair<std::string, std::string>, unsigned> accepted;
    std::optional<std::string> coordinator; // Empty string denotes the in-process coordinator.
    std::filesystem::path receipt_file;
    std::map<std::string, std::uint64_t> clear_receipts;
    std::uint64_t* last_clear = nullptr;
    bool receipt_dirty = false;

    Impl(WorkerHooks value, const std::filesystem::path& profile) : hooks(std::move(value)) {
        if (profile.empty()) return;
        receipt_file = profile / "cache-clear-receipts.json";
        if (!std::filesystem::exists(receipt_file)) return;
        const auto records = jobs_detail::parse_record(
            jobs_detail::read_small(receipt_file, kMaxPayloadBytes), kMaxPayloadBytes);
        require(records.is_object(), "invalid cache clear receipts");
        for (const auto& [peer, generation] : records.obj) {
            require(generation.type == JsonValue::Type::String, "invalid cache clear receipt");
            require(clear_receipts.emplace(peer, jobs_detail::decimal(generation)).second,
                "duplicate cache clear receipt");
        }
    }
    ~Impl() {
        for (const auto& entry : runs) entry.second->stop.store(true);
        input.close();
    }

    void save_clear_receipts() {
        if (receipt_file.empty()) return;
        JsonWriter w(false);
        w.object();
        for (const auto& [peer, generation] : clear_receipts)
            if (generation) w.field(peer.c_str(), std::to_string(generation));
        std::filesystem::create_directories(receipt_file.parent_path());
        jobs_detail::atomic_text(receipt_file, w.end().str());
    }

    void keep_paired_clear_receipts(const std::vector<std::string>& peers) {
        require(!coordinator, "cannot change cache clear receipts while bound");
        const auto count = clear_receipts.size();
        for (auto it = clear_receipts.begin(); it != clear_receipts.end();) {
            if (!it->first.empty() && std::find(peers.begin(), peers.end(), it->first) == peers.end())
                it = clear_receipts.erase(it);
            else ++it;
        }
        if (count != clear_receipts.size()) save_clear_receipts();
    }

    void bind(const std::string& peer) {
        require(!coordinator || *coordinator == peer, "cluster worker cannot switch coordinators");
        if (coordinator) return;
        last_clear = &clear_receipts[peer];
        coordinator = peer;
    }

    Inventory inventory() {
        auto snapshot = hooks.inventory();
        snapshot.active.clear();
        for (const auto& [attempt, run] : runs) {
            const std::lock_guard<std::mutex> lock(run->mutex);
            snapshot.active.push_back({attempt, run->progress});
        }
        validate_inventory(snapshot, snapshot.resources.id);
        return snapshot;
    }

    void commands(Commands c, const NodeResources& resources) {
        validate_commands(c, resources);
        for (const auto& attempt : c.stop) {
            const auto it = runs.find(attempt);
            // The trainer may still need an uncached input to finish the current step.
            if (it != runs.end()) it->second->stop.store(true);
        }
        if (receipt_dirty) {
            save_clear_receipts();
            receipt_dirty = false;
        }
        const auto clear = c.clear_cache > *last_clear ? c.clear_cache : 0;
        hooks.control(c.limits, c.paused, clear);
        if (clear) {
            *last_clear = clear;
            // If the write fails, retry the receipt on reconnect, not the successful clear.
            receipt_dirty = true;
            save_clear_receipts();
            receipt_dirty = false;
        }
        for (auto& offer : c.offers) start(std::move(offer));
    }

    void start(Assignment offer) {
        const Attempt attempt = offer.task.attempt;
        const auto key = std::make_pair(attempt.job, attempt.task);
        const auto last = accepted.find(key);
        if (last != accepted.end() && last->second >= attempt.number) return;
        require(runs.size() < kSlots, "too many active cluster attempts");
        encode_task(offer.task);  // Includes local offers, which do not cross the wire codec.
        auto run = std::make_unique<Run>();
        auto& state = *run;
        state.job = std::async(std::launch::async, [this, &state, offer = std::move(offer)] {
            const auto& task_attempt = offer.task.attempt;
            try {
                auto result = hooks.run(offer, input.fetch(task_attempt), state.stop, [&state](std::string progress) {
                    if (progress.size() > kProgressBytes) {
                        auto end = kProgressBytes;
                        while (end && (static_cast<unsigned char>(progress[end]) & 0xc0u) == 0x80u) --end;
                        progress.resize(end);
                    }
                    if (!valid_utf8(progress)) return;
                    for (auto& c : progress) if (static_cast<unsigned char>(c) < 32 || c == 127) c = ' ';
                    const std::lock_guard<std::mutex> lock(state.mutex);
                    state.progress = std::move(progress);
                });
                require(same_attempt(result.result.attempt, task_attempt), "cluster run returned a different attempt");
                encode_result(result.result);
                require(!result.result.manifest || result.files.count(result.result.manifest->sha256),
                    "cluster run did not provide its result manifest");
                return result;
            } catch (const std::exception& e) {
                std::string detail(e.what());
                if (detail.size() > kProgressBytes || !printable(detail) || !valid_utf8(detail))
                    detail = "cluster task execution failed";
                return Produced{{task_attempt, Outcome::InfrastructureError, {}, std::move(detail)}, {}, {}};
            }
        });
        runs.emplace(attempt, std::move(run));
        accepted[key] = attempt.number;
    }

    const TaskResult* result(const Attempts& sent) {
        const TaskResult* next = nullptr;
        for (const auto& [attempt, run] : runs) {
            if (run->job.valid() && run->job.wait_for(0ms) == std::future_status::ready)
                run->produced.emplace(run->job.get());
            if (!next && run->produced && !sent.count(attempt)) next = &run->produced->result;
        }
        return next;
    }

    std::string output(const Range& request, const Attempts& sent) const {
        const auto it = runs.find(request.attempt);
        require(sent.count(request.attempt) && it != runs.end() && it->second->produced.has_value(),
            "cluster result fetch for unannounced attempt");
        return read_range(request, [&] { return file_fetch(it->second->produced->files); });
    }

    void receipt(const Attempt& attempt, Attempts& sent) {
        const auto it = runs.find(attempt);
        require(sent.erase(attempt) == 1 && it != runs.end() && it->second->produced.has_value(),
            "unexpected cluster result receipt");
        runs.erase(it);
    }

    void remote(net::Channel& ch, const std::atomic_bool& quit) {
        Clock::time_point next_inventory{};
        Attempts sent;
        std::uint64_t id = 0;
        while (!quit.load()) {
            bool busy = false;
            if (Clock::now() >= next_inventory) {
                const auto snapshot = inventory();
                ch.send({MessageType::Inventory, ++id, encode_inventory(snapshot)});
                auto msg = reply(ch, id);
                expect(msg, MessageType::Limits);
                auto c = decode_controls(msg.payload);
                for (msg = reply(ch, id); msg.type != MessageType::Heartbeat; msg = reply(ch, id)) {
                    if (msg.type == MessageType::Stop && c.stop.size() < kSlots) {
                        Reader r{msg.payload};
                        c.stop.push_back(r.attempt());
                        r.end();
                    } else if (msg.type == MessageType::Offer && c.offers.size() < kSlots) {
                        c.offers.push_back(decode_offer(msg.payload));
                    } else { throw std::runtime_error("unexpected cluster command stream"); }
                }
                expect(msg, MessageType::Heartbeat, true);
                commands(std::move(c), snapshot.resources);
                next_inventory = Clock::now() + kInventoryPeriod;
            }
            if (const auto* r = result(sent)) {
                ch.send({MessageType::Publish, ++id, encode_result(*r)});
                expect(reply(ch, id), MessageType::Heartbeat, true);
                sent.insert(r->attempt);
                busy = true;
            }
            if (const auto request = input.front()) {
                ch.send({MessageType::Fetch, ++id, encode_range(request->range)});
                const auto chunk = reply(ch, id);
                expect(chunk, MessageType::Chunk);
                input.complete(request, chunk.payload);
                busy = true;
            }
            ch.send({MessageType::Heartbeat, ++id, {}});
            const auto msg = reply(ch, id);
            if (msg.type == MessageType::Fetch) {
                ch.send({MessageType::Chunk, id, output(decode_range(msg.payload), sent)});
                busy = true;
            } else if (msg.type == MessageType::Published) {
                Reader r{msg.payload};
                const auto attempt = r.attempt();
                r.bounded(static_cast<unsigned>(Receipt::Stale), 1);
                r.end();
                receipt(attempt, sent);
                busy = true;
            } else {
                expect(msg, MessageType::Heartbeat, true);
            }
            if (!busy) input.idle(quit);
        }
    }

    void local(const HostHooks& host, const std::atomic_bool& quit) {
        HostExchange session(host);
        Clock::time_point next_inventory{};
        Attempts sent;
        while (!quit.load()) {
            bool busy = false;
            if (Clock::now() >= next_inventory) {
                const auto snapshot = inventory();
                commands(session.update(snapshot), snapshot.resources);
                next_inventory = Clock::now() + kInventoryPeriod;
            }
            if (const auto* r = result(sent)) {
                session.publish(*r);
                sent.insert(r->attempt);
                busy = true;
            }
            if (const auto request = input.front()) {
                input.complete(request, session.input(request->range));
                busy = true;
            }
            if (const auto ack = session.receipt()) {
                receipt(ack->first, sent);
                busy = true;
            } else if (const auto request = session.output.front()) {
                session.output.complete(request, output(request->range, sent));
                busy = true;
            }
            if (!busy) input.idle(quit);
        }
    }
};

Worker::Worker(WorkerHooks hooks, std::filesystem::path profile)
    : impl_(std::make_unique<Impl>(std::move(hooks), profile)) {}
Worker::~Worker() = default;

void Worker::keep_paired_clear_receipts(const std::vector<std::string>& peers) {
    impl_->keep_paired_clear_receipts(peers);
}

void Worker::connect(net::Channel& channel, const std::atomic_bool& quit) {
    QuitChannel guard(channel, quit);
    try {
        impl_->bind(channel.peer_name());
        impl_->remote(channel, quit);
    } catch (...) { if (!quit.load()) throw; }
}

void Worker::local(const HostHooks& host, const std::atomic_bool& quit) {
    impl_->bind({});
    impl_->local(host, quit);
}

} // namespace spirula::cluster
