// SiftKeys.cpp -- see SiftKeys.h.

#include "sfm/slam/SiftKeys.h"

#include <cstring>
#include <exception>
#include <memory>

#include "sfm/feature/Sift.h"

namespace sfm::slam {

KeySource siftKeySource(int max_keys, std::string& error) {
    std::shared_ptr<SiftExtractor> sift;
    try {
        SiftOptions so;
        so.max_num_features = max_keys;
        so.verbose = false;
        sift = std::make_shared<SiftExtractor>(so);
    } catch (const std::exception& e) {
        error = e.what();
        return nullptr;
    }
    return [sift](const uint8_t* grey, const TrackLens& lens, FrameKeys& out) {
        out = FrameKeys();
        out.width = lens.cam.width;
        out.height = lens.cam.height;
        GrayImage im;
        im.width = out.width;
        im.height = out.height;
        im.data.resize((size_t)out.width * out.height);
        for (size_t i = 0; i < im.data.size(); i++) im.data[i] = grey[i] * (1.0f / 255.0f);
        FeatureSet fs;
        try {
            fs = sift->extract(im);
        } catch (const std::exception&) {
            return false;
        }
        for (size_t i = 0; i < fs.keypoints.size(); i++) {
            // Its pixel centres sit at halves, the tracker's at integers.
            const Pt p{fs.keypoints[i].x - 0.5f, fs.keypoints[i].y - 0.5f};
            const int x = (int)(p.x + 0.5f), y = (int)(p.y + 0.5f);
            if (x < 0 || y < 0 || x >= out.width || y >= out.height) continue;
            if (!lens.mask.empty() && !lens.mask[(size_t)y * out.width + x]) continue;
            out.at.push_back(p);
            out.scale.push_back(fs.keypoints[i].scale);
            const size_t n = out.desc.size();
            out.desc.resize(n + kKeyDim);
            std::memcpy(&out.desc[n], &fs.descriptors[i * kKeyDim], kKeyDim);
        }
        out.bin();
        return true;
    };
}

}  // namespace sfm::slam
