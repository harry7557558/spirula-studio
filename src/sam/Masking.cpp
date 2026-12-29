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

    // For the overlay and the subject mask's margin; false and {} when empty. The
    // pipeline's mask_bounding_box lives behind sam/pipeline/, which this file is not part of.
    static bool find_box(const sam::Mask& m, sam::Box& box) {
        box = {};
        const int w = m.width, h = m.height;
        if (w <= 0 || h <= 0) return false;
        // Each row's first and last set pixel, rows in parallel: a frame-sized mask a class.
        std::vector<int> first((size_t)h, -1), last((size_t)h, -1);
        nn::parallel_for(h, [&](int64_t lo, int64_t hi) {
            for (int64_t y = lo; y < hi; ++y) {
                const uint8_t* row = m.data.data() + (size_t)y * w;
                int a = 0, b = w - 1;
                while (a < w && row[a] <= 127) ++a;
                if (a == w) continue;
                while (row[b] <= 127) --b;
                first[(size_t)y] = a;
                last[(size_t)y] = b;
            }
        }, /*min_chunk=*/64);
        int x0 = w, y0 = -1, x1 = -1, y1 = -1;
        for (int y = 0; y < h; ++y) {
            if (first[(size_t)y] < 0) continue;
            if (y0 < 0) y0 = y;
            y1 = y;
            x0 = std::min(x0, first[(size_t)y]);
            x1 = std::max(x1, last[(size_t)y]);
        }
        if (y0 < 0) return false;
        box = {(float)x0, (float)y0, (float)x1, (float)y1};
        return true;
    }
    static sam::Box bounding_box(const sam::Mask& m) {
        sam::Box box;
        find_box(m, box);
        return box;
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
    int width = 0, height = 0;         // the caller's image, and every mask's
    std::vector<float> subject;        // BiRefNet's input, until infer() runs it
    ssnet::Input input;                // the class pack's, until infer() queues it
    ssnet::Pending pass;               // ... and its head, until finish() reads it
    std::vector<std::pair<int, bool>> picks;  // that pass's planes: channel, invert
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
    // Each model resizes the frame once, from the source, to the size it runs at.
    try {
        if (s.subject_mode) st.subject = birefnet::Predictor::prepare(image);
        if (s.class_mode)
            st.input = s.classes.prepare(image.data.data(), image.width, image.height,
                                         image.width, image.height);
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
            d.mask.width = image.width;
            d.mask.height = image.height;
            d.mask.data = s.subject.segment(st.subject, image.width, image.height);
            st.subject = std::vector<float>();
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
            st.picks.clear();
            for (const auto* chs : {&s.pos_ch, &s.neg_ch, features ? &s.feat_ch : nullptr})
                if (chs)
                    for (const Impl::Channel& c : *chs)
                        st.picks.emplace_back(c.index, c.invert);
            std::sort(st.picks.begin(), st.picks.end());
            st.picks.erase(std::unique(st.picks.begin(), st.picks.end()), st.picks.end());
            // Thresholding the logit at logit(p) is thresholding the sigmoid at p.
            const float p = std::min(0.999f, std::max(0.001f, s.opts.threshold));
            const float t = std::log(p / (1.0f - p));
            std::vector<ssnet::MaskPick> picks;
            for (const auto& [index, invert] : st.picks)
                picks.push_back({index, invert ? -t : t, invert});
            // Nothing reads the head of feature phrases a run does not write.
            if (!picks.empty()) st.pass = s.classes.submitMasks(st.input, picks);
            st.input = ssnet::Input();
        } catch (const std::exception& e) {
            s.error = e.what();
            return failed();
        }
    } else if (!s.session.encodeImage(image)) {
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
                const sam::VisualPrompt& vp = seed.prompt;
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
            const sam::VisualPrompt& sc = seed.prompt;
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
            boxes = s.detector.detect(image, phrases, go);
        } catch (const std::exception& e) {
            s.error = e.what();
            return failed();
        }
        // Grounding DINO boxes the whole frame for a phrase it cannot place (0.32
        // for "sky" indoors, 0.59 on real sky), and SAM fills that box: as a
        // feature mask it hides the frame. SAM 3 has no such failure.
        const float whole_w = 0.95f * image.width, whole_h = 0.95f * image.height;
        for (const gdino::Detection& b : boxes) {
            const size_t k = (size_t)b.phrase;
            const bool feature = k >= s.pos.size() + s.neg.size();
            if (feature && b.x1 - b.x0 >= whole_w && b.y1 - b.y0 >= whole_h) continue;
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
            Impl::append(feature ? feat_found : k < s.pos.size() ? all : neg, r);
        }
    }

    for (size_t i = positive_count; i < positive_count + negative_count; ++i)
        Impl::append(neg, phrase_results[i]);
    for (size_t i = positive_count + negative_count; i < phrase_results.size(); ++i)
        Impl::append(feat_found, phrase_results[i]);
    s.frame = frame_id + 1;
    return true;
}

bool Masker::finish(MaskStage& stage, sam::Mask& out, sam::Result* overlay_out,
                    sam::Mask* features_out) const {
    const Impl& s = *impl_;
    MaskStage::Data& st = *stage.d_;
    if (features_out) *features_out = sam::Mask{};
    const int width = st.width, height = st.height;
    const size_t n = (size_t)width * height;
    const bool want_features = features_out && st.features && !s.feat.empty();
    sam::Result& all = st.all;

    if (s.class_mode) {
        // One detection per class: the margin dilates each of its components
        // on its own, as it does SAM's instances.
        std::vector<std::vector<uint8_t>> planes;
        try {
            if (st.pass.valid()) planes = s.classes.masks(std::move(st.pass));
        } catch (const std::exception& e) {
            st.error = e.what();
            return false;
        }
        if (planes.size() != st.picks.size() ||
            std::any_of(planes.begin(), planes.end(),
                        [n](const std::vector<uint8_t>& m) { return m.size() != n; })) {
            st.error = "ssnet: the class masks do not cover the frame";
            return false;
        }
        // A plane serves every phrase of its class; the last of them takes it.
        std::vector<int> uses(planes.size(), 0);
        auto plane_of = [&](const Impl::Channel& c) {
            return (size_t)(std::lower_bound(st.picks.begin(), st.picks.end(),
                                             std::make_pair(c.index, c.invert)) -
                            st.picks.begin());
        };
        for (const auto* chs : {&s.pos_ch, &s.neg_ch, want_features ? &s.feat_ch : nullptr})
            if (chs)
                for (const Impl::Channel& c : *chs) ++uses[plane_of(c)];
        auto detect = [&](const Impl::Channel& c, sam::Result& into) {
            const size_t k = plane_of(c);
            sam::Detection d;
            d.mask.width = width;
            d.mask.height = height;
            if (--uses[k] == 0) d.mask.data = std::move(planes[k]);
            else d.mask.data = planes[k];
            if (!Impl::find_box(d.mask, d.box)) return;
            d.score = d.mask.iou_score = 1.0f;
            into.detections.push_back(std::move(d));
        };
        for (const Impl::Channel& c : s.pos_ch) detect(c, all);
        for (const Impl::Channel& c : s.neg_ch) detect(c, st.neg);
        if (want_features)
            for (const Impl::Channel& c : s.feat_ch) detect(c, st.feat_found);
    }

    std::vector<uint8_t> hit(n, 0);
    compose_hit(all, st.neg, s.opts.dilate_ratio, hit);

    // Covered -> 0 (255 under `keep`).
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
        m.data = std::move(mask);
    };
    // With nothing to keep by name, "keep the named" would keep nothing.
    emit(hit, s.opts.keep_prompted && hasTarget(), out);
    if (want_features) {
        // No margin: it covers the halo round a moving object, and grown into
        // the skyline it would take the rooftops a distant scene registers by.
        std::vector<uint8_t> covered(n, 0);
        compose_hit(st.feat_found, sam::Result{}, 0.0f, covered);
        emit(covered, false, *features_out);
    }

    if (overlay_out) {
        *overlay_out = std::move(all);
    }
    return true;
}

}  // namespace sam
