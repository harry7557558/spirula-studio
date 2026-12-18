// The dataset screen's basic reconstruction options, lenses and rigs.

#include "app/gui/GuiApp.h"

#include "app/gui/DatasetPrep.h"
#include "app/gui/Ui.h"
#include "data/rosbag/BagScan.h"
#include "i18n/catalog/Dataset.h"
#include "i18n/catalog/SfmOptions.h"

#include "imgui.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <filesystem>
#include <iterator>
#include <string>

namespace fs = std::filesystem;
namespace i18n = spirula::i18n;
namespace dmsg = spirula::i18n::msg::dataset;
namespace smsg = spirula::i18n::msg::sfmoption;
using spirula::i18n::Msg;

namespace gui {

// ---------------------------------------------------------------------------
// The basics
// ---------------------------------------------------------------------------

namespace {

// A bag's camera folders when it writes several, which then take a row each.
std::vector<std::string> bag_lens_rows(const PrepInput& in) {
    std::vector<std::string> f = bag_folders(in);
    if (f.size() < 2) f.clear();
    return f;
}
std::string join_rel(const std::string& a, const std::string& b) { return a.empty() ? b : a + "/" + b; }

// Two paragraphs rather than one message, because only the second one changes
// with the selection. `inherited` names the model too, for a row reading "same
// as above" -- the picker is no longer showing which lens that is.
void lens_tooltip(const Msg& model_help, const Msg* inherited = nullptr) {
    if (!ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort) ||
        !ImGui::BeginTooltip())
        return;
    ImGui::PushTextWrapPos(px(kTooltipWrapW));
    ui::Text(dmsg::camera_lens_help);
    ImGui::Separator();
    if (inherited) ui::Text(*inherited);
    ui::Text(model_help);
    ImGui::PopTextWrapPos();
    ImGui::EndTooltip();
}

// ImGui's Combo has nowhere to hang a description on a row, so the popup is
// built by hand: which physical camera each model is for is the whole of the
// question. `inherit` adds "(same as above)" and makes -1 a selection.
bool sfm_lens_combo(const char* id, int* idx, bool inherit = false) {
    const auto labels = sfm_camera_model_labels();
    const auto helps = sfm_camera_model_helps();
    const char* shown = *idx < 0 ? dmsg::lens_same_as_above.get()
                                 : labels[(size_t)*idx]->get();
    if (!ui::BeginComboRaw(id, shown)) return false;
    bool changed = false;
    if (inherit) {
        if (ui::Selectable(dmsg::lens_same_as_above, *idx < 0)) {
            *idx = -1;
            changed = true;
        }
        ui::help_on_hover(dmsg::lens_same_as_above_help);
        ImGui::Separator();
    }
    for (int i = 0; i < (int)labels.size(); i++) {
        if (ui::Selectable(*labels[(size_t)i], i == *idx)) {
            *idx = i;
            changed = true;
        }
        ui::help_on_hover(*helps[(size_t)i]);
    }
    ImGui::EndCombo();
    return changed;
}

// The same for COLMAP's, whose rows are COLMAP's own model names -- what a
// user who read its documentation is looking for -- with the translated
// sentence beside them rather than instead of them.
bool colmap_lens_combo(const char* id, int* idx) {
    const auto helps = colmap_camera_model_helps();
    if (!ui::BeginComboRaw(id, kColmapCameraModels[*idx])) return false;
    bool changed = false;
    for (int i = 0; i < kNumColmapCameraModels; i++) {
        if (ui::SelectableRaw(kColmapCameraModels[i], i == *idx)) {
            *idx = i;
            changed = true;
        }
        ui::help_on_hover(*helps[(size_t)i]);
    }
    ImGui::EndCombo();
    return changed;
}

}  // namespace

void GuiApp::draw_dataset_basics() {
    const bool builtin = effective_engine() == Engine::BuiltIn;

    // A model in the output folder is reused, so these settings reach it only
    // through a rebuild -- which a difference from the record it was built
    // with forces (DatasetPlan.h). One with no record is kept regardless.
    const WorkspaceState& prior = workspace_state();
    const bool reusing = !dataset_busy() && prior.model && !_redo_model;
    const bool inert = reusing && !_ws_record.step(Step::Model).present;
    if (reusing)
        ui::TextColoredWrapped(inert ? kWarn : kDim,
                               inert ? dmsg::recon_reuse_locked
                                     : dmsg::recon_reuse_rebuild);

    // Everything down to the frame-rate control is read by feature extraction
    // and after; the frame settings below it were read the moment the run
    // began. Hence two guards rather than one round the lot.
    ImGui::BeginDisabled(inert || dataset_locked(Stage::Features));

    // Quality means the same thing to both engines even though it moves
    // different knobs, so it is one control.
    ImGui::SetNextItemWidth(px(kFieldW));
    int& quality = builtin ? _sfm_job.quality : _colmap_job.quality;
    const int quality_before = quality;
    if (builtin) {
        ui::ComboWithHelp(dmsg::quality, &quality, dmsg::quality_help_builtin,
            {{dmsg::quality_fast, smsg::quality_fast_help},
             {dmsg::quality_balanced, smsg::quality_balanced_help},
             {dmsg::quality_high_recommended, smsg::quality_high_help},
             {dmsg::quality_maximum, smsg::quality_maximum_help}});
    } else {
        ui::ComboWithHelp(dmsg::quality, &quality, dmsg::quality_help_colmap,
            {{dmsg::quality_fast, smsg::quality_fast_help},
             {dmsg::quality_balanced, smsg::quality_balanced_help},
             {dmsg::quality_high, smsg::quality_high_help}});
    }
    // The masking models go with it while they are the ones it picked.
    if (quality != quality_before)
        follow_mask_quality(quality_before, quality, _model_id, _mask_detector_id);

    // Lens model, spelled per engine under one set of labels. The built-in
    // engine takes one lens per camera folder (draw_source_cameras) when there
    // are several, per-image cameras included; COLMAP takes one for the run.
    bool any_subcameras = false, bag_lenses = false;
    for (const PrepInput& s : _sources) {
        any_subcameras = any_subcameras || !s.subcameras.empty();
        bag_lenses = bag_lenses || bag_folders(s).size() >= 2;
    }
    // A bag's cameras are a camera each whatever the sharing (effective_camera_mode).
    const bool per_input_lens =
        builtin && ((_sfm_job.camera_mode != 0 && (_sources.size() > 1 || any_subcameras)) || bag_lenses);
    if (!per_input_lens) {
        ImGui::SetNextItemWidth(px(kFieldW));
        if (builtin) {
            // Kept equal to the first row's by normalize_source_lenses, so
            // this reads the same lens whichever control last wrote it.
            const std::string& model = _sfm_job.camera_model;
            int idx = 0;
            for (int i = 0; i < kNumSfmCameraModels; i++)
                if (model == kSfmCameraModels[i]) idx = i;
            if (sfm_lens_combo(ui::detail::label(dmsg::camera_lens), &idx))
                apply_lens_to_sources(_sources, _sfm_job, kSfmCameraModels[idx]);
            lens_tooltip(*sfm_camera_model_helps()[idx]);
        } else {
            int idx = 0;
            for (int i = 0; i < kNumColmapCameraModels; i++)
                if (_colmap_job.camera_model == kColmapCameraModels[i]) idx = i;
            if (colmap_lens_combo(ui::detail::label(dmsg::camera_lens), &idx))
                _colmap_job.camera_model = kColmapCameraModels[idx];
            lens_tooltip(*colmap_camera_model_helps()[idx]);
        }
        // One model for every input, so the first it does not fit speaks.
        for (const PrepInput& s : _sources)
            if (draw_lens_warning(s.path, s.is_video,
                                  builtin ? _sfm_job.camera_model : _colmap_job.camera_model,
                                  builtin))
                break;
        if (!builtin && _sources.size() > 1)
            ui::TextColoredWrapped(kWarn, dmsg::colmap_one_lens_warning);
    } else {
        draw_source_cameras();
    }

    ImGui::SetNextItemWidth(px(kFieldW));
    ui::ComboWithHelp(dmsg::camera_sharing,
        builtin ? &_sfm_job.camera_mode : &_colmap_job.camera_mode, dmsg::camera_sharing_help,
        {{dmsg::camera_sharing_one, smsg::camera_sharing_one_help},
         {dmsg::camera_sharing_folder, smsg::camera_sharing_folder_help},
         {dmsg::camera_sharing_image, smsg::camera_sharing_image_help}});

    ImGui::EndDisabled();

    // A folder of Insta360 photos stitches as its videos do.
    if (any_pano360(_sources) || any_pano360_fit(_sources)) {
        ImGui::Spacing();
        ImGui::BeginDisabled(dataset_locked(Stage::Frames));
        draw_pano360_options();
        ImGui::EndDisabled();
    }

    // Which frames are left out, of photographs and video alike: a switch,
    // and while it is on, its settings whatever Advanced says.
    const auto draw_skip_blurry = [&] {
        PrepJob& prep = _sfm_job.prep;
        ui::Checkbox(dmsg::skip_blurry, &prep.skip_blurry);
        ui::help_on_hover(dmsg::skip_blurry_help);
        // Kept frames are not sorted, whatever this says: without the note
        // "Keep them, run the rest" looks like a run that did nothing.
        const StepPlan& frames = dataset_plan()[Step::Frames];
        bool kept_unsorted = false;
        for (const FieldChange& c : frames.changes)
            kept_unsorted = kept_unsorted || c.key == "skip_blurry" || c.key == "blur_px" ||
                            c.key == "blur_neighbour" || c.key == "similar_bits";
        if (frames.act == Act::Keep && kept_unsorted)
            ui::TextColoredWrapped(kWarn, dmsg::blur_kept_note);
        if (!prep.skip_blurry) return;
        ImGui::Indent();
        // "Every frame" means it: extraction leaves the rule out there.
        if (all_videos_every_frame(_sources, prep.video_fps))
            ui::TextColoredWrapped(kWarn, dmsg::blur_every_frame);
        ImGui::SetNextItemWidth(px(kFieldW));
        // Whole pixels: a finer threshold than the measurement means nothing,
        // and every other value is one more "made with other settings".
        if (ui::SliderFloat(dmsg::blur_px, &prep.blur_px, 1.0f, 40.0f, "%.0f px"))
            prep.blur_px = std::round(prep.blur_px);
        ui::help_on_hover(dmsg::blur_px_help);
        ui::Checkbox(dmsg::blur_neighbour, &prep.blur_neighbour);
        ui::help_on_hover(dmsg::blur_neighbour_help);
        ImGui::SetNextItemWidth(px(kFieldW));
        ui::SliderInt(dmsg::similar_bits, &prep.similar_bits, 0, 32);
        ui::help_on_hover(dmsg::similar_bits_help);
        ui::Checkbox(dmsg::blur_review, &prep.blur_review);
        ui::help_on_hover(dmsg::blur_review_help);
        if (prep.blur_review)
            ui::TextDisabledWrapped(builtin ? dmsg::blur_review_note : dmsg::blur_review_no_pause);
        ui::Checkbox(dmsg::keep_skipped, &prep.keep_skipped);
        ui::help_on_hover(dmsg::keep_skipped_help);
        ImGui::Unindent();
    };

    bool any_video = false;
    for (const PrepInput& s : _sources) any_video = any_video || s.is_video;
    if (any_video) {
        // The rate itself is a column of the input list, beside the video it
        // describes; what is left here is what it means for all of them.
        ImGui::BeginDisabled(dataset_locked(Stage::Frames));
        // Tracking spaces the frames itself, so the motion pass has nothing left to do.
        ImGui::BeginDisabled(_sfm_job.prep.track_camera);
        ui::Checkbox(dmsg::adaptive_fps, &_sfm_job.prep.adaptive_fps);
        ImGui::EndDisabled();
        if (_sfm_job.prep.track_camera) ui::help_on_hover_disabled(dmsg::adaptive_off_tracked);
        else ui::help_on_hover(dmsg::adaptive_fps_help);
        // Each switch's settings directly under it, not under the next switch.
        if (_sfm_job.prep.adaptive_fps && !_sfm_job.prep.track_camera) {
            ImGui::Indent();
            if (all_videos_every_frame(_sources, _sfm_job.prep.video_fps))
                ui::TextColoredWrapped(kWarn, dmsg::adaptive_fps_every_frame);
            ImGui::SetNextItemWidth(px(kFieldW));
            ui::SliderFloat(dmsg::adaptive_range, &_sfm_job.prep.adaptive_range,
                            1.0f, 16.0f, "%.1f");
            ui::help_on_hover(dmsg::adaptive_range_help);
            ImGui::Unindent();
        }
        ui::Checkbox(dmsg::track_camera, &_sfm_job.prep.track_camera);
        ui::help_on_hover(dmsg::track_camera_help);
        if (_sfm_job.prep.track_camera) {
            ImGui::Indent();
            ImGui::SetNextItemWidth(px(kFieldW));
            ui::SliderFloat(dmsg::track_overlap, &_sfm_job.prep.track_overlap, 0.5f, 0.95f,
                            "%.2f");
            ui::help_on_hover(dmsg::track_overlap_help);
            if (_sfm_job.prep.skip_blurry) ui::TextDisabledWrapped(dmsg::track_blur_note);
            ImGui::EndDisabled();
            // What the reconstruction makes of the track is its own step's.
            ImGui::BeginDisabled(dataset_locked(Stage::Matching));
            ImGui::SetNextItemWidth(px(kFieldW));
            ui::ComboWithHelp(dmsg::track_use, &_sfm_job.track_use, dmsg::track_use_help,
                              {{dmsg::track_use_none, dmsg::track_use_none_help},
                               {dmsg::track_use_firm, dmsg::track_use_firm_help},
                               {dmsg::track_use_auto, dmsg::track_use_auto_help},
                               {dmsg::track_use_all, dmsg::track_use_all_help}});
            ImGui::EndDisabled();
            ImGui::BeginDisabled(dataset_locked(Stage::Frames));
            ImGui::Unindent();
        }
        draw_skip_blurry();
        if (!backends().builtin_video) {
            // What the note says is a build-configuration diagnostic and
            // stays English; the sentence around it does not.
            ImGui::PushTextWrapPos();
            ui::TextDisabled(dmsg::build_note, {backends().video_note});
            ImGui::PopTextWrapPos();
            ui::help_on_hover_raw(backends().video_reason.c_str());
        }
        ImGui::EndDisabled();
    } else if (!_sources.empty()) {
        ImGui::BeginDisabled(dataset_locked(Stage::Frames));
        draw_skip_blurry();
        ImGui::EndDisabled();
    }
    if (dataset_busy()) ui::help_on_hover_disabled(dmsg::step_locked);
}

// Advanced's frame settings, a card of their own so opening Advanced does not
// grow the cards above it; none without a video.
void GuiApp::draw_frames_advanced() {
    bool any_video = false, any_multi = false;
    for (const PrepInput& s : _sources) {
        any_video = any_video || s.is_video;
        any_multi = any_multi || (s.is_video && !s.pano360.valid() && s.video_tracks >= 2);
    }
    if (!any_video) return;
    ui::BeginCard("##dscard_frames");
    ui::CardTitle(dmsg::step_frames);
    ImGui::BeginDisabled(dataset_locked(Stage::Frames));
    ImGui::SetNextItemWidth(px(kFieldW));
    ui::SliderInt(dmsg::sharpness_window, &_sfm_job.prep.sharp_window, 1, 30);
    ui::help_on_hover(dmsg::sharpness_window_help);
    for (int l = 0; l < kRigShared; l++) {
        if (shared_rig_video_sync(_sources, _sfm_job.prep, kRigFirstShared + l)
                .per_file_selection) {
            ui::TextColoredWrapped(kWarn, dmsg::rig_video_sync_warn, {rig_letter(l)});
            break;
        }
    }
    if (any_multi) {
        ui::Checkbox(dmsg::sync_lenses, &_sfm_job.prep.sync_tracks);
        ui::help_on_hover(dmsg::sync_lenses_help);
    }
    ImGui::EndDisabled();
    ui::EndCard();
}

// What a 360 capture is unwrapped into and how its tracks are read (its lenses
// are switched in the preview): one control, or a row per 360 input, each after
// the first able to follow the one above. apply_pano_lens follows the choice.
void GuiApp::draw_pano360_options() {
    using app::Pano360Mode;
    using app::Pano360Read;
    struct Choice {
        const i18n::Msg& label;
        Pano360Mode mode;
        Pano360Read read;
    };
    // Three reads a mode, in Pano360Read's order.
    static const Choice kChoices[] = {
        {dmsg::pano360_faces_auto, Pano360Mode::Faces, Pano360Read::Auto},
        {dmsg::pano360_faces_cube, Pano360Mode::Faces, Pano360Read::Eac},
        {dmsg::pano360_faces_pair, Pano360Mode::Faces, Pano360Read::Sphere},
        {dmsg::pano360_equirect_auto, Pano360Mode::Equirect, Pano360Read::Auto},
        {dmsg::pano360_equirect_cube, Pano360Mode::Equirect, Pano360Read::Eac},
        {dmsg::pano360_equirect_pair, Pano360Mode::Equirect, Pano360Read::Sphere},
    };
    static const i18n::Msg* const kReadHelp[] = {
        &dmsg::pano360_read_auto_help, &dmsg::pano360_read_cube_help, &dmsg::pano360_read_pair_help};
    app::Pano360Options& p = _sfm_job.prep.pano;
    auto read_as_360 = [&] {
        return (size_t)std::count_if(_sources.begin(), _sources.end(),
                                     [](const PrepInput& s) { return s.pano360.valid(); });
    };
    auto choice_of = [](const app::Pano360Options& o) {
        return (o.mode == Pano360Mode::Equirect ? 3 : 0) + std::clamp((int)o.read, 0, 2);
    };
    // `edit` writes the choice; what it settles is the same for every row.
    auto commit = [&](const auto& edit) {
        const size_t was = read_as_360();
        std::vector<Pano360Mode> modes;
        for (const PrepInput& s : _sources) modes.push_back(input_pano(p, s).mode);
        edit();
        // A face side and a panorama width are not the same number.
        for (size_t i = 0; i < _sources.size(); i++)
            if (input_pano(p, _sources[i]).mode != modes[i]) _sources[i].pano_size = 0;
        apply_pano_read(_sources, p);
        // A panorama now leaving a lens's half black has it cut as a fixed area.
        for (const PrepInput& s : _sources)
            if (input_lens_border(p, s)) _border_enable = true;
        if (read_as_360() != was) {
            // An input became a 360 capture or stopped being one, which
            // settles what a probe landing would.
            apply_capture_defaults(_sources, _sfm_job, _colmap_job);
            normalize_source_lenses(_sources, _sfm_job.camera_model);
            reapply_dataset_builtin();
        } else {
            apply_pano_sharing(_sources, _sfm_job, _colmap_job);
            apply_pano_lens(_sources, _sfm_job, _colmap_job);
        }
    };
    // A dual fisheye's: kept as recorded, or stitched by its own calibration.
    struct Stitch {
        const i18n::Msg& label;
        const i18n::Msg& help;
        Pano360Mode mode;
    };
    static const Stitch kStitch[] = {
        {dmsg::stitch_fisheye, dmsg::stitch_fisheye_help, Pano360Mode::Off},
        {dmsg::stitch_faces, smsg::pano_faces_help, Pano360Mode::Faces},
        {dmsg::stitch_equirect, smsg::pano_equirect_help, Pano360Mode::Equirect},
    };
    float combo_w = px(kFieldW);
    auto stitch_combo = [&](const char* id, size_t row, bool job, bool follow) {
        PrepInput* in = &_sources[row];
        const bool follows = follow && in->pano_follows;
        const int cur = in->stitch == Pano360Mode::Equirect ? 2 : in->stitch == Pano360Mode::Faces ? 1 : 0;
        const char* shown = follows ? dmsg::lens_same_as_above.get() : kStitch[cur].label.get();
        ImGui::SetNextItemWidth(combo_w);
        if (!ui::BeginComboRaw(id, shown)) {
            if (follows) ui::help_on_hover_raw(kStitch[cur].label.get());
            else ui::help_on_hover(dmsg::stitch_output_help);
            return;
        }
        if (follow) {
            if (ui::Selectable(dmsg::lens_same_as_above, follows) && !follows)
                commit([&] { in->pano_follows = true; });
            ui::help_on_hover(dmsg::stitch_same_as_above_help);
            ImGui::Separator();
        }
        for (int i = 0; i < (int)std::size(kStitch); i++) {
            const bool selected = !follows && i == cur;
            if (ui::Selectable(kStitch[i].label, selected) && !selected)
                commit([&] {
                    in->stitch = kStitch[i].mode;
                    if (job) p.stitch = kStitch[i].mode;
                    else in->pano_follows = false;
                });
            ui::help_on_hover(kStitch[i].help);
            if (selected) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    };
    auto combo = [&](const char* id, size_t row, bool job, bool follow) {
        if (_sources[row].pano360_fit.fisheye.valid()) return stitch_combo(id, row, job, follow);
        PrepInput* in = &_sources[row];
        const bool follows = follow && in->pano_follows;
        const int cur = choice_of(input_pano(p, *in));
        const char* shown = follows ? dmsg::lens_same_as_above.get() : kChoices[cur].label.get();
        ImGui::SetNextItemWidth(combo_w);
        if (!ui::BeginComboRaw(id, shown)) {
            if (follows) ui::help_on_hover_raw(kChoices[cur].label.get());
            else ui::help_on_hover(dmsg::pano360_output_help);
            return;
        }
        if (follow) {
            if (ui::Selectable(dmsg::lens_same_as_above, follows) && !follows)
                commit([&] { in->pano_follows = true; });
            ui::help_on_hover(dmsg::pano360_same_as_above_help);
            ImGui::Separator();
        }
        for (int i = 0; i < (int)std::size(kChoices); i++) {
            const Choice& c = kChoices[i];

            const bool selected = !follows && i == cur;
            if (ui::Selectable(c.label, selected) && !selected) {
                commit([&] {
                    if (!job) {
                        in->pano_follows = false;
                        in->pano_mode = c.mode;
                        in->pano_read = c.read;
                    } else {
                        p.mode = c.mode;
                        p.read = c.read;
                        in->pano_mode = Pano360Mode::Off;
                    }
                });
            }
            const std::string help =
                std::string(c.mode == Pano360Mode::Equirect ? smsg::pano_equirect_help.get()
                                                            : smsg::pano_faces_help.get()) +
                "\n" + kReadHelp[(int)c.read]->get();
            ui::help_on_hover_raw(help.c_str());
            if (selected) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    };

    // The 360 inputs in the order they are listed, .360 files and dual fisheyes alike.
    std::vector<size_t> rows;
    for (size_t i = 0; i < _sources.size(); i++)
        if (_sources[i].pano360_fit.any() || _sources[i].pano360.valid()) rows.push_back(i);
    if (rows.empty()) return;
    // The row's own width, what its own packing and mode make until typed;
    // none for lenses as recorded. `beside` fills a table cell, else it is a
    // labelled line of its own.
    auto size_box = [&](size_t row, bool beside) {
        PrepInput& in = _sources[row];
        if (input_pano(p, in).mode == Pano360Mode::Off) return;
        if (beside) {
            ImGui::SetNextItemWidth(-FLT_MIN);
        } else {
            ImGui::SetNextItemWidth(px(kFieldW));
            form_label(dmsg::pano360_size.get());
        }
        int v = input_pano_size(p, in);
        if (ui::InputIntRaw("##pano_size", &v, 32, 128)) {
            PrepInput bare = in;
            bare.pano_size = 0;
            v = std::clamp(v, 0, 16384);
            in.pano_size = v == input_pano_size(p, bare) ? 0 : v;
            apply_pano_sharing(_sources, _sfm_job, _colmap_job);
        }
        ui::help_on_hover(dmsg::pano360_size_help);
    };
    draw_pano360_rows(rows, combo_w, combo, size_box);
    if (pano_read_unfit(_sources, p)) ui::TextColoredWrapped(kWarn, dmsg::pano360_no_cube_room);
    bool equirect = false;
    for (size_t i : rows) equirect = equirect || input_pano(p, _sources[i]).mode == Pano360Mode::Equirect;
    if (equirect && effective_engine() != Engine::BuiltIn)
        ui::TextColoredWrapped(kWarn, dmsg::pano360_colmap_warning);
}

// The 360 inputs in listed order: one combo with its width under it, or a
// table of them. Each kind's first row is the job's, and a row may follow
// only one of its kind straight above it (settle_source_pano).
void GuiApp::draw_pano360_rows(const std::vector<size_t>& rows, float& combo_w,
                               const std::function<void(const char*, size_t, bool, bool)>& combo,
                               const std::function<void(size_t, bool)>& size_box) {
    const auto stitched = [&](size_t k) { return _sources[rows[k]].pano360_fit.fisheye.valid(); };
    bool any_unwrap = false, any_stitch = false;
    for (size_t k = 0; k < rows.size(); k++) (stitched(k) ? any_stitch : any_unwrap) = true;
    const i18n::Msg& label = !any_stitch ? dmsg::pano360_output
                             : !any_unwrap ? dmsg::stitch_output : dmsg::pano360_any_output;
    const i18n::Msg& help = !any_stitch ? dmsg::pano360_output_help
                            : !any_unwrap ? dmsg::stitch_output_help
                                          : dmsg::pano360_any_output_help;
    if (rows.size() == 1) {
        combo(ui::detail::label(label), rows[0], true, false);
        ImGui::Indent();
        size_box(rows[0], false);
        ImGui::Unindent();
        return;
    }
    std::vector<std::string> names;
    float name_w = 0.0f;
    for (size_t i : rows) {
        fs::path path(_sources[i].path);
        if (path.filename().empty()) path = path.parent_path();
        names.push_back(path.filename().string());
        name_w = std::max(name_w, ImGui::CalcTextSize(names.back().c_str()).x);
    }
    name_w = std::min(name_w, px(150.0f));
    // A width only for a row made into views; none while every lens stays as recorded.
    bool any_size = false;
    for (size_t i : rows)
        any_size = any_size || input_pano(_sfm_job.prep.pano, _sources[i]).mode != app::Pano360Mode::Off;
    const ImGuiTableFlags flags = ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoSavedSettings;
    if (!ImGui::BeginTable("##pano_rows", any_size ? 3 : 2, flags)) return;
    ui::TableSetupColumn(dmsg::stencil_rows_input, ImGuiTableColumnFlags_WidthFixed, name_w);
    ui::TableSetupColumn(label, ImGuiTableColumnFlags_WidthStretch);
    if (any_size)
        ui::TableSetupColumn(dmsg::pano360_size, ImGuiTableColumnFlags_WidthFixed, px(130.0f));
    ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
    for (int c = 0; c < (any_size ? 3 : 2); c++) {
        if (!ImGui::TableSetColumnIndex(c)) continue;
        ImGui::TableHeader(ImGui::TableGetColumnName(c));
        if (c == 1) ui::help_on_hover(help);
        if (c == 2) ui::help_on_hover(dmsg::pano360_size_help);
    }
    combo_w = -FLT_MIN;
    for (size_t k = 0; k < rows.size(); k++) {
        ImGui::TableNextRow();
        ImGui::PushID(_sources[rows[k]].path.c_str());
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ui::TextRaw(ImGui::CalcTextSize(names[k].c_str()).x > name_w ? elide_middle(names[k], name_w)
                                                                     : names[k]);
        if (ImGui::IsItemHovered()) ui::SetTooltipRaw(_sources[rows[k]].path);
        ImGui::TableNextColumn();
        bool job = true;
        for (size_t j = 0; j < k; j++) job = job && stitched(j) != stitched(k);
        combo("##unwrap", rows[k], job, k > 0 && stitched(k - 1) == stitched(k));
        if (any_size) {
            ImGui::TableNextColumn();
            size_box(rows[k], true);
        }
        ImGui::PopID();
    }
    ImGui::EndTable();
    combo_w = px(kFieldW);
}

// One lens per camera group, in place of the single "Camera / lens" control,
// once there is more than one camera to tell apart -- which lets a 360 clip and
// a phone clip reconstruct as one scene, neither fitted with the other's model.
void GuiApp::draw_source_cameras() {
    ui::Text(dmsg::camera_lens_per_input);
    ui::help_on_hover(dmsg::camera_lens_per_input_help);
    ImGui::Indent();
    const std::vector<CameraGroup> groups = camera_groups(_sources);
    const std::vector<std::string> models =
        camera_group_models(_sources, groups, _sfm_job.camera_model);
    const auto labels = sfm_camera_model_labels();
    const auto helps = sfm_camera_model_helps();

    // A row names the folder it measures, which is also the prefix the
    // override matches on -- so an input with several camera folders repeats
    // its own name, and that is what says which rows belong together.
    std::vector<std::string> names(groups.size());
    float col = px(200.0f);
    for (size_t i = 0; i < groups.size(); i++) {
        fs::path p(_sources[groups[i].input].path);
        if (p.filename().empty()) p = p.parent_path();   // trailing separator
        names[i] = groups[i].rel.empty() ? p.filename().string() : groups[i].rel;
        col = std::max(col, ImGui::CalcTextSize(names[i].c_str()).x + px(24.0f));
        for (const std::string& f : bag_lens_rows(_sources[groups[i].input]))
            col = std::max(col, ImGui::CalcTextSize(join_rel(groups[i].rel, f).c_str()).x + px(24.0f));
    }
    col = std::min(col, px(420.0f));

    // One letter per two rows, and never fewer than a row already holds.
    int letters = std::max<int>(1, (int)groups.size() / 2);
    for (const CameraGroup& g : groups)
        letters = std::max(letters, group_rig(_sources, g) - kRigFirstShared + 1);
    letters = std::min(letters, kRigShared);
    std::vector<std::string> letter_names;
    for (int l = 0; l < letters; l++) letter_names.push_back(rig_letter(l));

    bool edited = false;
    for (size_t i = 0; i < groups.size(); i++) {
        const CameraGroup& g = groups[i];
        PrepInput& in = _sources[g.input];
        const std::string dir =
            g.sub < 0 ? in.path
                      : (fs::path(in.path) /
                         in.subcameras[(size_t)g.sub].rel).string();
        // A bag that mixes cameras has a row for each; its first is the input's.
        const std::vector<std::string> bag = bag_lens_rows(in);
        for (size_t k = 0; k < std::max<size_t>(bag.size(), 1); k++) {
            const std::string name = bag.empty() ? names[i] : join_rel(g.rel, bag[k]);
            // The row's own prefix as its ID, so adding or dropping an input does
            // not carry an open picker or a half-typed focal onto another row.
            ImGui::PushID(bag.empty() ? g.rel.c_str() : name.c_str());
            ui::TextRaw(name);
            if (ImGui::IsItemHovered()) {
                const spirula::rosbag::TopicScan* t = bag.empty() ? nullptr : bag_camera_topic(in, bag[k]);
                ui::SetTooltipRaw(t ? dir + "\n" + t->topic : dir);
            }
            // A name too long for the column takes the row and leaves the controls
            // on the next one, rather than being drawn through them.
            if (ImGui::CalcTextSize(name.c_str()).x + px(8.0f) < col)
                ImGui::SameLine(col);
            ImGui::SetNextItemWidth(px(kFieldW));
            if (k > 0) {
                // An empty choice follows the camera above, as a row does.
                const auto it = in.bag.models.find(bag[k]);
                const std::string stored = it == in.bag.models.end() ? std::string() : it->second;
                const std::string model = bag_folder_lens(in, bag[k], models[i]);
                int idx = -1, shown = 0;
                for (int m = 0; m < kNumSfmCameraModels; m++) {
                    if (stored == kSfmCameraModels[m]) idx = m;
                    if (model == kSfmCameraModels[m]) shown = m;
                }
                if (sfm_lens_combo("##lens", &idx, true)) {
                    in.bag.models[bag[k]] = idx < 0 ? std::string() : kSfmCameraModels[idx];
                    edited = true;
                }
                lens_tooltip(*helps[(size_t)shown], idx < 0 ? labels[(size_t)shown] : nullptr);
                // A panorama is a whole 2:1 frame, as for any other input.
                if (model == "equirectangular" && bag_camera_topic(in, bag[k])) {
                    const spirula::rosbag::TopicScan& t = *bag_camera_topic(in, bag[k]);
                    if (t.height > 0 && std::fabs((double)t.width / t.height - 2.0) > 0.02)
                        ui::TextColoredWrapped(kWarn, dmsg::lens_warn_not_2to1, {t.width, t.height});
                }
                ImGui::PopID();
                continue;
            }
            std::string& stored = group_model(_sources, g);
            int idx = stored.empty() ? -1 : 0;
            for (int m = 0; m < kNumSfmCameraModels; m++)
                if (stored == kSfmCameraModels[m]) idx = m;
            // Only a row of its own kind can be followed (normalize_source_lenses).
            const bool inherit =
                i > 0 && _sources[groups[i - 1].input].pano360.valid() == in.pano360.valid();
            if (sfm_lens_combo("##lens", &idx, inherit)) {
                stored = idx < 0 ? std::string() : kSfmCameraModels[idx];
                edited = true;
            }
            int shown = 0;
            for (int m = 0; m < kNumSfmCameraModels; m++)
                if (models[i] == kSfmCameraModels[m]) shown = m;
            lens_tooltip(*helps[(size_t)shown],
                         idx < 0 ? labels[(size_t)shown] : nullptr);
            // "This input's lenses" only means something for an input with
            // several: a lone photo folder or a one-lens video has none to rig.
            const bool multi = g.sub >= 0 || lens_dirs(_sfm_job.prep, in).size() >= 2;
            int& rig = group_rig(_sources, g);
            // A lens switched off can come back, and the rig with it.
            if (!multi && rig == kRigOwn && in.active_lens < 0) rig = kRigNone;
            {
                ImGui::SameLine();
                ImGui::SetNextItemWidth(px(150.0f));
                std::vector<const char*> items = {ui::detail::label(dmsg::rig_none)};
                std::vector<int> ids = {kRigNone};
                if (multi) {
                    items.push_back(ui::detail::label(dmsg::rig_own));
                    ids.push_back(kRigOwn);
                }
                for (int l = 0; l < letters; l++) {
                    items.push_back(letter_names[(size_t)l].c_str());
                    ids.push_back(kRigFirstShared + l);
                }
                int idx = (int)(std::find(ids.begin(), ids.end(), rig) - ids.begin());
                if (idx >= (int)ids.size()) idx = 0;
                const int prev_rig = rig;
                if (ui::BeginComboRaw("##rig", items[(size_t)idx])) {
                    for (size_t j = 0; j < items.size(); ++j) {
                        if (ui::SelectableRaw(items[j], (int)j == idx)) {
                            rig = ids[j];
                            if (rig != prev_rig) {
                                if (rig == kRigNone)
                                    group_rig_dual_fisheye(_sources, g) = false;
                                else
                                    maybe_default_dual_fisheye(_sources, groups, _sfm_job.prep,
                                                               rig);
                            }
                        }
                        ui::help_on_hover(ids[j] == kRigNone ? smsg::rig_none_help
                                          : ids[j] == kRigOwn ? smsg::rig_own_help
                                                              : smsg::rig_shared_help);
                        if ((int)j == idx) ImGui::SetItemDefaultFocus();
                    }
                    ImGui::EndCombo();
                } else {
                    ui::help_on_hover(dmsg::rig_help);
                }
            }
            draw_lens_warning(dir, in.is_video, models[i], /*builtin=*/true);
            ImGui::PopID();
        }
    }
    draw_rig_kinds(groups, names);
    if (groups.size() >= 2) {
        if (ui::SmallButton(dmsg::rig_guess)) guess_source_rigs(_sources, /*force=*/true);
        ui::help_on_hover(dmsg::rig_guess_help);
    }
    ImGui::Unindent();
    // Only now: the edit is the row's own, and collapsing it into the row above
    // rewrites what the loop was holding references into.
    if (edited) {
        normalize_source_lenses(_sources, _sfm_job.camera_model);
        normalize_source_fps(_sources, _sfm_job.prep.video_fps);
    }
}

static void fix_rig_video_sync(std::vector<PrepInput>& sources, PrepJob& prep,
                               int rig_id) {
    const bool fix_fps = shared_rig_video_sync(sources, prep, rig_id).mismatched_fps;
    prep.sharp_window = 1;
    prep.track_camera = false;
    prep.adaptive_fps = false;
    if (!fix_fps) return;
    float target = -1.0f;
    for (size_t i = 0; i < sources.size(); i++) {
        const PrepInput& in = sources[i];
        if (!in.is_video || in.is_bag || in.rig != rig_id) continue;
        const float fps = input_fps(sources, prep.video_fps, i);
        if (fps > 0.0f) {
            target = fps;
            break;
        }
    }
    if (!(target > 0.0f)) return;
    for (PrepInput& in : sources) {
        if (!in.is_video || in.is_bag || in.rig != rig_id) continue;
        in.fps = std::fabs(target - prep.video_fps) < 1e-4f ? -1.0f : target;
    }
    normalize_source_fps(sources, prep.video_fps);
}

// Two folders on one rig may be the two lenses of one dual-fisheye camera
// (two photo folders or two single-folder videos); multi-lens files state theirs.
void GuiApp::draw_rig_kinds(const std::vector<CameraGroup>& groups,
                            const std::vector<std::string>& names) {
    for (int id = kRigOwn; id < kRigFirstShared + kRigShared; id++) {
        // "own" is a rig per input, so it is asked per input; a letter once.
        const size_t n_inputs = id == kRigOwn ? _sources.size() : 1;
        for (size_t input = 0; input < n_inputs; input++) {
            std::vector<size_t> rows;
            bool single_folder = true;
            for (size_t i = 0; i < groups.size(); i++) {
                const CameraGroup& g = groups[i];
                if (group_rig(_sources, g) != id) continue;
                if (id == kRigOwn && (g.input != input || g.sub < 0)) continue;
                const PrepInput& in = _sources[g.input];
                if (in.is_bag || (g.sub < 0 && lens_dirs(_sfm_job.prep, in).size() > 1))
                    single_folder = false;
                rows.push_back(i);
            }
            std::string rig_name;
            if (id == kRigOwn) {
                fs::path own(_sources[input].path);
                if (own.filename().empty()) own = own.parent_path();
                rig_name = own.filename().string();
            } else {
                rig_name = rig_letter(id - kRigFirstShared);
            }
            if (single_folder && rows.size() == 2) {
                bool dual = false;
                for (size_t i : rows) dual = dual || group_rig_dual_fisheye(_sources, groups[i]);
                const std::string label =
                    i18n::format(dmsg::rig_dual_fisheye, {rig_name, names[rows[0]], names[rows[1]]}) +
                    "###rig_dual_fisheye_" + std::to_string(id) + "_" + std::to_string(input);
                if (ui::CheckboxRaw(label.c_str(), &dual))
                    for (size_t i : rows) group_rig_dual_fisheye(_sources, groups[i]) = dual;
                ui::help_on_hover(dmsg::rig_dual_fisheye_help);
            }
            if (id >= kRigFirstShared) {
                const SharedRigVideoSync vs =
                    shared_rig_video_sync(_sources, _sfm_job.prep, id);
                if (vs.any()) {
                    ui::TextColoredWrapped(kWarn, dmsg::rig_video_sync_warn, {rig_name});
                    if (!dataset_locked(Stage::Frames)) {
                        ImGui::PushID(id);
                        if (ui::SmallButton(dmsg::rig_video_sync_fix))
                            fix_rig_video_sync(_sources, _sfm_job.prep, id);
                        ImGui::PopID();
                    }
                }
            }
        }
    }
}

bool GuiApp::input_pixel_size(const std::string& path, bool is_video,
                              int& w, int& h) {
    w = h = 0;
    if (path.empty()) return false;
    auto it = _input_size.find(path);
    if (it == _input_size.end()) {
        if (is_video) return false;
        std::pair<int, int> size{0, 0};
        std::error_code ec;
        if (fs::is_directory(path, ec)) {
            int iw = 0, ih = 0;
            if (DatasetPrep::first_image_dims(path, iw, ih)) size = {iw, ih};
        }
        it = _input_size.emplace(path, size).first;
    }
    w = it->second.first;
    h = it->second.second;
    return w > 0 && h > 0;
}

bool GuiApp::draw_lens_warning(const std::string& path, bool is_video,
                               const std::string& model, bool builtin) {
    const bool fisheye = builtin ? sfm_model_is_fisheye(model)
                                 : colmap_model_is_fisheye(model);
    // COLMAP has no panorama model, so the question only arises for the
    // built-in engine.
    const bool pano = builtin && model == "equirectangular";
    // A 360 capture's lens describes the WARPED views, 2:1 only when unwrapped
    // to a panorama; the frame this would measure is the packing.
    for (const PrepInput& s : _sources) {
        if (!s.pano360.valid() || s.path != path) continue;
        if (!pano || input_pano(_sfm_job.prep.pano, s).mode == app::Pano360Mode::Equirect)
            return false;
        ui::TextColoredWrapped(kWarn, dmsg::lens_warn_pano_unwrapped);
        return true;
    }
    // A dual-lens file is two fisheye circles per frame whatever its pixel
    // dimensions are, so this one needs no measurement.
    bool known_fisheye = is_dual_fisheye_path(path);
    for (const PrepInput& s : _sources)
        if (s.path == path) known_fisheye = known_fisheye || has_fisheye_lens(s);
    if (known_fisheye) {
        if (pano) ui::TextColoredWrapped(kWarn, dmsg::lens_warn_dual_fisheye);
        else if (!fisheye)
            ui::TextColoredWrapped(kWarn, dmsg::lens_warn_needs_fisheye);
        return pano || !fisheye;
    }
    if (!pano) return false;
    int w = 0, h = 0;
    if (!input_pixel_size(path, is_video, w, h)) return false;
    if (std::fabs((double)w / (double)h - 2.0) <= 0.02) return false;
    ui::TextColoredWrapped(kWarn, dmsg::lens_warn_not_2to1, {w, h});
    return true;
}

}  // namespace gui
