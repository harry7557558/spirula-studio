#include "core/HardwareThreads.h"
#include "dense/Fusion.h"
#include "dense/DiskTable.h"

#include <chrono>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <thread>

namespace fs = std::filesystem;
using namespace spirula::dense;

namespace {
void require(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
struct Fixture {
    fs::path root = fs::temp_directory_path() /
        ("spirula-fusion-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Fixture() { fs::create_directories(root); }
    ~Fixture() { std::error_code error; fs::remove_all(root,error); }
};
Surface point(double x, double y, double z, double radius = 0.03, bool normal = true) {
    Surface p{}; p.point[0] = x; p.point[1] = y; p.point[2] = z;
    p.normal[2] = normal ? 1 : 0; p.radius = radius; p.support = 3; p.color[0] = 0.4f;
    return p;
}
std::vector<Surface> read(const fs::path& path) {
    std::ifstream input(path,std::ios::binary); std::vector<Surface> output; Surface p;
    while (read_disk_record(input,p)) output.push_back(p);
    return output;
}
}

int main() {
    try {
        Fixture fixture;
        const auto source = fixture.root / "input.bin";
        std::vector<Surface> input;
        for (int i = 0; i < 240; ++i) {
            input.push_back(point(10 + 3 * i + 0.99,0.5,0.5));
            auto p = point(10 + 3 * i + 1.01,0.5,0.5); p.support = 5; p.color[0] = 0.8f; input.push_back(p);
        }
        for (int i = 0; i < 90; ++i) input.push_back(point(-10.1 - 0.7 * i / 90,4.5,0.5,0,false));
        input.push_back(point(-0.01,-0.01,-0.01,1,false)); input.push_back(point(0.01,0.01,0.01,1,false));
        input.push_back(point(0.99,10.5,5)); input.push_back(point(1.01,10.5,5.05,0.01));
        input.push_back(point(0.99,20.5,0.5)); auto rotated = point(1.01,20.5,0.5);
        rotated.normal[0] = 1; rotated.normal[2] = 0; input.push_back(rotated);
        input.push_back(point(0,30.5,0.5,1)); input.push_back(point(0.8,30.5,0.5,1)); input.push_back(point(1.2,30.5,0.5,1));
        for (size_t i = 0; i < input.size(); ++i) input[i].id = i + 1;
        {
            std::ofstream output(source,std::ios::binary);
            for (const auto& p : input) write_disk_record(output,p);
        }
        std::vector<Surface> baseline;
        const unsigned hardware = std::max(1u,spirula::hardware_threads());
        // The small budgets cut the cloud into partitions themselves. The roomy one would hold it in one, so the threads cut it.
        const uint64_t roomy = uint64_t(64) << 20;
        for (auto [name,budget,workers] : {std::tuple{"serial",uint64_t(64 * 1024),1u},
            std::tuple{"parallel",uint64_t(64 * 1024),2u},std::tuple{"spilled",uint64_t(4096),2u},
            std::tuple{"spilled-all",uint64_t(4096),0u},std::tuple{"roomy-serial",roomy,1u},
            std::tuple{"roomy-parallel",roomy,4u},std::tuple{"roomy-all",roomy,0u}}) {
            const auto work = fixture.root / name; fs::create_directories(work);
            const auto output = work / "fused.bin";
            const auto stats = fuse_surfaces(source,output,work,1,budget,workers);
            auto result = read(output);
            require(stats.surfaces == 337 && result.size() == 337,"neighbor fusion duplicated or lost a surface");
            if (std::string(name) == "parallel" && hardware > 1)
                require(stats.workers == 2,"independent fusion partitions were not processed in parallel");
            if (budget == roomy && workers)
                require(stats.workers == std::min(workers,hardware),"fusion's threads followed the memory budget, not the worker count");
            if (baseline.empty()) baseline = result;
            else {
                for (size_t i = 0; i < result.size(); ++i)
                    require(std::memcmp(&baseline[i],&result[i],sizeof(Surface)) == 0,
                        "fusion output changed with worker count or memory budget");
            }
            uint64_t merged = 0, preserved = 0;
            for (const auto& p : result) {
                if (p.point[0] > 10 && p.point[1] == 0.5) {
                    require(p.support == 8 && std::fabs(std::fmod(p.point[0] - 11,3) - 0.0025) < 1e-10 &&
                        std::fabs(p.color[0] - 0.65f) < 1e-7,"boundary owner or support-weighted color was incorrect");
                    ++merged;
                }
                if (p.point[0] < -10) ++preserved;
            }
            require(merged == 240 && preserved == 90,"large incompatible cell or cross-partition boundaries were lost");
            for (const auto& file : fs::directory_iterator(work))
                require(file.path() == output,"successful fusion retained a sorting, partition or table file");
        }
        // Candidate pairs against a count of every pair. One surface to a cell makes every cluster a
        // surface; one normal and radii above the voxel make a pair a candidate within one voxel.
        std::vector<Surface> scattered;
        uint64_t state = 0x9e3779b97f4a7c15ull;
        auto unit = [&] {
            state = state * 6364136223846793005ull + 1442695040888963407ull;
            return (double)(state >> 11) / (double)(1ull << 53);
        };
        for (int x = -7; x < 7; ++x) for (int y = -7; y < 7; ++y) for (int z = -3; z < 3; ++z) {
            if (unit() < 0.4) continue;
            const double px = x + unit(), py = y + unit(), pz = z + unit();
            scattered.push_back(point(px,py,pz,2));
        }
        // Cells with no neighbour, before and after every other in the index.
        for (const double lone : {-60.5,-40.5,40.5,60.5}) scattered.push_back(point(lone,lone,lone,2));
        uint64_t pairs = 0;
        for (size_t a = 0; a < scattered.size(); ++a) {
            scattered[a].id = a + 1;
            for (size_t b = 0; b < a; ++b) {
                double distance = 0;
                for (int c = 0; c < 3; ++c) distance += std::pow(scattered[a].point[c] - scattered[b].point[c],2);
                if (distance <= 1) ++pairs;
            }
        }
        require(scattered.size() > 500 && pairs > 500,"the scattered cloud has too few neighbouring cells");
        // Three surfaces to a cell: the third joins the first and brings it within the second's
        // radius, which leaves one candidate pair inside the cell.
        const int layered = 40;
        for (int i = 0; i < layered; ++i) for (const auto& [x,z] : {std::pair{0.2,0.5},std::pair{0.3,0.56},std::pair{0.4,0.54}}) {
            scattered.push_back(point(100 + 3 * i + x,0.5,z,0.05)); scattered.back().id = scattered.size();
        }
        pairs += layered;
        const auto scattered_source = fixture.root / "scattered.bin";
        {
            std::ofstream output(scattered_source,std::ios::binary);
            for (const auto& p : scattered) write_disk_record(output,p);
        }
        baseline.clear();
        // 4096 bytes cut the cell index every three cells, so partitions start inside rows.
        for (auto [name,budget,workers] : {std::tuple{"pairs-spilled",uint64_t(4096),1u},
            std::tuple{"pairs-parallel",uint64_t(64 * 1024),2u},std::tuple{"pairs-serial",roomy,1u},
            std::tuple{"pairs-all",roomy,0u}}) {
            const auto work = fixture.root / name; fs::create_directories(work);
            const auto stats = fuse_surfaces(scattered_source,work / "fused.bin",work,1,budget,workers);
            require(stats.boundary_candidates == pairs,"fusion missed or repeated a pair of neighbouring cells");
            const auto result = read(work / "fused.bin");
            require(stats.surfaces == result.size() && result.size() < scattered.size(),"scattered surfaces did not fuse");
            uint64_t layers = 0;
            for (const auto& p : result) if (p.point[0] > 100) ++layers;
            require(layers == (uint64_t)layered,"a candidate pair inside one cell was missed");
            if (baseline.empty()) baseline = result;
            require(result.size() == baseline.size() &&
                std::memcmp(baseline.data(),result.data(),result.size() * sizeof(Surface)) == 0,
                "fusion of scattered cells changed with worker count or memory budget");
        }
        bool cancelled = false;
        const auto cancelled_work = fixture.root / "cancelled"; fs::create_directories(cancelled_work);
        std::atomic<unsigned> checks{0};
        try { fuse_surfaces(source,cancelled_work / "fused.bin",cancelled_work,1,4096,2,[&] {
            if (++checks > 3000) throw std::runtime_error("cancelled");
        }); } catch (const std::exception&) { cancelled = true; }
        require(cancelled,"fusion ignored cancellation");
        const auto table = fixture.root / "table.bin";
        {
            std::ofstream output(table,std::ios::binary);
            for (uint64_t i = 0; i < 251; ++i) write_disk_record(output,i);
        }
        {
            DiskTable<uint64_t> values(table,128,true);
            for (uint64_t i = 0; i < 251; ++i) { const auto index = i * 97 % 251; values.set(index,index * index); }
            for (uint64_t i = 0; i < 251; ++i) require(values.get(i) == i * i,"paged table lost a random update");
            values.flush();
        }
        {
            DiskTable<uint64_t> values(table,128);
            for (uint64_t i = 0; i < 251; ++i) require(values.get(i) == i * i,"table eviction did not persist an update");
        }
        {
            // A few pages in memory: runs along one page and jumps between pages, against a copy in memory.
            std::vector<uint64_t> mirror(251);
            for (uint64_t i = 0; i < 251; ++i) mirror[i] = i * i;
            {
                DiskTable<uint64_t> values(table,1024,true);
                uint64_t at = 0;
                for (uint64_t step = 0; step < 4000; ++step) {
                    at = unit() < 0.7 ? (at + 1) % 251 : (uint64_t)(unit() * 251);
                    if (unit() < 0.3) { mirror[at] += step; values.set(at,mirror[at]); }
                    require(values.get(at) == mirror[at],"a paged table returned a stale record");
                }
            }
            DiskTable<uint64_t> values(table,128);
            for (uint64_t i = 0; i < 251; ++i) require(values.get(i) == mirror[i],"a paged table lost an update to the page it used last");
        }
        std::printf("PASS neighbor-cell fusion, deterministic owners, parallel/spilled partitions, normal/depth boundaries, chain bounds, cancellation and paged tables\n");
        return 0;
    } catch (const std::exception& error) { std::fprintf(stderr,"FAIL: %s\n",error.what()); return 1; }
}
