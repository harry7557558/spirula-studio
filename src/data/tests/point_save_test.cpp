#include "app/gui/edit/PointsDoc.h"
#include "core/AtomicFile.h"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string_view>
#ifndef _WIN32
#include <csignal>
#include <sys/resource.h>
#endif

namespace fs = std::filesystem;
using spirula::Sim3;

namespace {
constexpr std::string_view kEnd = "end_header\r\n";
constexpr size_t kStride = 3 * sizeof(double) + 4 * sizeof(float) + 3;

void require(bool ok, const char* why) {
    if (!ok) throw std::runtime_error(why);
}

struct Scratch {
    fs::path dir = fs::temp_directory_path() / ("spirula-point-save-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Scratch() { fs::create_directories(dir); }
    ~Scratch() { std::error_code ec; fs::remove_all(dir, ec); }
};

std::string read(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    require((bool)in, "could not read PLY");
    return {std::istreambuf_iterator<char>(in), {}};
}

std::string row(double x) {
    const double xyz[] = {x, 4649776.12345678, 12.125};
    const float attr[] = {1, 0, 0, 0.375f};
    return std::string(reinterpret_cast<const char*>(xyz), sizeof xyz) +
        std::string(reinterpret_cast<const char*>(attr), sizeof attr) + "\x01\x02\x03";
}

std::string fixture(const fs::path& path, bool faces = false) {
    std::string bytes = "ply\r\nformat binary_little_endian 1.0\r\ncomment preserve this\r\n"
        "element\tvertex 0003\r\nproperty double x\r\nproperty double y\r\nproperty double z\r\n"
        "property float nx\r\nproperty float ny\r\nproperty float nz\r\nproperty float intensity\r\n"
        "property uchar red\r\nproperty uchar green\r\nproperty uchar blue\r\n";
    if (faces) bytes += "element face 1\r\nproperty list uchar int vertex_indices\r\n";
    bytes += kEnd;
    bytes += row(500000.11111111) + row(500000.22222222) + row(std::numeric_limits<double>::quiet_NaN());
    if (faces) {
        const int triangle[] = {0, 1, 2};
        bytes += '\3';
        bytes.append(reinterpret_cast<const char*>(triangle), sizeof triangle);
    }
    std::ofstream out(path, std::ios::binary);
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    return bytes;
}

gui::PointsDoc open(const fs::path& path) {
    ParsedDataset ds;
    ds.points = read_ply_points(path.string());
    ds.train_frame_scale = 1;
    ds.train_to_normalized = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    return {std::move(ds), {}, path.string(), {}, nullptr};
}

void hide(gui::PointsDoc& doc, size_t index) {
    std::vector<uint8_t> selection(static_cast<size_t>(doc.count()), 0);
    selection[index] = 255;
    doc.set_selection(selection);
    doc.run(gui::make_hide_op(doc, false));
}

void check_saves(const fs::path& path) {
    const std::string original = fixture(path);
    const size_t body = original.find(kEnd) + kEnd.size();
    const std::string nan = original.substr(body + 2 * kStride);
    auto doc = open(path);
    hide(doc, 0);
    doc.save(0, path.string(), nullptr);
    std::string filtered = original;
    filtered[filtered.find("0003") + 3] = '2';
    filtered.erase(body, kStride);
    require(read(path) == filtered, "filter changed kept rows or header metadata");
    doc.undo();
    doc.save(0, path.string(), nullptr);
    require(read(path) == original, "undo did not restore the original file bytes");
    puts("PASS byte-exact filtering and delete/save/undo/save");

    doc.set_selection({255, 0, 0});
    doc.run(gui::make_hide_op(doc, true));
    doc.save(0, path.string(), nullptr);
    filtered = original;
    filtered[filtered.find("0003") + 3] = '2';
    filtered.erase(body + kStride, kStride);
    require(read(path) == filtered, "deleting unselected points removed a nonfinite row");
    doc.save(0, path.string(), nullptr);
    require(read(path) == filtered, "repeated save lost the retained nonfinite row");
    doc.undo();
    doc.save(0, path.string(), nullptr);
    require(read(path) == original, "undo used the wrong row map after retaining nonfinite rows");
    puts("PASS inverted deletion keeps nonfinite rows across saves and undo");

    Sim3 move;
    move.R[0] = 0; move.R[1] = -1;
    move.R[3] = 1; move.R[4] = 0;
    move.t[2] = 0.000000123456;
    doc.set_placement(move);
    doc.save(0, path.string(), nullptr);
    const auto moved = read(path);
    const auto points = read_ply_points(path.string());
    require(points.xyz[0] == -4649776.12345678 && points.xyz[1] == 500000.11111111 &&
            points.xyz[2] == 12.125000123456, "moved doubles lost precision");
    const float normal[] = {0, 1, 0};
    require(std::memcmp(moved.data() + body + 3 * sizeof(double), normal, sizeof normal) == 0,
            "normal was not rotated");
    const size_t extra = body + 3 * sizeof(double) + sizeof normal;
    require(moved.compare(extra, sizeof(float) + 3, original, extra, sizeof(float) + 3) == 0,
            "move changed intensity or color");
    require(moved.substr(body + 2 * kStride) == nan, "move changed nonfinite row bytes");
    hide(doc, 0);
    doc.save(0, path.string(), nullptr);
    require(read(path).substr(body) == moved.substr(body + kStride), "second save moved or lost surviving rows");
    const auto copy = path.parent_path() / "moved-copy.ply";
    doc.save(0, copy.string(), nullptr);
    require(read(copy) == read(path), "copy rewrote saved rows or applied placement twice");
    hide(doc, 1);
    doc.save(0, path.string(), nullptr);
    require(read(path).substr(body) == nan, "third save filtered the wrong disk row");
    doc.undo();
    doc.save(0, path.string(), nullptr);
    require(read(path).substr(body) == moved.substr(body + kStride), "undo after moving lost saved row bytes");
    puts("PASS double placement, normals, nonfinite row, repeated saves and undo");
}

void check_refusal(const fs::path& path) {
    const auto original = fixture(path, true);
    auto doc = open(path);
    hide(doc, 0);
    bool refused = false;
    try { doc.save(0, path.string(), nullptr); }
    catch (const std::exception&) { refused = true; }
    require(refused && read(path) == original, "overwrote a PLY whose faces refer to vertex indices");
    const auto copy = path.parent_path() / "copy.ply";
    doc.save(0, copy.string(), nullptr);
    const ColmapPoints3D points = read_ply_points(copy.string());
    require(points.num() == 2 && read(path) == original, "Save a copy did not leave the source alone");
    require(std::isnan(points.xyz[3]) && points.xyz[4] == 4649776.12345678 && points.xyz[5] == 12.125,
            "Save a copy changed the coordinates of a nonfinite row");
    puts("PASS unsupported layout refusal and Save a copy with a retained nonfinite row");
}

void check_write_failure(const fs::path& path) {
    const auto original = fixture(path);
    bool failed = false;
    {
        spirula::PointCloudWriter writer(path.string(), spirula::PlyCoordinates::Float64);
        const double xyz[] = {1, 2, 3};
#ifdef _WIN32
        fs::path stage = path;
        for (const auto& e : fs::directory_iterator(path.parent_path()))
            if (e.path().extension() == ".tmp") stage = e.path();
        struct File {
            HANDLE h;
            ~File() { if (h != INVALID_HANDLE_VALUE) CloseHandle(h); }
        } lock{CreateFileW(stage.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                          nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)};
        OVERLAPPED at{};
        require(lock.h != INVALID_HANDLE_VALUE && LockFileEx(lock.h, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY,
            0, 65536, 0, &at), "could not lock staging writes");
#else
        struct Limit {
            rlimit old{};
            Limit() {
                std::signal(SIGXFSZ, SIG_IGN);
                require(getrlimit(RLIMIT_FSIZE, &old) == 0, "could not read file size limit");
                rlimit tiny = old;
                tiny.rlim_cur = 16;
                require(setrlimit(RLIMIT_FSIZE, &tiny) == 0, "could not limit writes");
            }
            ~Limit() { setrlimit(RLIMIT_FSIZE, &old); }
        } limit;
#endif
        try { writer.append(xyz, nullptr); writer.finish(); }
        catch (const std::exception&) { failed = true; }
    }
    require(failed && read(path) == original, "write failure changed original file bytes");
    puts("PASS staging write failure leaves original bytes intact");
}

void check_replace_failure(const fs::path& path) {
#ifdef _WIN32
    const auto original = fixture(path);
    auto doc = open(path);
    hide(doc, 0);
    const HANDLE held = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                    nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    require(held != INVALID_HANDLE_VALUE, "could not deny replacement of destination");
    bool failed = false;
    try { doc.save(0, path.string(), nullptr); }
    catch (const fs::filesystem_error&) { failed = true; }
    catch (...) { CloseHandle(held); throw; }
    CloseHandle(held);
    require(failed && read(path) == original, "replace failure changed original file bytes");
    doc.save(0, path.string(), nullptr);
    require(read_ply_points(path.string()).num() == 2, "retry after failed replace lost the row map");
#else
    spirula::PointCloudWriter writer(path.string());
    fs::create_directory(path);
    const auto marker = path / "original.ply";
    const auto original = fixture(marker);
    bool failed = false;
    try { writer.finish(); }
    catch (const fs::filesystem_error&) { failed = true; }
    require(failed && read(marker) == original, "replace failure changed original file bytes");
#endif
    puts("PASS final replace failure preserves destination");
}
}  // namespace

int main() {
    Scratch scratch;
    int failures = 0, index = 0;
    for (const auto f : {check_saves, check_refusal, check_write_failure, check_replace_failure}) {
        try { f(scratch.dir / ("points" + std::to_string(index++) + ".ply")); }
        catch (const std::exception& e) { std::fprintf(stderr, "FAIL %s\n", e.what()); ++failures; }
    }
    return failures ? 1 : 0;
}
