#include "core/PngWrite.h"
#include "data/DataManager.h"
#include "external/stb_image.h"
#include "external/stb_image_write.h"
#include "i18n/catalog/Data.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <regex>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

namespace fs = std::filesystem;
using namespace std::chrono_literals;

namespace {

constexpr int kWidth = 8, kHeight = 8, kSteps = 64;
constexpr std::array<uint8_t, 3> kColors[] = {{17, 83, 241}, {193, 41, 7}};
using ImagePaths = std::array<std::string, 2>;

void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

void write_image(const std::string& path, int index) {
    std::array<uint8_t, kWidth * kHeight * 3> pixels;
    for (size_t i = 0; i < pixels.size(); ++i) pixels[i] = kColors[index][i % 3];
    require(stbi_write_png(path.c_str(), kWidth, kHeight, 3, pixels.data(), kWidth * 3) != 0,
            "could not write RGB fixture");
}

DataManagerConfig manager_config(CacheMode mode) {
    DataManagerConfig cfg;
    cfg.cache_mode = mode;
    cfg.load_masks = cfg.load_depths = cfg.load_normals = false;
    cfg.seed = 42;
    cfg.workers_rgb = 1;
    cfg.prefetch_batches = 1;
    return cfg;
}

DataManager make_manager(const ImagePaths& paths, const DataManagerConfig& cfg,
                         std::vector<int32_t> train, std::vector<int32_t> val = {},
                         int extent = 0, std::vector<std::string> masks = {}) {
    std::vector<float> viewmats(32, 0.0f);
    for (int i = 0; i < 4; ++i) viewmats[i * 5] = viewmats[16 + i * 5] = 1.0f;
    const int width = extent ? extent : kWidth;
    const int height = extent ? extent : kHeight;
    return DataManager(cfg, {0, 0}, {0, 0}, {paths[0], paths[1]}, std::move(masks), {}, {},
        {width, width}, {height, height}, {}, {}, std::move(viewmats),
        {10, 10, 4, 4, 10, 10, 4, 4}, std::vector<float>(16, 0.0f),
        {}, {}, {}, {}, {}, {}, {}, std::move(train), std::move(val));
}

DataManager make_manager(const ImagePaths& paths, CacheMode mode,
                         std::vector<int32_t> train, std::vector<int32_t> val = {}) {
    return make_manager(paths, manager_config(mode), std::move(train), std::move(val));
}

void planar_neighbors(const ImagePaths& paths, CacheMode mode) {
    auto cfg = manager_config(mode);
    std::vector<float> viewmats(80, 0.f);
    for (int i = 0; i < 5; ++i) {
        for (int j = 0; j < 4; ++j) viewmats[16*i + 5*j] = 1.f;
        viewmats[16*i + 3] = 0.1f * i;
    }
    viewmats[16*4 + 10] = -1.f;
    DataManager manager(cfg, {0,0,0,0,0}, {0,0,0,0,0},
        {paths[0],paths[1],paths[0],paths[1],paths[0]}, {}, {}, {},
        std::vector<int32_t>(5,kWidth), std::vector<int32_t>(5,kHeight), {}, {},
        std::move(viewmats), std::vector<float>(20,4.f), std::vector<float>(40,0.f),
        {}, {}, {}, {}, {}, {}, {}, {0,2,3,4}, {1});
    DecodedBatch out;
    require(manager.fetch_planar_neighbor(0,1,0,out) && out.indices[0] == 2,
            "held-out nearest view selected");
    for (int step = 0; step < 32; ++step) {
        require(manager.fetch_planar_neighbor(0,4,step,out), "missing training neighbor");
        require(out.indices[0] == 2 || out.indices[0] == 3, "invalid training neighbor");
    }
    require(!manager.fetch_planar_neighbor(1,4,0,out), "held-out reference accepted");
    require(!manager.fetch_planar_neighbor(4,4,0,out), "opposite view accepted");
}

void planar_neighbor_lenses(const ImagePaths& paths, CacheMode mode) {
    std::vector<float> viewmats(64, 0.f);
    for (int i = 0; i < 4; ++i) {
        for (int j = 0; j < 4; ++j) viewmats[16*i + 5*j] = 1.f;
        viewmats[16*i + 3] = 0.1f * i;
    }
    auto load = [&](std::vector<int32_t> models, std::vector<int32_t> tiers) {
        return DataManager(manager_config(mode), std::move(models), std::move(tiers),
            {paths[0],paths[1],paths[0],paths[1]}, {}, {}, {},
            std::vector<int32_t>(4,kWidth), std::vector<int32_t>(4,kHeight), {}, {},
            viewmats, std::vector<float>(16,4.f), std::vector<float>(32,0.01f),
            {}, {}, {}, {}, {}, {}, {}, {0,1,2,3}, {});
    };
    const int pinhole = int(CameraModelType::PINHOLE), fisheye = int(CameraModelType::FISHEYE);
    DecodedBatch out;
    auto mixed = load({fisheye,pinhole,fisheye,fisheye}, {2,2,1,2});
    for (int step = 0; step < 8; ++step)
        require(mixed.fetch_planar_neighbor(0,4,step,out) && out.indices[0] == 3 &&
                out.model == CameraModelType::FISHEYE &&
                out.distortion == CameraDistortionType::ThinPrism && out.dist_coeffs.size() >= 8,
                "neighbor with another lens selected");
    auto panorama = load(std::vector<int32_t>(4,int(CameraModelType::EQUIRECTANGULAR)), {0,0,0,0});
    require(!panorama.fetch_planar_neighbor(0,4,0,out), "panorama accepted");
}

DataManagerConfig fetch_config() {
    auto cfg = manager_config(CacheMode::DISK);
    cfg.fetch_only = true;
    return cfg;
}

template<typename Load>
std::string load_error(Load load) {
    try {
        load();
    } catch (const std::runtime_error& e) {
        return e.what();
    }
    throw std::runtime_error("broken PNG unexpectedly loaded");
}

int64_t utc_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

int64_t check_png_error(const std::string& message, const std::string& path, int index,
                        const std::string& modality, const std::string& op,
                        const std::string& decoder, bool report = false, int open_errno = ENOENT) {
    namespace dmsg = spirula::i18n::msg::data;
    const bool missing = op == "open" && open_errno == ENOENT;
    const auto prefix = spirula::i18n::format(missing ? dmsg::file_gone : dmsg::file_unreadable, {path});
    require(message.compare(0, prefix.size(), prefix) == 0, "wrong localized PNG error prefix");
    const auto suffix = message.substr(prefix.size());
    static const std::regex fields(
        R"( \[png utc_ms=([0-9]+) index=([0-9]+) modality=(rgb8|rgb16|mask|alpha) op=([a-z_]+))"
        R"( requested=([0-9]+|unknown) received=([0-9]+|unknown) callback_bytes=([0-9]+))"
        R"png( errno=([0-9]+|unknown) doserrno=([0-9]+|unknown) decoder="([^"]+)"\])png");
    std::smatch m;
    require(suffix.size() <= 512 &&
            std::all_of(suffix.begin(), suffix.end(), [](char c) { return c >= ' ' && c <= '~'; }) &&
            std::regex_match(suffix, m, fields), "malformed PNG diagnostic suffix");
    if (report) std::printf("%s\n", suffix.c_str());
    require(m[2] == std::to_string(index) && m[3] == modality && m[4] == op && m[10] == decoder,
            "wrong PNG diagnostic index, modality, operation or decoder");
    const auto bytes = std::stoull(m[7].str());
    if (op == "read" || op == "short_read") {
        require(m[5] != "unknown" && m[6] != "unknown", "missing read byte counts");
        const auto received = std::stoull(m[6].str());
        require(received < std::stoull(m[5].str()) && bytes >= received && bytes != 0,
                "invalid partial read byte counts");
        if (op == "read") require(bytes > received, "locked read did not follow successful reads");
    } else {
        require(m[5] == "unknown" && m[6] == "unknown", "unexpected callback counts");
        require((bytes == 0) == (op == "open"), "wrong cumulative callback bytes");
    }
    if (op == "open") {
        require(m[8] == std::to_string(open_errno), "wrong open errno");
#ifdef _MSC_VER
        require(m[9] == std::to_string(missing ? ERROR_FILE_NOT_FOUND : ERROR_SHARING_VIOLATION),
                "wrong open doserrno");
#endif
    } else if (op == "read") {
#ifdef _MSC_VER
        require(m[8] == std::to_string(EACCES), "read did not capture EACCES");
        require(m[9] == std::to_string(ERROR_LOCK_VIOLATION), "read lost ERROR_LOCK_VIOLATION");
#else
        require(m[8] != "unknown" && std::stoull(m[8].str()) != 0, "read lost errno");
#endif
    } else {
        require(m[8] == "unknown" && m[9] == "unknown", "decoder retained stale I/O errors");
    }
#ifndef _MSC_VER
    require(m[9] == "unknown", "decoder reported unavailable doserrno");
#endif
    return std::stoll(m[1].str());
}

void check_batch(const DecodedBatch& batch, int index) {
    require(batch.indices.size() == 1 && batch.indices[0] == index,
            "batch did not contain exactly the expected camera");
    require(batch.width == kWidth && batch.height == kHeight && batch.num == 1 &&
            batch.rgb_dtype == PixelDType::UINT8 && batch.rgb_buffer.size() == kWidth * kHeight * 3,
            "unexpected batch shape or dtype");
    for (size_t i = 0; i < batch.rgb_buffer.size(); ++i)
        require(batch.rgb_buffer[i] == kColors[index][i % 3], "wrong RGB bytes");
}

void check_step(DataManager& manager, int index) {
    const auto& step = manager.next_train_step();
    require(step.subs.size() == 1 && step.subs.front(), "expected one training sub-batch");
    check_batch(*step.subs.front(), index);
}

template<typename Scenario>
void run_watched(const char* name, Scenario scenario) {
    std::mutex mu;
    std::condition_variable cv;
    std::atomic<int> steps{0};
    bool done = false;
    std::exception_ptr error;
    std::thread consumer([&] {
        try {
            scenario(steps);
        } catch (...) {
            error = std::current_exception();
        }
        {
            std::lock_guard<std::mutex> lock(mu);
            done = true;
        }
        cv.notify_one();
    });
    {
        std::unique_lock<std::mutex> lock(mu);
        if (!cv.wait_for(lock, 5s, [&] { return done; })) {
            std::fprintf(stderr, "FAIL %s: deadline after %d completed train steps\n", name, steps.load());
            std::fflush(stderr);
            std::_Exit(1);
        }
    }
    consumer.join();
    if (error) {
        try {
            std::rethrow_exception(error);
        } catch (const std::exception& e) {
            throw std::runtime_error(std::string(name) + ": " + e.what());
        }
    }
    std::printf("PASS %s (%d completed train steps)\n", name, steps.load());
    std::fflush(stdout);
}

void train(const ImagePaths& paths, CacheMode mode, bool holdout, std::atomic<int>& steps) {
    auto manager = make_manager(paths, mode, {0}, holdout ? std::vector<int32_t>{1} : std::vector<int32_t>{});
    for (int i = 0; i < kSteps; ++i) {
        check_step(manager, 0);
        ++steps;
    }
    if (holdout) {
        DecodedBatch batch;
        manager.fetch_one(1, batch);
        check_batch(batch, 1);
    }
}

std::string wait_for_data_error(DataManager& manager) {
    std::string message;
    while ((message = manager.data_error()).empty()) std::this_thread::yield();
    return message;
}

void full_queue_teardown(const ImagePaths& paths) {
    int second;
    {
        auto cpu = make_manager(paths, CacheMode::CPU, {0, 1});
        cpu.next_train_step();
        second = cpu.next_train_batch().indices.at(0);
    }
    const std::string displaced = paths.at(second) + ".moved";
    fs::rename(paths.at(second), displaced);
    {
        auto disk = make_manager(paths, CacheMode::DISK, {0, 1});
        // Only one worker: it cannot fault on the second image until it has filled the ready queue.
        check_png_error(wait_for_data_error(disk), paths.at(second), second, "rgb8", "open", "unknown");
    }
    fs::rename(displaced, paths.at(second));
}

void missing_file(const ImagePaths& paths, bool retry, std::atomic<int>& steps) {
    const std::string displaced = paths[0] + ".moved";
    fs::rename(paths[0], displaced);
    {
        const auto started = utc_ms();
        auto disk = make_manager(paths, CacheMode::DISK, {0});
        const auto original = wait_for_data_error(disk);
        const auto observed = utc_ms();
        const auto fault_time = check_png_error(original, paths[0], 0, "rgb8", "open", "unknown", retry);
        require(fault_time >= started && fault_time <= observed, "worker timestamp is not the capture time");
        std::this_thread::sleep_for(30ms);
        bool parked = false;
        try {
            disk.next_train_step();
        } catch (const DataDecodeError& e) {
            require(original == e.what() && original == disk.data_error(), "parked error was rewritten");
            require(check_png_error(e.what(), paths[0], 0, "rgb8", "open", "unknown") == fault_time,
                    "parked error timestamp changed during consumption");
            parked = true;
        }
        require(parked, "missing RGB file did not park the worker");
        if (retry) fs::rename(displaced, paths[0]);
        disk.resolve_data_error(retry);
        if (retry) {
            check_step(disk, 0);
            ++steps;
        } else {
            bool closed = false;
            try {
                disk.next_train_step();
            } catch (const DataDecodeError&) {
                throw std::runtime_error("aborted decode is still parked");
            } catch (const std::runtime_error&) {
                closed = true;
            }
            require(closed, "abort left a training step available");
        }
    }
    if (!retry) fs::rename(displaced, paths[0]);
}

// Training over: the decoded steps drain, then the queue is closed; a held-out fetch still decodes.
void stopped_prefetch(const ImagePaths& paths, std::atomic<int>& steps) {
    auto manager = make_manager(paths, CacheMode::DISK, {0}, {1});
    check_step(manager, 0);
    ++steps;
    manager.stop_prefetch();
    manager.stop_prefetch();
    bool closed = false;
    for (int i = 0; i < kSteps && !closed; ++i) {
        try {
            manager.next_train_step();
        } catch (const std::runtime_error&) {
            closed = true;
        }
    }
    require(closed, "training steps still arrived after stop_prefetch");
    DecodedBatch batch;
    manager.fetch_one(1, batch);
    check_batch(batch, 1);
}

// Masks of 0 or 255 for both images; `cut_out` trains masked pixels as empty.
DataManager make_masked_manager(const ImagePaths& paths, const ImagePaths& masks, CacheMode mode,
                                bool cut_out, std::vector<int32_t> train, std::vector<int32_t> val) {
    auto cfg = manager_config(mode);
    cfg.load_masks = true;
    cfg.segment_masks = cut_out;
    return make_manager(paths, cfg, std::move(train), std::move(val), 0, {masks[0], masks[1]});
}

void write_mask(const std::string& path, uint8_t value) {
    std::array<uint8_t, kWidth * kHeight> pixels;
    pixels.fill(value);
    require(stbi_write_png(path.c_str(), kWidth, kHeight, 1, pixels.data(), kWidth) != 0,
            "could not write mask fixture");
}

void write_png(const std::string& path, const std::vector<uint8_t>& bytes) {
    require(!bytes.empty(), "empty PNG fixture");
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()), (std::streamsize)bytes.size());
    out.close();
    require(bool(out), "could not write PNG fixture");
}

void bad_png_files(const ImagePaths& paths, const fs::path& dir) {
    const std::string broken = (dir / "malformed.png").string();
    auto bad_paths = paths;
    bad_paths[1] = broken;
    check_png_error(load_error([&] { make_manager(bad_paths, CacheMode::CPU, {0, 1}); }),
                    broken, 1, "rgb8", "open", "unknown");

    std::array<uint8_t, kWidth * kHeight * 3> pixels;
    for (size_t i = 0; i < pixels.size(); ++i) pixels[i] = kColors[1][i % 3];
    const auto valid = png::encode(pixels.data(), kWidth, kHeight, 3, 8);
    constexpr size_t ihdr_end = 33, idat_data = ihdr_end + 8;
    require(valid.size() > idat_data + 16, "invalid encoded PNG fixture");
    std::vector<uint8_t> critical(valid.begin(), valid.begin() + ihdr_end);
    png::detail::chunk(critical, "ZzZZ", nullptr, 0);
    critical.insert(critical.end(), valid.begin() + ihdr_end, valid.end());
    write_png(broken, critical);

    auto manager = make_manager(bad_paths, fetch_config(), {0}, {1});
    DecodedBatch batch;
    auto fetch_error = [&] { return load_error([&] { manager.fetch_one(1, batch); }); };
    check_png_error(fetch_error(), broken, 1, "rgb8", "decode", "unknown PNG chunk", true);

    const std::string truncated = (dir / "truncated.png").string();
    const std::vector<uint8_t> short_idat(valid.begin(), valid.begin() + idat_data + 1);
    write_png(truncated, short_idat);
    auto short_manager = make_manager({truncated, paths[1]}, fetch_config(), {1}, {0});
    std::promise<void> ready;
    auto go = ready.get_future();
    auto parallel = std::async(std::launch::async, [&] {
        go.wait();
        DecodedBatch other;
        return load_error([&] { short_manager.fetch_one(0, other); });
    });
    ready.set_value();
    check_png_error(fetch_error(), broken, 1, "rgb8", "decode", "unknown PNG chunk");
    check_png_error(parallel.get(), truncated, 0, "rgb8", "short_read", "outofdata");

    std::vector<uint8_t> reserved(valid.begin(), valid.begin() + ihdr_end);
    const uint8_t zlib[] = {0x78, 0x01, 0x07, 0, 0, 0, 1};  // final DEFLATE block, reserved type 3
    png::detail::chunk(reserved, "IDAT", zlib, sizeof zlib);
    png::detail::chunk(reserved, "IEND", nullptr, 0);
    write_png(broken, reserved);
    errno = EIO;
#ifdef _MSC_VER
    _set_doserrno(ERROR_LOCK_VIOLATION);
#endif
    check_png_error(fetch_error(), broken, 1, "rgb8", "decode", "unspecified");

    write_png(broken, short_idat);
    manager.prefetch_one(1);
    check_png_error(fetch_error(), broken, 1, "rgb8", "short_read", "outofdata", true);
    manager.prefetch_one(1);
    manager.fetch_one(0, batch);
    check_batch(batch, 0);

    manager.prefetch_one(1);
    manager.prefetch_one(-1);  // Join without replacing the failed result for index 1.
    require(valid.size() < 128, "fixture must hit an ordinary short refill at EOF");
    write_png(broken, valid);
    manager.fetch_one(1, batch);
    check_batch(batch, 1);
}

#ifdef _WIN32
void interrupted_png_read(const fs::path& dir) {
    constexpr int extent = 256;
    constexpr DWORD ihdr_end = 33, chunk_header = 8, chunk_overhead = 12;
    constexpr DWORD ancillary_size = 2u << 20, idat_lock_in_payload = 64u << 10;
    const auto locked = dir / "locked.png";
    const auto path = locked.string();
    std::vector<uint8_t> pixels(size_t(extent) * extent * 3);
    for (size_t i = 0; i < pixels.size(); ++i) pixels[i] = kColors[1][i % 3];
    const auto encoded = png::encode(pixels.data(), extent, extent, 3, 8, 0);
    // The encoder emits one IDAT after IHDR, followed by its CRC and an empty IEND.
    require(encoded.size() > ihdr_end + chunk_header + idat_lock_in_payload + 4 + chunk_overhead,
            "PNG IDAT does not reach the byte-range lock");
    {
        std::vector<uint8_t> fixture;
        fixture.reserve(encoded.size() + ancillary_size + chunk_overhead);
        fixture.insert(fixture.end(), encoded.begin(), encoded.begin() + ihdr_end);
        const std::vector<uint8_t> ancillary(ancillary_size, 0);
        png::detail::chunk(fixture, "spRL", ancillary.data(), ancillary.size());
        fixture.insert(fixture.end(), encoded.begin() + ihdr_end, encoded.end());
        write_png(path, fixture);
    }

    HANDLE handle = CreateFileW(locked.c_str(), GENERIC_READ,
                                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    require(handle != INVALID_HANDLE_VALUE, "could not open read-only lock handle");
    const std::unique_ptr<void, decltype(&CloseHandle)> file(handle, CloseHandle);
    OVERLAPPED region{};
    region.Offset = ihdr_end + chunk_header + ancillary_size / 2;
    require(LockFileEx(file.get(), LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY,
                       0, 1, 0, &region) != 0, "could not lock PNG ancillary byte");

    {
        int w = 0, h = 0, channels = 0;
        const std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> original(
            stbi_load(path.c_str(), &w, &h, &channels, 3), stbi_image_free);
        require(original && w == extent && h == extent && channels == 3 &&
                std::equal(pixels.begin(), pixels.end(), original.get()),
                "stbi_load did not skip the locked ancillary byte");
    }
    auto manager = make_manager({path, path}, fetch_config(), {0}, {1}, extent);
    DecodedBatch batch;
    auto check_fetch = [&](const char* message) {
        manager.fetch_one(1, batch);
        require(batch.indices == std::vector<int32_t>{1} && batch.width == extent && batch.height == extent &&
                batch.rgb_dtype == PixelDType::UINT8 && batch.rgb_buffer == pixels, message);
    };
    check_fetch("held-out RGB fetch did not skip the locked ancillary byte");
    require(UnlockFileEx(file.get(), 0, 1, 0, &region) != 0, "could not unlock PNG ancillary byte");

    region = {};
    region.Offset = ihdr_end + ancillary_size + chunk_overhead + chunk_header + idat_lock_in_payload;
    require(LockFileEx(file.get(), LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY,
                       0, 1, 0, &region) != 0, "could not lock PNG IDAT byte");
    const auto read_error = load_error([&] { manager.fetch_one(1, batch); });
    check_png_error(read_error, path, 1, "rgb8", "read", "outofdata", true);
    require(UnlockFileEx(file.get(), 0, 1, 0, &region) != 0, "could not unlock PNG IDAT byte");
    check_fetch("held-out RGB pixels did not recover after unlocking");
}
#endif

void png_pixels_and_masks(const fs::path& dir) {
    const auto rgb16_path = dir / "rgb16.png";
    const ImagePaths paths{(dir / "alpha.png").string(), rgb16_path.string()};
    const auto mask = (dir / "explicit.png").string();
    std::array<uint8_t, kWidth * kHeight * 4> rgba;
    std::array<uint16_t, kWidth * kHeight * 3> rgb16;
    for (size_t i = 0; i < rgba.size() / 4; ++i) {
        for (size_t c = 0; c < 3; ++c) {
            rgba[i * 4 + c] = kColors[0][c];
            rgb16[i * 3 + c] = uint16_t(258 * kColors[1][c] + i);
        }
        rgba[i * 4 + 3] = i % 2 ? 255 : 0;
    }
    require(stbi_write_png(paths[0].c_str(), kWidth, kHeight, 4, rgba.data(), 4 * kWidth) != 0,
            "could not write RGBA fixture");
    write_png(paths[1], png::encode(rgb16.data(), kWidth, kHeight, 3, 16));
    write_mask(mask, 255);
    auto cfg = fetch_config();
    cfg.load_masks = true;
    cfg.alpha_masks = {1, 0};
    auto manager = make_manager(paths, cfg, {0}, {1}, 0, {"", mask});
    DecodedBatch batch;
    manager.fetch_one(0, batch);
    check_batch(batch, 0);
    require(batch.mask_width == kWidth && batch.mask_height == kHeight &&
            batch.mask_buffer.size() == kWidth * kHeight, "wrong alpha mask shape");
    for (size_t i = 0; i < batch.mask_buffer.size(); ++i)
        require(batch.mask_buffer[i] == (i % 2), "wrong alpha mask pixel");

#ifdef _WIN32
    {
        // Deny sharing only after the manager has probed the RGB16 header.
        HANDLE handle = CreateFileW(rgb16_path.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
        require(handle != INVALID_HANDLE_VALUE, "could not deny read sharing on RGB16 fixture");
        const std::unique_ptr<void, decltype(&CloseHandle)> file(handle, CloseHandle);
        check_png_error(load_error([&] { manager.fetch_one(1, batch); }),
                        paths[1], 1, "rgb16", "open", "unknown", true, EACCES);
    }
#endif

    const auto moved = mask + ".moved";
    fs::rename(mask, moved);
    check_png_error(load_error([&] { manager.fetch_one(1, batch); }), mask, 1, "mask", "open", "unknown");
    fs::rename(moved, mask);
    manager.fetch_one(1, batch);
    require(batch.indices == std::vector<int32_t>{1} && batch.width == kWidth && batch.height == kHeight &&
            batch.rgb_dtype == PixelDType::UINT16 && batch.rgb_buffer.size() == sizeof rgb16 &&
            std::memcmp(batch.rgb_buffer.data(), rgb16.data(), sizeof rgb16) == 0, "wrong RGB16 pixels");
    require(batch.mask_width == kWidth && batch.mask_height == kHeight &&
            batch.mask_buffer == std::vector<uint8_t>(kWidth * kHeight, 1), "wrong explicit mask pixels");
}

void progressive_png(const ImagePaths& paths, const fs::path& dir, std::atomic<int>& steps) {
    const auto gradient = (dir / "gradient.png").string();
    std::array<uint8_t, kWidth * kHeight * 3> pixels;
    for (int y = 0; y < kHeight; ++y)
        for (int x = 0; x < kWidth; ++x) {
            const auto i = (y * kWidth + x) * 3;
            pixels[i] = uint8_t(20 * x);
            pixels[i + 1] = uint8_t(20 * y);
            pixels[i + 2] = 7;
        }
    require(stbi_write_png(gradient.c_str(), kWidth, kHeight, 3, pixels.data(), 3 * kWidth) != 0,
            "could not write gradient PNG fixture");
    auto cfg = manager_config(CacheMode::DISK);
    cfg.cache_downscaled_images = false;
    cfg.resolution_stages = {{0, 2}, {1, 1}};
    auto manager = make_manager({gradient, paths[1]}, cfg, {0});
    int halves = 0;
    for (int n = 0; n < 8; ++n, ++steps) {
        const auto& batch = manager.next_train_batch();
        const int d = batch.resolution_divisor;
        require(d == 1 || d == 2, "wrong progressive divisor");
        halves += d == 2;
        require(batch.width == kWidth / d && batch.height == kHeight / d &&
                batch.rgb_dtype == PixelDType::UINT8 &&
                batch.rgb_buffer.size() == size_t(batch.width * batch.height * 3), "wrong progressive RGB shape");
        for (int y = 0; y < batch.height; ++y)
            for (int x = 0; x < batch.width; ++x) {
                const auto* p = batch.rgb_buffer.data() + (y * batch.width + x) * 3;
                require(std::abs(p[0] - (20 * x * d + 10 * (d - 1))) <= d - 1 &&
                        std::abs(p[1] - (20 * y * d + 10 * (d - 1))) <= d - 1 && p[2] == 7,
                        "wrong progressive RGB pixels");
            }
    }
    require(halves == 1, "did not load both progressive PNG resolutions");
}

// Image 0's mask keeps nothing, image 1's everything; then a held-out image that keeps nothing.
void empty_masks(const ImagePaths& paths, const fs::path& dir, CacheMode mode, std::atomic<int>& steps) {
    const ImagePaths masks{(dir / "empty.png").string(), (dir / "full.png").string()};
    write_mask(masks[0], 0);
    write_mask(masks[1], 255);
    {
        auto manager = make_masked_manager(paths, masks, mode, false, {0, 1}, {});
        for (int i = 0; i < 8; ++i, ++steps) manager.next_train_step();
        require(manager.take_empty_masks() == std::vector<int32_t>{0},
                "the fully masked training image was not reported, or the kept one was");
        for (int i = 0; i < 8; ++i, ++steps) manager.next_train_step();
        require(manager.take_empty_masks().empty(), "a fully masked image was reported twice");
    }
    {
        auto manager = make_masked_manager(paths, masks, mode, true, {0, 1}, {});
        for (int i = 0; i < 8; ++i, ++steps) manager.next_train_step();
        require(manager.take_empty_masks().empty(), "a cut-out image trains as empty, not nothing");
    }
    {
        const ImagePaths swapped{masks[1], masks[0]};
        auto manager = make_masked_manager(paths, swapped, mode, false, {0}, {1});
        for (int i = 0; i < 8; ++i, ++steps) manager.next_train_step();
        DecodedBatch batch;
        manager.fetch_one(1, batch);
        require(manager.take_empty_masks().empty(), "a held-out image was reported as training");
    }
}

// CPU batch slots are reused without clearing, so a row whose image has no
// normal map must come back zero after its slot held one that had.
void reused_rows(const ImagePaths& paths, const fs::path& dir, std::atomic<int>& steps) {
    const std::string normal = (dir / "normal.png").string();
    write_image(normal, 0);
    DataManagerConfig cfg;
    cfg.load_masks = cfg.load_depths = false;
    cfg.seed = 42;
    std::vector<float> viewmats(32, 0.0f);
    for (int i = 0; i < 4; ++i) viewmats[i * 5] = viewmats[16 + i * 5] = 1.0f;
    DataManager manager(cfg, {0, 0}, {0, 0}, {paths[0], paths[1]}, {}, {}, {normal, ""},
        {kWidth, kWidth}, {kHeight, kHeight}, {}, {}, std::move(viewmats),
        {10, 10, 4, 4, 10, 10, 4, 4}, std::vector<float>(16, 0.0f),
        {}, {}, {}, {}, {}, {}, {}, {0, 1}, {});
    std::map<const uint8_t*, int32_t> held;   // slot -> the image it last held
    bool reused = false;
    for (int i = 0; i < kSteps; ++i, ++steps) {
        const DecodedBatch& b = *manager.next_train_step().subs.at(0);
        const int32_t index = b.indices.at(0);
        check_batch(b, index);
        require(b.normal_buffer.size() == kWidth * kHeight * 3, "expected a normal row");
        for (size_t k = 0; k < b.normal_buffer.size(); ++k)
            require(b.normal_buffer[k] == (index == 0 ? kColors[0][k % 3] : 0),
                    index == 0 ? "wrong normal bytes" : "a row without a normal map kept stale bytes");
        const auto it = held.find(b.normal_buffer.data());
        reused |= index == 1 && it != held.end() && it->second == 0;
        held[b.normal_buffer.data()] = index;
    }
    require(reused, "no slot went from an image with a normal map to one without");
}

}  // namespace

int main() {
    fs::path dir;
    try {
        auto path = fs::temp_directory_path() / ("spirula-data-manager-validation-" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()));
        require(fs::create_directory(path), "could not create fixture directory");
        dir = std::move(path);
        const ImagePaths paths{(dir / "train.png").string(), (dir / "holdout.png").string()};
        write_image(paths[0], 0);
        write_image(paths[1], 1);
        planar_neighbors(paths, CacheMode::CPU);
        planar_neighbors(paths, CacheMode::DISK);
        planar_neighbor_lenses(paths, CacheMode::CPU);
        planar_neighbor_lenses(paths, CacheMode::DISK);
        run_watched("CPU with holdout", [&](auto& steps) { train(paths, CacheMode::CPU, true, steps); });
        run_watched("DISK without holdout", [&](auto& steps) { train(paths, CacheMode::DISK, false, steps); });
        run_watched("full-queue teardown", [&](auto&) { full_queue_teardown(paths); });
        run_watched("missing-file retry", [&](auto& steps) { missing_file(paths, true, steps); });
        run_watched("missing-file abort", [&](auto& steps) { missing_file(paths, false, steps); });
        run_watched("PNG decode diagnostics and indexed retry", [&](auto&) { bad_png_files(paths, dir); });
#ifdef _WIN32
        run_watched("Windows PNG read interruption", [&](auto&) { interrupted_png_read(dir); });
#endif
        run_watched("PNG pixels and masks", [&](auto&) { png_pixels_and_masks(dir); });
        run_watched("progressive PNG without disk cache", [&](auto& steps) { progressive_png(paths, dir, steps); });
        run_watched("DISK with holdout", [&](auto& steps) { train(paths, CacheMode::DISK, true, steps); });
        run_watched("DISK stopped prefetch", [&](auto& steps) { stopped_prefetch(paths, steps); });
        run_watched("CPU fully masked", [&](auto& steps) { empty_masks(paths, dir, CacheMode::CPU, steps); });
        run_watched("DISK fully masked", [&](auto& steps) { empty_masks(paths, dir, CacheMode::DISK, steps); });
        run_watched("CPU reused rows", [&](auto& steps) { reused_rows(paths, dir, steps); });
        fs::remove_all(dir);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "FAIL %s\n", e.what());
        std::error_code ec;
        if (!dir.empty()) fs::remove_all(dir, ec);
        return 1;
    }
    return 0;
}
