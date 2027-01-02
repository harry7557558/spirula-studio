// Layout.cpp -- see Layout.h.

#include "app/gui/Layout.h"

#include "app/gui/Ui.h"

#include "imgui_internal.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <unordered_map>
#include <utility>

namespace gui {

namespace {

// The window the sizes in this GUI were chosen against. Below it the auto
// scale shrinks so the viewport keeps its share of a small screen; above it
// it grows, up to the point where growing stops buying legibility.
constexpr float kRefW = 1600.0f;
constexpr float kRefH = 950.0f;
constexpr float kAutoMin = 0.80f;
constexpr float kAutoMax = 1.25f;
// Comfortable's text: a touch larger than the 16 px the fonts are built at.
constexpr float kTextScale = 1.06f;

ImVec4 mix(ImVec4 a, ImVec4 b, float t) {
    return ImVec4(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, 1.0f);
}

}  // namespace

void apply_style(float scale) {
    ImGuiStyle& style = ImGui::GetStyle();
    style = ImGuiStyle();
    const bool light = light_theme();
    if (light) ImGui::StyleColorsLight(&style);
    else ImGui::StyleColorsDark(&style);
    // Compact keeps the sizes of the interface before this one.
    const bool compact = appearance().compact;
    style.WindowPadding = compact ? ImVec2(kSpaceS, kSpaceS) : ImVec2(kSpaceL, kSpaceM);
    style.FramePadding = compact ? ImVec2(6, 4) : ImVec2(kSpaceM, 7);
    style.ItemSpacing = compact ? ImVec2(kSpaceS, 6) : ImVec2(10, 10);
    style.ItemInnerSpacing = compact ? ImVec2(kSpaceXs, kSpaceXs) : ImVec2(kSpaceS, 7);
    style.CellPadding = compact ? ImVec2(kSpaceXs, 2) : ImVec2(kSpaceS, kSpaceXs);
    style.IndentSpacing = kSpaceXl - kSpaceXs;
    style.ScrollbarSize = kSpaceM;
    style.GrabMinSize = kSpaceM;
    const float corners = appearance().corners;
    style.WindowRounding = kSpaceM * corners;
    style.ChildRounding = kSpaceM * corners;
    style.PopupRounding = 10.0f * corners;
    style.FrameRounding = 7.0f * corners;
    style.GrabRounding = 7.0f * corners;
    style.TabRounding = 7.0f * corners;
    style.ScrollbarRounding = 7.0f * corners;
    style.WindowBorderSize = 1.0f;
    style.ChildBorderSize = 1.0f;
    style.PopupBorderSize = 1.0f;
    style.FrameBorderSize = 0.0f;
    style.TabBarOverlineSize = 2.0f;
    style.SeparatorTextBorderSize = 1.0f;
    style.SeparatorTextAlign = ImVec2(0.0f, 0.5f);
    style.SeparatorTextPadding = ImVec2(0.0f, 6.0f);
    style.DisabledAlpha = 0.45f;
    style.WindowMenuButtonPosition = ImGuiDir_None;

    ImVec4* c = style.Colors;
    const ImVec4 clear(0, 0, 0, 0);
    c[ImGuiCol_Text]                  = kText;
    c[ImGuiCol_TextDisabled]          = kTextHint;
    c[ImGuiCol_WindowBg]              = kCardBg;    // tool windows float a step above the screen
    c[ImGuiCol_ChildBg]               = clear;
    c[ImGuiCol_PopupBg]               = kPopupBg;
    c[ImGuiCol_Border]                = kLineStrong;
    c[ImGuiCol_BorderShadow]          = clear;
    c[ImGuiCol_FrameBg]               = kFieldBg;
    c[ImGuiCol_FrameBgHovered]        = kRaisedBg;
    c[ImGuiCol_FrameBgActive]         = kLineStrong;
    c[ImGuiCol_TitleBg]               = kCardBg;
    c[ImGuiCol_TitleBgActive]         = kFieldBg;
    c[ImGuiCol_TitleBgCollapsed]      = kFrameBg;
    c[ImGuiCol_MenuBarBg]             = kFrameBg;
    c[ImGuiCol_ScrollbarBg]           = clear;
    c[ImGuiCol_ScrollbarGrab]         = kLineStrong;
    c[ImGuiCol_ScrollbarGrabHovered]  = kRaisedActive;
    c[ImGuiCol_ScrollbarGrabActive]   = kTextHint;
    c[ImGuiCol_CheckMark]             = ImVec4(1.0f, 1.0f, 1.0f, 1.0f);
    c[ImGuiCol_CheckboxSelectedBg]    = kAccent;
    c[ImGuiCol_UnsavedMarker]         = kWarn;
    c[ImGuiCol_DragDropTargetBg]      = fade(kAccent, 0.18f);
    c[ImGuiCol_SliderGrab]            = kAccentText;
    c[ImGuiCol_SliderGrabActive]      = kText;
    // A step beyond a field, so a button reads as something to press.
    c[ImGuiCol_Button]                = kRaisedHovered;
    c[ImGuiCol_ButtonHovered]         = kRaisedActive;
    c[ImGuiCol_ButtonActive]          = mix(kRaisedActive, kTextHint, 0.25f);
    c[ImGuiCol_Header]                = kFieldBg;
    c[ImGuiCol_HeaderHovered]         = kRaisedBg;
    c[ImGuiCol_HeaderActive]          = kLineStrong;
    c[ImGuiCol_Separator]             = kLine;
    c[ImGuiCol_SeparatorHovered]      = kAccentHovered;
    c[ImGuiCol_SeparatorActive]       = kAccentText;
    c[ImGuiCol_ResizeGrip]            = fade(kAccent, 0.20f);
    c[ImGuiCol_ResizeGripHovered]     = fade(kAccent, 0.60f);
    c[ImGuiCol_ResizeGripActive]      = kAccentHovered;
    c[ImGuiCol_InputTextCursor]       = kText;
    c[ImGuiCol_Tab]                   = clear;
    c[ImGuiCol_TabHovered]            = kRaisedBg;
    c[ImGuiCol_TabSelected]           = kCardBg;
    c[ImGuiCol_TabSelectedOverline]   = kAccentText;
    c[ImGuiCol_TabDimmed]             = clear;
    c[ImGuiCol_TabDimmedSelected]     = kCardBg;
    c[ImGuiCol_TabDimmedSelectedOverline] = kLineStrong;
    c[ImGuiCol_PlotLines]             = kSpectrum[1];
    c[ImGuiCol_PlotLinesHovered]      = kAccentText;
    c[ImGuiCol_PlotHistogram]         = kAccent;   // also the ProgressBar fill
    c[ImGuiCol_PlotHistogramHovered]  = kAccentHovered;
    c[ImGuiCol_TableHeaderBg]         = kCardBg;
    c[ImGuiCol_TableBorderStrong]     = kLineStrong;
    c[ImGuiCol_TableBorderLight]      = kLine;
    c[ImGuiCol_TableRowBg]            = clear;
    c[ImGuiCol_TableRowBgAlt]         = light ? ImVec4(0, 0, 0, 0.03f) : ImVec4(1, 1, 1, 0.022f);
    c[ImGuiCol_TextLink]              = kAccentText;
    c[ImGuiCol_TextSelectedBg]        = fade(kAccent, 0.45f);
    c[ImGuiCol_TreeLines]             = kLine;
    c[ImGuiCol_DragDropTarget]        = kAccentText;
    c[ImGuiCol_NavCursor]             = kAccentText;
    c[ImGuiCol_NavWindowingHighlight] = fade(kText, 0.7f);
    c[ImGuiCol_NavWindowingDimBg]     = ImVec4(0.0f, 0.0f, 0.0f, light ? 0.25f : 0.45f);
    c[ImGuiCol_ModalWindowDimBg]      = ImVec4(0.0f, 0.0f, 0.0f, light ? 0.30f : 0.55f);
    style.ScaleAllSizes(scale);
    style.FontScaleMain = scale * appearance().text * (compact ? 1.0f : kTextScale);
    detail::layout_scale() = scale;
}

Appearance& appearance() {
    static Appearance a;
    return a;
}

const ImVec4 kAccents[kAccentCount] = {
    {0.416f, 0.353f, 0.910f, 1.0f},   // violet
    {0.231f, 0.494f, 0.937f, 1.0f},   // blue
    {0.051f, 0.580f, 0.565f, 1.0f},   // teal
    {0.204f, 0.612f, 0.365f, 1.0f},   // green
    {0.835f, 0.522f, 0.094f, 1.0f},   // amber
    {0.851f, 0.263f, 0.435f, 1.0f},   // rose
};

void fill_stops(int fill, ImVec4 out[4]) {
    static const ImVec4 fixed[kFillCount][4] = {
        {},                                                         // the accent's
        {{0.545f, 0.361f, 0.965f, 1}, {0.231f, 0.616f, 1.000f, 1},
         {0.133f, 0.827f, 0.773f, 1}, {0.420f, 0.910f, 0.627f, 1}},   // spectrum
        {{0.165f, 0.333f, 0.890f, 1}, {0.169f, 0.514f, 0.973f, 1},
         {0.122f, 0.698f, 0.910f, 1}, {0.200f, 0.839f, 0.851f, 1}},   // ocean
        {{0.855f, 0.243f, 0.471f, 1}, {0.937f, 0.384f, 0.337f, 1},
         {0.965f, 0.553f, 0.204f, 1}, {0.976f, 0.761f, 0.247f, 1}},   // sunset
        {{0.090f, 0.522f, 0.494f, 1}, {0.149f, 0.651f, 0.455f, 1},
         {0.380f, 0.776f, 0.341f, 1}, {0.663f, 0.855f, 0.271f, 1}},   // forest
    };
    fill = std::clamp(fill, 0, kFillCount - 1);
    if (fill == 0) {
        const ImVec4 c = kAccents[std::clamp(appearance().accent, 0, kAccentCount - 1)];
        out[0] = mix(c, ImVec4(0, 0, 0, 1), 0.12f);
        out[1] = c;
        out[2] = mix(c, ImVec4(1, 1, 1, 1), 0.22f);
        out[3] = mix(c, ImVec4(1, 1, 1, 1), 0.42f);
        return;
    }
    for (int i = 0; i < 4; i++) out[i] = fixed[fill][i];
}

namespace {

bool g_style_dirty = false;


struct Surfaces {
    ImVec4 frame, panel, card, popup, field, raised, raised_hov, raised_act, line, line_strong,
        text, text2, hint;
};
// Abyss: blue-black, the colour of the deep water the shell comes from.
// Graphite: the same steps in neutral grey. Pearl: the shell's own white,
// its steps going darker.
const Surfaces abyss = {
    {0.035f, 0.043f, 0.067f, 1}, {0.059f, 0.071f, 0.102f, 1}, {0.082f, 0.098f, 0.141f, 1},
    {0.118f, 0.137f, 0.192f, 1}, {0.137f, 0.161f, 0.227f, 1}, {0.169f, 0.196f, 0.271f, 1},
    {0.212f, 0.243f, 0.333f, 1}, {0.255f, 0.290f, 0.392f, 1}, {0.129f, 0.157f, 0.224f, 1},
    {0.188f, 0.224f, 0.314f, 1}, {0.933f, 0.941f, 0.965f, 1}, {0.667f, 0.694f, 0.769f, 1},
    {0.514f, 0.545f, 0.643f, 1}};
const Surfaces graphite = {
    {0.067f, 0.067f, 0.071f, 1}, {0.094f, 0.094f, 0.102f, 1}, {0.122f, 0.122f, 0.129f, 1},
    {0.157f, 0.157f, 0.165f, 1}, {0.176f, 0.176f, 0.188f, 1}, {0.212f, 0.212f, 0.227f, 1},
    {0.259f, 0.259f, 0.275f, 1}, {0.302f, 0.302f, 0.322f, 1}, {0.165f, 0.165f, 0.176f, 1},
    {0.235f, 0.235f, 0.251f, 1}, {0.937f, 0.937f, 0.941f, 1}, {0.690f, 0.690f, 0.706f, 1},
    {0.537f, 0.537f, 0.561f, 1}};
const Surfaces pearl = {
    {0.894f, 0.906f, 0.933f, 1}, {0.949f, 0.957f, 0.973f, 1}, {1.000f, 1.000f, 1.000f, 1},
    {0.992f, 0.992f, 0.996f, 1}, {0.906f, 0.918f, 0.941f, 1}, {0.875f, 0.890f, 0.918f, 1},
    {0.851f, 0.871f, 0.906f, 1}, {0.796f, 0.820f, 0.863f, 1}, {0.867f, 0.882f, 0.910f, 1},
    {0.773f, 0.800f, 0.847f, 1}, {0.086f, 0.102f, 0.137f, 1}, {0.278f, 0.306f, 0.369f, 1},
    {0.431f, 0.463f, 0.533f, 1}};
const Surfaces& surfaces(Appearance::Theme t) {
    switch (t) {
        case Appearance::Theme::Graphite: return graphite;
        case Appearance::Theme::Pearl:    return pearl;
        case Appearance::Theme::Abyss:    break;
    }
    return abyss;
}

}  // namespace

void apply_appearance() {
    const Appearance& a = appearance();
    const Surfaces& t = surfaces(a.theme);
    kFrameBg = t.frame;
    kPanelBg = t.panel;
    kCardBg = t.card;
    kPopupBg = t.popup;
    kFieldBg = t.field;
    kRaisedBg = t.raised;
    kRaisedHovered = t.raised_hov;
    kRaisedActive = t.raised_act;
    kLine = t.line;
    kLineStrong = t.line_strong;
    kText = t.text;
    kTextSecondary = t.text2;
    kTextHint = t.hint;

    const ImVec4 c = kAccents[std::clamp(a.accent, 0, kAccentCount - 1)];
    const ImVec4 white(1, 1, 1, 1), black(0, 0, 0, 1);
    const bool light = a.theme == Appearance::Theme::Pearl;
    kAccent = c;
    kAccentHovered = mix(c, white, 0.12f);
    kAccentActive = mix(c, black, 0.12f);
    kAccentText = light ? mix(c, black, 0.22f) : mix(c, white, 0.45f);
    kAccentSoft = kAccentHovered;
    kAccentSoft.w = light ? 0.14f : 0.16f;
    fill_stops(a.fill, kSpectrum);
    kOk = light ? ImVec4(0.086f, 0.541f, 0.302f, 1.0f) : ImVec4(0.239f, 0.839f, 0.549f, 1.0f);
    kWarn = light ? ImVec4(0.702f, 0.431f, 0.0f, 1.0f) : ImVec4(0.961f, 0.722f, 0.239f, 1.0f);
    kErr = light ? ImVec4(0.788f, 0.161f, 0.169f, 1.0f) : ImVec4(1.0f, 0.439f, 0.439f, 1.0f);
    g_style_dirty = true;
}

void UiScale::invalidate() { g_style_dirty = true; }

ImVec4 ink(ImVec4 c) {
    if (!light_theme()) return c;
    const float w = c.w;
    c = mix(c, ImVec4(0, 0, 0, 1), 0.38f);
    c.w = w;
    return c;
}

void theme_preview(Appearance::Theme t, ImVec4 out[4]) {
    const Surfaces& s = surfaces(t);
    out[0] = s.frame;
    out[1] = s.panel;
    out[2] = s.card;
    out[3] = s.field;
}

void UiScale::update(ImVec2 display_size) {
    float f = _user;
    if (f <= 0.0f) {
        const float w = display_size.x / _dpi, h = display_size.y / _dpi;
        f = std::min(w / kRefW, h / kRefH);
        f = std::clamp(f, kAutoMin, kAutoMax);
        // Snapped, so that dragging a window edge steps the interface size a
        // few times rather than reflowing it on every pixel.
        f = std::round(f * 20.0f) / 20.0f;
    }
    const float s = _dpi * f;
    const bool dirty = std::exchange(g_style_dirty, false);
    if (std::fabs(s - _applied) < 1e-3f && !dirty) return;
    _applied = s;
    apply_style(s);
}

// NewFrame() has turned this frame's wheel into a scroll target for one
// window; the window's Begin() applies it, so it can still be shortened here.
void damp_wheel_scroll() {
    ImGuiContext& g = *GImGui;
    ImGuiWindow* w = g.WheelingWindow;
    if (!w || g.WheelingWindowScrolledFrame != g.FrameCount) return;
    // Vertical only: ImGui's horizontal step is already 2 lines.
    const float k = kWheelScrollLines / 5.0f;
    float& target = w->ScrollTarget[ImGuiAxis_Y];
    if (target != FLT_MAX) target = w->Scroll[ImGuiAxis_Y] + (target - w->Scroll[ImGuiAxis_Y]) * k;
}

bool window_overflows(const char* title) {
    const ImGuiWindow* w = ImGui::FindWindowByName(title);
    return w && w->ScrollMax.y > px(kSpaceXs);
}

// Into the window's own draw list, after its contents: the shadow lies wholly
// outside the window, so it covers what is beneath and nothing of its own.
static void draw_shadow(ImGuiWindow* w, float strength) {
    ImDrawList* dl = w->DrawList;
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    dl->PushClipRect(vp->Pos, ImVec2(vp->Pos.x + vp->Size.x, vp->Pos.y + vp->Size.y), false);
    const ImVec2 p = w->Pos, q(w->Pos.x + w->Size.x, w->Pos.y + w->Size.y);
    const float spread = px(18.0f), drop = px(5.0f);
    constexpr int kLayers = 9;
    const float step = spread / kLayers;
    for (int i = 0; i < kLayers; i++) {
        const float d = step * ((float)i + 0.5f);
        const float t = (float)i / kLayers;
        const float a = 0.10f * strength * (1.0f - t) * (1.0f - t);
        const float dy = drop * t;
        dl->AddRect(ImVec2(p.x - d, p.y - d + dy), ImVec2(q.x + d, q.y + d + dy),
                    ImGui::GetColorU32(ImVec4(0, 0, 0, a)), w->WindowRounding + d, 0,
                    step + 0.5f);
    }
    dl->PopClipRect();
}

void shadow_floating_windows() {
    ImGuiContext& g = *GImGui;
    for (ImGuiWindow* w : g.Windows) {
        if (!w->Active || w->Hidden || w->Collapsed) continue;
        const ImGuiWindowFlags f = w->Flags;
        if (f & ImGuiWindowFlags_Tooltip) draw_shadow(w, 0.6f);
        else if (f & ImGuiWindowFlags_Modal) draw_shadow(w, 1.6f);
        else if (f & ImGuiWindowFlags_Popup) draw_shadow(w, 1.0f);
        // A tool window; not the full-window host, not a see-through overlay.
        else if (!(f & (ImGuiWindowFlags_ChildWindow | ImGuiWindowFlags_NoBringToFrontOnFocus |
                        ImGuiWindowFlags_NoBackground)))
            draw_shadow(w, 1.4f);
    }
}

namespace {
// The last form label drawn: its window and frame, where its field starts.
struct LabelHit {
    ImGuiID window = 0;
    int frame = -1;
    ImVec2 field;
    bool hovered = false;
} g_label;
bool g_next_inline = false;
// Per window, the widest label in the column when last drawn and so far this frame.
struct LabelColumn {
    int frame = -1;
    float last = 0.0f, now = 0.0f;
};
std::unordered_map<ImGuiID, LabelColumn> g_columns;
}  // namespace

void next_label_inline() { g_next_inline = true; }

bool last_item_label_hovered(bool allow_disabled) {
    const ImGuiContext& g = *GImGui;
    const ImVec2 at = g.LastItemData.Rect.Min;
    if (!allow_disabled && (g.LastItemData.ItemFlags & ImGuiItemFlags_Disabled)) return false;
    return g_label.hovered && g_label.frame == g.FrameCount &&
           g.CurrentWindow && g_label.window == g.CurrentWindow->ID &&
           std::fabs(at.x - g_label.field.x) < 1.0f && std::fabs(at.y - g_label.field.y) < 1.0f;
}

bool form_label(const char* text, const ImVec4* colour) {
    ImGuiContext& g = *GImGui;
    ImGuiWindow* w = g.CurrentWindow;
    const ImGuiStyle& st = g.Style;
    const char* end = ImGui::FindRenderedTextEnd(text);
    const ImVec2 ts = ImGui::CalcTextSize(text, end);
    const ImU32 col = ImGui::GetColorU32(colour ? *colour : kTextSecondary);
    const float want = (g.NextItemData.HasFlags & ImGuiNextItemDataFlags_HasWidth)
                           ? g.NextItemData.Width
                           : w->DC.ItemWidth;
    // Inline, the width the caller asked for; in a form, every field ends at
    // the same right edge, up to a width past which a field only gets emptier.
    auto fit = [&](float room) {
        return std::max(1.0f, want > 0.0f ? std::min(want, room) : room + want);
    };
    auto fill = [&](float room) {
        return std::max(1.0f, want > 0.0f ? std::min(room, px(kFormFieldMaxW)) : room + want);
    };
    const ImVec2 p = ImGui::GetCursorScreenPos();
    float avail = ImGui::GetContentRegionAvail().x;
    ImDrawList* dl = w->DrawList;
    ImVec2 lo = p, hi(p.x + ts.x, p.y + ImGui::GetFrameHeight());
    // A window sized to its contents (a popup) is only as wide as last frame's,
    // so fitting the field to that would starve it: take its width and grow.
    const bool grows = want > 0.0f && !ImGui::GetCurrentTable() &&
                       ((w->Flags & ImGuiWindowFlags_AlwaysAutoResize) ||
                        (w->ChildFlags & ImGuiChildFlags_AutoResizeX));
    constexpr float kShare = 0.42f, kColumnMin = 96.0f, kColumnMax = 210.0f;

    if (std::exchange(g_next_inline, false) || w->DC.IsSameLine || ImGui::GetCurrentTable()) {
        dl->AddText(ImVec2(p.x, p.y + st.FramePadding.y), col, text, end);
        const float x = ts.x > 0.0f ? ts.x + st.ItemInnerSpacing.x : 0.0f;
        ImGui::SetCursorScreenPos(ImVec2(p.x + x, p.y));
        ImGui::SetNextItemWidth(fit(grows ? std::max(avail - x, want) : avail - x));
    } else {
        if (grows) {
            // The narrowest row whose column below leaves the field its width.
            const float f = std::min(want, px(kFormFieldMaxW));
            avail = std::max(avail, std::max(f + px(kColumnMin),
                                             std::min(f / (1.0f - kShare), f + px(kColumnMax))));
        }
        // As wide as the window's widest label needs: short labels sit by their
        // fields, and a long one stays on its line while the field keeps kWideShare.
        constexpr float kWideShare = 0.45f;
        LabelColumn& lc = g_columns[w->ID];
        if (lc.frame != g.FrameCount) {
            lc.last = lc.now;   // kept while hidden, so reopening does not shift
            lc.now = 0.0f;
            lc.frame = g.FrameCount;
        }
        const float base = std::clamp(avail * kShare, px(kColumnMin), px(kColumnMax));
        const float cap = std::max(base, avail * (1.0f - kWideShare));
        // One too long even for the cap wraps, and widens nobody's column.
        const float need = ts.x + st.ItemSpacing.x;
        if (need <= cap) lc.now = std::max(lc.now, need);
        float column = base;
        if (lc.last > 0.0f) column = std::min(cap, std::max(lc.last, need));
        else if (need > base && need <= cap) column = need;
        if (ts.x <= column - st.ItemInnerSpacing.x) {
            dl->AddText(ImVec2(p.x, p.y + st.FramePadding.y), col, text, end);
            ImGui::SetCursorScreenPos(ImVec2(p.x + column, p.y));
            ImGui::SetNextItemWidth(fill(avail - column));
        } else {
            ImFont* font = ImGui::GetFont();
            const float fs = ImGui::GetFontSize();
            const ImVec2 wrapped = font->CalcTextSizeA(fs, FLT_MAX, avail, text, end);
            dl->AddText(font, fs, p, col, text, end, avail);
            hi = ImVec2(p.x + wrapped.x, p.y + wrapped.y);
            ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + wrapped.y + px(kSpaceXs)));
            ImGui::SetNextItemWidth(fill(avail));
        }
    }
    const bool hovered = ImGui::IsMouseHoveringRect(lo, hi) && ImGui::IsWindowHovered();
    g_label = {w->ID, g.FrameCount, ImGui::GetCursorScreenPos(), hovered};
    return hovered;
}

// ---------------------------------------------------------------------------
// Splitters
// ---------------------------------------------------------------------------

namespace {

float grab_thickness() { return std::max(4.0f, px(6.0f)); }

void draw_grab(ImVec2 p, ImVec2 size, bool hot) {
    const ImU32 col = ImGui::GetColorU32(hot ? ImGuiCol_SeparatorActive
                                            : ImGuiCol_Separator);
    const float t = 1.0f + px(0.5f);
    ImVec2 a, b;
    if (size.x < size.y) {
        const float cx = p.x + size.x * 0.5f;
        a = ImVec2(cx - t, p.y);
        b = ImVec2(cx + t, p.y + size.y);
    } else {
        const float cy = p.y + size.y * 0.5f;
        a = ImVec2(p.x, cy - t);
        b = ImVec2(p.x + size.x, cy + t);
    }
    ImGui::GetWindowDrawList()->AddRectFilled(a, b, col);
}

}  // namespace

float splitter_extent() {
    return grab_thickness() + ImGui::GetStyle().ItemSpacing.y;
}

bool splitter_v(const char* id, float* extent, float lo, float hi, float span) {
    hi = std::max(hi, lo);   // a window too narrow for the minimum: pin it
    const float t = grab_thickness();
    ImGui::SameLine(0.0f, 0.0f);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ui::InvisibleButtonRaw(id, ImVec2(t, span));
    const bool hot = ImGui::IsItemActive() || ImGui::IsItemHovered();
    if (hot) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    draw_grab(p, ImVec2(t, span), hot);
    ImGui::SameLine(0.0f, 0.0f);
    if (!ImGui::IsItemActive()) return false;
    const float was = *extent;
    *extent = std::clamp(*extent + ImGui::GetIO().MouseDelta.x, lo, hi);
    return *extent != was;
}

bool splitter_h(const char* id, float* extent, float lo, float hi, float span) {
    hi = std::max(hi, lo);
    const float t = grab_thickness();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ui::InvisibleButtonRaw(id, ImVec2(span, t));
    const bool hot = ImGui::IsItemActive() || ImGui::IsItemHovered();
    if (hot) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
    draw_grab(p, ImVec2(span, t), hot);
    if (!ImGui::IsItemActive()) return false;
    const float was = *extent;
    // The handle sits above the pane it sizes, so dragging up makes it taller.
    *extent = std::clamp(*extent - ImGui::GetIO().MouseDelta.y, lo, hi);
    return *extent != was;
}

// ---------------------------------------------------------------------------

std::string elide_middle(const std::string& s, float max_w) {
    if (max_w <= 0.0f || ImGui::CalcTextSize(s.c_str()).x <= max_w) return s;
    const char* kDots = "...";
    // Bytes kept from each end, grown together until the result stops fitting.
    size_t head = 0, tail = 0;
    std::string best = kDots;
    auto step_fwd = [&](size_t i) {
        i++;
        while (i < s.size() && (s[i] & 0xC0) == 0x80) i++;
        return i;
    };
    auto step_back = [&](size_t i) {
        i--;
        while (i > 0 && (s[i] & 0xC0) == 0x80) i--;
        return i;
    };
    while (true) {
        const size_t nh = step_fwd(head);
        const size_t nt = s.size() - step_back(s.size() - tail);
        if (nh + nt >= s.size()) return best;
        std::string cand = s.substr(0, nh) + kDots + s.substr(s.size() - nt);
        if (ImGui::CalcTextSize(cand.c_str()).x > max_w) return best;
        head = nh;
        tail = nt;
        best.swap(cand);
    }
}

}  // namespace gui
