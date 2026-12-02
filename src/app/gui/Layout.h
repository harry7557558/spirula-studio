#pragma once

// How big the interface is, the drag handles that let the user say otherwise,
// and the widths and status colours every screen shares.
//
// Everything the screens lay out against is stored UNSCALED and multiplied by
// ui_scale() at the point of use, so a saved layout survives a change of
// monitor, of DPI, or of the user's size preference.

#include "imgui.h"

#include <string>

namespace gui {

// Rebuilds ImGuiStyle from defaults at `scale`. Not incremental:
// ImGuiStyle::ScaleAllSizes() multiplies in place, so applying it to a style
// that already carries a scale compounds.
void apply_style(float scale);

namespace detail {
inline float& layout_scale() { static float s = 1.0f; return s; }
}  // namespace detail

// The scale the style currently carries, set only by apply_style. The text is
// drawn at this times Appearance::text.
inline float ui_scale() { return detail::layout_scale(); }

// A hand-written pixel constant, at the current scale.
inline float px(float unscaled) { return unscaled * ui_scale(); }

// The spacing scale: gaps between blocks and insets inside them step through it.
inline constexpr float kSpaceXs = 4.0f;
inline constexpr float kSpaceS = 8.0f;
inline constexpr float kSpaceM = 12.0f;
inline constexpr float kSpaceL = 16.0f;
inline constexpr float kSpaceXl = 24.0f;
inline constexpr float kSpaceXxl = 32.0f;

// Unscaled widths for SetNextItemWidth(px(...)). Fields in a settings form:
inline constexpr float kFieldW = 220.0f;
inline constexpr float kTextFieldW = 320.0f;    // free text: prompts, names
inline constexpr float kPathFieldW = 300.0f;
inline constexpr float kCompactFieldW = 120.0f; // toolbar sliders and combos
// A form's fields fill their row up to this.
inline constexpr float kFormFieldMaxW = 340.0f;

// Wrap widths for PushTextWrapPos(px(...)), and button sizes: a modal's, a
// screen's main action, and the "..." that opens a picker beside a path.
inline constexpr float kTooltipWrapW = 420.0f;
inline constexpr float kModalWrapW = 460.0f;
inline constexpr float kModalButtonW = 170.0f;
inline constexpr float kActionButtonW = 200.0f;
inline constexpr float kActionButtonH = 34.0f;
inline constexpr float kBrowseButtonW = 60.0f;

// The palette. Surfaces step up in lightness from the window frame to a
// hovered field; text comes in three strengths. The theme and the accent in
// Appearance set these; read them at the point of use, not into a static.
inline ImVec4 kFrameBg(0.035f, 0.043f, 0.067f, 1.0f);    // menu bar, rail, status bar
inline ImVec4 kPanelBg(0.059f, 0.071f, 0.102f, 1.0f);    // screens
inline ImVec4 kCardBg(0.082f, 0.098f, 0.141f, 1.0f);     // cards, tool windows
inline ImVec4 kPopupBg(0.118f, 0.137f, 0.192f, 1.0f);    // popups, notes, over a card
inline ImVec4 kFieldBg(0.137f, 0.161f, 0.227f, 1.0f);    // fields
inline ImVec4 kRaisedBg(0.169f, 0.196f, 0.271f, 1.0f);   // buttons, hover
inline ImVec4 kRaisedHovered(0.212f, 0.243f, 0.333f, 1.0f);
inline ImVec4 kRaisedActive(0.255f, 0.290f, 0.392f, 1.0f);
inline ImVec4 kLine(0.129f, 0.157f, 0.224f, 1.0f);
inline ImVec4 kLineStrong(0.188f, 0.224f, 0.314f, 1.0f);
inline ImVec4 kText(0.933f, 0.941f, 0.965f, 1.0f);
inline ImVec4 kTextSecondary(0.667f, 0.694f, 0.769f, 1.0f);
inline ImVec4 kTextHint(0.514f, 0.545f, 0.643f, 1.0f);
inline ImVec4 kAccent(0.416f, 0.353f, 0.910f, 1.0f);
inline ImVec4 kAccentHovered(0.486f, 0.427f, 0.957f, 1.0f);
inline ImVec4 kAccentActive(0.353f, 0.290f, 0.839f, 1.0f);
inline ImVec4 kAccentText(0.682f, 0.643f, 1.0f, 1.0f);
inline ImVec4 kAccentSoft(0.486f, 0.427f, 0.957f, 0.16f);
// The progress fill's four stops, as apply_appearance() sets them from
// Appearance::fill.
inline ImVec4 kSpectrum[4] = {
    {0.545f, 0.361f, 0.965f, 1.0f}, {0.231f, 0.616f, 1.0f, 1.0f},
    {0.133f, 0.827f, 0.773f, 1.0f}, {0.420f, 0.910f, 0.627f, 1.0f}};

// Status colours for text and marks; deeper on the light theme.
inline ImVec4 kOk(0.239f, 0.839f, 0.549f, 1.0f);
inline ImVec4 kWarn(0.961f, 0.722f, 0.239f, 1.0f);
inline ImVec4 kErr(1.0f, 0.439f, 0.439f, 1.0f);
inline const ImVec4& kDim = kTextHint;
// The button that leads on to the next stage, at rest, hovered and pressed.
inline const ImVec4& kGoButton = kAccent;
inline const ImVec4& kGoButtonHovered = kAccentHovered;
inline const ImVec4& kGoButtonActive = kAccentActive;

// How the interface looks beyond its size: the user's choices in Settings.
struct Appearance {
    enum class Theme { Abyss, Graphite, Pearl };
    Theme theme = Theme::Abyss;
    int accent = 0;          // into kAccents
    int fill = 0;            // the progress fill, as for fill_stops()
    float corners = 0.5f;    // the share of each corner's radius kept: 0 is square
    bool compact = true;     // the earlier interface's padding, gaps and text
    float text = 1.0f;       // the text's share of the interface size
    int icon = 0;            // into the built-in designs (Artwork.h); 0 is rainbow
    int banner = 0;
};
Appearance& appearance();
// The light theme: what is drawn on its surfaces goes darker, not lighter.
inline bool light_theme() { return appearance().theme == Appearance::Theme::Pearl; }
// `c`, chosen to read on the dark themes, deepened on the light one.
ImVec4 ink(ImVec4 c);
// A radius of `r` pixels, cut by the corner setting; corner_px() for unscaled.
inline float corner_r(float r) { return r * appearance().corners; }
inline float corner_px(float unscaled) { return corner_r(px(unscaled)); }
// The palette from appearance(), at once; the style follows on the next frame.
void apply_appearance();
// A theme's frame, screen, card and field colours, for a picture of it.
void theme_preview(Appearance::Theme t, ImVec4 out[4]);
// The accent choices; the first is the default.
inline constexpr int kAccentCount = 6;
extern const ImVec4 kAccents[kAccentCount];
// The progress fills: the accent's own, the spectrum, and three more. Saved
// by name, as kFillKeys.
inline constexpr int kFillCount = 5;
inline constexpr const char* kFillKeys[kFillCount] = {"accent", "spectrum", "ocean", "sunset",
                                                      "forest"};
void fill_stops(int fill, ImVec4 out[4]);

// `c` at `alpha` times its own opacity.
inline ImVec4 fade(ImVec4 c, float alpha) { return ImVec4(c.x, c.y, c.z, c.w * alpha); }

// The fill `stops` at `t` in [0, 1], its four stops evenly spaced.
inline ImVec4 spectrum_at(float t, const ImVec4* stops = kSpectrum) {
    t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
    const float f = t * 3.0f;
    const int i = f >= 3.0f ? 2 : (int)f;
    const float u = f - (float)i;
    const ImVec4 a = stops[i], b = stops[i + 1];
    return ImVec4(a.x + (b.x - a.x) * u, a.y + (b.y - a.y) * u, a.z + (b.z - a.z) * u, 1.0f);
}

// The DPI scale and the user's size preference, resolved into one number once
// per frame.
class UiScale {
public:
    void set_dpi(float s) { _dpi = s > 0.0f ? s : 1.0f; }

    // 0 = follow the window size, which is the default; otherwise a fixed
    // multiplier on the DPI scale.
    void set_user(float f) { _user = f; }
    float user() const { return _user; }

    // Call before the first widget of the frame: a mid-frame style swap would
    // measure half the window against one scale and half against the other.
    void update(ImVec2 display_size);
    // Rebuild the style on the next update(): the appearance changed.
    static void invalidate();

private:
    float _dpi = 1.0f;
    float _user = 0.0f;
    float _applied = 0.0f;
};

// Panels scroll this many lines per wheel step; ImGui's own is 5. Leaves the
// wheel itself alone, so the 3D views zoom as before. Call right after NewFrame().
inline constexpr float kWheelScrollLines = 2.0f;
void damp_wheel_scroll();

// Whether the window `title` held more than it showed last frame, beyond a
// pixel or two of rounding.
bool window_overflows(const char* title);

// A soft shadow round every popup, menu, tooltip, dialog and tool window
// drawn this frame. Call after the last window, before Render().
void shadow_floating_windows();

// A form row's label left of its field (above it when too long), the field's
// width then fitted to the row; just before it after SameLine or in a table.
// Submits no item. True while the label is under the mouse.
bool form_label(const char* text, const ImVec4* colour = nullptr);
// The next form label sits just before its field, as after SameLine: a lone
// field in a small popup, with no column to line up with.
void next_label_inline();
// True when the pointer is on the form label of the item just submitted, so
// its hover help shows over the label as over the field.
bool last_item_label_hovered(bool allow_disabled = false);

// The gap a splitter occupies between two panes, including the spacing ImGui
// puts after it.
float splitter_extent();

// Drag handles. `*extent` is the pane size being edited in PIXELS (callers
// hold unscaled units and convert), clamped to [lo, hi]; `span` is the length
// of the handle across the other axis. True when it moved this frame.
bool splitter_v(const char* id, float* extent, float lo, float hi, float span);
bool splitter_h(const char* id, float* extent, float lo, float hi, float span);

// `s`, cut down the middle with an ellipsis until it fits `max_w` pixels.
// Cuts on UTF-8 boundaries. The middle is what goes: for a path, the two ends
// are the parts that identify it.
std::string elide_middle(const std::string& s, float max_w);

}  // namespace gui
