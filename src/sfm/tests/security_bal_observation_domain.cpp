#include <cerrno>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <limits>

#include "sfm/ba/BalText.h"
#include "sfm/ba/Problem.h"

static bool validProblemLoads() {
    namespace fs = std::filesystem;
    const auto nonce = std::chrono::steady_clock::now().time_since_epoch().count();
    const fs::path dir = fs::temp_directory_path() / ("sfm-bal-" + std::to_string(nonce));
    if (!fs::create_directory(dir)) throw std::runtime_error("Cannot create BAL test directory");
    struct Cleanup {
        const fs::path& dir;
        ~Cleanup() {
            std::error_code ec;
            fs::remove_all(dir, ec);
        }
    } cleanup{dir};

    const fs::path file = dir / "valid.txt";
    std::ofstream out(file, std::ios::binary);
    out << "2 2 3\n"
           "1 1 -12.5 25\n"
           "0 1 12.5 25\n"
           "-0 -00 0 0\n"
           "0 0 0 0 0 0 100 0 0\n"
           "0 0 0 -1 0 0 100 0 0\n"
           "0 0 -4\n"
           "0.5 1 -4";
    out.close();
    if (!out) throw std::runtime_error("Cannot write BAL test fixture");

    const BAProblem problem = loadBAL(file.string(), 0, false);
    return problem.obs_image == std::vector<uint32_t>{0, 0, 1} &&
           problem.obs_point == std::vector<uint32_t>{0, 1, 1} &&
           problem.obs_xy == std::vector<double>{0, 0, 12.5, 25, -12.5, 25} &&
           problem.obs_ranges == std::vector<uint32_t>{0, 1, 3};
}

int main() {
    struct Case {
        const char* name;
        const char* text;
        uint32_t cameras, points;
        bool accepted;
    };
    const Case cases[] = {
        {"first indices", "0 0 1.25 -2.5", 2, 3, true},
        {"last indices", "1 2 1.25 -2.5", 2, 3, true},
        {"signed-zero camera", "-0 1 1.25 -2.5", 2, 3, true},
        {"signed-zero point", "1 -00 1.25 -2.5", 2, 3, true},
        {"camera at count", "2 0 1.25 -2.5", 2, 3, false},
        {"point at count", "0 3 1.25 -2.5", 2, 3, false},
        {"negative camera", "-1 0 1.25 -2.5", 2, 3, false},
        {"negative point", "0 -1 1.25 -2.5", 2, 3, false},
        {"empty camera domain", "0 0 1.25 -2.5", 0, 3, false},
        {"empty point domain", "0 0 1.25 -2.5", 2, 0, false},
        {"unreadable camera", "x 0 1.25 -2.5", 2, 3, false},
        {"unreadable point", "0 x 1.25 -2.5", 2, 3, false},
        {"index not representable", "4294967296 0 1.25 -2.5", 2, 3, false},
        {"unreadable coordinate", "0 0 x -2.5", 2, 3, false},
        {"partial coordinate", "0 0 1.25 -2.5x", 2, 3, false},
        {"missing coordinate", "0 0 1.25", 2, 3, false},
        {"x underflow to zero", "0 0 1e-4000 1", 2, 3, false},
        {"y underflow to zero", "0 0 1 -1e-4000", 2, 3, false},
    };
    int failures = 0;
    unsigned rows = 0;
    auto countRow = [&](const sfm::bal::Observation&) { ++rows; };
    for (const auto& c : cases) {
        const char* text = c.text;
        sfm::bal::Observation obs{};
        const unsigned before = rows;
        if (sfm::bal::readObservation(text, c.cameras, c.points, obs)) countRow(obs);
        const bool accepted = rows != before;
        if (rows != before + unsigned(c.accepted)) {
            std::fprintf(stderr, "%s: expected %s, got %s\n", c.name,
                         c.accepted ? "accept" : "reject", accepted ? "accept" : "reject");
            ++failures;
        }
    }
    std::printf("BAL observation admission: %u rows forwarded (expected 4)\n", rows);
    const char* tiny = "0 0 0 4.9406564584124654e-324";
    sfm::bal::Observation obs{};
    errno = ERANGE;
    if (!sfm::bal::readObservation(tiny, 1, 1, obs) || obs.x != 0 ||
        obs.y != std::numeric_limits<double>::denorm_min()) {
        std::fputs("Exact zero and representable subnormal must survive stale ERANGE\n", stderr);
        ++failures;
    }
    try {
        if (!validProblemLoads()) {
            std::fputs("Valid BAL load did not preserve sorted observations and point ranges\n", stderr);
            return 1;
        }
    } catch (const std::runtime_error& e) {
        std::fprintf(stderr, "Valid BAL load failed: %s\n", e.what());
        return 1;
    }
    std::puts("Valid BAL load: signed-zero indices, sorted coordinates and point ranges match");
    return failures != 0;
}
