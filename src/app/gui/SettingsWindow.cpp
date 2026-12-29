// The Settings window: what was the View, language and GPU menus, and how
// the interface looks, in sections down its left side.

#include "app/gui/GuiApp.h"

#include "app/CpuThreads.h"
#include "app/Version.h"
#include "app/gui/Artwork.h"
#include "app/gui/DesktopEntry.h"
#include "app/gui/GuiAppShared.h"
#include "app/gui/Ui.h"
#include "core/HardwareThreads.h"
#include "i18n/Locale.h"
#include "i18n/catalog/Brand.h"
#include "i18n/catalog/Dataset.h"
#include "i18n/catalog/Gui.h"

#include "imgui.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>

namespace i18n = spirula::i18n;
namespace msg = spirula::i18n::msg::gui;
namespace dmsg = spirula::i18n::msg::dataset;

namespace gui {

namespace {

enum Section { General, Look, Art, Panels, Keys, About, kSections };

// One entry down the side: an icon and a name, filled when chosen.
bool nav_item(const i18n::Msg& name, Icon icon, bool active, float w) {
    const float h = std::round(ImGui::GetFrameHeight() * 1.35f);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const bool hit = ui::InvisibleButtonRaw(name.id, ImVec2(w, h));
    const bool hot = ImGui::IsItemHovered();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (active || hot)
        dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h),
                          ImGui::GetColorU32(active ? kRaisedBg : kFieldBg), corner_px(8.0f));
    const float is = std::round(ImGui::GetFontSize() * 1.1f);
    draw_icon(dl, icon, ImVec2(p.x + px(10.0f), p.y + 0.5f * (h - is)), is,
              ImGui::GetColorU32(active ? kAccentText : kTextSecondary));
    if (active) ui::PushBold();
    dl->AddText(ImVec2(p.x + px(10.0f) + is + px(10.0f), p.y + 0.5f * (h - ImGui::GetFontSize())),
                ImGui::GetColorU32(active || hot ? kText : kTextSecondary), name.get());
    if (active) ImGui::PopFont();
    return hit;
}

// A small picture of a theme: its frame, a rail, a screen and a card on it,
// and the accent, outlined in the accent when it is the one in use.
bool theme_tile(const i18n::Msg& name, Appearance::Theme t, bool chosen) {
    ImVec4 c[4];
    theme_preview(t, c);
    const float w = px(150.0f), h = px(94.0f);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::BeginGroup();
    const bool hit = ui::InvisibleButtonRaw(name.id, ImVec2(w, h));
    const bool hot = ImGui::IsItemHovered();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float r = corner_px(10.0f);
    const ImVec2 q(p.x + w, p.y + h);
    dl->AddRectFilled(p, q, ImGui::GetColorU32(c[0]), r);
    const float rail = px(22.0f);
    dl->AddRectFilled(ImVec2(p.x + rail, p.y + px(8.0f)), ImVec2(q.x - px(8.0f), q.y - px(8.0f)),
                      ImGui::GetColorU32(c[1]), corner_px(6.0f));
    for (int i = 0; i < 4; i++)
        dl->AddRectFilled(ImVec2(p.x + px(7.0f), p.y + px(12.0f) + i * px(14.0f)),
                          ImVec2(p.x + px(15.0f), p.y + px(20.0f) + i * px(14.0f)),
                          ImGui::GetColorU32(i == 0 ? kAccent : c[3]), corner_px(2.0f));
    const ImVec2 card0(p.x + rail + px(8.0f), p.y + px(16.0f));
    const ImVec2 card1(p.x + rail + px(70.0f), q.y - px(16.0f));
    dl->AddRectFilled(card0, card1, ImGui::GetColorU32(c[2]), corner_px(5.0f));
    for (int i = 0; i < 3; i++)
        dl->AddRectFilled(ImVec2(card0.x + px(6.0f), card0.y + px(8.0f) + i * px(14.0f)),
                          ImVec2(card1.x - px(6.0f), card0.y + px(15.0f) + i * px(14.0f)),
                          ImGui::GetColorU32(c[3]), corner_px(3.0f));
    dl->AddRectFilled(ImVec2(card1.x + px(8.0f), card0.y), ImVec2(q.x - px(16.0f), card0.y + px(12.0f)),
                      ImGui::GetColorU32(kAccent), corner_px(6.0f));
    dl->AddRect(p, q, ImGui::GetColorU32(chosen ? kAccentText : hot ? kTextHint : kLineStrong), r, 0,
                chosen ? px(2.0f) : 1.0f);
    const float tw = ImGui::CalcTextSize(name.get()).x;
    ImGui::SetCursorScreenPos(ImVec2(p.x + 0.5f * (w - tw), q.y + px(kSpaceXs)));
    if (chosen) ui::PushBold();
    ui::TextRaw(name.get());
    if (chosen) ImGui::PopFont();
    ImGui::EndGroup();
    return hit;
}

// One design in the Icon & Banner picker, its name on hover, ringed when chosen.
bool artwork_tile(int i, unsigned tex, ImVec2 size, float round, bool chosen) {
    const ImVec2 p = ImGui::GetCursorScreenPos(), q(p.x + size.x, p.y + size.y);
    ImGui::PushID(i);
    const bool hit = ui::InvisibleButtonRaw("##art", size);
    ImGui::PopID();
    const bool hot = ImGui::IsItemHovered();
    if (hot) ui::SetTooltipRaw(artwork_name(i));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (tex)
        dl->AddImageRounded((ImTextureID)(intptr_t)tex, p, q, ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE, round);
    if (chosen || hot) {
        const float o = px(3.0f);
        dl->AddRect(ImVec2(p.x - o, p.y - o), ImVec2(q.x + o, q.y + o),
                    ImGui::GetColorU32(chosen ? kAccentText : kTextHint), round + o, 0,
                    chosen ? px(2.0f) : px(1.0f));
    }
    return hit;
}

// Tiles of `size` in rows across the width there is, inset for their rings;
// returns the one clicked, or -1.
template <class Tex>
int artwork_grid(const char* id, ImVec2 size, float round, int chosen, Tex tex) {
    const float gap = px(kSpaceM), ring = px(3.0f);
    const int per_row =
        std::max(1, (int)((ImGui::GetContentRegionAvail().x - 2.0f * ring + gap) / (size.x + gap)));
    int picked = -1;
    ImGui::PushID(id);
    ImGui::Indent(ring);
    for (int i = 0; i < artwork_count(); i++) {
        if (i % per_row) ImGui::SameLine(0.0f, gap);
        else if (i) ImGui::Dummy(ImVec2(0.0f, px(kSpaceXs)));
        if (artwork_tile(i, tex(i), size, round, i == chosen)) picked = i;
    }
    ImGui::Unindent(ring);
    ImGui::PopID();
    return picked;
}

const i18n::Msg* const kAccentNames[kAccentCount] = {
    &msg::accent_violet, &msg::accent_blue, &msg::accent_teal,
    &msg::accent_green,  &msg::accent_amber, &msg::accent_rose,
};

const i18n::Msg* const kFillNames[kFillCount] = {
    &msg::fill_accent, &msg::fill_spectrum, &msg::fill_ocean, &msg::fill_sunset, &msg::fill_forest,
};

}  // namespace

void GuiApp::draw_cpu_threads() {
    const unsigned all = std::max(1u, spirula::logical_processors());
    const unsigned cur = spirula::cpu_thread_limit();
    const bool every = cur == 0 || cur >= all;
    const std::string all_label = i18n::format(msg::cpu_threads_all, {all});
    const std::string shown = every ? all_label : std::to_string(cur);
    auto pick = [&](unsigned n) {
        _cpu_threads = n;
        app::use_cpu_threads(n);
        save_settings();
    };
    ImGui::SetNextItemWidth(px(kFieldW));
    if (ui::BeginCombo(msg::cpu_threads, shown.c_str())) {
        if (ui::SelectableRaw(all_label, every)) pick(0);
        for (unsigned n = all - 1; n >= 1; n--)
            if (ui::SelectableRaw(std::to_string(n), !every && n == cur)) pick(n);
        ImGui::EndCombo();
    }
    ui::help_on_hover(msg::cpu_threads_help);
}

void GuiApp::draw_settings_window() {
    if (std::exchange(_open_settings, false)) ui::OpenPopup(dmsg::section_settings);
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowSize(ImVec2(std::min(px(800.0f), vp->WorkSize.x * 0.92f),
                                    std::min(px(560.0f), vp->WorkSize.y * 0.86f)),
                             ImGuiCond_Always);
    ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    bool open = true;
    _settings_shown = ui::BeginPopupModal(dmsg::section_settings, &open,
                                          ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoResize |
                                              ImGuiWindowFlags_NoMove);
    if (!_settings_shown) return;

    // The sections.
    const struct {
        const i18n::Msg* name;
        Icon icon;
    } sections[kSections] = {
        {&msg::settings_general, Icon::Settings}, {&msg::settings_appearance, Icon::Sparkle},
        {&msg::settings_artwork, Icon::Image},    {&msg::settings_panels, Icon::Layers},
        {&msg::shortcuts_title, Icon::Grid},      {&msg::menu_about, Icon::Info},
    };
    const float nav_w = px(200.0f);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, kCardBg);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, px(2.0f)));
    ImGui::BeginChild("##setnav", ImVec2(nav_w, 0.0f),
                      ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoScrollbar);
    for (int i = 0; i < kSections; i++)
        if (nav_item(*sections[i].name, sections[i].icon, _settings_section == i,
                     ImGui::GetContentRegionAvail().x))
            _settings_section = i;
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    ImGui::SameLine(0.0f, px(kSpaceL));

    ImGui::BeginChild("##setbody", ImVec2(0.0f, 0.0f));
    ImGui::PushFont(ui::BoldFont(), ImGui::GetStyle().FontSizeBase * 1.25f);
    ui::TextRaw(sections[_settings_section].name->get());
    ImGui::PopFont();
    ImGui::Dummy(ImVec2(0.0f, px(kSpaceS)));
    Appearance& a = appearance();
    auto changed_look = [&] {
        apply_appearance();
        save_settings();
    };

    switch (_settings_section) {
        case General: {
            // The icon first, for a reader who cannot read the current language.
            const i18n::Lang cur = i18n::current();
            form_label((std::string(SS_LANG_MENU_ICON "  ") + msg::menu_language.get()).c_str());
            if (ui::BeginComboRaw("##language", i18n::native_name(cur))) {
                for (unsigned i = 0; i < i18n::kLangCount; i++) {
                    const i18n::Lang l = i18n::Lang(i);
                    if (ui::SelectableRaw(i18n::native_name(l), l == cur) && l != cur) {
                        i18n::set_current(l);
                        save_settings();
                    }
                }
                ImGui::EndCombo();
            }
            draw_font_offer(0.0f);
#if defined(SS_BUILD_SAM) || defined(SS_TOOL_SFM) || defined(SS_BACKEND_VULKAN)
            draw_device_picker();
#endif
            draw_cpu_threads();
            ImGui::Spacing();
            bool native = _dialog.native_enabled();
            ImGui::BeginDisabled(!_dialog.native_available());
            if (ui::Checkbox(msg::menu_native_dialogs, &native)) {
                _dialog.use_native(native);
                _layout_dirty = true;
            }
            ImGui::EndDisabled();
            ui::help_on_hover_disabled(msg::native_dialogs_help);
            break;
        }
        case Look: {
            form_label(msg::theme_label.get());
            ImGui::NewLine();
            {
                const struct {
                    const i18n::Msg* name;
                    Appearance::Theme theme;
                } themes[] = {{&msg::theme_abyss, Appearance::Theme::Abyss},
                              {&msg::theme_graphite, Appearance::Theme::Graphite},
                              {&msg::theme_pearl, Appearance::Theme::Pearl}};
                for (const auto& t : themes) {
                    if (t.theme != Appearance::Theme::Abyss) ImGui::SameLine(0.0f, px(kSpaceM));
                    if (theme_tile(*t.name, t.theme, a.theme == t.theme)) {
                        a.theme = t.theme;
                        changed_look();
                    }
                }
            }
            ImGui::Dummy(ImVec2(0.0f, px(kSpaceM)));

            // The accents, as swatches: a ring round the one in use.
            form_label(msg::accent_label.get());
            {
                const float d = ImGui::GetFrameHeight();
                ImDrawList* dl = ImGui::GetWindowDrawList();
                for (int i = 0; i < kAccentCount; i++) {
                    if (i) ImGui::SameLine(0.0f, px(kSpaceS));
                    const ImVec2 p = ImGui::GetCursorScreenPos();
                    ImGui::PushID(i);
                    if (ui::InvisibleButtonRaw(kAccentNames[i]->id, ImVec2(d, d))) {
                        a.accent = i;
                        changed_look();
                    }
                    const bool hot = ImGui::IsItemHovered();
                    if (hot) ui::SetTooltipWrapped(*kAccentNames[i]);
                    ImGui::PopID();
                    const ImVec2 c(p.x + 0.5f * d, p.y + 0.5f * d);
                    dl->AddCircleFilled(c, 0.5f * d - px(4.0f), ImGui::GetColorU32(kAccents[i]));
                    if (a.accent == i || hot)
                        dl->AddCircle(c, 0.5f * d - px(1.0f),
                                      ImGui::GetColorU32(a.accent == i ? kText : kTextHint), 0, px(1.5f));
                }
            }
            ImGui::Dummy(ImVec2(0.0f, px(kSpaceXs)));

            // The progress fills, each as a short bar of itself.
            form_label(msg::progress_label.get());
            {
                const float h = ImGui::GetFrameHeight(), w = std::round(h * 1.9f);
                ImDrawList* dl = ImGui::GetWindowDrawList();
                for (int i = 0; i < kFillCount; i++) {
                    if (i) ImGui::SameLine(0.0f, px(kSpaceS));
                    const ImVec2 p = ImGui::GetCursorScreenPos();
                    ImGui::PushID(i);
                    if (ui::InvisibleButtonRaw(kFillNames[i]->id, ImVec2(w, h))) {
                        a.fill = i;
                        changed_look();
                    }
                    const bool hot = ImGui::IsItemHovered();
                    if (hot) ui::SetTooltipWrapped(*kFillNames[i]);
                    ImGui::PopID();
                    ImVec4 stops[4];
                    fill_stops(i, stops);
                    const float in = px(5.0f), r = corner_r(0.5f * (h - 2.0f * in));
                    const ImVec2 lo(p.x + in, p.y + in), hi(p.x + w - in, p.y + h - in);
                    ui::detail::spectrum_fill(dl, lo, hi, lo.x, hi.x, r, stops);
                    if (a.fill == i || hot)
                        dl->AddRect(ImVec2(p.x + px(1.0f), p.y + px(1.0f)),
                                    ImVec2(p.x + w - px(1.0f), p.y + h - px(1.0f)),
                                    ImGui::GetColorU32(a.fill == i ? kText : kTextHint),
                                    corner_r(0.5f * h - px(1.0f)), 0, px(1.5f));
                }
            }
            ImGui::Dummy(ImVec2(0.0f, px(kSpaceXs)));

            form_label(msg::density_label.get());
            int density = a.compact ? 0 : 1;
            if (ui::Segmented("##density", &density, {&msg::density_compact, &msg::density_comfortable})) {
                a.compact = density == 0;
                changed_look();
            }

            // Interface size: automatic, or a fixed share of the DPI scale.
            const float cur = _scale.user();
            char preview[64];
            if (cur <= 0.0f) std::snprintf(preview, sizeof preview, "%s", msg::ui_size_auto.get());
            else std::snprintf(preview, sizeof preview, "%d%%", (int)(cur * 100.0f + 0.5f));
            form_label(msg::menu_ui_size.get());
            if (ui::BeginComboRaw("##ui_size", preview)) {
                if (ui::Selectable(msg::ui_size_auto, cur <= 0.0f)) {
                    _scale.set_user(0.0f);
                    _layout_dirty = true;
                }
                for (float f : {0.75f, 0.9f, 1.0f, 1.15f, 1.35f, 1.6f, 2.0f}) {
                    char label[16];
                    std::snprintf(label, sizeof label, "%d%%", (int)(f * 100.0f + 0.5f));
                    if (ui::SelectableRaw(label, std::fabs(cur - f) < 1e-3f)) {
                        _scale.set_user(f);
                        _layout_dirty = true;
                    }
                }
                ImGui::EndCombo();
            }

            constexpr float kCorners[3] = {1.0f, 0.5f, 0.0f};
            int corners = 0;
            for (int i = 0; i < 3; i++)
                if (std::fabs(a.corners - kCorners[i]) < 0.01f) corners = i;
            form_label(msg::corners_label.get());
            if (ui::Segmented("##corners", &corners,
                              {&msg::corners_round, &msg::corners_slight, &msg::corners_square})) {
                a.corners = kCorners[corners];
                changed_look();
            }

            constexpr float kTextSizes[3] = {0.9f, 1.0f, 1.12f};
            int ts = 1;
            for (int i = 0; i < 3; i++)
                if (std::fabs(a.text - kTextSizes[i]) < 0.01f) ts = i;
            form_label(msg::text_size_label.get());
            if (ui::Segmented("##textsize", &ts, {&msg::text_small, &msg::text_default, &msg::text_large})) {
                a.text = kTextSizes[ts];
                changed_look();
            }
            break;
        }
        case Art: {
            ImGui::PushTextWrapPos(0.0f);
            ui::TextDisabled(msg::artwork_help);
            ImGui::PopTextWrapPos();
            ImGui::Dummy(ImVec2(0.0f, px(kSpaceXs)));
            form_label(msg::artwork_icon.get());
            ImGui::NewLine();
            const float is = px(56.0f);
            const int icon = artwork_grid("##icons", ImVec2(is, is), is * 0.22f, a.icon, artwork_icon_texture);
            if (icon >= 0 && icon != a.icon) {
                a.icon = icon;
                set_window_icon(nullptr, icon);
                register_desktop_entry(icon);
                save_settings();
            }
            ImGui::Dummy(ImVec2(0.0f, px(kSpaceM)));
            form_label(msg::artwork_banner.get());
            ImGui::NewLine();
            const float gap = px(kSpaceM);
            const float bw = std::floor((ImGui::GetContentRegionAvail().x - px(6.0f) - 2.0f * gap) / 3.0f);
            const int banner = artwork_grid("##banners", ImVec2(bw, std::round(bw * 0.3f)), corner_px(6.0f),
                                            a.banner, artwork_banner_thumb);
            if (banner >= 0 && banner != a.banner) {
                a.banner = banner;
                save_settings();
            }
            break;
        }
        case Panels:
            if (ui::Checkbox(msg::menu_show_log, &_show_log)) _layout_dirty = true;
            if (ui::Checkbox(msg::menu_show_settings, &_show_settings)) _layout_dirty = true;
            ImGui::Spacing();
            if (ui::IconTextButton(msg::menu_reset_layout, Icon::Reset)) reset_panel_sizes();
            break;
        case Keys:
            draw_shortcut_table();
            break;
        case About: {
            if (const unsigned tex = app_icon_texture()) {
                const float s = px(64.0f);
                const ImVec2 p = ImGui::GetCursorScreenPos();
                ImGui::Dummy(ImVec2(s, s));
                ImGui::GetWindowDrawList()->AddImageRounded((ImTextureID)(intptr_t)tex, p,
                                                            ImVec2(p.x + s, p.y + s), ImVec2(0, 0),
                                                            ImVec2(1, 1), IM_COL32_WHITE, s * 0.22f);
                ImGui::SameLine(0.0f, px(kSpaceL));
            }
            ImGui::BeginGroup();
            ImGui::PushFont(ui::BoldFont(), ImGui::GetStyle().FontSizeBase * 1.4f);
            ui::Text(i18n::msg::brand::product);
            ImGui::PopFont();
            ui::TextDisabled(msg::about_version, {spirula::kVersion});
            ImGui::EndGroup();
            ImGui::Spacing();
            ImGui::PushTextWrapPos(0.0f);
            ui::Text(i18n::msg::brand::about_line);
            ImGui::PopTextWrapPos();
            ui::TextDisabledRaw("github.com/harry7557558/spirulae-splat");
            break;
        }
        default:
            break;
    }
    ImGui::EndChild();

    // ImGui closes an open dropdown on Escape before this runs; that press
    // is the dropdown's, not also the window's.
    static bool dropdown_was_open = false;
    if (!open || (ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !dropdown_was_open &&
                  ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)))
        ImGui::CloseCurrentPopup();
    dropdown_was_open = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId);
    ImGui::EndPopup();
}

}  // namespace gui
