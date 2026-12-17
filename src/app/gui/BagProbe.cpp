#include "app/gui/BagProbe.h"

#include "core/HardwareThreads.h"
#include "data/rosbag/BagScan.h"

#include <algorithm>

namespace gui {

namespace rb = spirula::rosbag;

BagProbe::~BagProbe() { stop(); }

void BagProbe::stop() {
    {
        std::lock_guard<std::mutex> lk(_mu);
        _quit = true;
        _cancel = true;
    }
    _cv.notify_all();
    if (_worker.joinable()) _worker.join();
}

BagProbeInfo BagProbe::get(const std::string& path) {
    if (path.empty()) return {};
    std::unique_lock<std::mutex> lk(_mu);
    auto it = _known.find(path);
    if (it != _known.end()) return it->second;
    _known[path] = BagProbeInfo();
    _queue.push_back(path);
    if (!_worker.joinable()) _worker = std::thread([this] { run(); });
    lk.unlock();
    _cv.notify_one();
    return {};
}

void BagProbe::run() {
    for (;;) {
        std::string path;
        {
            std::unique_lock<std::mutex> lk(_mu);
            _cv.wait(lk, [this] { return _quit || !_queue.empty(); });
            if (_quit) return;
            path = _queue.front();
            _queue.pop_front();
        }
        BagProbeInfo info;
        auto bag = std::make_shared<rb::Bag>();
        auto scan = std::make_shared<rb::BagScan>();
        rb::ScanOptions so;
        // One core left to the screen drawing it.
        so.threads = (unsigned)std::max(1, (int)spirula::hardware_threads() - 1);
        so.cancel = &_cancel;
        so.progress = [&](uint64_t done, uint64_t total) {
            std::lock_guard<std::mutex> lk(_mu);
            if (total > 0) _known[path].progress = (double)done / (double)total;
        };
        if (bag->open(path, info.error) && rb::scan_bag(*bag, *scan, info.error, so)) {
            info.bag = bag;
            info.scan = scan;
        }
        info.done = true;
        info.progress = 1;
        std::lock_guard<std::mutex> lk(_mu);
        if (_quit) return;
        _known[path] = std::move(info);
    }
}

}  // namespace gui
