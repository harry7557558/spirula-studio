// BagFrames.cpp -- see BagFrames.h.

#include "app/gui/BagFrames.h"

#include "data/rosbag/BagScan.h"
#include "data/rosbag/RosImage.h"

#include <algorithm>

namespace rb = spirula::rosbag;

namespace gui {

std::shared_ptr<PreviewReader> bag_reader(std::shared_ptr<const rb::Bag> bag,
                                          std::shared_ptr<const rb::BagScan> scan,
                                          const std::vector<int>& group) {
    const rb::TopicScan& ref = scan->topics[(size_t)group[0]];
    auto reader = std::make_shared<PreviewReader>();
    reader->frames = (long long)ref.stamps.size();
    reader->fps = ref.frame_rate_hz();
    reader->seconds = (double)reader->frames / reader->fps;
    for (int t : group)
        reader->sizes.push_back({scan->topics[(size_t)t].width, scan->topics[(size_t)t].height});
    reader->read = [bag = std::move(bag), scan = std::move(scan), group](
                       long long i, int k, PreviewPixels& out, std::string& err) {
        const rb::TopicScan& r = scan->topics[(size_t)group[0]];
        const rb::TopicScan& t = scan->topics[(size_t)group[(size_t)k]];
        if (!bag || i < 0 || (size_t)i >= r.stamps.size() || t.stamps.empty()) return false;
        // Another camera's message is the one nearest in time.
        size_t j = (size_t)i;
        if (k > 0) {
            const int64_t at = r.stamps[(size_t)i];
            j = (size_t)(std::lower_bound(t.stamps.begin(), t.stamps.end(), at) - t.stamps.begin());
            if (j == t.stamps.size() || (j > 0 && at - t.stamps[j - 1] < t.stamps[j] - at)) j--;
        }
        std::vector<uint8_t> bytes;
        if (j >= t.refs.size() || !bag->fetch(t.refs[j], bytes, err)) return false;
        rb::Rgb8 rgb;
        rb::Depth16 depth;
        if (!rb::decode_rgb8(bag->connections()[t.conn], bytes.data(), bytes.size(), rgb, &depth, err))
            return false;
        out.w = rgb.width;
        out.h = rgb.height;
        out.rgb = std::move(rgb.rgb);
        return true;
    };
    return reader;
}

std::vector<PreviewCamera> bag_cameras(const std::shared_ptr<const rb::Bag>& bag,
                                       const std::shared_ptr<const rb::BagScan>& scan,
                                       const app::BagSelect& select, std::string& error) {
    rb::Choice c;
    if (!bag || !scan || !rb::choose(*scan, select.topics, "none", "none", select.rig, c, error)) return {};
    std::vector<PreviewCamera> out(c.topics.size());
    for (const std::vector<int>& group : c.groups) {
        const std::shared_ptr<const PreviewReader> reader = bag_reader(bag, scan, group);
        for (size_t k = 0; k < group.size(); k++) {
            const size_t at = (size_t)(std::find(c.topics.begin(), c.topics.end(), group[k]) - c.topics.begin());
            if (at < out.size()) out[at] = {c.folders[at], reader, (int)k};
        }
    }
    return out;
}

}  // namespace gui
