#include "app/cluster/Streaming.h"

#include "core/AtomicFile.h"
#include "core/HardwareThreads.h"
#include "core/HashLedger.h"
#include "core/PngWrite.h"
#include "core/Sha256.h"
#include "data/DataManager.h"
#include "data/DatasetParser.h"
#include "data/ScenePartition.h"
#include "external/stb_image_write.h"
#include "sfm/core/Exif.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <fstream>
#include <future>
#include <iostream>
#include <mutex>
#include <tuple>

namespace fs = std::filesystem;
namespace stream = spirula::stream_input;
using namespace spirula::cluster;

namespace {
constexpr int W = 16, H = 12;
constexpr const char* rotated = "images/late.jpg";
constexpr const char* left = "images/left/shared.png";
constexpr const char* right = "images/right/shared.png";
constexpr const char* sixteen = "images/16.png";
constexpr const char* indexed = "masks/left/shared.png_7.mask.png";
constexpr std::array<const char*, 4> photos{rotated, left, right, sixteen};

void require(bool good, const std::string& message) {
    if (!good) throw std::runtime_error(message);
}

template<class F>
void refused(F operation, const char* message) {
    try { operation(); }
    catch (const std::exception&) { return; }
    throw std::runtime_error(message);
}

struct Scratch {
    fs::path root = spirula::reserve_file_directory(fs::temp_directory_path() / "spirula-cluster-stream");
    ~Scratch() {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
};

void write_bytes(const fs::path& p, const std::vector<uint8_t>& bytes) {
    require(!bytes.empty(), "empty encoded image fixture");
    fs::create_directories(p.parent_path());
    std::ofstream out(p, std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    out.close();
    require(bool(out), "could not write " + p.string());
}

template<class T>
std::vector<T> pixels(int channels, int offset) {
    std::vector<T> result(static_cast<size_t>(W * H * channels));
    for (size_t i = 0; i < result.size(); ++i)
        result[i] = static_cast<T>(i * 181 + 31 + offset);
    return result;
}

void write_fixture(const fs::path& root) {
    std::vector<uint8_t> jpeg;
    const auto rgb = pixels<uint8_t>(3, 0);
    require(stbi_write_jpg_to_func([](void* buf, void* data, int size) {
        auto& out = *static_cast<std::vector<uint8_t>*>(buf);
        auto* begin = static_cast<const uint8_t*>(data);
        out.insert(out.end(), begin, begin + size);
    }, &jpeg, W, H, 3, rgb.data(), 92) != 0, "could not encode JPEG fixture");
    // A little-endian EXIF IFD with Orientation=6 and ISO=400.
    const std::vector<uint8_t> exif = {
        'E','x','i','f',0,0, 'I','I',42,0,8,0,0,0, 2,0,
        0x12,1,3,0,1,0,0,0,6,0,0,0, 0x27,0x88,3,0,1,0,0,0,0x90,1,0,0, 0,0,0,0
    };
    require(sfm::jpegInsertApp1(jpeg, exif), "could not add EXIF");
    // Put EXIF beyond a fixed prefix by inserting valid max-size APP2 segments.
    std::vector<uint8_t> side(65537, 0);
    side[0] = 0xff; side[1] = 0xe2; side[2] = 0xff; side[3] = 0xff;
    for (int i = 0; i < 20; ++i) jpeg.insert(jpeg.begin() + 2, side.begin(), side.end());
    write_bytes(root / rotated, jpeg);

    auto rgba = png::encode(pixels<uint8_t>(4, 17).data(), W, H, 4, 8);
    std::vector<uint8_t> ancillary(2u << 20, 0), chunk;
    png::detail::chunk(chunk, "spRL", ancillary.data(), ancillary.size());
    rgba.insert(rgba.begin() + 33, chunk.begin(), chunk.end());  // after IHDR, before IDAT
    write_bytes(root / left, rgba);
    write_bytes(root / right, png::encode(pixels<uint8_t>(4, 48).data(), W, H, 4, 8));
    write_bytes(root / sixteen, png::encode(pixels<uint16_t>(3, 531).data(), W, H, 3, 16));
    write_bytes(root / indexed, png::encode(pixels<uint8_t>(1, 77).data(), W, H, 1, 8));
    write_bytes(root / "masks/late.png", png::encode(pixels<uint8_t>(1, 14).data(), W, H, 1, 8));
    write_bytes(root / "depths/late.png", png::encode(pixels<uint16_t>(1, 561).data(), W, H, 1, 16));
    write_bytes(root / "normals/late.png", png::encode(rgb.data(), W, H, 3, 8));
    write_bytes(root / "images_8/.spirula-downscaled", {'\n'});
    fs::copy_file(root / left, root / "images_8/ignored.png");

    std::ofstream out(root / "transforms.json");
    out << "{\"camera_model\":\"PINHOLE\",\"w\":" << W << ",\"h\":" << H
        << ",\"fl_x\":12,\"fl_y\":12,\"cx\":8,\"cy\":6,\"frames\":[";
    for (size_t i = 0; i < photos.size(); ++i) {
        out << (i ? "," : "") << "{\"file_path\":\"" << photos[i] << '"';
        // EXIF "apply" expects the reconstruction to describe the shown image,
        // not the unturned JPEG stored on disk.
        if (i == 0)
            out << ",\"w\":" << H << ",\"h\":" << W << ",\"cx\":6,\"cy\":8";
        out << ",\"transform_matrix\":[[1,0,0," << i << "],[0,1,0,0],[0,0,1,0],[0,0,0,1]]}";
    }
    out << "]}";
    out.close();
    require(bool(out), "could not write transforms fixture");
}

using Probe = std::tuple<int, int, int, PixelDType, dscache::Format, bool, int,
                         unsigned, double, std::string, std::string, bool, bool>;

Probe probe(const std::string& path, const stream::ImageFacts* facts = nullptr) {
    imagefile::Info info;
    require(probe_image_header(path.c_str(), info), "could not probe " + path);
    int orientation = 1;
    double ev = 0;
    unsigned parts = 0;
    imagefile::DeclaredColor color;
    if (facts) {
        orientation = facts->orientation;
        if (facts->exposure) {
            parts = facts->exposure->parts;
            ev = facts->exposure->ev;
        }
        if (facts->color) color = *facts->color;
    } else {
        const auto exif = sfm::readExif(path);
        orientation = exif.orientation;
        if (sfm::exifExposureEv(exif, ev)) parts = sfm::exifExposureParts(exif);
        imagefile::declared_color_space(path, color);
    }
    return {info.width, info.height, info.channels, probe_training_pixel_dtype(path),
            dscache::format_of(path), image_has_transparency(path), orientation, parts, ev,
            color.format, color.gamut, color.is_linear, color.gamut_known};
}

std::string pixel_hash(const std::vector<uint8_t>& buffer) {
    if (buffer.empty()) return {};
    spirula::Sha256 hash;
    hash.update(buffer.data(), buffer.size());
    return hash.hex();
}

struct Pixels {
    std::array<int, 12> shape;
    std::array<std::string, 4> hashes;
    bool operator==(const Pixels& rhs) const { return shape == rhs.shape && hashes == rhs.hashes; }
};

Pixels pixels(const DecodedBatch& b) {
    return {{b.input_width, b.input_height, static_cast<int>(b.rgb_dtype), b.resolution_divisor,
             b.mask_width, b.mask_height, b.depth_width, b.depth_height, static_cast<int>(b.depth_dtype),
             b.normal_width, b.normal_height, static_cast<int>(b.normal_dtype)},
            {pixel_hash(b.rgb_buffer), pixel_hash(b.mask_buffer), pixel_hash(b.depth_buffer), pixel_hash(b.normal_buffer)}};
}

using PixelTable = std::map<fs::path, Pixels>;

std::unique_ptr<DataManager> manager(const ParsedDataset& ds, const fs::path& root, bool training, bool cache) {
    DataManagerConfig cfg;
    cfg.cache_mode = CacheMode::DISK;
    cfg.fetch_only = !training;
    cfg.seed = 17;
    cfg.prefetch_batches = 1;
    // The streamed pass uses the application's default pools with a one-core
    // allocation. Keep the local pixel baseline's original worker counts.
    if (!stream::active()) cfg.workers_rgb = cfg.workers_depth = cfg.workers_normal = 1;
    cfg.alpha_masks = probe_alpha_masks(ds.image_filenames);
    cfg.exif_quarter_turns = ds.exif_quarter_turns;
    cfg.image_dir = (root / "images").string();
    cfg.cache_downscaled_images = cache;
    cfg.cache_disk_reserve = false;
    cfg.downscale_cache_divisor = cache ? 2 : 0;
    if (training) {
        cfg.resolution_stages = {{0, 4}, {3, 2}};
        cfg.first_step = 3;  // re-open at the resumed progressive stage
    }
    const auto post = bake_post_split(ds, false, false);
    return std::make_unique<DataManager>(cfg, ds.camera_models, ds.camera_distortions, ds.image_filenames,
        ds.mask_filenames, ds.depth_filenames, ds.normal_filenames, ds.widths, ds.heights,
        std::vector<int32_t>{}, std::vector<int32_t>{}, post.viewmats, post.intrins, post.dist_coeffs,
        std::vector<int32_t>{}, std::vector<int32_t>{}, std::vector<float>{},
        std::vector<float>{}, std::vector<float>{}, std::vector<int32_t>{}, std::vector<float>{},
        ds.train_indices, ds.val_indices);
}

PixelTable decode(const ParsedDataset& ds, const fs::path& root, bool training, bool cache) {
    const auto dm = manager(ds, root, training, cache);
    PixelTable result;
    for (int32_t i = 0; i < ds.num_cameras; ++i) {
        DecodedBatch fetch;
        const DecodedBatch* batch;
        if (training) {
            batch = &dm->next_train_batch();
            require(batch->indices.size() == 1 && batch->resolution_divisor == 2,
                    "resumed training did not use the selected progressive stage");
        } else {
            dm->prefetch_one(i);
            dm->fetch_one(i, fetch);
            batch = &fetch;
        }
        const auto key = fs::path(ds.image_filenames[static_cast<size_t>(batch->indices.at(0))]).lexically_relative(root);
        auto image = pixels(*batch);
        require(!image.hashes[0].empty(), "empty RGB decode for " + key.string());
        require(result.emplace(key, std::move(image)).second, "decoded one view twice: " + key.string());
    }
    dm->stop_prefetch();
    return result;
}

void compare_pixels(const PixelTable& local, const PixelTable& remote, const char* pass) {
    require(local.size() == remote.size(), std::string(pass) + ": different view counts");
    for (const auto& [path, expected] : local) {
        const auto it = remote.find(path);
        require(it != remote.end() && it->second == expected,
                std::string(pass) + ": pixel shape, dtype or SHA-256 differs for " + path.string());
    }
}

void stage(const fs::path& src, const fs::path& dst) {
    fs::create_directories(dst.parent_path());
    auto part = dst;
    part += ".part";
    fs::copy_file(src, part);
    fs::last_write_time(part, fs::last_write_time(src));
    fs::rename(part, dst);
}

void concurrent_leases(const fs::path& source, const fs::path& root, const Manifest& files,
                       const ProbeTable& facts) {
    fs::create_directories(root);
    stage(source / right, root / right);  // an original already at the destination is not ours
    std::promise<void> inbound, release;
    auto pending = release.get_future();
    int calls = 0;
    auto input = stream_dataset(root, files, facts, [&](const ManifestEntry& entry) {
        if (entry.path == left && ++calls == 1) {
            inbound.set_value();
            pending.wait();
        }
        const auto path = fs::u8path(entry.path);
        stage(source / path, root / path);
    });
    auto first = std::async(std::launch::async, [&] { return input->ensure_local((root / left).string()); });
    if (inbound.get_future().wait_for(std::chrono::seconds(3)) != std::future_status::ready) {
        release.set_value();
        throw std::runtime_error("no transfer reached the fixture");
    }
    auto same = std::async(std::launch::async, [&] { return input->ensure_local((root / left).string()); });
    auto other = std::async(std::launch::async, [&] { return input->ensure_local((root / rotated).string()); });
    const auto independent = other.wait_for(std::chrono::seconds(3)) == std::future_status::ready;
    release.set_value();
    auto first_lease = first.get(), same_lease = same.get(), other_lease = other.get();
    require(independent, "an unrelated blob stalled behind a blocked transfer");
    require(calls == 1, "overlapping reads transferred one path twice");
    first_lease.reset();
    require(spirula::sha256_file(root / left) == spirula::sha256_file(source / left),
            "the first reader removed another reader's source");
    same_lease.reset();
    require(!fs::exists(root / left), "last reader did not remove its temporary view");
    input->ensure_local((root / right).string()).reset();
    require(fs::exists(root / right), "released a pre-existing original");
    other_lease.reset();
    require(!fs::exists(root / rotated), "other view remained staged after release");

    enum class Delivery { Corrupt, LostAcknowledgement, Good };
    auto delivery = Delivery::Corrupt;
    auto checked = stream_dataset(root, files, facts, [&](const ManifestEntry& entry) {
        const auto path = fs::u8path(entry.path);
        stage(source / path, root / path);
        if (delivery == Delivery::Corrupt)
            std::fstream(root / path, std::ios::in | std::ios::out | std::ios::binary).put('\0');
        if (delivery == Delivery::LostAcknowledgement) throw std::runtime_error("acknowledgement lost");
    });
    refused([&] { checked->ensure_local((root / left).string()); }, "same-sized bad bytes acquired a lease");
    require(!fs::exists(root / left), "unverified temporary source was left on disk");
    delivery = Delivery::LostAcknowledgement;
    refused([&] { checked->ensure_local((root / left).string()); }, "failed delivery acquired a lease");
    require(!fs::exists(root / left), "unacknowledged temporary source was left on disk");
    delivery = Delivery::Good;
    auto reopened = checked->ensure_local((root / left).string());
    require(fs::exists(root / left), "could not reopen a view after bad delivery");
}

std::vector<std::string> region_hashes(const ParsedDataset& ds, const fs::path& out,
                                     const fs::path& cache, bool expect_reuse) {
    const double points[] = {1, 0, -2, 2, 0, -2, 3, 0, -2, 0, 0, -2};
    const uint8_t labels[] = {1, 1, 1, 1};
    bool reused = false;
    const auto masks = spirula::cached_region_masks(ds, points, 4, labels, out.string(),
        false, false, cache.string(), nullptr, nullptr, {}, &reused);
    require(reused == expect_reuse, "region mask cache key did not preserve the source masks");
    std::vector<std::string> result;
    for (const auto& path : masks) {
        auto hash = spirula::sha256_file(path);
        require(!hash.empty(), "could not read generated region mask");
        result.push_back(std::move(hash));
    }
    return result;
}

void parity(const fs::path& source, const fs::path& root, bool fixture) {
    const auto child = root / "inputs";
    fs::create_directories(child);
    spirula::HashLedger hashes(root / "hashes");
    auto files = build_manifest(source, hashes);
    const auto facts = decode_probes(encode_probes(probe_training_files(source, files)));
    files = decode_manifest(encode_manifest(files));
    std::map<std::string, Probe> probes;
    for (const auto& entry : files) {
        const auto path = fs::u8path(entry.path);
        if (entry.role == FileRole::View)
            probes.emplace(entry.path, probe((source / path).string()));
        else stage(source / path, child / path);
        if (fixture) require(path.begin()->string() != "images_8", "marked cache leaked into manifest");
    }
    DatasetParserConfig cfg;
    cfg.probe_image_size = probe_image_size;
    cfg.exif_orientation = "apply";
    if (fixture) cfg.train_resolution_divisor = 2;
    const auto train = parse_dataset(source.string(), cfg, "");
    require(train.num_cameras == (fixture ? 4 : 32), "unexpected fixture view count");
    const auto train_pixels = decode(train, source, true, fixture);
    cfg.split = "eval";  // mode "all" lets the eval consumer reopen every camera
    const auto eval = parse_dataset(source.string(), cfg, "");
    require(eval.num_cameras == train.num_cameras, "eval did not reopen every view");
    const auto eval_pixels = decode(eval, source, false, fixture);
    PixelTable holdout_pixels;
    std::vector<std::string> roi_pixels;
    if (fixture) {
        cfg.eval_mode = "interval";
        cfg.eval_interval = 2;
        const auto holdout = parse_dataset(source.string(), cfg, "");
        require(holdout.num_cameras == 2, "held-out split did not select two cameras");
        holdout_pixels = decode(holdout, source, false, true);
        roi_pixels = region_hashes(train, root / "local-roi-masks", root / "roi-cache", false);
        require(std::get<6>(probes.at(rotated)) == 6 && std::get<7>(probes.at(rotated)) == sfm::kExifIso,
                "local baseline did not read late EXIF orientation and exposure");
        const auto& late = eval_pixels.at(rotated);
        require(late.shape[0] == H / 2 && late.shape[1] == W / 2, "rotated RGB has the wrong shape");
        require(!late.hashes[1].empty(), "rotated view did not decode its mask");
        require(!late.hashes[2].empty(), "rotated view did not decode its depth");
        require(!late.hashes[3].empty(), "rotated view did not decode its normals");
        require(std::get<3>(probes.at(sixteen)) == PixelDType::UINT16 &&
                std::get<5>(probes.at(left)) && !eval_pixels.at(right).hashes[1].empty() &&
                eval_pixels.at(left).hashes[0] != eval_pixels.at(right).hashes[0],
                "16-bit, alpha or same-basename fixture missed");
        concurrent_leases(source, root / "overlap", files, facts);
    }

    int staged = 0;
    std::mutex counter;
    auto input = stream_dataset(child, files, facts, [&](const ManifestEntry& entry) {
        const auto path = fs::u8path(entry.path);
        stage(source / path, child / path);
        std::lock_guard<std::mutex> lock(counter);
        ++staged;
    });
    const unsigned saved_limit = spirula::cpu_thread_limit();
    spirula::set_cpu_thread_limit(1);
    {
        stream::Scope scope(*input);
        for (const auto& [name, expected] : probes) {
            const auto path = child / fs::u8path(name);
            require(!fs::exists(path), "a streamed view was present before fetch: " + name);
            const auto* meta = input->image(path.string());
            require(meta && probe(path.string(), meta) == expected, "metadata differs for " + name);
        }
        if (fixture) {
            const auto found = input->list(child / "images", true);
            require(found.size() == photos.size() &&
                    std::find(found.begin(), found.end(), child / left) != found.end() &&
                    std::find(found.begin(), found.end(), child / right) != found.end(),
                    "manifest listing lost nested photographs of the same name");
            require(*input->files(child / "masks/left") == std::vector<std::string>{"shared.png_7.mask.png"},
                    "manifest did not list the absent indexed RealityScan mask");
            refused([&] { input->reference(child, "images/../transforms.json"); }, "traversing reference accepted");
        }
        cfg.eval_mode = "all";
        cfg.split = "train";
        const auto remote_train = parse_dataset(child.string(), cfg, "");
        require(remote_train.widths == train.widths && remote_train.heights == train.heights &&
                remote_train.exif_quarter_turns == train.exif_quarter_turns, "parser probe results differ");
        if (fixture) {
            require(std::any_of(remote_train.mask_filenames.begin(), remote_train.mask_filenames.end(),
                                [&](const std::string& path) { return fs::path(path) == child / indexed; }),
                    "parser did not resolve absent indexed mask from manifest");
        }
        require(staged == 0, "metadata or dataset parsing downloaded a view");
        compare_pixels(train_pixels, decode(remote_train, child, true, fixture), "progressive training");
        cfg.split = "eval";
        const auto remote_eval = parse_dataset(child.string(), cfg, "");
        compare_pixels(eval_pixels, decode(remote_eval, child, false, fixture), "eval/reopen");
        compare_pixels(eval_pixels, decode(remote_eval, child, false, fixture), "warm eval/reopen");
        if (fixture) {
            cfg.eval_mode = "interval";
            const auto holdout = parse_dataset(child.string(), cfg, "");
            compare_pixels(holdout_pixels, decode(holdout, child, false, true), "held-out eval");
            require(roi_pixels == region_hashes(remote_train, root / "stream-roi-masks", {}, false) &&
                    roi_pixels == region_hashes(remote_train, root / "cached-roi-masks", root / "roi-cache", true),
                    "generated ROI mask pixels differ");
        }
    }
    spirula::set_cpu_thread_limit(saved_limit);
    require(staged >= train.num_cameras, "decode did not request missing views");
    for (const auto& entry : files)
        require(fs::exists(child / fs::u8path(entry.path)) == (entry.role != FileRole::View),
                "a staged view leaked or a startup file was deleted: " + entry.path);
    if (fixture) {
        require(fs::is_regular_file(child / "images_4/.spirula-downscaled") &&
                fs::is_regular_file(child / "images_2/.spirula-downscaled") &&
                fs::is_regular_file(source / left), "derived copies or original did not survive lease release");
    }
    std::cout << "PASS: " << train.num_cameras << " views matched probe and decoded-pixel hashes\n";
}
}  // namespace

int main(int argc, char** argv) {
    try {
        require(argc <= 2, "usage: cluster_stream_test [frozen-32-dataset]");
        Scratch scratch;
        const auto fixture = scratch.root / "local";
        write_fixture(fixture);
        parity(fixture, scratch.root / "generated", true);
        if (argc == 2) parity(fs::canonical(argv[1]), scratch.root / "frozen", false);
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
    return 0;
}
