// The dataset screen's advanced options: colour space, built-in SfM, COLMAP.

#include "app/gui/GuiApp.h"

#include "app/CubeLut.h"
#include "app/LogLuts.h"
#include "app/gui/GuiAppShared.h"
#include "app/gui/LensTable.h"
#include "app/gui/OptionSearch.h"
#include "app/gui/ProgressView.h"
#include "app/gui/SfmOptions.h"
#include "app/gui/Subprocess.h"
#include "app/gui/Ui.h"
#include "core/ColorSpace.h"
#include "i18n/catalog/Dataset.h"
#include "i18n/catalog/Gui.h"
#include "i18n/catalog/SfmOptions.h"

#include "imgui.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <filesystem>
#include <cstdio>
#include <cstdlib>

namespace fs = std::filesystem;
namespace i18n = spirula::i18n;
namespace msg = spirula::i18n::msg::gui;
namespace dmsg = spirula::i18n::msg::dataset;
namespace smsg = spirula::i18n::msg::sfmoption;
using spirula::i18n::Msg;

namespace gui {

// ---------------------------------------------------------------------------
// Advanced: the photographs' colour space
// ---------------------------------------------------------------------------

// The LUT box of a video row. Automatic is what the file says it was shot
// for, else the row above's choice; the rest are choices of its own.
void GuiApp::draw_source_lut(size_t i) {
    PrepInput& s = _sources[i];
    const std::string resolved = input_lut(_sources, i);
    const std::string shown = !s.lut.empty()          ? (s.lut == kLutNone
                                                             ? dmsg::video_lut_none.get()
                                                             : app::lut_display_name(s.lut))
                              : !s.lut_detected.empty() ? app::lut_display_name(s.lut_detected)
                              : !resolved.empty()       ? dmsg::lens_same_as_above.get()
                                                        : dmsg::video_lut_none.get();
    const std::string before = s.lut;
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (ui::BeginComboRaw("##lut", shown.c_str(), ImGuiComboFlags_HeightLarge)) {
        if (ui::Selectable(dmsg::video_lut_auto, s.lut.empty())) s.lut.clear();
        ui::help_on_hover(dmsg::video_lut_auto_help);
        ImGui::Separator();
        for (const app::BuiltinLut& b : app::builtin_luts()) {
            const std::string spec = app::builtin_lut_spec(b.id);
            if (ui::SelectableRaw(b.name, s.lut == spec)) s.lut = spec;
        }
        ImGui::Separator();
        if (!s.lut.empty() && s.lut != kLutNone && !app::is_builtin_lut(s.lut))
            ui::SelectableRaw(app::lut_display_name(s.lut).c_str(), true);
        if (ui::Selectable(dmsg::video_lut_choose, false)) {
            _pick_lut = (int)i;
            open_pick(PickAction::SourceLut, dmsg::video_lut_pick_title.get(),
                      FileDialog::Mode::File, {".cube"},
                      resolved.empty() || app::is_builtin_lut(resolved)
                          ? std::string()
                          : fs::path(resolved).parent_path().string());
        }
        if (ui::Selectable(dmsg::video_lut_none, s.lut == kLutNone)) s.lut = kLutNone;
        ImGui::EndCombo();
    }
    ui::help_on_hover(dmsg::video_lut_help,
                      {resolved.empty() ? std::string(dmsg::video_lut_none.get())
                                        : app::is_builtin_lut(resolved)
                                              ? app::lut_display_name(resolved)
                                              : resolved});
    if (s.lut != before) {
        normalize_source_luts(_sources);
        close_native_previews();
    }
}

namespace {

int gamut_index(const std::string& name) {
    for (size_t i = 0; i < std::size(colorspace::kGamuts); ++i)
        if (name == colorspace::kGamuts[i]) return static_cast<int>(i) + 1;
    return 0;
}

}  // namespace

void GuiApp::draw_color_space_options(bool with_point_color) {
    bool source_changed = false;
    // A LUT is a video's alone.
    bool any_video = false;
    for (const PrepInput& s : _sources) any_video = any_video || s.is_video;
    if (!_sources.empty() && ImGui::BeginTable("##source_colors", any_video ? 4 : 3,
            ImGuiTableFlags_SizingStretchSame | ImGuiTableFlags_NoSavedSettings)) {
        ui::TableSetupColumn(dmsg::stencil_rows_input);
        if (any_video)
            ui::TableSetupColumn(dmsg::source_color_lut, ImGuiTableColumnFlags_WidthStretch, 1.25f);
        ui::TableSetupColumn(msg::viewport_gamut);
        ui::TableSetupColumn(dmsg::source_color_encoding);
        ImGui::TableHeadersRow();

        const spirula::ImageColor fallback{_sfm_job.image_gamut, _sfm_job.image_is_linear};
        for (size_t i = 0; i < _sources.size(); ++i) {
            PrepInput& source = _sources[i];
            if (source.path.empty()) continue;
            ImGui::PushID(static_cast<int>(i));
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            fs::path path(source.path);
            if (path.filename().empty()) path = path.parent_path();
            ImGui::AlignTextToFramePadding();
            ui::TextRaw(path.filename().empty() ? source.path : path.filename().string());
            if (ImGui::IsItemHovered()) ui::SetTooltipRaw(source.path);

            if (any_video) ImGui::TableNextColumn();
            if (source.is_video) {
                ImGui::BeginDisabled(dataset_locked(Stage::Frames));
                draw_source_lut(i);
                ImGui::EndDisabled();
            }

            ImGui::BeginDisabled(dataset_busy());
            spirula::ImageColor color = source.color.value_or(fallback);
            int gamut = gamut_index(color.gamut);
            ImGui::TableNextColumn();
            ImGui::SetNextItemWidth(-FLT_MIN);
            const bool gamut_changed = ui::ComboWithHelpRaw("##gamut", &gamut, dmsg::input_gamut_help,
                {{dmsg::space_from_file, smsg::gamut_file_help},
                 {dmsg::gamut_rec709, smsg::gamut_rec709_help},
                 {dmsg::gamut_aces2065_1, smsg::gamut_aces2065_1_help},
                 {dmsg::gamut_acescg, smsg::gamut_acescg_help},
                 {dmsg::gamut_rec2020, smsg::gamut_rec2020_help},
                 {dmsg::gamut_adobergb, smsg::gamut_adobergb_help},
                 {dmsg::gamut_prophotorgb, smsg::gamut_prophotorgb_help},
                 {dmsg::gamut_dcip3, smsg::gamut_dcip3_help}});
            if (gamut_changed) color.gamut = gamut == 0 ? "" : colorspace::kGamuts[gamut - 1];

            int transfer = !color.linear ? 0 : *color.linear ? 1 : 2;
            ImGui::TableNextColumn();
            ImGui::SetNextItemWidth(-FLT_MIN);
            const bool transfer_changed = ui::ComboWithHelpRaw(
                "##encoding", &transfer, dmsg::input_is_linear_help,
                {{dmsg::space_from_file, smsg::transfer_file_help},
                 {dmsg::transfer_linear, smsg::transfer_linear_help},
                 {dmsg::transfer_display, smsg::transfer_display_help}});
            if (transfer_changed)
                color.linear = transfer == 0 ? std::optional<bool>{} : std::optional<bool>{transfer == 1};
            if (gamut_changed || transfer_changed) {
                if (color.gamut == fallback.gamut && color.linear == fallback.linear)
                    source.color.reset();
                else
                    source.color = std::move(color);
                source_changed = true;
            }
            ImGui::EndDisabled();
            ImGui::PopID();
        }
        ImGui::EndTable();
    }

    // "" / "auto" / a number of stops: item 2 keeps a number even at zero.
    std::string& ex = _sfm_job.image_exposure;
    int exposure = ex.empty() ? 0 : ex == "auto" ? 1 : 2;
    ImGui::SetNextItemWidth(px(kFieldW));
    if (ui::ComboWithHelp(dmsg::input_exposure, &exposure, dmsg::input_exposure_help,
        {{dmsg::exposure_as_stored, smsg::exposure_stored_help},
         {dmsg::exposure_auto, smsg::exposure_auto_help},
         {dmsg::exposure_fixed, smsg::exposure_fixed_help}})) {
        ex = exposure == 0 ? "" : exposure == 1 ? "auto" : "+2.0";
        source_changed = true;
    }
    if (exposure == 2) {
        colorspace::Exposure e;
        colorspace::parse_exposure(ex, e);
        float stops = e.stops;
        ImGui::SetNextItemWidth(px(kFieldW));
        if (ui::SliderFloat(dmsg::input_exposure_stops, &stops, -4.0f, 10.0f, "%+.1f EV")) {
            char buf[16];
            std::snprintf(buf, sizeof buf, "%+.1f", stops);
            ex = buf;
            source_changed = true;
        }
    }
    if (source_changed) close_native_previews();

    // COLMAP writes its own point cloud, so the choice is the built-in SfM's.
    if (!with_point_color) return;
    ImGui::BeginDisabled(dataset_busy());
    auto& point = _sfm_job.point_color;
    const auto resolved = resolve_point_color(_sfm_job, _sources);
    const auto gamut_preview = i18n::format(dmsg::point_color_auto_value, {resolved.gamut});
    int gamut = gamut_index(point.gamut);
    ImGui::SetNextItemWidth(px(kFieldW));
    if (ui::ComboWithHelp(dmsg::point_cloud_gamut, &gamut, dmsg::point_color_auto_help,
        {{dmsg::exposure_auto, dmsg::point_color_auto_help},
         {dmsg::gamut_rec709, smsg::gamut_rec709_help},
         {dmsg::gamut_aces2065_1, smsg::gamut_aces2065_1_help},
         {dmsg::gamut_acescg, smsg::gamut_acescg_help},
         {dmsg::gamut_rec2020, smsg::gamut_rec2020_help},
         {dmsg::gamut_adobergb, smsg::gamut_adobergb_help},
         {dmsg::gamut_prophotorgb, smsg::gamut_prophotorgb_help},
         {dmsg::gamut_dcip3, smsg::gamut_dcip3_help}}, gamut_preview.c_str()))
        point.gamut = gamut == 0 ? "" : colorspace::kGamuts[gamut - 1];

    const auto& encoding = *resolved.linear ? dmsg::transfer_linear : dmsg::transfer_display;
    const auto encoding_preview = i18n::format(dmsg::point_color_auto_value, {encoding.get()});
    int transfer = !point.linear ? 0 : *point.linear ? 1 : 2;
    ImGui::SetNextItemWidth(px(kFieldW));
    if (ui::ComboWithHelp(dmsg::point_cloud_encoding, &transfer, dmsg::point_color_auto_help,
        {{dmsg::exposure_auto, dmsg::point_color_auto_help},
         {dmsg::transfer_linear, smsg::transfer_linear_help},
         {dmsg::transfer_display, smsg::transfer_display_help}}, encoding_preview.c_str()))
        point.linear = transfer == 0 ? std::optional<bool>{} : std::optional<bool>{transfer == 1};
    ImGui::EndDisabled();
}

// ---------------------------------------------------------------------------
// Advanced: built-in SfM
// ---------------------------------------------------------------------------

// Would the reconstruction reach the learned frontend and find no checkpoint?
// The same question mask_model_missing() asks, of the other download.
bool GuiApp::feature_model_missing() const {
    if (effective_engine() != Engine::BuiltIn) return false;
    return !sfm_features_cached(_sfm_job.features, _sfm_job.matcher);
}

void GuiApp::request_feature_download() {
    for (const std::string& id : sfm_own_weights(_sfm_job.features, _sfm_job.matcher))
        if (app::own_weights_path(id).empty()) {
            _own_weights.choose(id, feature_weights_switch());
            return;
        }
    _feat_download.start(sfm_feature_downloads(_sfm_job.features, _sfm_job.matcher));
}

// A LoMa or ALIKED file for another variant moves the frontend to the one the
// list has: the matcher itself, or the variant whose descriptor it is.
OwnWeightsSwitch GuiApp::feature_weights_switch() {
    auto variant = [](const std::string& id) {
        for (int i = 0; i < (int)std::size(kSfmFeatures); ++i) {
            const std::string f = kSfmFeatures[i];
            const std::vector<std::string> reads = sfm_own_weights(i, 0);
            if (f != "sift" && (f == id || (!reads.empty() && reads.front() == id))) return i;
        }
        return -1;
    };
    return {[variant](const std::string& id) { return variant(id) >= 0; },
            [this, variant](const std::string& id) { _sfm_job.features = variant(id); }};
}

// The detector and, with LightGlue, the matcher: what they cost and a button
// that gets them. Right under the combo that asked for them.
void GuiApp::draw_feature_download() {
    FileDownload& dl = _feat_download.current();
    if (_feat_download.running()) {
        download_bar(dl, dl.status());
        ImGui::SameLine();
        ImGui::PushID("featdl");
        if (ui::IconTextButton(dmsg::stop, Icon::Stop)) _feat_download.cancel();
        ImGui::PopID();
        return;
    }
    // The user's files, one row each; a LoMa bundle fills all three.
    const std::vector<std::string> own = sfm_own_weights(_sfm_job.features, _sfm_job.matcher);
    for (const std::string& id : own) _own_weights.draw_row(id, feature_weights_switch());
    // ALIKED and LightGlue: a file of the user's in place of either download.
    const std::vector<std::string> fetched =
        sfm_fetched_weights(_sfm_job.features, _sfm_job.matcher);
    std::vector<WeightsChoice> open;
    for (const std::string& id : fetched)
        if (!_own_weights.draw_chosen(id, feature_weights_switch()))
            open.push_back({id, feature_weights_switch()});
    if (!feature_model_missing()) {
        if (own.empty() && (fetched.empty() || !open.empty())) {
            ui::TextColored(kOk, dmsg::feat_model_ready);
            ImGui::SameLine();
            _own_weights.draw_use_file(open);
        }
        return;
    }
    const std::vector<PendingDownload> pending =
        sfm_feature_downloads(_sfm_job.features, _sfm_job.matcher);
    if (pending.empty()) return;
    uint64_t bytes = 0;
    for (const PendingDownload& d : pending) bytes += d.bytes;
    ui::BeginCallout("##featdl");
    if (ui::DownloadButton(dmsg::feat_get_model)) request_feature_download();
    ImGui::SameLine();
    ui::TextDisabledRaw(human_bytes(bytes));
    for (const WeightsChoice& c : open)
        if (sfm_weights_missing(c.id)) {
            _own_weights.draw_choose(c.id, c.sw);
            break;
        }
    if (dl.state() == FileDownload::State::Failed)
        ui::TextColoredWrappedRaw(kErr, dl.status());
    ui::EndCallout();
}

namespace {

void sfm_option_box(SfmReconSettings& job, const SfmOption& row, const Msg& label,
                    const Msg& help) {
    const std::string& flag = row.flag;
    std::string value = sfm_option_value(job, flag);
    const bool bounded = row.lo < row.hi;
    bool changed = false;
    bool popup_open = false;
    ImGui::PushID(flag.c_str());
    const float width = px(row.label && row.type != SfmOptionType::Text
                              ? kCompactFieldW : kFieldW);
    const float widget_width = row.type == SfmOptionType::Switch ? ImGui::GetFrameHeight()
                                                                 : width;
    const ImGuiStyle& style = ImGui::GetStyle();
    const float reset_width = ImGui::CalcTextSize(dmsg::option_default.get()).x +
                              2 * style.FramePadding.x + style.ItemSpacing.x;
    const bool wrap_label = widget_width + style.ItemInnerSpacing.x + reset_width +
                            ImGui::CalcTextSize(label.get()).x > ImGui::GetContentRegionAvail().x;
    if (wrap_label) {
        ui::TextWrapped(label);
        ui::help_on_hover(help);
    }
    const char* widget = ui::detail::label(wrap_label ? "" : label.get(), label.id);
    ImGui::SetNextItemWidth(width);
    switch (row.type) {
        case SfmOptionType::Switch: {
            bool on = value == "on";
            changed = ui::CheckboxRaw(widget, &on);
            value = on ? "on" : "off";
            break;
        }
        case SfmOptionType::Integer: {
            int v = std::atoi(value.c_str());
            changed = ui::InputIntRaw(widget, &v);
            if (bounded) v = (int)std::clamp((double)v, row.lo, row.hi);
            value = std::to_string(v);
            break;
        }
        case SfmOptionType::Real: {
            double v = std::strtod(value.c_str(), nullptr);
            changed = ui::InputDoubleRaw(widget, &v, 0.0, 0.0, "%g");
            if (bounded) v = std::clamp(v, row.lo, row.hi);
            char text[32];
            std::snprintf(text, sizeof text, "%g", v);
            value = text;
            break;
        }
        case SfmOptionType::Text: {
            if (row.choices.empty()) {
                changed = ui::InputTextRaw(widget, &value);
            } else {
                const auto selected = std::find_if(row.choices.begin(), row.choices.end(),
                    [&](const SfmOptionChoice& c) { return c.value == value; });
                const char* preview = selected != row.choices.end() && selected->label
                                          ? selected->label->get() : value.c_str();
                popup_open = ui::detail::named_combo(widget, [&] {
                    return ui::BeginComboRaw(widget, preview);
                });
                if (!popup_open) break;
                for (const SfmOptionChoice& c : row.choices) {
                    const bool current = c.value == value;
                    const bool clicked = c.label ? ui::Selectable(*c.label, current)
                                                 : ui::SelectableRaw(c.value, current);
                    if (clicked && !current) {
                        value = c.value;
                        changed = true;
                    }
                    if (c.help) ui::help_on_hover(*c.help);
                    if (current) ImGui::SetItemDefaultFocus();
                }
                ImGui::EndCombo();
            }
            break;
        }
    }
    if (!popup_open) ui::help_on_hover(help);
    if (changed) set_sfm_option(job, flag, value);
    if (job.options.count(flag)) {
        ImGui::SameLine();
        if (ui::SmallButton(dmsg::option_default)) job.options.erase(flag);
    }
    ImGui::PopID();
}

void sfm_option_box(SfmReconSettings& job, const std::string& flag, const Msg& label,
                    const Msg& help) {
    SfmOption row;
    if (find_sfm_option(flag, row)) sfm_option_box(job, row, label, help);
}

void sfm_options_fold(SfmReconSettings& job, const Msg& title,
                      const std::vector<SfmOption>& rows, SfmOptionFilter& filter) {
    if (rows.empty() || !ui::TreeNode(title)) return;

    constexpr size_t kFilterThreshold = 10;
    std::vector<std::string> tokens;
    bool show_expert = true;
    if (rows.size() > kFilterThreshold) {
        const float tier_width = px(130.0f);
        const float search_width = ImGui::GetContentRegionAvail().x - tier_width -
                                   ImGui::GetStyle().ItemSpacing.x;
        ImGui::SetNextItemWidth(std::clamp(search_width, 1.0f, px(320.0f)));
        ui::InputTextWithHintRaw("##search", smsg::filter_search_hint, &filter.search);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(tier_width);
        const Msg* tiers[] = {&msg::cfg_tier_advanced, &msg::cfg_tier_all};
        if (ui::detail::named_combo("##tier", [&] {
                return ui::BeginComboRaw("##tier", tiers[filter.tier]->get());
            })) {
            for (int i = 0; i < (int)std::size(tiers); ++i) {
                const bool selected = filter.tier == i;
                if (ui::Selectable(*tiers[i], selected)) filter.tier = i;
                if (selected) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        } else {
            ui::help_on_hover(msg::cfg_tier_help);
        }
        tokens = option_search::query_tokens(filter.search.c_str());
        show_expert = filter.tier == 1 || !tokens.empty();
    }

    bool found = false;
    for (const SfmOption& row : rows) {
        if (row.expert && !show_expert) continue;
        if (!tokens.empty()) {
            std::string searchable = row.flag;
            option_search::add_text(searchable, *row.label);
            option_search::add_text(searchable, *row.help);
            for (const SfmOptionChoice& choice : row.choices) {
                searchable += ' ' + choice.value;
                if (choice.label) option_search::add_text(searchable, *choice.label);
            }
            if (!option_search::matches(option_search::lower_ascii(searchable), tokens)) continue;
        }
        found = true;
        sfm_option_box(job, row, *row.label, *row.help);
    }
    if (!found) ui::TextDisabled(smsg::filter_no_results);
    ImGui::TreePop();
}

// One card of Advanced, its rows disabled while `locked`. Pair with end_card.
void begin_card(const char* id, const Msg& title, bool locked) {
    ui::BeginCard(id);
    ui::CardTitle(title);
    ImGui::BeginDisabled(locked);
}
void end_card() {
    ImGui::EndDisabled();
    ui::EndCard();
}

}  // namespace

void GuiApp::draw_sfm_advanced(bool locked) {
    begin_card("##dscard_features", dmsg::plan_part_features, locked);
    ui::TextDisabledWrapped(dmsg::feature_extraction_section_caption);
    ImGui::SetNextItemWidth(px(kFieldW));
    ui::ComboWithHelp(dmsg::features, &_sfm_job.features, dmsg::features_help,
        {{dmsg::features_sift, smsg::detector_sift_help},
         {dmsg::features_aliked_n16, smsg::detector_aliked_n16_help},
         {dmsg::features_aliked_n32, smsg::detector_aliked_n32_help},
         {dmsg::features_loma_b128, smsg::detector_loma_b128_help},
         {dmsg::features_loma_b, smsg::detector_loma_b_help}});
    // A learned detector's checkpoint, the matcher's with it when it pairs one.
    if (_sfm_job.features != 0) draw_feature_download();
    sfm_options_fold(_sfm_job, dmsg::sfm_detector_options,
                     sfm_owned_options(sfm_detector_owner(_sfm_job.features)), _detector_filter);

    // What Quality picked, until typed over.
    sfm_option_box(_sfm_job, sfm_feature_count_flag(_sfm_job.features),
                   dmsg::max_features_auto, dmsg::max_features_auto_help);
    sfm_option_box(_sfm_job, "max-image-size", dmsg::max_image_size_auto,
                   dmsg::max_image_size_auto_help);
    end_card();

    begin_card("##dscard_matching", dmsg::section_feature_matching, locked);
    ui::TextDisabledWrapped(dmsg::feature_matching_section_caption);
    {
        const bool learned = _sfm_job.features != 0;
        const bool is_loma = sfm_detector_owner(_sfm_job.features) == "loma";
        const ui::ComboChoice brute_force{dmsg::matcher_brute_force, smsg::matcher_brute_force_help};
        const ui::ComboChoice flexglue{dmsg::matcher_flexglue, dmsg::matcher_flexglue_help};
        ImGui::SetNextItemWidth(px(kFieldW));
        if (learned) {
            const ui::ComboChoice companion = is_loma
                ? ui::ComboChoice{dmsg::matcher_loma, smsg::matcher_loma_help}
                : ui::ComboChoice{dmsg::matcher_lightglue, smsg::matcher_lightglue_help};
            ui::ComboWithHelp(dmsg::matcher, &_sfm_job.matcher, dmsg::matcher_help,
                              {brute_force, companion, flexglue});
        } else {
            int shown = _sfm_job.matcher == 2 ? 1 : 0;
            if (ui::ComboWithHelp(dmsg::matcher, &shown, dmsg::matcher_help, {brute_force, flexglue}))
                _sfm_job.matcher = shown == 1 ? 2 : 0;
            // SIFT itself downloads nothing, so only FlexGlue's checkpoint goes here.
            if (_sfm_job.matcher == 2) draw_feature_download();
        }
        sfm_options_fold(_sfm_job, dmsg::sfm_matcher_options,
                         sfm_owned_options(sfm_matcher_owner(_sfm_job.features, _sfm_job.matcher)),
                         _matcher_filter);
        if (_sfm_job.matcher == 2 &&
            any_fisheye_or_pano_lens(_sources, _sfm_job.camera_model))
            ui::TextColoredWrapped(kWarn, dmsg::matcher_flexglue_wide_lens);
    }

    const bool builtin = effective_engine() == Engine::BuiltIn;
    int matcher_idx = _colmap_job.matcher - 1;
    if (!builtin && (matcher_idx < 0 || matcher_idx > 2)) {
        matcher_idx = (!_sources.empty() && _sources[0].is_video) ? 1 : 0;
        _colmap_job.matcher = matcher_idx + 1;
    }

    ImGui::SetNextItemWidth(px(kFieldW));
    if (builtin) {
        // Cheapest first; SfmJob::pairs keeps its stored numbering.
        static const int kOrder[] = {kPairsPrefilter, kPairsSequential, kPairsExhaustive};
        int shown = 0;
        for (int i = 0; i < 3; i++)
            if (sfm_pairs(_sfm_job.pairs) == kOrder[i]) shown = i;
        if (ui::ComboWithHelp(dmsg::image_matching, &shown, dmsg::matching_help_builtin,
            {{dmsg::matching_gpu_preselect, smsg::pairs_prefilter_help},
             {dmsg::matching_neighbours, smsg::pairs_sequential_help},
             {dmsg::matching_every_pair, smsg::pairs_exhaustive_help}}))
            _sfm_job.pairs = kOrder[shown];
    } else {
        if (ui::ComboWithHelp(dmsg::image_matching, &matcher_idx, dmsg::matching_help_colmap,
            {{dmsg::matching_exhaustive, smsg::pairs_exhaustive_help},
             {dmsg::matching_sequential, smsg::pairs_sequential_help},
             {dmsg::matching_vocab_tree, smsg::pairs_vocab_help}}))
            _colmap_job.matcher = matcher_idx + 1;
        if (_colmap_job.matcher == 2) {
            ImGui::Indent();
            ui::Checkbox(dmsg::loop_closure, &_colmap_job.seq_loop_closure);
            ui::help_on_hover(dmsg::loop_closure_help_colmap);
            ImGui::Unindent();
        }
    }

    // Each belongs to one pair mode, and is offered while that one is chosen.
    {
        ImGui::Indent();
        const int pairs = sfm_pairs(_sfm_job.pairs);
        if (sequential_pairing(_sfm_job)) {
            ui::Checkbox(dmsg::loop_closure, &_sfm_job.loop_closure);
            ui::help_on_hover(dmsg::loop_closure_help_builtin);
            ImGui::SetNextItemWidth(px(kFieldW));
            ui::InputInt(dmsg::sequential_overlap, &_sfm_job.overlap);
            ui::help_on_hover(dmsg::sequential_overlap_help);
        }
        if (pairs == kPairsPrefilter || (pairs == kPairsSequential && _sfm_job.loop_closure))
            sfm_option_box(_sfm_job, "prefilter-neighbors",
                        dmsg::prefilter_neighbors, dmsg::prefilter_neighbors_help);
        ImGui::Unindent();
    }
    end_card();

    begin_card("##dscard_mapping", dmsg::step_mapping, locked);
    ui::TextDisabledWrapped(dmsg::mapping_section_caption);
    ImGui::SetNextItemWidth(px(kFieldW));
    ui::ComboWithHelp(dmsg::mapper_schedule, &_sfm_job.mapper, dmsg::mapper_schedule_help,
        {{dmsg::mapper_flat, smsg::mapper_flat_help},
         {dmsg::mapper_bottom_up, smsg::mapper_bottom_up_help},
         {dmsg::mapper_global, smsg::mapper_global_help}});
    sfm_options_fold(_sfm_job, dmsg::sfm_mapper_options, sfm_mapper_options(_sfm_job.mapper),
                     _mapper_filter);
    if (tracks_any(_sources, _sfm_job.prep)) {
        ImGui::SetNextItemWidth(px(kFieldW));
        ui::ComboWithHelp(dmsg::track_use, &_sfm_job.track_use, dmsg::track_use_help,
                          {{dmsg::track_use_none, dmsg::track_use_none_help},
                           {dmsg::track_use_firm, dmsg::track_use_firm_help},
                           {dmsg::track_use_auto, dmsg::track_use_auto_help},
                           {dmsg::track_use_all, dmsg::track_use_all_help}});
    }

    draw_lens_table();

    ImGui::SetNextItemWidth(px(kFieldW));
    ui::ComboWithHelp(dmsg::sfm_distortion_refinement, &_sfm_job.distortion_refine,
                      dmsg::sfm_distortion_refinement_help,
        {{dmsg::sfm_distortion_during, smsg::distortion_during_help},
         {dmsg::sfm_distortion_final, smsg::distortion_final_help},
         {dmsg::sfm_distortion_never, smsg::distortion_never_help}});

    // Per-image cameras already give every image its own intrinsics, so the
    // pass would have nothing to split.
    ImGui::BeginDisabled(_sfm_job.camera_mode == 2);
    ui::Checkbox(dmsg::sfm_per_image_intrinsics,
                 &_sfm_job.final_per_image_intrinsics);
    ImGui::EndDisabled();
    ui::help_on_hover(dmsg::sfm_per_image_intrinsics_help);
    ui::Checkbox(dmsg::sfm_final_free_rig, &_sfm_job.final_free_rig);
    ui::help_on_hover(dmsg::sfm_final_free_rig_help);
    end_card();

    // GPS from a video's track or a photo's EXIF, a video's IMU, and a
    // drone's recorded attitude. Any one can be all an input has.
    begin_card("##dscard_sensors", dmsg::section_sensors, locked);
    ui::TextDisabledWrapped(dmsg::sensors_section_caption);
    ImGui::SetNextItemWidth(px(kFieldW));
    ui::ComboWithHelp(dmsg::sfm_metric_gps, &_sfm_job.metric_gps,
                      dmsg::sfm_metric_gps_help,
        {{dmsg::sfm_metric_gps_off, smsg::gps_off_help},
         {dmsg::sfm_metric_gps_horizontal, smsg::gps_horizontal_help},
         {dmsg::sfm_metric_gps_full, smsg::gps_full_help},
         {dmsg::sfm_metric_gps_auto, smsg::gps_auto_help}});

    ImGui::SetNextItemWidth(px(kFieldW));
    ui::ComboWithHelp(dmsg::sfm_sensor_gauge, &_sfm_job.sensor_gauge,
                      dmsg::sfm_sensor_gauge_help,
        {{dmsg::sfm_sensor_gauge_off, smsg::imu_off_help},
         {dmsg::sfm_sensor_gauge_up, smsg::imu_up_help},
         {dmsg::sfm_sensor_gauge_auto, smsg::imu_scale_help}});

    ImGui::SetNextItemWidth(px(kFieldW));
    ui::ComboWithHelp(dmsg::sfm_exif_attitude, &_sfm_job.exif_attitude,
                      dmsg::sfm_exif_attitude_help,
        {{dmsg::sfm_sensor_gauge_off, smsg::attitude_off_help},
         {dmsg::sfm_sensor_gauge_up, smsg::attitude_up_help},
         {dmsg::sfm_exif_attitude_auto, smsg::attitude_north_help}});
    end_card();

    begin_card("##dscard_color", dmsg::section_color_space, locked);
    draw_color_space_options(/*with_point_color=*/true);
    end_card();

    begin_card("##dscard_fallbacks", dmsg::section_fallbacks, locked);
    ui::TextDisabledWrapped(dmsg::fallbacks_section_caption);
    ImGui::BeginDisabled(!backends().builtin_video);
    ui::Checkbox(dmsg::use_ffmpeg, &_sfm_job.prep.force_external_decode);
    ImGui::EndDisabled();
    ui::help_on_hover(backends().builtin_video ? dmsg::use_ffmpeg_help
                                               : dmsg::use_ffmpeg_always);

    ui::Checkbox(dmsg::sfm_ba_cpu, &_sfm_job.ba_cpu);
    ui::help_on_hover(dmsg::sfm_ba_cpu_help);
    // Settings of the application, not of the run, so never locked.
    ImGui::EndDisabled();
    ui::SeparatorText(dmsg::section_tool_locations);
    draw_tool_locations();
    ImGui::BeginDisabled(locked);
    end_card();

    begin_card("##dscard_additional", dmsg::section_additional, locked);
    // Unticking it is what throws the resumable state away, so it asks first
    // and the answer is remembered; ticking it back needs no ceremony.
    if (ui::Checkbox(dmsg::keep_intermediate, &_sfm_job.keep_intermediate)) {
        if (_sfm_job.keep_intermediate) save_settings();
        else _drop_intermediate_open = true;
    }
    ui::help_on_hover(dmsg::keep_intermediate_help);

    draw_dataset_finish_command();

    ui::Text(dmsg::extra_sfm_flags);
    ImGui::SetNextItemWidth(-1);
    ui::InputTextWithHintRaw("##sfmextra", dmsg::extra_sfm_flags_hint,
                             &_sfm_job.extra_args);
    ui::help_on_hover(dmsg::extra_sfm_flags_help);
    end_card();
}

std::vector<LensRow> GuiApp::lens_table_rows() {
    // Read as the import will write them: a re-encode bakes the turn in.
    const bool turn = _photo_import == PhotoImport::ConvertJpeg;
    const PhotoGroupLookup photos = [this, turn](const PrepInput& in, int sub,
                                                 const std::string&) -> const PhotoScan* {
        const fs::path dir = sub < 0 ? fs::path(in.path) : fs::path(in.path) / in.subcameras[(size_t)sub].rel;
        std::error_code ec;
        if (!in.scan.empty() || !fs::is_directory(dir, ec)) return nullptr;
        return _photo_groups.get(dir.string(), turn);
    };
    return lens_rows(_sources, _sfm_job.prep.pano, _sfm_job.camera_model, photos,
                     _sfm_job.camera_mode == 2);
}

std::vector<LensResolved> GuiApp::resolve_lens_table(const std::vector<LensRow>& rows) {
    // Only a file that states a calibration is worth a fit.
    const FactoryLookup factory = [this](const PrepInput& in, const LensRow& r) -> const FactoryFit* {
        if (in.is_bag) return _factory_lenses.get_bag(in, r.lens, r.model);
        if (!in.is_video && in.packed_lenses >= 2 && r.track >= 0) {
            auto it = _packed_first.find(in.path);
            if (it == _packed_first.end()) it = _packed_first.emplace(in.path, first_packed_photo(in.path)).first;
            return it->second.empty() ? nullptr : _factory_lenses.get(it->second, r.track, r.model);
        }
        if (!in.is_video && !r.group.first.empty())
            return _factory_lenses.get(r.group.first, kPhotoTrack, r.model);
        if (r.track < 0 || !in.is_video) return nullptr;
        const TelemetryInfo t = _telemetry.get(in.path, true);
        if (!t.done || t.lenses <= 0) return nullptr;
        return _factory_lenses.get(in.path, r.track, r.model);
    };
    const LensFrameSize size = [this](const LensRow& r, int& w, int& h) {
        const PrepInput& in = _sources[r.input];
        if (r.sub < 0) return input_pixel_size(in.path, in.is_video, w, h);
        return input_pixel_size((fs::path(in.path) / in.subcameras[(size_t)r.sub].rel).string(),
                                false, w, h);
    };
    return resolve_lens_rows(rows, _sources, first_lens_prior(_sfm_job), factory, size);
}

// The starting intrinsics, a row per lens (LensTable.h). The first row is the
// job's, which a preset saves; the rest are kept on the inputs. A box shows its
// automatic value dimmed until something is typed into it.
void GuiApp::draw_lens_table() {
    constexpr float kFocalW = 90.0f, kCentreW = 110.0f, kNameMaxW = 200.0f;
    const std::vector<LensRow> rows = lens_table_rows();
    ui::Text(dmsg::lens_table);
    ui::help_on_hover(dmsg::lens_table_help);
    if (rows.empty()) {
        if (any_pano360(_sources)) ui::TextDisabledWrapped(dmsg::lens_table_none);
        return;
    }
    const std::vector<LensResolved> res = resolve_lens_table(rows);
    // "Canon-Canon EOS 5D Mark II" (make, model) reads as its model.
    auto camera_name = [](const std::string& cam) {
        const size_t dash = cam.find('-');
        return cam.empty() ? std::string(dmsg::lens_group_no_exif.get())
               : dash == std::string::npos ? cam
                                           : cam.substr(dash + 1);
    };
    auto range = [](double lo, double hi, const char* unit) {
        char buf[64];
        if (lo == hi) std::snprintf(buf, sizeof buf, "%.4g %s", lo, unit);
        else std::snprintf(buf, sizeof buf, "%.4g-%.4g %s", lo, hi, unit);
        return std::string(buf);
    };
    // A photo folder's groups say only what sets them apart, and their count.
    auto group_tail = [&](const LensRow& row) {
        const PhotoGroup& g = row.group;
        std::string t = g.dir.empty() ? std::string() : "/" + g.dir;
        if (!row.split) return t;
        bool sizes = false, cams = false, focals = false;
        for (const LensRow& o : rows)
            if (o.input == row.input && o.split && o.prefix == row.prefix) {
                sizes = sizes || o.group.width != g.width || o.group.height != g.height;
                cams = cams || o.group.exif_camera != g.exif_camera;
                focals = focals || o.group.mm_lo != g.mm_lo || o.group.mm_hi != g.mm_hi;
            }
        char buf[64];
        if (sizes) {
            std::snprintf(buf, sizeof buf, " %d×%d", g.width, g.height);
            t += buf;
        }
        if (cams) t += " " + camera_name(g.exif_camera);
        if (focals && g.mm_hi > 0) t += " " + range(g.mm_lo, g.mm_hi, "mm");
        return t + " (" + std::to_string(g.images) + ")";
    };
    // Past this many, a folder's groups fold under one row until it is opened.
    constexpr size_t kManyGroups = 6;
    std::map<std::pair<size_t, std::string>, size_t> groups_of;   // a folder's group rows
    for (const LensRow& row : rows)
        if (row.split) groups_of[{row.input, row.prefix}]++;
    // A long file name gives up its middle, so the lens folder after it shows.
    std::vector<std::string> names(rows.size()), shown(rows.size());
    float name_w = 0.0f;
    for (size_t k = 0; k < rows.size(); k++) {
        const LensRow& row = rows[k];
        fs::path path(_sources[row.input].path);
        if (path.filename().empty()) path = path.parent_path();
        std::string base = row.sub >= 0 && !row.prefix.empty() ? row.prefix
                                                                 : path.filename().string();
        const std::string tail = row.lens.empty()    ? std::string()
                                 : row.lens[0] == '@' ? group_tail(row)
                                                      : "/" + row.lens;
        names[k] = base + tail;
        const size_t keep = std::min<size_t>(8, base.size());
        while (base.size() > keep + 1 &&
               ImGui::CalcTextSize((base + "..." + tail).c_str()).x > px(kNameMaxW))
            base.erase(keep, 1);
        shown[k] = base.size() + tail.size() < names[k].size() ? base.insert(keep, "...") + tail
                                                                 : names[k];
        name_w = std::max(name_w, ImGui::CalcTextSize(shown[k].c_str()).x);
    }

    // The factory switch only where some file states a calibration.
    const bool factory_col =
        std::any_of(res.begin(), res.end(), [](const LensResolved& r) { return r.has_factory; });
    const int cols = factory_col ? 6 : 5;
    const ImGuiTableFlags flags = ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoSavedSettings;
    if (!ImGui::BeginTable("##lens_table", cols, flags)) return;
    ui::TableSetupColumn(dmsg::lens_col_lens, ImGuiTableColumnFlags_WidthFixed, name_w);
    if (factory_col) ui::TableSetupColumn(dmsg::lens_col_factory, ImGuiTableColumnFlags_WidthFixed);
    ui::TableSetupColumn(dmsg::lens_col_focal, ImGuiTableColumnFlags_WidthFixed, px(kFocalW));
    ui::TableSetupColumn(dmsg::focal_exact, ImGuiTableColumnFlags_WidthFixed);
    ui::TableSetupColumn(dmsg::lens_col_distortion, ImGuiTableColumnFlags_WidthStretch);
    ui::TableSetupColumn(dmsg::lens_col_centre, ImGuiTableColumnFlags_WidthFixed, px(kCentreW));
    ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
    std::vector<const Msg*> helps = {&dmsg::lens_table_help, &dmsg::lens_col_focal_help,
                                     &dmsg::focal_exact_help, &dmsg::lens_col_distortion_help,
                                     &dmsg::lens_col_centre_help};
    if (factory_col) helps.insert(helps.begin() + 1, &dmsg::lens_col_factory_help);
    for (int c = 0; c < cols; c++) {
        if (!ImGui::TableSetColumnIndex(c)) continue;
        ImGui::TableHeader(ImGui::TableGetColumnName(c));
        ui::help_on_hover(*helps[(size_t)c]);
    }

    // A box's tooltip: its value when the box is too narrow for it, what the
    // column takes, then where an automatic value came from.
    auto cell_help = [&](const LensCell& cell, const Msg& help, const std::string& extra,
                         const LensResolved& r) {
        if (!ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) return;
        std::string t;
        if (ImGui::CalcTextSize(cell.shown.c_str()).x > ImGui::GetItemRectSize().x)
            t = cell.shown + "\n\n";
        t += help.get();
        if (!extra.empty()) t += "\n" + extra;
        char worst[16];
        std::snprintf(worst, sizeof worst, "%.2f",
                      cell.factory ? r.factory_max_px : r.factory_misfit_px);
        if (cell.automatic)
            t += "\n\n" + (cell.shown == "^"         ? std::string(dmsg::lens_auto_above.get())
                            : cell.factory            ? i18n::format(dmsg::lens_auto_factory, {worst})
                            : cell.exif               ? std::string(dmsg::lens_auto_exif.get())
                            : r.factory_off           ? std::string(dmsg::lens_auto_factory_off.get())
                            : r.factory_misfit_px > 0 ? i18n::format(dmsg::lens_auto_misfit, {worst})
                                                      : std::string(dmsg::lens_auto_none.get()));
        if (cell.factory && r.factory_max_px > kFactoryLoosePx)
            t += "\n" + i18n::format(dmsg::lens_factory_loose, {worst});
        ui::help_on_hover_raw(t.c_str());
    };
    // One text box; true with `text` when it was edited this frame.
    auto box = [&](const char* id, const LensCell& cell, std::string& text) {
        text = cell.shown;
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (cell.automatic) ImGui::PushStyleColor(ImGuiCol_Text, kDim);
        const bool edited = ui::InputTextRaw(id, &text);
        if (cell.automatic) ImGui::PopStyleColor();
        return edited;
    };
    bool focal_typing = false;
    for (size_t k = 0; k < rows.size(); k++) {
        const LensRow& row = rows[k];
        const LensResolved& r = res[k];
        PrepInput& in = _sources[row.input];
        const size_t many = row.split ? groups_of[{row.input, row.prefix}] : 0;
        if (many > kManyGroups) {
            const std::string fold = in.path + "\n" + row.prefix;
            const bool open = _lens_groups_open.count(fold) > 0;
            if (k == 0 || rows[k - 1].input != row.input || rows[k - 1].prefix != row.prefix) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::PushID(fold.c_str());
                if (ui::ArrowButtonRaw("##groups", open ? ImGuiDir_Down : ImGuiDir_Right)) {
                    if (open) _lens_groups_open.erase(fold);
                    else _lens_groups_open.insert(fold);
                }
                ImGui::PopID();
                ImGui::SameLine();
                fs::path path(in.path);
                if (path.filename().empty()) path = path.parent_path();
                const std::string name = row.prefix.empty() ? path.filename().string() : row.prefix;
                ui::TextRaw(name + ": " + i18n::format(dmsg::lens_groups_many, {(long long)many}));
                ui::help_on_hover(dmsg::lens_groups_many_help);
            }
            if (!open) continue;
        }
        ImGui::TableNextRow();
        ImGui::PushID((int)k);

        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ui::TextRaw(shown[k]);
        if (ImGui::IsItemHovered()) {
            std::string t = names[k] + "\n" + in.path;
            const PhotoGroup& g = row.group;
            if (g.width > 0) {
                std::string focal = "-";
                if (g.focal_hi > 0) {
                    focal = range(std::round(g.focal_lo), std::round(g.focal_hi), "px");
                    if (g.mm_hi > 0) focal += " (" + range(g.mm_lo, g.mm_hi, "mm") + ")";
                }
                t += "\n\n" + i18n::format(dmsg::lens_group_detail,
                                            {(long long)g.images, (long long)g.width, (long long)g.height,
                                             camera_name(g.exif_camera), focal});
            }
            ui::SetTooltipRaw(t);
        }

        if (factory_col) {
            ImGui::TableNextColumn();
            bool on = !r.factory_off;
            if (r.has_factory && ui::CheckboxRaw("##factory", &on)) {
                if (k > 0) lens_prior(_sources, row).factory = on ? -1 : 0;
                else _sfm_job.init_factory = on;
            }
            if (r.has_factory) ui::help_on_hover(dmsg::lens_col_factory_help);
        }

        ImGui::TableNextColumn();
        std::string text;
        if (box("##focal", r.focal, text)) {
            if (k > 0) {
                lens_prior(_sources, row).focal = text;
            } else {
                // The first row's is a number the job keeps; 0 is its automatic one.
                char* end = nullptr;
                const double v = std::strtod(text.c_str(), &end);
                const bool blank = text.find_first_not_of(" \t") == std::string::npos;
                if (blank || (end && *end == '\0' && v >= 0.0 && std::isfinite(v))) {
                    _sfm_job.init_focal_px = blank ? 0.0f : (float)v;
                    _lens_focal_typed.clear();
                } else {
                    _lens_focal_typed = text;
                }
            }
        }
        if (k == 0) focal_typing = ImGui::IsItemActive() && !_lens_focal_typed.empty();
        cell_help(r.focal, dmsg::lens_col_focal_help, {}, r);

        ImGui::TableNextColumn();
        bool exact = r.exact;
        ImGui::BeginDisabled(!(r.focal_px > 0));
        if (ui::CheckboxRaw("##exact", &exact)) {
            // Back at its default is automatic again, and no change to the plan.
            (k > 0 ? lens_prior(_sources, row).exact : _sfm_job.init_focal_exact) =
                exact == r.auto_exact ? -1 : exact ? 1 : 0;
            if (k == 0 && !exact) in.lens_exact = false;
        }
        ImGui::EndDisabled();
        if (r.focal_px > 0) ui::help_on_hover(dmsg::focal_exact_help);
        else ui::help_on_hover_raw((std::string(dmsg::focal_exact_help.get()) + "\n\n" +
                                    dmsg::focal_exact_needs_focal.get()).c_str(),
                                   ImGuiHoveredFlags_AllowWhenDisabled);

        ImGui::TableNextColumn();
        if (box("##distortion", r.distortion, text))
            (k > 0 ? lens_prior(_sources, row).distortion : _sfm_job.init_distortion) = text;
        const int n = lens_coefficient_count(row.model);
        std::string coeffs;
        for (int m = 0; n > 0 && m < kNumSfmCameraModels; m++)
            if (row.model == kSfmCameraModels[m])
                coeffs = i18n::format(dmsg::lens_coeff_list, {sfm_camera_model_labels()[(size_t)m]->get(),
                                                              lens_coefficient_names(row.model)});
        cell_help(r.distortion, dmsg::lens_col_distortion_help, coeffs, r);

        ImGui::TableNextColumn();
        if (box("##centre", r.centre, text))
            (k > 0 ? lens_prior(_sources, row).centre : _sfm_job.init_centre) = text;
        cell_help(r.centre, dmsg::lens_col_centre_help, {}, r);
        ImGui::PopID();
    }
    ImGui::EndTable();
    if (!focal_typing) _lens_focal_typed.clear();

    // What cannot be used, as it is typed: the run leaves such a box out.
    for (size_t k = 0; k < rows.size(); k++) {
        std::string focal_error = res[k].focal.error;
        if (k == 0 && focal_typing)
            focal_error = _lens_focal_typed == "^" ? dmsg::lens_caret_first.get()
                                                   : dmsg::lens_focal_bad.get();
        const std::string* errors[] = {&focal_error, &res[k].distortion.error, &res[k].centre.error};
        for (const std::string* e : errors)
            if (!e->empty()) ui::TextColoredWrappedRaw(kErr, names[k] + ": " + *e);
    }
}

void GuiApp::draw_dataset_finish_command() {
    ImGui::AlignTextToFramePadding();
    ui::Text(dmsg::finish_command);
    ImGui::SameLine();
    ImGui::BeginDisabled(_finish_cmd_run.busy() || split_args(_dataset_finish_command).empty());
    if (ui::Button(msg::batch_cmd_test))
        run_finish_command(_dataset_finish_command, msg::batch_cmd_test_message.get());
    ui::help_on_hover_disabled(msg::batch_cmd_test_help);
    ImGui::EndDisabled();

    ImGui::SetNextItemWidth(-1);
    ui::InputTextEnglishRaw("##dataset_finish_command",
                            "python notify_me.py --message \"{message}\"",
                            &_dataset_finish_command);
    if (ImGui::IsItemDeactivatedAfterEdit()) save_settings();
    ui::help_on_hover(dmsg::finish_command_help);
}

// ---------------------------------------------------------------------------
// Advanced: external COLMAP
// ---------------------------------------------------------------------------

void GuiApp::draw_colmap_options(bool locked) {
    const bool fisheye = _colmap_job.camera_model.find("FISHEYE") != std::string::npos;
    begin_card("##dscard_features", dmsg::plan_part_features, locked);
    ImGui::SetNextItemWidth(px(kFieldW));
    ui::InputFloat(dmsg::colmap_initial_focal,
                   &_colmap_job.init_focal_factor, 0, 0, "%.4g");
    ui::help_on_hover(dmsg::colmap_initial_focal_help);
    ImGui::SetNextItemWidth(px(280.0f));
    ui::InputTextWithHint(dmsg::colmap_camera_params,
                          dmsg::colmap_camera_params_hint,
                          &_colmap_job.camera_params);
    ui::help_on_hover(dmsg::colmap_camera_params_help);
    ImGui::SetNextItemWidth(px(kFieldW));
    ui::InputInt(dmsg::colmap_max_features, &_colmap_job.max_num_features);
    ui::help_on_hover(dmsg::colmap_max_features_help);
    ImGui::SetNextItemWidth(px(kFieldW));
    ui::InputInt(dmsg::colmap_max_image_size, &_colmap_job.max_image_size);
    ui::help_on_hover(dmsg::colmap_max_image_size_help);
    if (_colmap_job.feature_type == 0) {
        ui::Checkbox(dmsg::colmap_affine_sift,
                     &_colmap_job.estimate_affine_shape);
        ui::help_on_hover(dmsg::colmap_affine_sift_help);
    }
    end_card();

    begin_card("##dscard_matching", dmsg::section_feature_matching, locked);
    ImGui::SetNextItemWidth(px(kFieldW));
    ui::InputInt(dmsg::sequential_overlap, &_colmap_job.seq_overlap);
    ui::help_on_hover(dmsg::colmap_seq_overlap_help);
    ui::Checkbox(dmsg::colmap_quadratic_overlap,
                 &_colmap_job.seq_quadratic_overlap);
    ui::help_on_hover(dmsg::colmap_quadratic_overlap_help);
    ui::Checkbox(dmsg::colmap_lightglue, &_colmap_job.lightglue);
    ui::help_on_hover(dmsg::colmap_lightglue_help);
    form_label(dmsg::colmap_vocab_tree.get());
    {
        const ImGuiStyle& st = ImGui::GetStyle();
        const float browse = ui::IconTextButtonWidth(dmsg::browse);
        ImGui::SetNextItemWidth(
            std::max(1.0f, ImGui::GetContentRegionAvail().x - browse - st.ItemSpacing.x));
    }
    ui::InputTextWithHintRaw("##vocab", dmsg::colmap_vocab_tree_hint,
                             &_colmap_job.vocab_tree_path);
    ImGui::SameLine();
    ImGui::PushID("vt");
    if (ui::IconTextButton(dmsg::browse, Icon::Folder)) {
        open_pick(PickAction::VocabTree, msg::pick_vocab_tree.get(),
                  FileDialog::Mode::File, {".bin"});
    }
    ImGui::PopID();

    ImGui::SetNextItemWidth(px(kFieldW));
    ui::InputInt(dmsg::colmap_min_matches, &_colmap_job.min_num_matches);
    ui::help_on_hover(dmsg::colmap_min_matches_help);

    ui::SeparatorText(dmsg::colmap_repetitive);
    ui::help_on_hover(dmsg::colmap_repetitive_help);
    // Preset levels filling the five fields below (editing any field
    // afterwards shows "Custom"). Stricter = fewer wrong welds but
    // fewer registered images on genuinely weak overlap.
    struct RepLevel {
        const Msg& name;
        const Msg& help;
        float ratio; int pair_in; int reg_in; float reg_ratio; float err;
    };
    static const RepLevel kRepLevels[] = {
        {dmsg::colmap_rep_off,    smsg::rep_off_help,    0.0f,    0,   0, 0.0f,  0.0f},
        {dmsg::colmap_rep_low,    smsg::rep_low_help,    0.75f,  30,  40, 0.30f, 10.0f},
        {dmsg::colmap_rep_medium, smsg::rep_medium_help, 0.70f,  60,  60, 0.40f,  8.0f},
        {dmsg::colmap_rep_high,   smsg::rep_high_help,   0.62f, 100, 100, 0.50f,  6.0f},
    };
    int rep_idx = -1;
    for (int i = 0; i < (int)std::size(kRepLevels); i++)
        if (_colmap_job.match_max_ratio == kRepLevels[i].ratio &&
            _colmap_job.min_inliers_per_pair == kRepLevels[i].pair_in &&
            _colmap_job.abs_pose_min_num_inliers == kRepLevels[i].reg_in &&
            _colmap_job.abs_pose_min_inlier_ratio == kRepLevels[i].reg_ratio &&
            _colmap_job.abs_pose_max_error == kRepLevels[i].err) {
            rep_idx = i;
            break;
        }
    ImGui::SetNextItemWidth(px(kFieldW));
    if (ui::BeginCombo(dmsg::colmap_repetitive_level,
                       rep_idx < 0 ? dmsg::colmap_rep_custom.get()
                                   : kRepLevels[rep_idx].name.get())) {
        for (int i = 0; i < (int)std::size(kRepLevels); i++) {
            const RepLevel& level = kRepLevels[i];
            if (ui::Selectable(level.name, rep_idx == i)) {
                _colmap_job.match_max_ratio = level.ratio;
                _colmap_job.min_inliers_per_pair = level.pair_in;
                _colmap_job.abs_pose_min_num_inliers = level.reg_in;
                _colmap_job.abs_pose_min_inlier_ratio = level.reg_ratio;
                _colmap_job.abs_pose_max_error = level.err;
            }
            ui::help_on_hover(level.help);
            if (rep_idx == i) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    } else {
        ui::help_on_hover(dmsg::colmap_repetitive_level_help);
    }
    ImGui::SetNextItemWidth(px(kFieldW));
    ui::InputFloat(dmsg::colmap_match_ratio, &_colmap_job.match_max_ratio,
                   0, 0, "%.3g");
    ui::help_on_hover(dmsg::colmap_match_ratio_help);
    ImGui::SetNextItemWidth(px(kFieldW));
    ui::InputInt(dmsg::colmap_min_inliers_pair,
                 &_colmap_job.min_inliers_per_pair);
    ui::help_on_hover(dmsg::colmap_min_inliers_pair_help);
    ImGui::SetNextItemWidth(px(kFieldW));
    ui::InputInt(dmsg::colmap_min_inliers_reg,
                 &_colmap_job.abs_pose_min_num_inliers);
    ui::help_on_hover(dmsg::colmap_min_inliers_reg_help);
    ImGui::SetNextItemWidth(px(kFieldW));
    ui::InputFloat(dmsg::colmap_min_inlier_ratio,
                   &_colmap_job.abs_pose_min_inlier_ratio, 0, 0, "%.3g");
    ui::help_on_hover(dmsg::colmap_min_inlier_ratio_help);
    ImGui::SetNextItemWidth(px(kFieldW));
    ui::InputFloat(dmsg::colmap_max_reg_error,
                   &_colmap_job.abs_pose_max_error, 0, 0, "%.3g");
    ui::help_on_hover(dmsg::colmap_max_reg_error_help);
    end_card();

    begin_card("##dscard_mapping", dmsg::step_mapping, locked);
    ImGui::SetNextItemWidth(px(kFieldW));
    ui::ComboWithHelp(dmsg::colmap_distortion_refinement, &_colmap_job.mapper_extra_params,
                      dmsg::colmap_distortion_refinement_help,
        {{dmsg::colmap_extra_auto, smsg::colmap_distortion_auto_help},
         {dmsg::colmap_extra_during, smsg::distortion_during_help},
         {dmsg::colmap_extra_final, smsg::colmap_distortion_final_help}});
    if (fisheye) ImGui::BeginDisabled();
    ui::Checkbox(dmsg::colmap_gpu_ba, &_colmap_job.ba_use_gpu);
    if (fisheye) ImGui::EndDisabled();
    ui::help_on_hover(fisheye ? dmsg::colmap_gpu_ba_fisheye
                              : dmsg::colmap_gpu_ba_help);
    ui::Checkbox(dmsg::colmap_merge_models, &_colmap_job.merge_models);
    ui::help_on_hover(dmsg::colmap_merge_models_help);
    ui::Checkbox(dmsg::colmap_final_ba, &_colmap_job.final_bundle_adjust);
    ui::help_on_hover(dmsg::colmap_final_ba_help);
    end_card();

    begin_card("##dscard_color", dmsg::section_color_space, locked);
    draw_color_space_options(/*with_point_color=*/false);
    end_card();

    // Settings of the application, not of the run, so never locked.
    begin_card("##dscard_fallbacks", dmsg::section_tool_locations, false);
    draw_tool_locations();
    end_card();

    begin_card("##dscard_additional", dmsg::section_additional, locked);
    draw_dataset_finish_command();
    end_card();
}

void GuiApp::draw_tool_locations() {
    bool ch = false;
    // A folder is resolved once the field is left, not under the cursor.
    auto resolve = [](std::string& exe, const char* name) {
        if (!ImGui::IsItemDeactivatedAfterEdit()) return false;
        const std::string found = tool_in_folder(exe, name);
        if (found == exe) return false;
        exe = found;
        return true;
    };
    if (effective_engine() == Engine::Colmap) {
        ImGui::SetNextItemWidth(px(kPathFieldW));
        ch |= ui::InputText(dmsg::colmap_executable, &_colmap_exe);
        ch |= resolve(_colmap_exe, "colmap");
    }
    ImGui::SetNextItemWidth(px(kPathFieldW));
    bool ffmpeg_changed = ui::InputText(dmsg::ffmpeg_executable, &_ffmpeg_exe);
    ffmpeg_changed |= resolve(_ffmpeg_exe, "ffmpeg");
    ch |= ffmpeg_changed;
    ui::help_on_hover(backends().builtin_video
                          ? dmsg::ffmpeg_executable_help_fallback
                          : dmsg::ffmpeg_executable_help_always);
    if (ffmpeg_changed) mark_source_metadata_dirty();
    if (ch) save_settings();
}

}  // namespace gui
