// The disk plan's arithmetic, the per-dataset scratch folder, a sort that consumes its source,
// and what a failed write says: the file, the size, the room left and the system's reason.
#include "dense/Clouds.h"
#include "dense/ConfigFields.h"
#include "dense/DiskPlan.h"
#include "dense/ExternalSort.h"

#include <cerrno>
#include <chrono>
#include <cstdio>
#include <stdexcept>

namespace fs = std::filesystem;
using namespace spirula::dense;

namespace {
void require(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }
}

int main() {
    const auto root = fs::temp_directory_path() /
        ("spirula-disk-plan-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    try {
        fs::create_directories(root);
        {
            // The 1,900-view capture this was calibrated on: 1280 x 1280 cells, 2,761 pairs, 103 GB of surfaces.
            DiskPlanInput in;
            in.cells = 1280ull * 1280; in.references = 1900; in.open_directions = 100;
            in.new_pairs = 2761; in.prediction_bytes = 24 + in.cells * 6 * 4 * 2;
            const DiskPlan plan = plan_disk(in);
            const double gb = 1e9;
            require(plan.surfaces / gb > 103 && plan.surfaces / gb < 160, "planned surfaces are not near the measured 103 GB");
            require(plan.predictions / gb > 210 && plan.predictions / gb < 225, "planned predictions are not the measured 217 GB");
            require(plan.kept > plan.surfaces && plan.fusion > plan.surfaces && plan.fusion == fusion_disk_bytes(plan.surfaces),
                    "kept references or fusion are not sized from the surfaces");
            require(plan.peak() == plan.predictions + plan.kept + plan.surfaces + plan.fusion && plan.required() == plan.surfaces + plan.fusion,
                    "the peak does not add what coexists");
            auto more = in; more.open_directions = 100000;
            require(plan_disk(more).peak() > plan.peak() && plan_disk(more).required() == plan_disk(more).surfaces + plan_disk(more).tiles,
                    "open tiles past fusion's need do not raise the peak");
            auto cached = in; cached.new_pairs = 0;
            require(plan_disk(cached).predictions == 0 && plan_disk(cached).required() == plan.required(), "cached pairs still count as new");
            auto tracked = in; tracked.tracks = true;
            require(plan_disk(tracked).surfaces > plan.surfaces && plan_disk(tracked).kept > plan.kept, "point tracks cost nothing");
            auto sampled = in; sampled.samples = 10000;
            require(plan_disk(sampled).surfaces < plan.surfaces / 50, "sampled references are planned at the grid's size");
            auto coarse = in; coarse.cells /= 4;
            require(plan_disk(coarse).surfaces * 4 <= plan.surfaces + 4 * 104 && plan_disk(coarse).tiles * 4 <= plan.tiles + 4 * 104,
                    "a stride of two does not quarter the plan");
        }
        {
            const auto data_a = root / "captures" / "site", data_b = root / "other" / "site";
            fs::create_directories(data_a); fs::create_directories(data_b); fs::create_directories(root / "scratch");
            const auto inside = scratch_root(data_a.string(), "");
            require(inside == work_root(resolved_dataset(data_a.string()).string()), "no temporary folder moved the work files");
            const auto a = scratch_root(data_a.string(), (root / "scratch").string()), b = scratch_root(data_b.string(), (root / "scratch").string());
            require(a != b && a.parent_path() == b.parent_path() && a.parent_path() == fs::weakly_canonical(root / "scratch"),
                    "two datasets with one leaf name share a scratch folder");
            require(a == scratch_root((data_a / ".").string(), (root / "scratch" / ".").string()) && has(a.filename().string(), "site"),
                    "one dataset spelled two ways has two scratch folders");
            DenseConfig config;
            config.temp_dir = (root / "scratch").string();
            DenseConfig read;
            read_config(read, json_parse(config_json(config)));
            require(read.temp_dir == config.temp_dir && has(config_json(DenseConfig{}), "\"temp_dir\""), "temp_dir does not round trip");
        }
        {
            struct Row { uint64_t key, ordinal; };
            const auto source = root / "rows.bin", kept = root / "kept.bin", consumed = root / "consumed.bin";
            { std::ofstream out(source, std::ios::binary); for (uint64_t i = 0; i < 5000; ++i) write_disk_record(out, Row{(i * 7919) % 97, i}); }
            auto by_key = [](const Row& a, const Row& b) { return a.key < b.key; };
            external_sort<Row>(source, kept, 64 * sizeof(Row), by_key);
            require(fs::exists(source), "a sort removed a source it was not given");
            SortOptions options; options.fan_in = 8; options.consume_source = true;
            external_sort<Row>(source, consumed, 64 * sizeof(Row), by_key, {}, {}, options);
            require(!fs::exists(source) && spirula::sha256_file(kept.string()) == spirula::sha256_file(consumed.string()),
                    "a sort that consumes its source kept it or sorted differently");
        }
        {
            const auto file = root / "surfaces.bin";
            spirula::BufferedOutputFile output(file, std::ios::binary | std::ios::trunc);
            const uint64_t value[13] = {};
            write_disk_record(output, value); flush_disk_output(output);
            require(output.path() == file, "a buffered file forgot its path");
            // The state a full volume leaves: the stream failed and errno says why.
            output.setstate(std::ios::failbit); errno = ENOSPC;
            std::string message;
            try { write_disk_record(output, value); } catch (const std::exception& error) { message = error.what(); }
            require(has(message, "cannot write 104 bytes to") && has(message, file.string()) && has(message, "104 bytes written") &&
                    has(message, "free on its volume") && has(message, std::strerror(ENOSPC)), "a failed write did not say what, where and why");
            errno = ENOSPC; message.clear();
            try { flush_disk_output(output); } catch (const std::exception& error) { message = error.what(); }
            require(has(message, "cannot finish writing") && has(message, file.string()) && has(message, std::strerror(ENOSPC)),
                    "a failed flush did not name its file and reason");
            std::ofstream plain(root / "plain.bin", std::ios::binary);
            plain.setstate(std::ios::failbit); errno = EIO; message.clear();
            try { write_disk_record(plain, value); } catch (const std::exception& error) { message = error.what(); }
            require(has(message, "104 bytes") && has(message, std::strerror(EIO)), "a failed write to a plain stream lost its reason");
            require(byte_text(900) == "900 bytes" && byte_text(3ull << 20) == "3.0 MiB" && byte_text(5ull << 29) == "2.5 GiB", "byte counts read wrongly");
        }
        std::error_code ignored; fs::remove_all(root, ignored);
        std::printf("PASS disk plan, per-dataset scratch folder, consumed sort source and write failure text\n");
        return 0;
    } catch (const std::exception& error) {
        std::error_code ignored; fs::remove_all(root, ignored);
        std::fprintf(stderr, "FAIL: %s\n", error.what()); return 1;
    }
}
