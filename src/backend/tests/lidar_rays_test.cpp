#include "data/LidarRays.h"
#include "core/BufferedFile.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <set>
#include <stdexcept>

namespace {
namespace fs = std::filesystem;

void check(bool ok) {
    if (!ok) throw std::runtime_error("LiDAR sample or schedule mismatch");
}

struct Fixture {
    fs::path root = fs::temp_directory_path() /
        ("spirula-lidar-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Fixture() {
        fs::create_directories(root / "lidar");
        std::ofstream(root / "lidar/poses.csv") << "# time xyz quaternion\n10 1001 0 0 1 0 0 0\n11 1002 0 0 1 0 0 0\n";
    }
    ~Fixture() { std::error_code ec; fs::remove_all(root, ec); }

    void write(double t, int fmt = 1) {
        const int stride = fmt == 1 ? 28 : 30;
        // In format 6, put a full I/O buffer of out-of-range returns
        // between the two halves of each timestamp's scan.
        const int pad = fmt == 6 ? (int)spirula::kFileBufferBytes / stride : 0;
        std::vector<char> data(375 + stride * (7 + pad), 0);
        auto put = [&](int k, auto v) { std::memcpy(data.data()+k,&v,sizeof v); };
        std::memcpy(data.data(),"LASF",4);
        data[24] = 1;
        data[25] = 4;
        put(96,375);
        data[104] = (char)fmt;
        put(105,(uint16_t)stride);
        put(247,(uint64_t)(7 + pad));
        for (int i = 0; i < 3; ++i) put(131+8*i,0.001);
        put(155,1000.);
        const int y[] = {3,2,4,3,4,50,5};
        for (int j = 0; j < 7 + pad; ++j) {
            const int i = j < 2 ? j : j < 2 + pad ? 5 : j - pad;
            const bool a = i == 0 || i == 2 || i == 5;
            int r = 375 + j * stride;
            put(r,a ? 1000 : 2000);
            put(r+4,y[i]*1000);
            put(r+(fmt == 1 ? 20 : 22),i == 0 ? t : (a ? 10.0000002 : 10.9999998));
        }
        std::ofstream(root / "lidar/map_remov.las",std::ios::binary).write(data.data(),data.size());
    }
};
}

int main() try {
    Fixture dir;
    TrainConfig c;
    c.data = dir.root.string();
    c.relative_scale = 2;
    c.lidar_num_rays = 3;
    for (int format : {1,6}) {
        dir.write(10.0000002,format);
        spirula::LidarRays scan(c,{1000.,0.,0.});
        check(scan.frames() == 2);
        std::set<float> seen[2];
        for (int i = 0; i < 32; ++i) {
            auto v = scan.sample(i);
            check(v == scan.sample(i));
            int f = (int)v[0]/2-1;
            check((f == 0 || f == 1) && v[3] == 2);
            check(scan.pose_time() == 10.0 + f);
            check(scan.gps_time() == (f == 0 ? 10.0000002 : 10.9999998));
            std::set<float> unique;
            for (size_t j = 4; j < v.size(); j += 4) {
                check(v[j] == 0 && v[j+1] == 1 && v[j+2] == 0);
                unique.insert(v[j+3]);
                seen[f].insert(v[j+3]);
            }
            check(unique.size() == (size_t)(2+f) && v.size() == 4*(unique.size()+1));
        }
        check(seen[0] == std::set<float>{3,4} && seen[1] == std::set<float>{2,3,4,5});
    }
    for (double t : {10.01,9.9999998}) {
        dir.write(t);
        bool rejected = false;
        try { spirula::LidarRays scan(c,{}); }
        catch (const std::runtime_error&) { rejected = true; }
        check(rejected);
    }
    using spirula::LidarWeightSchedule;
    c.num_iterations = 30000;
    const LidarWeightSchedule defaults(c);
    check(defaults.fixed_steps == 12000 && defaults.decay_steps == 18000);
    check(defaults.weight(0) == c.lidar_supervision_weight);
    check(defaults.weight(11999) == defaults.fixed && defaults.weight(12000) == defaults.fixed);
    check(defaults.weight(29999) == 0.001f);
    for (int i = 1; i < c.num_iterations; ++i)
        check(defaults.weight(i) <= defaults.weight(i-1));

    c.num_iterations = 100;
    c.lidar_supervision_stop_iter = 0.2f;
    c.lidar_supervision_decay_iters = 41;
    c.lidar_supervision_weight2 = 0.3f;
    c.lidar_supervision_weight2_end = 0.1f;
    const LidarWeightSchedule tail(c);
    check(tail.weight(19) == c.lidar_supervision_weight && tail.weight(20) == 0.3f);
    check(std::abs(tail.weight(40) - 0.2f) < 1e-6f);
    check(tail.weight(60) == 0.1f && tail.weight(99) == 0.1f);
    c.lidar_supervision_stop_iter = 20;
    c.lidar_supervision_decay_iters = 0.41f;
    const LidarWeightSchedule resumed(c);
    for (int step = 31; step < c.num_iterations; ++step)
        check(tail.weight(step) == resumed.weight(step));

    c.lidar_supervision_decay_iters = 0;
    check(LidarWeightSchedule(c).weight(20) == 0);
    c.lidar_supervision_decay_iters = 1;
    check(LidarWeightSchedule(c).weight(20) == 0.1f);
    c.lidar_supervision_decay_iters = 200;
    check(LidarWeightSchedule(c).weight(99) == 0.1f);
    c.lidar_supervision_weight2_end = 0.5f;
    check(LidarWeightSchedule(c).weight(99) == 0.3f);
    for (float stop : {0.f, 60000.f}) {
        c.lidar_supervision_stop_iter = stop;
        check(LidarWeightSchedule(c).weight(99) == c.lidar_supervision_weight);
    }
    std::puts("LiDAR pose timestamps, cross-buffer sampling, scale and schedule passed");
    return 0;
} catch (const std::exception& e) {
    std::fprintf(stderr,"%s\n",e.what());
    return 1;
}
