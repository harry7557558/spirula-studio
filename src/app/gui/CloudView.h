#pragma once

// CloudView -- the point clouds of a dataset run, in a view of their own: a
// scan as it came, a bag's LiDAR as its pass left it, the scans merged, and
// the reconstruction's cameras among the scans' points once the two are
// aligned. An entry is read, thinned, on a thread of its own when it is first
// shown; a file written again is read again.

#include "app/gui/ViewportPanel.h"
#include "data/DatasetParser.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace gui {

class CloudView {
public:
    struct Entry {
        std::string label;     // in the picker
        std::string cloud;     // a .e57 / .las / .ply, or
        std::string dataset;   // a dataset folder: its model's cameras and points
        std::string stamp;     // moves when what it names was written again
    };

    // The clouds there are now, in the order a run makes them: the last is
    // shown until the user picks another.
    void set(std::vector<Entry> entries);
    void clear();
    bool any() const { return !_entries.empty(); }
    void draw(float height);
    void destroy_gl();

private:
    struct Loaded {
        std::mutex mu;
        bool done = false;
        std::string error;
        ParsedDataset ds;
        PostSplitCameras post;
        int64_t total = 0;                    // points in the file
        std::atomic<int64_t> read{0};
        std::atomic<bool> cancel{false};
    };
    void start(const Entry& e);

    std::vector<Entry> _entries;
    std::string _picked;                      // a label the user chose; "" follows the last
    std::string _key;                         // label and stamp of what is loading or shown
    std::shared_ptr<Loaded> _load;
    bool _attached = false;
    ViewportPanel _view;
};

}  // namespace gui
