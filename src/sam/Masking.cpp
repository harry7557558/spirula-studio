#include "sam/Masking.h"

#include "birefnet/BiRefNet.h"
#include "gdino/GroundingDino.h"
#include "nn/core/Parallel.h"
#include "ssnet/Ssnet.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <map>
#include <utility>

namespace sam {
namespace {

// What a phrase names in a class pack, and the head output that answers it.
struct ClassWord {
    const char* word;
    const char* output;
};
const ClassWord kClassWords[] = {
    {"person", "person"},   {"people", "person"},     {"persons", "person"},
    {"human", "person"},    {"humans", "person"},     {"pedestrian", "person"},
    {"pedestrians", "person"},
    {"vehicle", "vehicle"}, {"vehicles", "vehicle"},  {"car", "vehicle"},
    {"cars", "vehicle"},    {"truck", "vehicle"},     {"trucks", "vehicle"},
    {"bus", "vehicle"},     {"buses", "vehicle"},     {"bicycle", "vehicle"},
    {"bicycles", "vehicle"}, {"bike", "vehicle"},     {"bikes", "vehicle"},
    {"motorcycle", "vehicle"}, {"motorcycles", "vehicle"},
    {"animal", "animal"},   {"animals", "animal"},    {"dog", "animal"},
    {"dogs", "animal"},     {"cat", "animal"},        {"cats", "animal"},
    {"bird", "animal"},     {"birds", "animal"},
    {"sky", "sky"},         {"cloud", "sky"},         {"clouds", "sky"},
    {"water", "water"},
    {"glass", "glass"},     {"window", "glass"},      {"windows", "glass"},
    {"mirror", "mirror"},   {"mirrors", "mirror"},
    {"screen", "screen"},   {"screens", "screen"},    {"monitor", "screen"},
    {"monitors", "screen"}, {"display", "screen"},    {"displays", "screen"},
    {"tv", "screen"},
    {"border", "valid"},
};

const ClassWord* class_word(const std::string& phrase) {
    std::string w = phrase;
    for (char& c : w) c = (char)std::tolower((unsigned char)c);
    for (const ClassWord& cw : kClassWords)
        if (w == cw.word) return &cw;
    return nullptr;
}

}  // namespace

bool is_mask_class(const std::string& phrase) { return class_word(phrase) != nullptr; }

bool is_class_model(const std::string& model) {
    return ssnet::is_task(model, ssnet::Task::Masks);
}

const std::vector<std::string>& mask_class_names() {
    static const std::vector<std::string> k = {"person", "vehicle", "animal", "sky", "water",
                                               "glass",  "mirror",  "screen", "border"};
    return k;
}

std::vector<std::string> split_phrases(const std::string& s) {
    std::vector<std::string> out;
    size_t start = 0;
    while (start <= s.size()) {
        const size_t end = s.find(';', start);
        std::string p = s.substr(start, end == std::string::npos ? std::string::npos
                                                                 : end - start);
        const size_t b = p.find_first_not_of(" \t");
        const size_t e = p.find_last_not_of(" \t");
        if (b != std::string::npos) out.push_back(p.substr(b, e - b + 1));
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return out;
}

std::pair<int, int> mask_grid_size(int width, int height, int max_size) {
    const int longest = std::max(width, height);
    if (max_size <= 0 || longest <= max_size || width <= 0 || height <= 0)
        return {width, height};
    // Keep the truncation used by the masking script for both axes.
    const double sc = (double)max_size / (double)longest;
    return {std::max(1, (int)(width * sc)), std::max(1, (int)(height * sc))};
}

nn::Image downscale_to_fit(const nn::Image& src, int max_size) {
    const auto [width, height] = mask_grid_size(src.width, src.height, max_size);
    if (src.empty() || (width == src.width && height == src.height)) return src;
    nn::Image out;
    out.width = width;
    out.height = height;
    out.channels = src.channels;
    out.data.resize((size_t)out.width * out.height * 3);

    const double sx = (double)src.width / out.width;
    const double sy = (double)src.height / out.height;
    // Row-parallel: at 4K in, this is tens of milliseconds of the per-frame
    // budget on one thread and a rounding error on many, and every caller runs
    // it once per frame with the GPU idle behind it.
    nn::parallel_for(out.height, [&](int64_t y_lo, int64_t y_hi) {
    for (int y = (int)y_lo; y < (int)y_hi; ++y) {
        double fy = (y + 0.5) * sy - 0.5;
        if (fy < 0.0) fy = 0.0;
        const int y0 = (int)fy;
        const int y1 = (y0 < src.height - 1) ? y0 + 1 : y0;
        const double wy = fy - y0;
        for (int x = 0; x < out.width; ++x) {
            double fx = (x + 0.5) * sx - 0.5;
            if (fx < 0.0) fx = 0.0;
            const int x0 = (int)fx;
            const int x1 = (x0 < src.width - 1) ? x0 + 1 : x0;
            const double wx = fx - x0;
            for (int c = 0; c < 3; ++c) {
                const double p00 = src.data[((size_t)y0 * src.width + x0) * 3 + c];
                const double p01 = src.data[((size_t)y0 * src.width + x1) * 3 + c];
                const double p10 = src.data[((size_t)y1 * src.width + x0) * 3 + c];
                const double p11 = src.data[((size_t)y1 * src.width + x1) * 3 + c];
                const double v = (1 - wy) * ((1 - wx) * p00 + wx * p01) +
                                 wy * ((1 - wx) * p10 + wx * p11);
                out.data[((size_t)y * out.width + x) * 3 + c] =
                    (uint8_t)std::min(255, std::max(0, (int)(v + 0.5)));
            }
        }
    }
    }, /*min_chunk=*/16);
    return out;
}

namespace {

// Nearest-neighbour preserves the binary mask on the source grid.
void upscale_nearest(const std::vector<uint8_t>& src, int sw, int sh,
                     std::vector<uint8_t>& dst, int dw, int dh) {
    dst.resize((size_t)dw * dh);
    if (dst.empty()) return;
    std::vector<int> sx;
    if (sw != dw) {
        sx.resize(dw);
        for (int x = 0; x < dw; ++x) sx[x] = (int)((int64_t)x * sw / dw);
    }
    nn::parallel_for(dh, [&](int64_t y_lo, int64_t y_hi) {
        int previous_sy = -1;
        for (int64_t y = y_lo; y < y_hi; ++y) {
            const int sy = (int)(y * sh / dh);
            const uint8_t* src_row = src.data() + (size_t)sy * sw;
            uint8_t* dst_row = dst.data() + (size_t)y * dw;
            if (sy == previous_sy) {
                std::memcpy(dst_row, dst_row - dw, dw);
            } else if (sw == dw) {
                std::memcpy(dst_row, src_row, dw);
            } else {
                for (int x = 0; x < dw; ++x) dst_row[x] = src_row[sx[x]];
            }
            previous_sy = sy;
        }
    }, /*min_chunk=*/64);
}

}  // namespace

struct Masker::Impl {
    sam::Session session;
    birefnet::Predictor subject;
    gdino::Detector detector;
    ssnet::Predictor classes;
    bool subject_mode = false, class_mode = false;
    std::string loaded_subject, loaded_detector, loaded_classes;
    // A class pack's channel per phrase; `invert` is "border", 1 - valid.
    struct Channel {
        int index = 0;
        bool invert = false;
        bool operator==(const Channel& o) const { return index == o.index && invert == o.invert; }
    };
    std::vector<Channel> pos_ch, neg_ch, feat_ch;
    std::string error;
    // One tracker per positive phrase, plus -- when there are clicks -- one
    // more that only ever propagates what was seeded into it by hand.
    std::vector<std::unique_ptr<sam::Tracker>> trackers;
    std::unique_ptr<sam::Tracker> visual;
    std::vector<std::string> pos, neg, feat;
    MaskOptions opts;
    int64_t frame = 0;
    // Seeds not yet applied, in frame order, and the instance each object was
    // given when its first seed landed.
    std::vector<SeedPrompt> pending;
    std::map<int, int> instance_of;

    static void append(sam::Result& all, const sam::Result& r) {
        all.detections.insert(all.detections.end(), r.detections.begin(),
                              r.detections.end());
    }

    // Convert clicks and boxes from source pixels to the mask grid.
    static sam::VisualPrompt scaled_prompt(const sam::VisualPrompt& in, double fx,
                                           double fy) {
        sam::VisualPrompt vp = in;
        for (auto& p : vp.pos_points) { p.x = (float)(p.x * fx); p.y = (float)(p.y * fy); }
        for (auto& p : vp.neg_points) { p.x = (float)(p.x * fx); p.y = (float)(p.y * fy); }
        vp.box.x0 = (float)(vp.box.x0 * fx);
        vp.box.x1 = (float)(vp.box.x1 * fx);
        vp.box.y0 = (float)(vp.box.y0 * fy);
        vp.box.y1 = (float)(vp.box.y1 * fy);
        return vp;
    }

    // Phrases to the loaded pack's channels, once each.
    bool class_channels(const std::vector<std::string>& phrases, std::vector<Channel>& out,
                        std::string& err) const {
        out.clear();
        for (const std::string& p : phrases) {
            const ClassWord* hit = class_word(p);
            const ssnet::Output* o = hit ? classes.output(hit->output) : nullptr;
            if (!o) {
                std::string names;
                for (const std::string& n : mask_class_names())
                    names += (names.empty() ? "" : ", ") + n;
                err = "'" + p + "' is not a class this model masks; use " + names;
                return false;
            }
            const Channel c{o->first, std::strcmp(hit->output, "valid") == 0};
            if (std::find(out.begin(), out.end(), c) == out.end()) out.push_back(c);
        }
        return true;
    }

    // For the overlay and the subject mask's margin; the pipeline's own
    // mask_bounding_box lives behind sam/pipeline/, which this file is not part of.
    static sam::Box bounding_box(const sam::Mask& m) {
        int x0 = m.width, y0 = m.height, x1 = -1, y1 = -1;
        for (int y = 0; y < m.height; ++y)
            for (int x = 0; x < m.width; ++x)
                if (m.data[(size_t)y * m.width + x] > 127) {
                    if (x < x0) x0 = x;
                    if (x > x1) x1 = x;
                    if (y < y0) y0 = y;
                    if (y > y1) y1 = y;
                }
        if (x1 < 0) return {};
        return {(float)x0, (float)y0, (float)x1, (float)y1};
    }
};

Masker::Masker() : impl_(new Impl()) {}
Masker::~Masker() = default;

const std::string& Masker::lastError() const {
    return impl_->error.empty() ? impl_->session.lastError() : impl_->error;
}
sam::Session& Masker::session() { return impl_->session; }
bool Masker::subjectMode() const { return impl_->subject_mode; }
bool Masker::classMode() const { return impl_->class_mode; }
bool Masker::hasTarget() const {
    return impl_->subject_mode || !impl_->pos.empty() || !impl_->opts.seeds.empty();
}
bool Masker::hasFeatureMask() const { return !impl_->feat.empty(); }

void Masker::unload() {
    impl_->trackers.clear();
    impl_->visual.reset();
    impl_->session.unload();
    impl_->subject.unload();
    impl_->detector.unload();
    impl_->classes.unload();
    impl_->loaded_subject.clear();
    impl_->loaded_detector.clear();
    impl_->loaded_classes.clear();
}

bool is_subject_model(const std::string& model) {
    return birefnet::find_model_source(model) != nullptr || birefnet::is_checkpoint(model);
}

bool Masker::init(const MaskOptions& o, std::string& error) {
    // init() is also how a policy is *changed* -- the mask preview calls it on
    // every edit -- so everything a previous run accumulated goes first. The
    // trackers hold a reference to the session and must not outlive its model.
    impl_->trackers.clear();
    impl_->visual.reset();
    impl_->instance_of.clear();
    impl_->frame = 0;
    impl_->opts = o;
    impl_->pos = split_phrases(o.text);
    impl_->neg = split_phrases(o.neg_text);
    impl_->feat = split_phrases(o.feature_text);
    // Exceptions to nothing: with only feature phrases there is no union for
    // them to carve out of.
    if (impl_->pos.empty() && o.seeds.empty()) impl_->neg.clear();
    impl_->pending = o.seeds;
    // Applied in frame order regardless of the order they were given in, so a
    // correction drawn on frame 200 cannot land before the click on frame 3
    // that created the object it corrects.
    std::stable_sort(impl_->pending.begin(), impl_->pending.end(),
                     [](const SeedPrompt& a, const SeedPrompt& b) {
                         return a.frame < b.frame;
                     });
    impl_->error.clear();
    impl_->subject_mode = is_subject_model(o.model);
    impl_->class_mode = !impl_->subject_mode && is_class_model(o.model);
    // BiRefNet reads no words, so it has none to find the sky with.
    if (impl_->subject_mode) impl_->feat.clear();
    // A class pack has nothing to track a click with.
    if (impl_->class_mode) {
        impl_->opts.seeds.clear();
        impl_->pending.clear();
        if (impl_->pos.empty()) impl_->neg.clear();
    }
    // BiRefNet and Grounding DINO load before the SAM session would freeze the device.
    if (!freeze_device(o.device, error, o.validate, o.profile)) return false;
    try {
        if (!impl_->class_mode && !impl_->loaded_classes.empty()) {
            impl_->classes.unload();
            impl_->loaded_classes.clear();
        }
        if (impl_->class_mode) {
            if (impl_->loaded_classes != o.model) {
                impl_->session.unload();
                impl_->detector.unload();
                impl_->loaded_detector.clear();
                impl_->subject.unload();
                impl_->loaded_subject.clear();
                impl_->classes.load(o.model);
                impl_->loaded_classes = o.model;
            }
            if (!impl_->class_channels(impl_->pos, impl_->pos_ch, error) ||
                !impl_->class_channels(impl_->neg, impl_->neg_ch, error) ||
                !impl_->class_channels(impl_->feat, impl_->feat_ch, error))
                return false;
            if (impl_->pos.empty() && impl_->feat.empty()) {
                error = "nothing to mask: name classes with --text (person; vehicle; sky ...)";
                return false;
            }
            return true;
        }
        if (impl_->subject_mode) {
            if (impl_->loaded_subject != o.model) {
                impl_->session.unload();
                impl_->detector.unload();
                impl_->loaded_detector.clear();
                impl_->subject.load(o.model);
                impl_->loaded_subject = o.model;
            }
            return true;
        }
        if (!impl_->loaded_subject.empty()) {
            impl_->subject.unload();
            impl_->loaded_subject.clear();
        }
        if (o.detector.empty()) {
            impl_->detector.unload();
            impl_->loaded_detector.clear();
        } else if (impl_->loaded_detector != o.detector &&
                   (!impl_->pos.empty() || !impl_->neg.empty() || !impl_->feat.empty())) {
            impl_->detector.load(o.detector);
            impl_->loaded_detector = o.detector;
        }
    } catch (const std::exception& e) {
        error = e.what();
        return false;
    }
    if (impl_->pos.empty() && impl_->pending.empty() && impl_->feat.empty()) {
        error = "nothing to segment: give --text, or --point to click on an object";
        return false;
    }

    sam::ModelParams mp;
    mp.model_path = o.model;
    // One spelling, parsed by the shared resolver: an ordinal is an ordinal,
    // a name is a name, "uuid:<hex>" is an identity -- never a name substring.
    mp.device = o.device;
    mp.validation = o.validate;
    mp.profile = o.profile;
    mp.img_size = o.img_size;
    if (!impl_->session.loadModel(mp)) {
        error = impl_->session.lastError();
        return false;
    }
    if ((!impl_->pos.empty() || !impl_->feat.empty()) && o.detector.empty() &&
        !impl_->session.supportsTextPrompts()) {
        error = "this checkpoint has no text encoder, so --text cannot be used; seed an "
                "instance with --point, or pair it with --detector gdino-tiny (SAM 2 "
                "checkpoints are visual-only)";
        return false;
    }

    if (o.video) {
        // One tracker per positive phrase, all reading the same backbone pass.
        auto make = [&](const std::string& phrase) {
            sam::VideoParams vp;
            vp.text_prompt = phrase;
            vp.score_threshold = o.threshold;
            vp.nms_threshold = o.nms;
            vp.detect_every = o.detect_every;
            vp.max_memory_frames = o.memory_frames;
            return std::make_unique<sam::Tracker>(impl_->session, vp);
        };
        // Grounding DINO detects every frame afresh, so text needs no tracker.
        if (o.track_text && o.detector.empty())
            for (const std::string& p : impl_->pos) impl_->trackers.push_back(make(p));
        // Clicked objects get their own tracker with no text, so the detector
        // never invents a second instance of something the user pointed at.
        if (!impl_->pending.empty()) impl_->visual = make("");
    }
    return true;
}

struct MaskStage::Data {
    int width = 0, height = 0;         // the caller's image
    int scaled_w = 0, scaled_h = 0;    // the mask grid
    nn::Image scaled;                  // the RGB on the grid, where a model reads it capped
    ssnet::Input input;                // the class pack's, until infer() runs it
    std::vector<float> logits;         // and what it answered, on the grid
    bool features = false;
    sam::Result all, neg, feat_found;
    std::string error;
};

MaskStage::MaskStage() : d_(new Data()) {}
MaskStage::~MaskStage() = default;
MaskStage::MaskStage(MaskStage&&) noexcept = default;
MaskStage& MaskStage::operator=(MaskStage&&) noexcept = default;
const std::string& MaskStage::error() const { return d_->error; }

bool Masker::run(const nn::Image& image, sam::Mask& out, sam::Result* overlay_out,
                 int64_t frame_id, sam::Mask* features_out) {
    MaskStage stage;
    if (prepare(image, stage) && infer(image, stage, frame_id, features_out != nullptr) &&
        finish(stage, out, overlay_out, features_out))
        return true;
    impl_->error = stage.error();
    return false;
}

bool Masker::prepare(const nn::Image& image, MaskStage& stage) const {
    const Impl& s = *impl_;
    if (!stage.d_) stage.d_.reset(new MaskStage::Data());
    MaskStage::Data& st = *stage.d_;
    st = MaskStage::Data();
    st.width = image.width;
    st.height = image.height;
    const auto scaled_size = mask_grid_size(image.width, image.height, s.opts.max_size);
    st.scaled_w = scaled_size.first;
    st.scaled_h = scaled_size.second;
    const bool capped = st.scaled_w != image.width || st.scaled_h != image.height;
    try {
        if (capped && (s.subject_mode || s.class_mode || !s.opts.detector.empty()))
            st.scaled = downscale_to_fit(image, s.opts.max_size);
        if (s.class_mode) {
            const nn::Image& rgb = st.scaled.empty() ? image : st.scaled;
            std::vector<float> f(rgb.data.size());
            const uint8_t* src = rgb.data.data();
            float* dst = f.data();
            nn::parallel_for((int64_t)f.size(), [src, dst](int64_t lo, int64_t hi) {
                for (int64_t i = lo; i < hi; ++i) dst[i] = src[i] * (1.0f / 255.0f);
            }, /*min_chunk=*/65536);
            st.input = ssnet::prepare(f.data(), rgb.width, rgb.height, st.scaled_w, st.scaled_h);
            st.scaled = nn::Image();
        }
    } catch (const std::exception& e) {
        st.error = e.what();
        return false;
    }
    return true;
}

bool Masker::infer(const nn::Image& image, MaskStage& stage, int64_t frame_id,
                   bool features) {
    Impl& s = *impl_;
    MaskStage::Data& st = *stage.d_;
    if (frame_id < 0) frame_id = s.frame;
    st.features = features;
    // No decoder passes for a second mask nobody reads.
    const std::vector<std::string> no_phrases;
    const std::vector<std::string>& feat = features ? s.feat : no_phrases;
    const int scaled_w = st.scaled_w, scaled_h = st.scaled_h;
    const nn::Image& rgb = st.scaled.empty() ? image : st.scaled;
    const double fx = (double)scaled_w / std::max(1, image.width);
    const double fy = (double)scaled_h / std::max(1, image.height);
    sam::Result& all = st.all;
    sam::Result& neg = st.neg;
    sam::Result& feat_found = st.feat_found;
    s.error.clear();
    auto failed = [&] {
        st.error = lastError();
        return false;
    };

    if (s.subject_mode) {
        // BiRefNet: the whole mask is one detection, so the margin and the
        // polarity below treat it exactly as they treat a prompted object.
        try {
            sam::Detection d;
            d.mask.width = scaled_w;
            d.mask.height = scaled_h;
            d.mask.data = s.subject.segment(rgb);
            d.box = Impl::bounding_box(d.mask);
            d.score = d.mask.iou_score = 1.0f;
            const bool any = std::any_of(d.mask.data.begin(), d.mask.data.end(),
                                         [](uint8_t v) { return v > 127; });
            if (any) all.detections.push_back(std::move(d));
        } catch (const std::exception& e) {
            s.error = e.what();
            return failed();
        }
    } else if (s.class_mode) {
        try {
            st.logits = s.classes.forward(st.input);
            st.input = ssnet::Input();
        } catch (const std::exception& e) {
            s.error = e.what();
            return failed();
        }
    } else if (!s.session.encodeImage(rgb, scaled_w, scaled_h)) {
        return failed();
    }

    std::vector<sam::Result> phrase_results;
    size_t positive_count = 0, negative_count = 0;
    if (!s.subject_mode && !s.class_mode && s.opts.detector.empty()) {
        std::vector<sam::ConceptPrompt> prompts;
        auto add = [&](const std::vector<std::string>& phrases) {
            for (const auto& phrase : phrases) {
                sam::ConceptPrompt cp;
                cp.text = phrase;
                cp.score_threshold = s.opts.threshold;
                cp.nms_threshold = s.opts.nms;
                prompts.push_back(std::move(cp));
            }
        };
        if (s.trackers.empty()) add(s.pos);
        positive_count = prompts.size();
        add(s.neg);
        negative_count = prompts.size() - positive_count;
        add(feat);
        if (!prompts.empty()) {
            phrase_results = s.session.segmentConcepts(prompts);
            if (!s.session.lastError().empty()) return failed();
        }
    }

    for (size_t i = 0; i < positive_count; ++i)
        Impl::append(all, phrase_results[i]);
    if (!s.subject_mode && !s.class_mode && s.opts.video) {
        for (auto& t : s.trackers) {
            sam::Result r = t->trackEncoded();
            if (!s.session.lastError().empty()) return failed();
            Impl::append(all, r);
        }
        if (s.visual) {
            // Propagate first: addInstance below attributes the instance to the
            // frame the tracker has just finished, and on an empty tracker this
            // is a no-op anyway.
            sam::Result r = s.visual->trackEncoded();
            if (!s.session.lastError().empty()) return failed();
            Impl::append(all, r);

            // Everything drawn at or before this frame that has not been used
            // yet. "At or before" and not "on", because the frame a click was
            // drawn on may be one this run never sees -- the extractor keeps
            // the sharpest frame of each window and drops the rest.
            while (!s.pending.empty() && s.pending.front().frame <= frame_id) {
                const SeedPrompt seed = s.pending.front();
                s.pending.erase(s.pending.begin());
                const sam::VisualPrompt vp =
                    Impl::scaled_prompt(seed.prompt, fx, fy);
                // The propagation above ran before this instance existed, so
                // its mask for THIS frame comes back from the seeding call
                // itself rather than from that Result.
                sam::Result seeded;
                seeded.detections.emplace_back();
                sam::Mask& m = seeded.detections.back().mask;
                auto it = s.instance_of.find(seed.object);
                if (it == s.instance_of.end()) {
                    const int id = s.visual->addInstance(vp, &m);
                    if (id < 0) return failed();
                    s.instance_of[seed.object] = id;
                } else if (!s.visual->refineInstance(it->second, vp.pos_points,
                                                     vp.neg_points, &m)) {
                    return failed();
                }
                seeded.detections.back().instance_id = m.instance_id;
                seeded.detections.back().score = m.iou_score;
                seeded.detections.back().box = Impl::bounding_box(m);
                Impl::append(all, seeded);
            }
        }
    } else if (!s.subject_mode && !s.class_mode && !s.opts.seeds.empty()) {
        // Without a memory bank a click means nothing on any frame but its own,
        // so only the seeds drawn on this one are used -- one segmentation per
        // object, unioned, never one prompt holding everybody's clicks.
        std::map<int, sam::VisualPrompt> per_object;
        for (const SeedPrompt& seed : s.opts.seeds) {
            if (seed.frame != frame_id) continue;
            sam::VisualPrompt& vp = per_object[seed.object];
            const sam::VisualPrompt sc = Impl::scaled_prompt(seed.prompt, fx, fy);
            vp.pos_points.insert(vp.pos_points.end(), sc.pos_points.begin(),
                                 sc.pos_points.end());
            vp.neg_points.insert(vp.neg_points.end(), sc.neg_points.begin(),
                                 sc.neg_points.end());
            if (sc.use_box) { vp.box = sc.box; vp.use_box = true; }
        }
        for (const auto& kv : per_object) {
            sam::Result r = s.session.segmentVisual(kv.second);
            Impl::append(all, r);
        }
    }

    // Grounding DINO: one detection pass for every phrase, positive, negative
    // and feature-only alike, then one box-prompted SAM decode per box -- the
    // features are already on the device.
    if (!s.subject_mode && !s.class_mode && !s.opts.detector.empty() &&
        (!s.pos.empty() || !s.neg.empty() || !feat.empty())) {
        std::vector<std::string> phrases = s.pos;
        phrases.insert(phrases.end(), s.neg.begin(), s.neg.end());
        phrases.insert(phrases.end(), feat.begin(), feat.end());
        std::vector<gdino::Detection> boxes;
        try {
            gdino::DetectOptions go;
            go.box_threshold = s.opts.detector_threshold;
            boxes = s.detector.detect(rgb, phrases, go);
        } catch (const std::exception& e) {
            s.error = e.what();
            return failed();
        }
        for (const gdino::Detection& b : boxes) {
            sam::VisualPrompt vp;
            vp.box = {b.x0, b.y0, b.x1, b.y1};
            vp.use_box = true;
            sam::Result r = s.session.segmentVisual(vp);
            if (r.detections.empty()) {
                if (!s.session.lastError().empty()) return failed();
                continue;
            }
            r.detections.resize(1);
            r.detections[0].box = vp.box;
            r.detections[0].score = b.score;
            const size_t k = (size_t)b.phrase;
            Impl::append(k < s.pos.size()                ? all
                         : k < s.pos.size() + s.neg.size() ? neg
                                                           : feat_found,
                         r);
        }
    }

    for (size_t i = positive_count; i < positive_count + negative_count; ++i)
        Impl::append(neg, phrase_results[i]);
    for (size_t i = positive_count + negative_count; i < phrase_results.size(); ++i)
        Impl::append(feat_found, phrase_results[i]);
    st.scaled = nn::Image();
    s.frame = frame_id + 1;
    return true;
}

bool Masker::finish(MaskStage& stage, sam::Mask& out, sam::Result* overlay_out,
                    sam::Mask* features_out) const {
    const Impl& s = *impl_;
    MaskStage::Data& st = *stage.d_;
    if (features_out) *features_out = sam::Mask{};
    const int width = st.width, height = st.height;
    const int scaled_w = st.scaled_w, scaled_h = st.scaled_h;
    const bool capped = scaled_w != width || scaled_h != height;
    const size_t n = (size_t)scaled_w * scaled_h;
    const bool want_features = features_out && st.features && !s.feat.empty();
    sam::Result& all = st.all;

    if (s.class_mode) {
        // One detection per class: the margin dilates each of its components
        // on its own, as it does SAM's instances.
        const size_t C = (size_t)s.classes.channels();
        if (st.logits.size() != n * C) {
            st.error = "ssnet: the class logits do not cover the mask grid";
            return false;
        }
        const float p = std::min(0.999f, std::max(0.001f, s.opts.threshold));
        const float t = std::log(p / (1.0f - p));
        auto detect = [&](const Impl::Channel& c, sam::Result& into) {
            sam::Detection d;
            d.mask.width = scaled_w;
            d.mask.height = scaled_h;
            d.mask.data.resize(n);
            bool any = false;
            for (size_t i = 0; i < n; ++i) {
                const float v = st.logits[i * C + (size_t)c.index];
                const bool on = c.invert ? v < -t : v > t;
                d.mask.data[i] = on ? 255 : 0;
                any |= on;
            }
            if (!any) return;
            d.box = Impl::bounding_box(d.mask);
            d.score = d.mask.iou_score = 1.0f;
            into.detections.push_back(std::move(d));
        };
        for (const Impl::Channel& c : s.pos_ch) detect(c, all);
        for (const Impl::Channel& c : s.neg_ch) detect(c, st.neg);
        if (want_features)
            for (const Impl::Channel& c : s.feat_ch) detect(c, st.feat_found);
        st.logits = std::vector<float>();
    }

    // Component bounds and margins are measured in scaled-image pixels.
    std::vector<uint8_t> hit(n, 0);
    compose_hit(all, st.neg, s.opts.dilate_ratio, hit);

    // Covered -> 0 (255 under `keep`), at the caller's resolution.
    auto emit = [&](const std::vector<uint8_t>& covered, bool keep, sam::Mask& m) {
        std::vector<uint8_t> mask(n);
        const uint8_t* src = covered.data();
        uint8_t* dst = mask.data();
        nn::parallel_for((int64_t)n, [src, dst, keep](int64_t lo, int64_t hi) {
            for (int64_t i = lo; i < hi; ++i)
                dst[i] = (uint8_t)(((src[i] != 0) == keep) ? 255 : 0);
        }, /*min_chunk=*/65536);
        m.width = width;
        m.height = height;
        if (!capped)
            m.data = std::move(mask);
        else
            upscale_nearest(mask, scaled_w, scaled_h, m.data, width, height);
    };
    // With nothing to keep by name, "keep the named" would keep nothing.
    emit(hit, s.opts.keep_prompted && hasTarget(), out);
    if (want_features) {
        // Grounding DINO answers a phrase it cannot place with a box round the
        // whole frame (0.32 for "sky" indoors, 0.59 on real sky), which SAM
        // fills with everything: as a feature mask that hides the frame.
        const float fw = 0.95f * scaled_w, fh = 0.95f * scaled_h;
        auto& fd = st.feat_found.detections;
        if (!s.class_mode)
            fd.erase(std::remove_if(fd.begin(), fd.end(),
                                    [&](const sam::Detection& d) {
                                        return d.box.x1 - d.box.x0 >= fw &&
                                               d.box.y1 - d.box.y0 >= fh;
                                    }),
                     fd.end());
        // No margin: it covers the halo round a moving object, and grown into
        // the skyline it would take the rooftops a distant scene registers by.
        std::vector<uint8_t> covered(n, 0);
        compose_hit(st.feat_found, sam::Result{}, 0.0f, covered);
        emit(covered, false, *features_out);
    }

    if (overlay_out) {
        // The overlay is drawn over the caller's image, so per-instance masks
        // have to come back to its resolution too.
        if (capped) {
            for (auto& d : all.detections) {
                if (d.mask.data.size() != n) continue;
                std::vector<uint8_t> up;
                upscale_nearest(d.mask.data, scaled_w, scaled_h, up, width, height);
                d.mask.data = std::move(up);
                d.mask.width = width;
                d.mask.height = height;
                const double fx = (double)width / scaled_w;
                const double fy = (double)height / scaled_h;
                d.box.x0 = (float)(d.box.x0 * fx);
                d.box.x1 = (float)(d.box.x1 * fx);
                d.box.y0 = (float)(d.box.y0 * fy);
                d.box.y1 = (float)(d.box.y1 * fy);
            }
        }
        *overlay_out = std::move(all);
    }
    return true;
}

}  // namespace sam
