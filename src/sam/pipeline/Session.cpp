// Session: the public entry points for single-image work.
//
// Ownership: the Session owns the model, the activation arena and the current
// frame's backbone features. Backbone output lives in VramPool slots so it
// survives the arena rewind between prompts -- encode once, prompt many times,
// which is the whole point of the split.

#include "sam/pipeline/Session.h"

#include "core/VulkanDeviceSelection.h"
#include "sam/Common.h"
#include "nn/Device.h"
#include "nn/core/Error.h"
#include "nn/core/Log.h"
#include "sam/model/Variants.h"
#include "sam/pipeline/PostProcess.h"
#include "nn/vk/EmbeddedSpirv.h"
#include "nn/vk/Pipelines.h"
#include "nn/vk/Stream.h"

#include <algorithm>
#include <cmath>
#include <cstring>

NN_DECLARE_EMBEDDED_MODULES(sam)

namespace sam {

namespace {

float sigmoid(float x) { return 1.0f / (1.0f + std::exp(-x)); }

// The arena is sized for the peak of the image encoder, which is the deepest
// stage: the neck's 4x transposed convolution holds a 288x288x256 output, its
// GEMM staging buffer and the im2col columns at once. Measured against the
// released SAM 3 checkpoint at its native 1008x1008, concept segmentation and
// video tracking both peak at 317 MiB (`spirula-sam --vram` prints it), so
// this is roughly 1.6x headroom. Overflowing it is a descriptive error, not a
// corruption: nn::Arena refuses to grow while pointers are live.
constexpr uint64_t kArenaReserve = 512ull << 20;

// Hiera's peak is driven by its widest block, which holds several copies of the
// stride-4 token map at once: measured 301 MiB for Hiera-T and 426 MiB for
// Hiera-L at 1024x1024, i.e. ~45 bytes per (stride-4 token x embed dim). The
// arena refuses to grow once a forward pass is under way, so this has to be
// right up front rather than discovered.
uint64_t arena_reserve_for(const SamModel& m) {
    if (m.family() != Family::Sam2) return kArenaReserve;
    const uint64_t tokens = (uint64_t)(m.imgSize() / 4) * (uint64_t)(m.imgSize() / 4);
    const uint64_t need = tokens * (uint64_t)m.hp().hiera_embed_dim * 64;
    return std::max(kArenaReserve, need);
}

// Whether a load request would produce the model already on the device. The
// device is not compared here: it is an identity, checked by loadModel against
// the live context. `validation` is a Context property, not a model one.
bool same_model(const ModelParams& a, const ModelParams& b) {
    return a.model_path == b.model_path && a.img_size == b.img_size;
}

}  // namespace

// ================
// Session
// ================

Session::Session() : impl_(new Impl()) {}
Session::~Session() { unload(); }

void Session::unload() {
    const bool was_loaded = impl_->loaded;
    impl_->loaded = false;
    impl_->feats = {};
    impl_->device_selector.clear();
    impl_->text_cache_ids.clear();
    impl_->text_cache_next = 0;
    // Nothing to give back, or the device is already gone (nn::shutdown() ran
    // first, which frees all of this wholesale).
    if (!was_loaded || !vk::Context::initialized()) return;
    // The process-wide pool outlives the session. Trackers and the stream
    // release their own allocations.
    static constexpr vk::PoolSlot kOwned[] = {
        vk::PoolSlot::Weights,      vk::PoolSlot::RepackedWeights,
        vk::PoolSlot::RopeTable,    vk::PoolSlot::PosEncTable,
        vk::PoolSlot::PromptEncCache,
        vk::PoolSlot::BackboneFeat, vk::PoolSlot::NeckDet,
        vk::PoolSlot::NeckTrk,      vk::PoolSlot::NeckPe,
        vk::PoolSlot::TextFeat,     vk::PoolSlot::PromptFeat,
        vk::PoolSlot::FusionFeat,   vk::PoolSlot::MaskLogits,
    };
    try {
        vk::Stream::get().sync();
        impl_->model = SamModel{};
        for (vk::PoolSlot s : kOwned) vk::VramPool::get().releaseSlot(s);
        impl_->arena.reset();
        impl_->arena.release();
    } catch (const std::exception& e) {
        NN_LOG_ERROR("unload: %s\n", e.what());
    }
}

bool Session::isLoaded() const { return impl_->loaded; }
bool Session::supportsTextPrompts() const {
    return impl_->loaded && impl_->model.canTextPrompt();
}
bool Session::imageEncoded() const { return impl_->feats.valid(); }
const std::string& Session::lastError() const { return impl_->error; }

bool freeze_device(const std::string& device, std::string& error, bool validation,
                   bool profile) {
    try {
        // Empty defaults inherit the live or configured identity.
        if (device.empty() && !nn::current_device_selector().empty()) {
            error.clear();
            return true;
        }
        const std::string recorded = nn::configured_device_selector();
        const std::string request = device.empty() ? recorded : device;
        const spirula::vkselect::Request req =
            spirula::vkselect::requestFrom(request, !request.empty());
        // Registers the resolved physical identity without creating a logical
        // device; a malformed, missing, ambiguous or unusable value throws the
        // resolver's own sentence here, before anything is allocated.
        nn::configure_device(req.text, validation, profile);
        error.clear();
        return true;
    } catch (const std::exception& e) {
        error = e.what();
        NN_LOG_ERROR("device selection: %s\n", e.what());
        return false;
    }
}

bool Session::loadModel(const ModelParams& params) {
    NN_ENSURE_EMBEDDED_MODULES(sam);
    // Validate the request before reuse; loaded weights cannot satisfy another GPU.
    if (!freeze_device(params.device, impl_->error, params.validation,
                       params.profile))
        return false;
    // Reuse only when the loaded model is the one asked for and the live device
    // is the same canonical UUID.
    if (impl_->loaded && same_model(impl_->loaded_params, params) &&
        impl_->device_selector == nn::current_device_selector()) {
        impl_->error.clear();
        return true;
    }
    try {
        impl_->feats = {};
        impl_->model.load(resolve_model(params.model_path), params.img_size);
        impl_->arena.reserve(arena_reserve_for(impl_->model));
        impl_->text_cache_ids.clear();
        impl_->text_cache_next = 0;
        impl_->loaded = true;
        impl_->loaded_params = params;
        // What the weights actually landed on -- the live context is the only
        // thing that can say, and it is what a later reuse compares against.
        impl_->device_selector = nn::current_device_selector();
        impl_->error.clear();
        return true;
    } catch (const std::exception& e) {
        impl_->error = e.what();
        NN_LOG_ERROR("loadModel: %s\n", e.what());
        return false;
    }
}

bool Session::encodeImage(const Image& image) {
    return encodeImage(image, 0, 0);
}

bool Session::encodeImage(const Image& image, int output_width, int output_height) {
    if (!impl_->loaded) {
        impl_->error = "no model loaded";
        return false;
    }
    if (image.empty() || image.channels != 3 || image.width <= 0 || image.height <= 0) {
        impl_->error = "encodeImage: expected a non-empty 3-channel RGB image";
        return false;
    }
    if (output_width < 0 || output_height < 0) {
        impl_->error = "encodeImage: output dimensions must be non-negative";
        return false;
    }
    try {
        impl_->arena.reset();
        vk::ArenaScope scope(impl_->arena);

        const int S = impl_->model.imgSize();
        auto host = model::preprocess_image(impl_->model, image.data.data(), image.width,
                                            image.height);
        nn::Tensor img = nn::arena_tensor(impl_->arena, nn::DType::F32, S, S, 3);
        nn::tensor_from_host(img, host.data(), (int64_t)host.size());

        model::encode_image(impl_->model, impl_->arena, img, impl_->feats);
        impl_->feats.orig_width = output_width > 0 ? output_width : image.width;
        impl_->feats.orig_height = output_height > 0 ? output_height : image.height;
        vk::Stream::get().sync();
        impl_->error.clear();
        return true;
    } catch (const std::exception& e) {
        impl_->error = e.what();
        NN_LOG_ERROR("encodeImage: %s\n", e.what());
        impl_->feats = model::ImageFeatures{};
        return false;
    }
}

// ---------------------------------------------------------------------------
// Concept prompt assembly
// ---------------------------------------------------------------------------

void Session::Impl::buildPrompt(const ConceptPrompt& prompt, const nn::Tensor& text_only_geometry,
                                const nn::Tensor& out_prompt, float* bias, float* valid) {
    const Hparams& h = model.hp();
    const int64_t D = h.neck_dim;
    const int64_t L = h.text_ctx_len;

    std::vector<int32_t> ids;
    if (!prompt.text.empty()) {
        NN_CHECK(model.canTextPrompt(),
                   "this checkpoint has no text encoder, so a text prompt cannot be "
                   "used (it is a visual-only export)");
        ids = model.tokenizer().encode(prompt.text, (int)L);
    } else {
        // No text: the reference still runs the encoder over an empty prompt
        // ([SOT, EOT] padded), which is not the same as skipping it -- the
        // fusion encoder and the scorer both expect the tokens to be there.
        ids.assign((size_t)L, 0);
        if (model.canTextPrompt()) {
            ids[0] = model.tokenizer().sotToken();
            ids[1] = model.tokenizer().eotToken();
        }
    }

    std::vector<model::Exemplar> exemplars;
    auto add_boxes = [&](const std::vector<Box>& boxes, int label) {
        for (const Box& b : boxes) {
            model::Exemplar e;
            e.cx = (b.x0 + b.x1) * 0.5f / (float)feats.orig_width;
            e.cy = (b.y0 + b.y1) * 0.5f / (float)feats.orig_height;
            e.w = (b.x1 - b.x0) / (float)feats.orig_width;
            e.h = (b.y1 - b.y0) / (float)feats.orig_height;
            e.label = label;
            exemplars.push_back(e);
        }
    };
    add_boxes(prompt.pos_exemplars, 0);
    add_boxes(prompt.neg_exemplars, 1);

    const int64_t n_geo = (int64_t)exemplars.size() + 1;  // + CLS
    const int64_t T = L + n_geo;

    {
        const nn::Tensor rows = out_prompt.slice0(0, L);
        const uint64_t bytes = (uint64_t)L * D * sizeof(float);
        const auto hit = std::find(text_cache_ids.begin(), text_cache_ids.end(), ids);
        if (hit != text_cache_ids.end()) {
            const uint32_t sub = (uint32_t)(hit - text_cache_ids.begin());
            vk::Stream::get().copy(rows.ptr,
                                   vk::VramPool::get().lookup(vk::PoolSlot::TextFeat, sub),
                                   bytes);
        } else {
            model::encode_text(model, arena, ids, rows);
            // 32 KiB an entry; a prompt holding more phrases than this is not
            // one anybody types.
            constexpr size_t kMaxCached = 32;
            size_t sub = text_cache_ids.size();
            if (sub < kMaxCached) {
                text_cache_ids.push_back(ids);
            } else {
                sub = text_cache_next++ % kMaxCached;
                text_cache_ids[sub] = ids;
            }
            nn::Tensor cached =
                nn::pool_tensor(vk::PoolSlot::TextFeat, (uint32_t)sub, nn::DType::F32, L, D);
            vk::Stream::get().copy(cached.ptr, rows.ptr, bytes);
        }
    }

    const nn::Tensor geometry = out_prompt.slice0(L, n_geo);
    if (exemplars.empty()) {
        vk::Stream::get().copy(geometry.ptr, text_only_geometry.ptr, geometry.bytes());
    } else {
        const int64_t G = model.grid();
        model::encode_geometry(model, arena, exemplars, feats.det[2].view(G * G, D),
                               model.neckPe().view(G * G, D), geometry);
    }

    // Padding tokens are masked out of every attention that reads the prompt,
    // and excluded from the mean the scorer pools over.
    int n_valid = 0;
    for (int64_t i = 0; i < L; ++i) {
        if (ids[(size_t)i] != 0) {
            bias[i] = 0.0f;
            ++n_valid;
        }
    }
    n_valid += (int)n_geo;
    const float inv = 1.0f / (float)std::max(n_valid, 1);
    for (int64_t i = 0; i < L; ++i) valid[i] = ids[(size_t)i] != 0 ? inv : 0.0f;
    std::fill(bias + L, bias + T, 0.0f);
    std::fill(valid + L, valid + T, inv);
}

// ---------------------------------------------------------------------------
// Promptable concept segmentation
// ---------------------------------------------------------------------------

std::vector<Result> Session::Impl::runConcepts(const std::vector<ConceptPrompt>& prompts) {
    const auto& h = model.hp();
    const int64_t D = h.neck_dim, NQ = h.ddec_num_queries;
    const int64_t G = model.grid(), N = G * G, S = G * 4;
    const uint64_t mask_bytes = (uint64_t)feats.orig_width * feats.orig_height;
    const uint64_t stride = (mask_bytes + 3) / 4 * 4;
    std::vector<Result> results(prompts.size());
    if (prompts.empty()) return results;
    vk::ArenaScope frame(arena);
    const auto pe = model.neckPe().view(N, D);
    const auto img_feats = feats.det[2].view(N, D);
    const nn::DType act_dt = nn::fp16_activations_enabled() ? nn::DType::F16 : nn::DType::F32;
    auto prefix = nn::arena_tensor(arena, act_dt, N, D);
    nn::strided_copy(prefix, img_feats, N, D, D, D);
    model::fusion_encoder_prefix(model, arena, prefix, pe);

    struct Readback {
        vk::DevicePtr ptr;
        void* mapped = nullptr;
        explicit Readback(uint64_t bytes) {
            ptr = vk::Allocator::get().allocHost(bytes, &mapped, "SAM phrase readback", true);
        }
        ~Readback() { vk::Allocator::get().free(ptr); }
    };
    struct Phrase {
        std::vector<Detection> detections;
        std::vector<int> keep;
        std::vector<int32_t> queries;
    };
    const auto prompt_tokens = [&h](const ConceptPrompt& prompt) {
        return h.text_ctx_len + 1 +
               (int64_t)(prompt.pos_exemplars.size() + prompt.neg_exemplars.size());
    };
    nn::Tensor text_only_geometry;
    if (std::any_of(prompts.begin(), prompts.end(), [&](const ConceptPrompt& prompt) {
            return prompt_tokens(prompt) == h.text_ctx_len + 1;
        })) {
        text_only_geometry = nn::arena_tensor(arena, nn::DType::F32, 1, D);
        model::encode_geometry(model, arena, {}, img_feats, pe, text_only_geometry);
    }

    constexpr size_t kMaxPhrases = 8;
    constexpr uint64_t kArenaMargin = 64 * 1024;
    for (size_t first = 0; first < prompts.size();) {
        const uint64_t available = arena.capacity() - vk::Arena::alignedBytes(arena.mark());
        const size_t limit = std::min(kMaxPhrases, prompts.size() - first);
        size_t count = 0;
        int64_t T = 0;
        uint64_t prompt_scratch = 0, mask_scratch = 0;
        for (; count < limit; ++count) {
            const auto& prompt = prompts[first + count];
            const int64_t tokens = prompt_tokens(prompt);
            const int64_t padded = std::max(T, tokens);
            const auto build = std::max(prompt_scratch,
                model::concept_prompt_scratch_bytes(model, arena, tokens));
            const int64_t max_masks = prompt.max_detections > 0 ?
                std::min<int64_t>(NQ, prompt.max_detections) : NQ;
            const auto decode = std::max(mask_scratch,
                model::concept_mask_scratch_bytes(model, arena, tokens, max_masks, stride, act_dt));
            // One phrase can size mask workspace after thresholding.
            const auto bytes = model::concept_batch_bytes(
                model, arena, (int)count + 1, padded, build, count == 0 ? 0 : decode, act_dt);
            if (bytes + kArenaMargin > available) break;
            T = padded;
            prompt_scratch = build;
            mask_scratch = decode;
        }
        NN_CHECK(count > 0, "Concept Segmentation prompt exceeds activation arena headroom");

        vk::ArenaScope batch(arena);
        std::vector<Phrase> phrases(count);
        auto fused = nn::arena_tensor(arena, act_dt, count * N, D);
        auto tokens = nn::arena_tensor(arena, nn::DType::F32, count * T, D);
        auto bias = nn::arena_tensor(arena, nn::DType::F32, count, T);
        auto valid = nn::arena_tensor(arena, nn::DType::F32, count, T);
        std::vector<float> host_bias(count * T, -1e9f), host_valid(count * T, 0.0f);
        for (size_t b = 0; b < count; ++b) {
            const auto& prompt = prompts[first + b];
            const int64_t length = prompt_tokens(prompt);
            buildPrompt(prompt, text_only_geometry, tokens.slice0(b * T, length),
                        host_bias.data() + b * T, host_valid.data() + b * T);
            if (length < T) nn::fill(tokens.slice0(b * T + length, T - length), 0.0f);
        }
        nn::tensor_from_host(bias, host_bias.data(), count * T);
        nn::tensor_from_host(valid, host_valid.data(), count * T);
        nn::strided_copy(fused, prefix, count, N * D, 0, N * D);
        model::fusion_encoder(model, arena, fused, pe, tokens, T, bias, true, (int)count);
        model::DetrOutputs det;
        model::detr_decoder(model, arena, fused, pe, tokens, T, bias, valid, det, (int)count);

        const uint64_t boxes_offset = det.class_scores.bytes();
        const uint64_t presence_offset = boxes_offset + det.boxes.bytes();
        Readback readback(presence_offset + det.presence.bytes());
        auto& stream = vk::Stream::get();
        stream.copy(readback.ptr, det.class_scores.ptr, boxes_offset);
        stream.copy(readback.ptr + boxes_offset, det.boxes.ptr, det.boxes.bytes());
        stream.copy(readback.ptr + presence_offset, det.presence.ptr, det.presence.bytes());
        stream.sync();
        const auto* scores = static_cast<const float*>(readback.mapped);
        const auto* all_boxes = scores + boxes_offset / sizeof(float);
        const auto* presence = scores + presence_offset / sizeof(float);
        for (size_t b = 0; b < count; ++b) {
            auto& p = phrases[b];
            const auto& prompt = prompts[first + b];
            const float* score = scores + b * NQ;
            const float* boxes = all_boxes + b * NQ * 4;
            const float presence_prob = sigmoid(presence[b]);
            struct Candidate { int query; float score; Box box; };
            std::vector<Candidate> cands;
            for (int64_t q = 0; q < NQ; ++q) {
                const float logit = std::max(-12.0f, std::min(12.0f, score[q]));
                const float value = sigmoid(logit) * presence_prob;
                if (value < prompt.score_threshold) continue;
                cands.push_back({(int)q, value,
                    cxcywh_to_xyxy(boxes[q * 4], boxes[q * 4 + 1],
                                  boxes[q * 4 + 2], boxes[q * 4 + 3],
                                  feats.orig_width, feats.orig_height)});
            }
            NN_LOG_INFO("[pcs] %zu queries over threshold %.2f (presence %.3f)\n",
                        cands.size(), prompt.score_threshold, presence_prob);
            p.detections.reserve(cands.size());
            for (const Candidate& c : cands) {
                Detection d;
                d.box = c.box;
                d.score = d.iou_score = c.score;
                p.detections.push_back(std::move(d));
            }
            p.keep = nms(p.detections, prompt.nms_threshold);
            if (prompt.max_detections > 0 && (int)p.keep.size() > prompt.max_detections)
                p.keep.resize((size_t)prompt.max_detections);
            for (int k : p.keep) p.queries.push_back((int32_t)cands[(size_t)k].query);
        }
        // Bound mapped mask storage even for low thresholds or large source images.
        constexpr uint64_t kReadbackLimit = 128ull << 20;
        const uint64_t masks_per_chunk = std::max<uint64_t>(1, kReadbackLimit / stride);
        uint64_t total_masks = 0;
        for (const auto& p : phrases) total_masks += p.keep.size();
        if (total_masks) {
            const uint64_t chunk = std::min(total_masks, masks_per_chunk);
            Readback masks(chunk * stride);
            struct Output { size_t phrase, row; uint64_t offset; };
            std::vector<Output> outputs;
            outputs.reserve((size_t)chunk);
            auto collect = [&] {
                if (outputs.empty()) return;
                stream.sync();
                for (const auto& output : outputs) {
                    auto& p = phrases[output.phrase];
                    Detection& d = p.detections[(size_t)p.keep[output.row]];
                    d.mask.width = feats.orig_width;
                    d.mask.height = feats.orig_height;
                    const auto* src = static_cast<const uint8_t*>(masks.mapped) + output.offset;
                    d.mask.data.assign(src, src + mask_bytes);
                    d.mask.iou_score = d.score;
                    d.mask.instance_id = d.instance_id = (int)output.row + 1;
                    results[first + output.phrase].detections.push_back(std::move(d));
                }
                outputs.clear();
            };
            for (size_t b = 0; b < count; ++b) {
                auto& p = phrases[b];
                const int64_t n = (int64_t)p.keep.size();
                if (!n) continue;
                const int64_t length = prompt_tokens(prompts[first + b]);
                const auto mask_headroom = arena.capacity() - vk::Arena::alignedBytes(arena.mark());
                NN_CHECK(model::concept_mask_scratch_bytes(model, arena, length, n, stride, act_dt) <=
                             mask_headroom,
                         "Concept Segmentation masks exceed activation arena headroom");
                vk::ArenaScope decode(arena);
                auto ids = nn::arena_tensor(arena, nn::DType::I32, n);
                stream.upload(ids.ptr, p.queries.data(), n * sizeof(int32_t));
                auto sel = nn::arena_tensor(arena, nn::DType::F32, n, D);
                nn::gather_rows(sel, det.queries.slice0(b * NQ, NQ), ids);
                auto logits = nn::arena_tensor(arena, nn::DType::F32, n, S * S);
                model::segmentation_head(model, arena, fused.slice0(b * N, N), feats, sel, n,
                                         tokens.slice0(b * T, length), length,
                                         bias.slice0(b, 1).view(length), logits);
                auto out = nn::arena_tensor(arena, nn::DType::U8, (int64_t)stride);
                for (int64_t i = 0; i < n; ++i) {
                    nn::resize_binarize(out, logits.slice0(i, 1).view(S, S),
                                        feats.orig_height, feats.orig_width, 0.0f);
                    const uint64_t offset = outputs.size() * stride;
                    stream.copy(masks.ptr + offset, out.ptr, stride);
                    outputs.push_back({b, (size_t)i, offset});
                    if (outputs.size() == chunk) collect();
                }
            }
            collect();
        }
        first += count;
    }
    return results;
}

// Resize each mask row to the original resolution, threshold at 0 and pull back
// the bytes. Both steps run on device (resample.slang::resize_binarize) so a
// 200-instance frame moves 200 x W x H BYTES instead of floats.
void Session::Impl::exportMasks(const nn::Tensor& masks, int64_t n, int64_t mask_size,
                                std::vector<Detection>& dets,
                                const std::vector<int>& keep, Result& result) {
    const int W = feats.orig_width, H = feats.orig_height;
    const int64_t bytes = (int64_t)W * H;

    vk::ArenaScope scope(arena);
    nn::Tensor out_u8 = nn::arena_tensor(arena, nn::DType::U8, (bytes + 3) / 4 * 4);
    for (int64_t i = 0; i < n; ++i) {
        nn::resize_binarize(out_u8, masks.slice0(i, 1).view(mask_size, mask_size), H, W,
                            0.0f);
        Detection& d = dets[(size_t)keep[(size_t)i]];
        d.mask.width = W;
        d.mask.height = H;
        d.mask.data.resize((size_t)bytes);
        d.mask.iou_score = d.score;
        d.mask.instance_id = (int)i + 1;
        d.instance_id = (int)i + 1;
        vk::Stream::get().download(d.mask.data.data(), out_u8.ptr, (uint64_t)bytes);
        result.detections.push_back(std::move(d));
    }
}

Result Session::segmentConcept(const ConceptPrompt& prompt) {
    auto results = segmentConcepts({prompt});
    return results.empty() ? Result{} : std::move(results.front());
}

std::vector<Result> Session::segmentConcepts(const std::vector<ConceptPrompt>& prompts) {
    if (!impl_->loaded || !impl_->feats.valid()) {
        impl_->error = "segmentConcept: call encodeImage() first";
        return {};
    }
    if (impl_->model.visualOnly()) {
        impl_->error = "segmentConcept: this checkpoint is a visual-only export and has "
                       "no detector; use segmentVisual() or the visual tracker";
        return {};
    }
    try {
        NN_SCOPED_TIMER("segmentConcept");
        auto results = impl_->runConcepts(prompts);
        impl_->error.clear();
        return results;
    } catch (const std::exception& e) {
        impl_->error = e.what();
        NN_LOG_ERROR("segmentConcept: %s\n", e.what());
        return {};
    }
}

// ---------------------------------------------------------------------------
// Promptable visual segmentation
// ---------------------------------------------------------------------------

void Session::Impl::ensureTrkNeck() {
    model::ensure_trk_neck(model, arena, feats);
}

int64_t Session::Impl::buildSparsePrompt(const VisualPrompt& prompt,
                                         nn::Tensor& out_sparse) {
    const int64_t D = model.hp().sam_embed_dim;
    const int num_pos_feats = (int)(D / 2);
    const int img = model.imgSize();

    // The reference's ordering: box corners first (labels 2 and 3), then the
    // user's positive and negative clicks, then one padding token. The padding
    // token stays even when a box is present, because the box is merged into
    // the point stream rather than passed separately.
    struct Tok { float x, y; int label; };
    std::vector<Tok> toks;
    if (prompt.use_box) {
        toks.push_back({prompt.box.x0, prompt.box.y0, 2});
        toks.push_back({prompt.box.x1, prompt.box.y1, 3});
    }
    for (const Point& p : prompt.pos_points) toks.push_back({p.x, p.y, 1});
    for (const Point& p : prompt.neg_points) toks.push_back({p.x, p.y, 0});
    toks.push_back({0.0f, 0.0f, -1});

    const int64_t n = (int64_t)toks.size();
    std::vector<float> host((size_t)(n * D));
    std::vector<float> enc((size_t)D);
    for (int64_t i = 0; i < n; ++i) {
        float* dst = host.data() + (size_t)(i * D);
        if (toks[(size_t)i].label < 0) {
            std::memcpy(dst, model.notAPointEmbed(), (size_t)D * sizeof(float));
            continue;
        }
        // Original pixels -> model input pixels -> pixel centers -> [0, 1].
        const float px = toks[(size_t)i].x / (float)feats.orig_width * (float)img + 0.5f;
        const float py = toks[(size_t)i].y / (float)feats.orig_height * (float)img + 0.5f;
        pe_encode_coord(enc.data(), px / (float)img, py / (float)img, model.peGaussian(),
                        num_pos_feats);
        const float* pe = model.pointEmbed(toks[(size_t)i].label);
        for (int64_t d = 0; d < D; ++d) dst[d] = enc[(size_t)d] + pe[d];
    }

    out_sparse = nn::arena_tensor(arena, nn::DType::F32, n, D);
    nn::tensor_from_host(out_sparse, host.data(), (int64_t)host.size());
    return n;
}

Result Session::segmentVisual(const VisualPrompt& prompt) {
    if (!impl_->loaded || !impl_->feats.valid()) {
        impl_->error = "segmentVisual: call encodeImage() first";
        return {};
    }
    if (prompt.pos_points.empty() && prompt.neg_points.empty() && !prompt.use_box) {
        impl_->error = "segmentVisual: give at least one point or a box";
        return {};
    }
    try {
        NN_SCOPED_TIMER("segmentVisual");
        impl_->ensureTrkNeck();
        const Hparams& h = impl_->model.hp();
        const int64_t D = h.sam_embed_dim;
        const int G = impl_->model.grid();
        const int64_t N = (int64_t)G * G;
        const int64_t S = (int64_t)G * 4;

        vk::ArenaScope scope(impl_->arena);

        nn::Tensor sparse;
        const int64_t n_sparse = impl_->buildSparsePrompt(prompt, sparse);

        // Single-image PVS has no memory, so the features enter with the
        // learned "no memory" embedding added (directly_add_no_mem_embed).
        nn::Tensor embed = nn::arena_tensor(impl_->arena, nn::DType::F32, N, D);
        nn::add(embed, impl_->feats.trk[2].view(N, D),
                impl_->model.w().get("no_mem_embed"));

        model::SamDecoderOutputs dec;
        model::sam_mask_decoder(impl_->model, impl_->arena, embed, sparse, n_sparse,
                                impl_->feats.trk[0], impl_->feats.trk[1], dec);

        Result r = impl_->collectSamMasks(dec, prompt.multimask, S);
        impl_->error.clear();
        return r;
    } catch (const std::exception& e) {
        impl_->error = e.what();
        NN_LOG_ERROR("segmentVisual: %s\n", e.what());
        return {};
    }
}

Result Session::Impl::collectSamMasks(const model::SamDecoderOutputs& dec, bool multimask,
                                      int64_t mask_size) {
    const Hparams& h = model.hp();
    const int64_t NM = h.num_mask_tokens();
    const int64_t D = h.sam_embed_dim;
    const int W = feats.orig_width, H = feats.orig_height;
    Result result;

    std::vector<float> iou((size_t)NM), obj(1), tokens((size_t)(NM * D));
    nn::tensor_to_host(dec.iou, iou.data(), NM);
    nn::tensor_to_host(dec.obj_score, obj.data(), 1);
    nn::tensor_to_host(dec.mask_tokens, tokens.data(), NM * D);
    const float obj_score = sigmoid(obj[0]);

    // Slot 0 is the single-mask output; slots 1..3 are the ambiguity-resolving
    // ones, which is what multimask returns.
    const int64_t begin = multimask ? 1 : 0;
    const int64_t end = multimask ? NM : 1;

    vk::ArenaScope scope(arena);
    const int64_t bytes = (int64_t)W * H;
    nn::Tensor out_u8 = nn::arena_tensor(arena, nn::DType::U8, (bytes + 3) / 4 * 4);

    for (int64_t k = begin; k < end; ++k) {
        nn::resize_binarize(out_u8, dec.masks.slice0(k, 1).view(mask_size, mask_size), H, W,
                            0.0f);
        Detection d;
        d.mask.width = W;
        d.mask.height = H;
        d.mask.data.resize((size_t)bytes);
        vk::Stream::get().download(d.mask.data.data(), out_u8.ptr, (uint64_t)bytes);
        d.mask.iou_score = iou[(size_t)k];
        d.mask.obj_score = obj_score;
        d.mask.instance_id = (int)k;
        d.score = iou[(size_t)k];
        d.iou_score = iou[(size_t)k];
        d.instance_id = (int)k;
        d.sam_token.assign(tokens.begin() + (size_t)(k * D),
                           tokens.begin() + (size_t)((k + 1) * D));
        mask_bounding_box(d.mask, d.box);
        result.detections.push_back(std::move(d));
    }
    return result;
}

// ---------------------------------------------------------------------------
// Diagnostics
// ---------------------------------------------------------------------------

std::string Session::vramReport() const {
    std::string s;
    char line[256];
    uint64_t total = 0;
    for (const auto& e : vk::VramPool::get().breakdown()) {
        std::snprintf(line, sizeof line, "  %-18s %-12s %8.1f MiB\n", e.name.c_str(),
                      vk::vram_category_name(e.category), e.capacity / 1048576.0);
        s += line;
        total += e.capacity;
    }
    // The high-water mark is what the reserve should be tuned against; it is
    // the one number here that is not simply a capacity we chose.
    std::snprintf(line, sizeof line, "  %-18s %-12s %8.1f MiB (peak %.1f MiB)\n", "arena",
                  "workspace", impl_->arena.capacity() / 1048576.0,
                  impl_->arena.highWater() / 1048576.0);
    s += line;
    total += impl_->arena.capacity();
    std::snprintf(line, sizeof line, "  %-18s %-12s %8.1f MiB\n", "TOTAL", "",
                  total / 1048576.0);
    s += line;
    return s;
}

void Session::printProfile() { vk::Stream::get().report(); }

}  // namespace sam
