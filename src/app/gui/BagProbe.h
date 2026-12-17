#pragma once

// A ROS bag read through once, off the GUI thread (data/rosbag/BagScan.h):
// its topics, clocks and calibrations, which the dataset screen shows and
// picks from. A scan reads every message, seconds for a large bag, so it is
// kept for the session and not repeated when the inputs change.

#include <atomic>
#include <condition_variable>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace spirula::rosbag {
class Bag;
struct BagScan;
}  // namespace spirula::rosbag

namespace gui {

struct BagProbeInfo {
    bool done = false;
    std::string error;
    double progress = 0;   // 0..1 while being read
    std::shared_ptr<const spirula::rosbag::Bag> bag;   // open, for its frames
    std::shared_ptr<const spirula::rosbag::BagScan> scan;
};

class BagProbe {
public:
    ~BagProbe();
    // What is known about `path`, queueing the read on the first call.
    BagProbeInfo get(const std::string& path);
    void stop();

private:
    void run();

    std::mutex _mu;
    std::condition_variable _cv;
    std::map<std::string, BagProbeInfo> _known;
    std::deque<std::string> _queue;
    std::thread _worker;
    std::atomic<bool> _cancel{false};
    bool _quit = false;
};

}  // namespace gui
