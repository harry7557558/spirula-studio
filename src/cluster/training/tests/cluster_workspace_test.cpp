#include "app/cluster/Execution.h"
#include "app/gui/Subprocess.h"
#include "cluster/jobs/JobFiles.h"
#include "cluster/store/PathSafety.h"
#include "core/AtomicFile.h"
#include "core/FileLock.h"
#include "core/Sha256.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#ifdef _WIN32
#include <winioctl.h>
#endif

namespace {
namespace fs = std::filesystem;
using namespace spirula::cluster;
using jobs_detail::atomic_text;

constexpr std::uint64_t budget = 1ULL << 20;
constexpr int interrupted = 73;

struct Temp {
    fs::path root = spirula::reserve_file_directory(fs::canonical(fs::temp_directory_path()) / "cluster-workspace");
    ~Temp() { std::error_code ec; fs::remove_all(root, ec); }
};

void check(bool ok, const char* why) {
    if (!ok) throw std::runtime_error(why);
}

Limits limits() {
    Limits limits;
    limits.disk_bytes = budget;
    return limits;
}

Assignment offer(std::uint64_t disk) {
    const auto manifest = encode_manifest({});
    spirula::Sha256 hash;
    hash.update(reinterpret_cast<const std::uint8_t*>(manifest.data()), manifest.size());
    return {{{"job", "benchmark", 1}, TaskKind::Benchmark, {hash.hex(), manifest.size()}, {},
             {disk, 0, 0, 1, false}, {}}, "worker", {}, {}};
}

fs::path workspace(const fs::path& root) {
    fs::path found;
    for (const auto& entry : fs::directory_iterator(root)) {
        const auto name = entry.path().filename().u8string();
        if (name.size() != 18 || name.compare(0, 2, "w-") ||
            name.find_first_not_of("0123456789abcdef", 2) != std::string::npos) continue;
        check(found.empty(), "more than one workspace in test fixture");
        found = entry.path();
    }
    check(!found.empty(), "test worker did not stage its attempt");
    return found;
}

int crash_worker(const fs::path& root) {
    Execution worker("worker", root, {}, limits(), false);
    const auto result = worker.hooks().run(offer(budget), [&](const Blob&, std::uint64_t, void*, std::size_t) -> std::size_t {
        atomic_text(workspace(root) / "inputs" / "staging", std::string(budget + 1, 'x'));
        std::_Exit(interrupted);
    }, false, [](const std::string&) {});
    std::fprintf(stderr, "crash fixture could not stage an attempt: %s\n", result.result.detail.c_str());
    return 1;
}

fs::path abandon(const fs::path& executable, const fs::path& root) {
    const int code = gui::run_process({executable.u8string(), "--interrupt-worker", root.u8string()}, {},
        [](const std::string& line) { std::fprintf(stderr, "%s\n", line.c_str()); }, false);
    check(code == interrupted, "worker fixture did not exit during staging");
    auto work = workspace(root);
    check(fs::file_size(work / "inputs" / "staging") > budget, "abandoned data did not exceed the disk budget");
    return work;
}

void disk_admission(const fs::path& executable, const fs::path& root) {
    const auto stale = abandon(executable, root);
    const auto other = root / "job-output" / stale.filename();
    const auto lookalike = root / "w-vacation" / "notes";
    atomic_text(other / "result", "keep");
    atomic_text(lookalike, "keep");

    constexpr std::string_view bytes = "remote result";
    spirula::Sha256 hash;
    hash.update(reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size());
    const Blob content{hash.hex(), bytes.size()};
    const auto path = root / "jobs" / "blobs" / content.sha256;
    const auto staging = path.parent_path() / ".incoming";
    fs::create_directories(staging);
    bool downloaded = false;
    const Fetch remote_fetch = [&](const Blob&, std::uint64_t offset, void* dst, std::size_t capacity) {
        check(offset < bytes.size() && capacity <= bytes.size() - offset, "invalid remote fetch range");
        downloaded = true;
        std::memcpy(dst, bytes.data() + static_cast<std::size_t>(offset), capacity);
        return capacity;
    };

    std::optional<spirula::FileLock> live(std::in_place, stale / ".worker-owner",
        spirula::FileLock::no_handle, spirula::FileLock::Mode::ExistingReadOnly);
    Execution restarted("worker", root, {}, limits(), false);
    auto& store = restarted.store();
    const auto reserve = [&] { return store.reserve({content}, 0); };
    const auto publish = [&] { return store.reserve_output(staging, content.size, path); };
    const auto download = [&] { return store.ensure_local(content, remote_fetch); };
    const auto check_blocked = [&] {
        const auto denied = [](const auto& operation, const char* why) {
            try { operation(); }
            catch (const DiskCapacityError&) {
                throw std::runtime_error("inherited workspace blockage was reported as permanent disk exhaustion");
            }
            catch (const std::runtime_error& error) {
                if (std::string_view(error.what()).find("cleanup") != std::string_view::npos) return;
                throw;
            }
            throw std::runtime_error(why);
        };
        denied(reserve, "store admitted a blob reservation with an inherited lease");
        denied(publish, "store admitted a publication reservation with an inherited lease");
        denied(download, "store admitted a remote download with an inherited lease");
        check(!downloaded, "store fetched remote bytes with an inherited lease");
    };

    check_blocked();
    check(restarted.inventory().resources.disk_bytes == 0 && fs::is_directory(stale),
        "startup advertised disk or deleted staging before the child lease closed");
    check_blocked();
    auto raised = limits();
    raised.disk_bytes = 2 * budget;
    restarted.configure(raised, false);
    check(restarted.hooks().inventory().resources.disk_bytes == 0 &&
        fs::file_size(stale / "inputs" / "staging") == budget + 1,
        "reconfiguration exposed disk or changed staging before the child lease closed");
    check_blocked();

    live.reset();
    check(restarted.hooks().inventory().resources.disk_bytes == 2 * budget,
        "recovered worker lost the owner's disk capacity");
    check(!fs::exists(stale), "closed interrupted workspace was not reclaimed");
    check(fs::is_regular_file(other / "result") && fs::is_regular_file(lookalike), "recovery removed unrelated data");
    check(bool(reserve()), "store did not reserve a blob after recovery");
    check(bool(publish()), "store did not reserve a publication after recovery");
    restarted.configure(limits(), false);
    bool fetched = false;
    const Fetch fetch = [&](const Blob&, std::uint64_t, void*, std::size_t) -> std::size_t {
        fetched = true;
        bool busy = false;
        try { Execution concurrent("worker", root, {}, limits(), false); }
        catch (const spirula::FileLock::Busy&) { busy = true; }
        check(busy && fs::is_directory(workspace(root)), "an active worker's staging was not protected");
        throw std::runtime_error("fixture reached fetch");
    };
    auto run = restarted.hooks().run;
    const auto rejected = run(offer(budget + 1), fetch, false, [](const std::string&) {});
    check(!fetched && rejected.result.outcome == Outcome::InfrastructureError &&
        rejected.result.detail.find("exceeds available disk") != std::string::npos,
        "worker fetched data for an attempt above the owner's disk cap");
    const auto accepted = run(offer(budget), fetch, false, [](const std::string&) {});
    check(fetched && accepted.result.detail == "fixture reached fetch", "worker did not admit work after recovery");
    const auto cached = download();
    check(downloaded && cached && spirula::sha256_file(*cached) == content.sha256,
        "store did not fetch and verify the remote blob after recovery");
}

void refuse_startup(const fs::path& root) {
    try { Execution worker("worker", root, {}, limits(), false); }
    catch (const std::runtime_error&) { return; }
    throw std::runtime_error("worker admitted unverifiable staging");
}

void copied_marker(const fs::path& executable, const fs::path& root) {
    const auto stale = abandon(executable, root);
    const auto elsewhere = root.parent_path() / "elsewhere" / stale.filename();
    fs::create_directories(elsewhere.parent_path());
    fs::rename(stale, elsewhere);
    // Same exact name and a copied ownership marker, but a different directory.
    fs::create_directory(stale);
    fs::copy_file(elsewhere / ".worker-owner", stale / ".worker-owner");
    atomic_text(stale / "notes", "unowned");
    const auto legacy = root / "w-0000ffffffff0000";
    atomic_text(legacy / "inputs" / "legacy-staging", std::string(budget / 2, 'x'));
    const auto charged = fs::file_size(stale / ".worker-owner") + fs::file_size(stale / "notes") +
        fs::file_size(legacy / "inputs" / "legacy-staging");

    Execution restarted("worker", root, {}, limits(), false);
    check(restarted.store().result_bytes() == charged && restarted.inventory().resources.disk_bytes == budget - charged,
        "worker did not charge retained data against the owner's cap");
    check(fs::is_regular_file(stale / "notes") && fs::is_regular_file(elsewhere / "inputs" / "staging") &&
        fs::is_regular_file(legacy / "inputs" / "legacy-staging"), "recovery deleted unowned data");
    bool fetched = false;
    const Fetch fetch = [&](const Blob&, std::uint64_t, void*, std::size_t) -> std::size_t { fetched = true; return 0; };
    const auto result = restarted.hooks().run(offer(budget - charged + 1), fetch, false, [](const std::string&) {});
    check(!fetched && result.result.detail.find("exceeds available disk") != std::string::npos,
        "uncharged staging bypassed local disk admission");
}

void directory_link(const fs::path& outside, const fs::path& link) {
#ifdef _WIN32
    // A junction needs neither Developer Mode nor elevation.
    const auto target = fs::canonical(outside).native();
    const auto substitute = L"\\??\\" + target;
    struct MountPoint {
        DWORD tag = IO_REPARSE_TAG_MOUNT_POINT;
        WORD length = 0, reserved = 0;
        WORD substitute_offset = 0, substitute_length = 0, print_offset = 0, print_length = 0;
        wchar_t names[2 * MAX_PATH + 8]{};
    } data;
    check(substitute.size() + target.size() + 2 <= sizeof(data.names) / sizeof(wchar_t), "junction target is too long");
    data.substitute_length = static_cast<WORD>(substitute.size() * sizeof(wchar_t));
    data.print_offset = static_cast<WORD>(data.substitute_length + sizeof(wchar_t));
    data.print_length = static_cast<WORD>(target.size() * sizeof(wchar_t));
    data.length = static_cast<WORD>(8 + data.print_offset + data.print_length + sizeof(wchar_t));
    std::copy(substitute.begin(), substitute.end(), data.names);
    std::copy(target.begin(), target.end(), data.names + substitute.size() + 1);
    fs::create_directory(link);
    const HANDLE handle = CreateFileW(link.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    check(handle != INVALID_HANDLE_VALUE, "could not open junction fixture");
    DWORD returned = 0;
    const auto ok = DeviceIoControl(handle, FSCTL_SET_REPARSE_POINT, &data,
        8u + data.length, nullptr, 0, &returned, nullptr);
    CloseHandle(handle);
    check(ok != 0, "could not create junction fixture");
#else
    fs::create_directory_symlink(outside, link);
#endif
}

void linked_path(const fs::path& executable, const fs::path& root) {
    const auto stale = abandon(executable, root);
    const auto outside = root.parent_path() / "unrelated";
    atomic_text(outside / "keep", "outside this workspace");
    const auto link = stale / "inputs" / "link";
    directory_link(outside, link);
    Execution worker("worker", root, {}, limits(), false);
    check(worker.inventory().resources.disk_bytes == 0,
        "worker advertised disk for an unsafe workspace it could not inspect");
    check(fs::is_regular_file(outside / "keep") && fs::is_regular_file(stale / "inputs" / "staging"),
        "worker touched a linked destination or partially deleted an ambiguous workspace");
    fs::remove(link);
    const auto alias = root.parent_path() / "alias";
    directory_link(root, alias);
    refuse_startup(alias / "child");
    check(!fs::exists(root / "child") && fs::is_regular_file(stale / "inputs" / "staging"),
        "worker traversed a linked storage ancestor");
    fs::remove(alias);
}
}  // namespace

int main(int argc, char** argv) {
    try {
        if (argc == 3 && std::string_view(argv[1]) == "--interrupt-worker") return crash_worker(fs::u8path(argv[2]));
        Temp temp;
        const auto executable = fs::absolute(fs::u8path(argv[0]));
        disk_admission(executable, temp.root / "admission");
        copied_marker(executable, temp.root / "copied");
        linked_path(executable, temp.root / "linked");
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s\n", e.what());
        return 1;
    }
    return 0;
}
