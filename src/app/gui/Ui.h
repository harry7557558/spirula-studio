#pragma once

// ui:: -- the only text-bearing ImGui entry points the GUI is allowed to call.
//
// `Msg` (src/i18n/Message.h) makes an INCOMPLETE translation a compile error.
// It cannot do anything about ImGui::Button("Start"), which compiles perfectly
// well and is simply never translated. This header closes that hole from the
// other side: every wrapper here takes a `const Msg&`, so a bare literal does
// not compile, and tools/check_i18n.sh fails the build if any of the wrapped
// ImGui functions is called anywhere in src/app/gui/ except from this file.
//
// Between the two, "forgot to translate" has no way in:
//   type system  -> a message with a missing language
//   the lint     -> a string that never became a message
//
// The `*Raw` overloads are the deliberate exceptions, and they are named so
// that using one is a visible decision in the diff. They are for text that
// MUST NOT be translated:
//   - paths, filenames, numbers, device names
//   - engine log lines and backend error strings (English, and grepped for)
//   - text already produced by i18n::format(), which is translated
//
// Widget IDs: everything with an ID gets "text###<message name>", so a widget
// keeps its identity when the language changes. Without it, switching to
// Japanese would collapse every open header and reset every scroll position,
// because ImGui derives a widget's ID from its label. Two call sites sharing
// one message therefore share an ID too -- wrap one in ImGui::PushID() exactly
// as you would for two identical literals.

#include "app/gui/Automation.h"
#include "app/gui/Icons.h"
#include "app/gui/Layout.h"
#include "i18n/Message.h"

#include "imgui.h"
#include "imgui_stdlib.h"

#include <algorithm>
#include <climits>
#include <cstddef>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace ui {

// The faces Fonts.cpp loads, by their place in the atlas: [0] the UI face,
// [1] its semibold, [2] the monospace log face. Null before the atlas exists.
inline ImFont* face(int i) {
    const ImVector<ImFont*>& f = ImGui::GetIO().Fonts->Fonts;
    return i < f.Size ? f[i] : nullptr;
}
inline ImFont* BoldFont() { return face(1); }
inline ImFont* MonoFont() { return face(2); }
// Keeps the current size, as PushFont(f, 0.0f) does.
inline void PushBold() { ImGui::PushFont(BoldFont(), 0.0f); }
inline void PushMono() { ImGui::PushFont(MonoFont(), 0.0f); }

// ---------------------------------------------------------------------------
// Depth and motion
// ---------------------------------------------------------------------------

namespace detail {
inline bool& anim_busy() { static bool b = false; return b; }
inline bool& reduce_motion() { static bool b = false; return b; }
}  // namespace detail

// Call before the first widget of a frame; Animating() after the last says
// whether anything moved, which keeps the frames coming until it settles.
inline void BeginAnimFrame() { detail::anim_busy() = false; }
inline bool Animating() { return detail::anim_busy(); }
// The system asks for less motion: every Approach() lands at once.
inline void SetReduceMotion(bool on) { detail::reduce_motion() = on; }

// `current` eased toward `target`, `rate` per second; `eps` is close enough.
inline float Approach(float& current, float target, float rate, float eps = 0.25f) {
    if (detail::reduce_motion() || std::fabs(target - current) <= eps) return current = target;
    const float dt = std::min(ImGui::GetIO().DeltaTime, 0.1f);
    current += (target - current) * (1.0f - std::exp(-rate * dt));
    detail::anim_busy() = true;
    return current;
}


using ::spirula::i18n::Arg;
using ::spirula::i18n::Msg;
using ::spirula::i18n::format;

namespace detail {

// "text###id" in a small rotating buffer. Valid until this thread has built
// four more labels, which is long enough for any single ImGui call and short
// enough to never grow. ImGui hashes what follows ### and renders what
// precedes it.
inline const char* label(const char* text, const char* id) {
    static thread_local std::string ring[4];
    static thread_local unsigned next = 0;
    std::string& s = ring[next++ & 3u];
    s.assign(text);
    s += "###";
    s += id;
    return s.c_str();
}

inline const char* label(const Msg& m) { return label(m.get(), m.id); }

// `s` cut at the end with "..." to fit `w` pixels, on a UTF-8 boundary.
inline std::string elide_end(const char* s, float w) {
    std::string out(s);
    if (ImGui::CalcTextSize(s).x <= w) return out;
    while (!out.empty()) {
        // The last character: its continuation bytes, then its lead byte.
        while (!out.empty() && (out.back() & 0xC0) == 0x80) out.pop_back();
        if (!out.empty()) out.pop_back();
        if (ImGui::CalcTextSize((out + "...").c_str()).x <= w) break;
    }
    return out + "...";
}

inline const char* label(const std::string& text, const Msg& m) {
    return label(text.c_str(), m.id);
}

// ImGui's combo reports no label to the item hooks (Automation.h), so a script
// could not find it by its message id. The id is taken first: an open popup
// moves ImGui's last item.
template <class Draw>
inline bool named_combo(const char* label, Draw&& draw) {
    const ImGuiID id = ImGui::GetID(label);
    const bool r = draw();
    ::gui::automation::name_item(id, label);
    return r;
}

// A raw field id that shows text ("Name###id"): the text goes left of the
// field as its form label, and the field keeps the same id, showing nothing.
inline const char* field_id(const char* id) {
    const char* h = std::strstr(id, "###");
    if (!h || h == id) return id;
    ::gui::form_label(id);
    return h;
}

// Msg* list -> the const char*[] ImGui's Combo wants.
inline const std::vector<const char*>& items(
        std::initializer_list<const Msg*> ms) {
    static thread_local std::vector<const char*> v;
    v.clear();
    for (const Msg* m : ms) v.push_back(m->get());
    return v;
}

// "10000000" and "1000000" look alike, so an integer of five digits or more
// is shown as "10,000,000", while it is typed too. Parsing skips the commas.
inline int group_digits(const char* s, int cursor, std::string& out) {
    std::string digits;
    int before = 0;
    for (int i = 0; s[i]; i++) {
        if (s[i] < '0' || s[i] > '9') continue;
        digits += s[i];
        if (i < cursor) before++;
    }
    out = s[0] == '-' ? "-" : "";
    int pos = (int)out.size();
    const size_t n = digits.size();
    for (size_t i = 0; i < n; i++) {
        if (i && n >= 5 && (n - i) % 3 == 0) out += ',';
        out += digits[i];
        if ((int)i < before) pos = (int)out.size();
    }
    return pos;
}

inline int int_field_callback(ImGuiInputTextCallbackData* d) {
    if (d->EventFlag == ImGuiInputTextFlags_CallbackCharFilter) {
        const ImWchar c = d->EventChar;
        return !((c >= '0' && c <= '9') || c == '-' || c == ',');
    }
    std::string out;
    const int pos = group_digits(d->Buf, d->CursorPos, out);
    if (out != d->Buf) {
        d->DeleteChars(0, d->BufTextLen);
        d->InsertChars(0, out.c_str());
    }
    d->CursorPos = d->SelectionStart = d->SelectionEnd = pos;
    return 0;
}

// ImGui::InputInt's layout and IDs, so automation finds the same widgets.
inline bool input_int(const char* label, int* v, int step, int step_fast) {
    std::string text;
    group_digits(std::to_string(*v).c_str(), 0, text);
    char buf[32];
    std::snprintf(buf, sizeof buf, "%s", text.c_str());
    const ImGuiInputTextFlags flags = ImGuiInputTextFlags_AutoSelectAll |
                                      ImGuiInputTextFlags_CallbackCharFilter |
                                      ImGuiInputTextFlags_CallbackEdit;
    const float button = ImGui::GetFrameHeight();
    const float gap = ImGui::GetStyle().ItemInnerSpacing.x;
    if (step) {
        ImGui::BeginGroup();
        ImGui::PushID(label);
        ImGui::SetNextItemWidth(std::max(1.0f, ImGui::CalcItemWidth() - (button + gap) * 2));
    }
    bool changed = false;
    if (ImGui::InputText(step ? "" : label, buf, sizeof buf, flags, int_field_callback)) {
        long long parsed = 0;
        bool any = false;
        for (const char* p = buf; *p; p++) {
            if (*p < '0' || *p > '9') continue;
            parsed = std::min(parsed * 10 + (*p - '0'), (long long)INT_MAX + 1);
            any = true;
        }
        if (buf[0] == '-') parsed = -parsed;
        const int nv = (int)std::clamp(parsed, (long long)INT_MIN, (long long)INT_MAX);
        if (any && nv != *v) { *v = nv; changed = true; }
    }
    if (step) {
        const ImGuiStyle& st = ImGui::GetStyle();
        const int d = ImGui::GetIO().KeyCtrl && step_fast ? step_fast : step;
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(st.FramePadding.y, st.FramePadding.y));
        ImGui::PushItemFlag(ImGuiItemFlags_ButtonRepeat, true);
        ImGui::SameLine(0, gap);
        if (ImGui::Button("-", ImVec2(button, button))) { *v -= d; changed = true; }
        ImGui::SameLine(0, gap);
        if (ImGui::Button("+", ImVec2(button, button))) { *v += d; changed = true; }
        ImGui::PopItemFlag();
        ImGui::PopStyleVar();
        const char* end = std::strstr(label, "##");
        if (!end) end = label + std::strlen(label);
        if (end != label) {
            ImGui::SameLine(0, gap);
            ImGui::TextUnformatted(label, end);
        }
        ImGui::PopID();
        ImGui::EndGroup();
    }
    return changed;
}

}  // namespace detail

// ---------------------------------------------------------------------------
// Text
// ---------------------------------------------------------------------------

inline void Text(const Msg& m) { ImGui::TextUnformatted(m.get()); }
inline void Text(const Msg& m, std::initializer_list<Arg> a) {
    ImGui::TextUnformatted(format(m, a).c_str());
}

inline void TextWrapped(const Msg& m) {
    ImGui::PushTextWrapPos();
    ImGui::TextUnformatted(m.get());
    ImGui::PopTextWrapPos();
}
inline void TextWrapped(const Msg& m, std::initializer_list<Arg> a) {
    ImGui::PushTextWrapPos();
    ImGui::TextUnformatted(format(m, a).c_str());
    ImGui::PopTextWrapPos();
}

namespace detail {
// `s` word-wrapped at `wrap`, each line centred on `cx`, from `y` down;
// returns the height drawn. `measure` only: nothing is drawn.
inline float centred_lines(ImDrawList* dl, ImFont* font, float size, const char* s, float cx,
                           float y, float wrap, ImU32 col, bool measure = false) {
    const char* end = s + std::strlen(s);
    float h = 0.0f;
    while (s < end) {
        const char* e = font->CalcWordWrapPosition(size, s, end, wrap);
        if (e == s) e = s + 1;
        const char* t = e;
        while (t > s && (t[-1] == ' ' || t[-1] == '\n')) t--;
        if (!measure) {
            const float w = font->CalcTextSizeA(size, FLT_MAX, 0.0f, s, t).x;
            dl->AddText(font, size, ImVec2(cx - 0.5f * w, y + h), col, s, t);
        }
        h += ImGui::GetTextLineHeight() * size / ImGui::GetFontSize();
        s = e;
        while (s < end && (*s == ' ' || *s == '\n')) s++;
    }
    return h;
}
}  // namespace detail

// What a list or a view shows with nothing in it: an icon in a soft disc, what
// is missing, and what to do about it, centred in `height` (the rest of the
// region when 0). Leaves the cursor below it.
inline void EmptyState(::gui::Icon icon, const Msg& title, const Msg* body = nullptr,
                       float height = 0.0f) {
    using namespace ::gui;
    const ImVec2 p = ImGui::GetCursorScreenPos(), avail = ImGui::GetContentRegionAvail();
    const float h = height > 0.0f ? height : avail.y;
    const float wrap = std::max(1.0f, std::min(avail.x - px(kSpaceL), px(400.0f)));
    const float disc = px(64.0f), gap = px(kSpaceM);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImFont* bold = BoldFont();
    const float fs = ImGui::GetFontSize(), title_fs = std::round(fs * 1.12f);
    const float title_h = detail::centred_lines(dl, bold, title_fs, title.get(), 0, 0, wrap, 0, true);
    const float body_h = body ? detail::centred_lines(dl, ImGui::GetFont(), fs, body->get(), 0, 0, wrap, 0, true)
                              : 0.0f;
    const float total = disc + gap + title_h + (body ? px(kSpaceXs) + body_h : 0.0f);
    const float cx = p.x + 0.5f * avail.x;
    float y = p.y + std::max(0.0f, 0.45f * (h - total));
    dl->AddCircleFilled(ImVec2(cx, y + 0.5f * disc), 0.5f * disc, ImGui::GetColorU32(kAccentSoft));
    const float is = std::round(disc * 0.44f);
    draw_icon(dl, icon, ImVec2(cx - 0.5f * is, y + 0.5f * (disc - is)), is, ImGui::GetColorU32(kAccentText));
    y += disc + gap;
    y += detail::centred_lines(dl, bold, title_fs, title.get(), cx, y, wrap, ImGui::GetColorU32(kText));
    if (body) {
        y += px(kSpaceXs);
        y += detail::centred_lines(dl, ImGui::GetFont(), fs, body->get(), cx, y, wrap,
                                   ImGui::GetColorU32(kTextHint));
    }
    ImGui::Dummy(ImVec2(avail.x, std::max(y - p.y + px(kSpaceM), height > 0.0f ? height : 0.0f)));
}

inline void CenteredText(const Msg& m) {
    const ImVec2 area = ImGui::GetContentRegionAvail();
    const ImVec2 pos = ImGui::GetCursorPos();
    const float width = std::max(1.f, area.x);
    const ImVec2 size = ImGui::CalcTextSize(m.get(), nullptr, false, width);
    const float x = pos.x + std::max(0.f, (area.x - size.x) * .5f);
    ImGui::SetCursorPos(ImVec2(x, pos.y + std::max(0.f, (area.y - size.y) * .5f)));
    ImGui::PushTextWrapPos(pos.x + width);
    Text(m);
    ImGui::PopTextWrapPos();
}

inline void TextDisabled(const Msg& m) {
    ImGui::TextDisabled("%s", m.get());
}
inline void TextDisabledWrapped(const Msg& m) {
    ImGui::PushTextWrapPos();
    ImGui::TextDisabled("%s", m.get());
    ImGui::PopTextWrapPos();
}
inline void TextDisabled(const Msg& m, std::initializer_list<Arg> a) {
    ImGui::TextDisabled("%s", format(m, a).c_str());
}
inline void TextDisabledWrapped(const Msg& m, std::initializer_list<Arg> a) {
    ImGui::PushTextWrapPos();
    ImGui::TextDisabled("%s", format(m, a).c_str());
    ImGui::PopTextWrapPos();
}

inline void TextColored(const ImVec4& c, const Msg& m) {
    ImGui::TextColored(c, "%s", m.get());
}
inline void TextColored(const ImVec4& c, const Msg& m,
                        std::initializer_list<Arg> a) {
    ImGui::TextColored(c, "%s", format(m, a).c_str());
}

inline void TextColoredWrapped(const ImVec4& c, const Msg& m) {
    ImGui::PushTextWrapPos();
    ImGui::TextColored(c, "%s", m.get());
    ImGui::PopTextWrapPos();
}
inline void TextColoredWrapped(const ImVec4& c, const Msg& m,
                               std::initializer_list<Arg> a) {
    ImGui::PushTextWrapPos();
    ImGui::TextColored(c, "%s", format(m, a).c_str());
    ImGui::PopTextWrapPos();
}

// ---- raw: paths, numbers, log lines, and already-formatted text ----
inline void TextRaw(const char* s)        { ImGui::TextUnformatted(s); }
inline void TextRaw(const std::string& s) { ImGui::TextUnformatted(s.c_str()); }
inline void TextDisabledRaw(const char* s)        { ImGui::TextDisabled("%s", s); }
inline void TextDisabledRaw(const std::string& s) { ImGui::TextDisabled("%s", s.c_str()); }
inline void TextDisabledWrappedRaw(const char* s) {
    ImGui::PushTextWrapPos();
    ImGui::TextDisabled("%s", s);
    ImGui::PopTextWrapPos();
}
inline void TextDisabledWrappedRaw(const std::string& s) { TextDisabledWrappedRaw(s.c_str()); }
inline void TextColoredRaw(const ImVec4& c, const char* s) {
    ImGui::TextColored(c, "%s", s);
}
inline void TextColoredRaw(const ImVec4& c, const std::string& s) {
    ImGui::TextColored(c, "%s", s.c_str());
}
inline void TextWrappedRaw(const std::string& s) {
    ImGui::PushTextWrapPos();
    ImGui::TextUnformatted(s.c_str());
    ImGui::PopTextWrapPos();
}
inline void TextColoredWrappedRaw(const ImVec4& c, const std::string& s) {
    ImGui::PushTextWrapPos();
    ImGui::TextColored(c, "%s", s.c_str());
    ImGui::PopTextWrapPos();
}

// ---------------------------------------------------------------------------
// Tooltips
// ---------------------------------------------------------------------------
// The delayed "(?)"-style hover help every option on the dataset and training
// screens carries. Kept here rather than in ConfigUI.h so that the wrapped-text
// tooltip and the widgets it annotates cannot drift apart.

inline void help_on_hover_raw(const char* text,
                              ImGuiHoveredFlags extra = 0) {
    if (!text || !*text) return;
    // A control that has been used needs no caption, and the help would sit on
    // top of whatever the control is changing -- so mute it from the first
    // click until the pointer leaves. Only one item is ever hovered at a time.
    static thread_local ImGuiID muted = 0;
    const ImGuiID id = ImGui::GetItemID();
    if (id != 0) {   // 0 is a Text and the like: nothing to click, never muted
        if (ImGui::IsItemActive() || ImGui::IsItemActivated()) muted = id;
        else if (muted == id &&
                 !ImGui::IsItemHovered(
                     ImGuiHoveredFlags_AllowWhenDisabled |
                     ImGuiHoveredFlags_AllowWhenBlockedByActiveItem))
            muted = 0;
        if (muted == id) return;
    }
    // NoSharedDelay: walking a toolbar should not pop one tooltip per item.
    // A form label is drawn outside its field, so it is asked separately.
    const bool on_label =
        gui::last_item_label_hovered((extra & ImGuiHoveredFlags_AllowWhenDisabled) != 0);
    if ((ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort |
                              ImGuiHoveredFlags_NoSharedDelay | extra) || on_label) &&
        ImGui::BeginTooltip()) {
        ImGui::PushTextWrapPos(gui::px(gui::kTooltipWrapW));
        ImGui::TextUnformatted(text);
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
}
inline void help_on_hover(const Msg& m) { help_on_hover_raw(m.get()); }
// For an item that may be greyed out, where the help is what explains why.
inline void help_on_hover_disabled(const Msg& m) {
    help_on_hover_raw(m.get(), ImGuiHoveredFlags_AllowWhenDisabled);
}
inline void help_on_hover_disabled(const Msg& m, std::initializer_list<Arg> a) {
    help_on_hover_raw(format(m, a).c_str(), ImGuiHoveredFlags_AllowWhenDisabled);
}
inline void help_on_hover(const Msg& m, std::initializer_list<Arg> a) {
    help_on_hover_raw(format(m, a).c_str());
}

inline void SetTooltip(const Msg& m) { ImGui::SetTooltip("%s", m.get()); }
inline void SetTooltip(const Msg& m, std::initializer_list<Arg> a) {
    ImGui::SetTooltip("%s", format(m, a).c_str());
}
inline void SetTooltipRaw(const char* s) { ImGui::SetTooltip("%s", s); }
// SetTooltip for a sentence or more: wrapped at help_on_hover's width.
inline void SetTooltipWrapped(const Msg& m) {
    if (!ImGui::BeginTooltip()) return;
    ImGui::PushTextWrapPos(gui::px(gui::kTooltipWrapW));
    ImGui::TextUnformatted(m.get());
    ImGui::PopTextWrapPos();
    ImGui::EndTooltip();
}
inline void SetTooltipRaw(const std::string& s) { ImGui::SetTooltip("%s", s.c_str()); }

// ---------------------------------------------------------------------------
// Buttons and toggles
// ---------------------------------------------------------------------------

inline bool Button(const Msg& m, const ImVec2& size = ImVec2(0, 0)) {
    return ImGui::Button(detail::label(m), size);
}
// How a button reads: the screen's main action, an ordinary one, a quiet one
// that only shows its face when hovered, or one that destroys something.
enum class Tone { Primary, Normal, Ghost, Danger };

namespace detail {
// Pushes the colours for `t`; returns how many to pop.
inline int push_tone(Tone t) {
    using namespace ::gui;
    switch (t) {
        case Tone::Primary:
            ImGui::PushStyleColor(ImGuiCol_Button, kAccent);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kAccentHovered);
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, kAccentActive);
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
            return 4;
        case Tone::Ghost:
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kRaisedBg);
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, kLineStrong);
            ImGui::PushStyleColor(ImGuiCol_Text, kTextSecondary);
            return 4;
        case Tone::Danger:
            ImGui::PushStyleColor(ImGuiCol_Text, kErr);
            return 1;
        case Tone::Normal: break;
    }
    return 0;
}
}  // namespace detail

// The way on to the next stage -- Done, Open in Trainer, Start Training -- in
// the accent colour, so it is found before the tools around it.
inline bool GoButton(const Msg& m, const ImVec2& size = ImVec2(0, 0)) {
    const int n = detail::push_tone(Tone::Primary);
    PushBold();
    const bool r = ImGui::Button(detail::label(m), size);
    ImGui::PopFont();
    ImGui::PopStyleColor(n);
    return r;
}
inline bool ToneButton(const Msg& m, Tone t, const ImVec2& size = ImVec2(0, 0)) {
    const int n = detail::push_tone(t);
    if (t == Tone::Primary) PushBold();
    const bool r = ImGui::Button(detail::label(m), size);
    if (t == Tone::Primary) ImGui::PopFont();
    ImGui::PopStyleColor(n);
    return r;
}

// A row of choices joined into one control, the current one raised. Each
// choice keeps its own message id. `width` 0 is as wide as the words need.
inline bool Segmented(const char* id, int* cur, std::initializer_list<const Msg*> opts,
                      float width = 0.0f) {
    using namespace ::gui;
    const ImGuiStyle& st = ImGui::GetStyle();
    const float pad = px(3.0f), h = ImGui::GetFrameHeight();
    float natural = 0.0f;
    for (const Msg* o : opts) natural += ImGui::CalcTextSize(o->get()).x + 2.0f * st.FramePadding.x;
    const float total = width > 0.0f ? width : natural + 2.0f * pad;
    const float stretch = natural > 0.0f ? (total - 2.0f * pad) / natural : 1.0f;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddRectFilled(p, ImVec2(p.x + total, p.y + h),
                                              ImGui::GetColorU32(kFieldBg), st.FrameRounding + corner_r(pad));
    ImGui::PushID(id);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,
                        ImVec2(st.FramePadding.x, std::max(0.0f, st.FramePadding.y - pad)));
    bool changed = false;
    int i = 0;
    float x = p.x + pad;
    for (const Msg* o : opts) {
        const float w = (ImGui::CalcTextSize(o->get()).x + 2.0f * ImGui::GetStyle().FramePadding.x) *
                        stretch;
        ImGui::SetCursorScreenPos(ImVec2(x, p.y + pad));
        const bool on = *cur == i;
        ImGui::PushStyleColor(ImGuiCol_Button, on ? kRaisedBg : ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, on ? kRaisedBg : kCardBg);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, kLineStrong);
        ImGui::PushStyleColor(ImGuiCol_Text, on ? kText : kTextSecondary);
        if (ImGui::Button(detail::label(*o), ImVec2(w, h - 2.0f * pad)) && !on) {
            *cur = i;
            changed = true;
        }
        ImGui::PopStyleColor(4);
        x += w;
        i++;
    }
    ImGui::PopStyleVar();
    ImGui::PopID();
    ImGui::SetCursorScreenPos(p);
    ImGui::Dummy(ImVec2(total, h));
    return changed;
}
// How wide Segmented draws `opts` at their natural size.
inline float SegmentedWidth(std::initializer_list<const Msg*> opts) {
    const ImGuiStyle& st = ImGui::GetStyle();
    float w = 2.0f * ::gui::px(3.0f);
    for (const Msg* o : opts) w += ImGui::CalcTextSize(o->get()).x + 2.0f * st.FramePadding.x;
    return w;
}

// The icon size that sits in a frame of height `h`.
inline float icon_size_for(float h) { return std::round(h * 0.64f); }

// A square button showing `icon`, with `id` ("###name") and no tooltip.
inline bool IconButtonRaw(const char* id, ::gui::Icon icon, Tone t = Tone::Ghost,
                          float side = 0.0f) {
    const float h = side > 0.0f ? side : ImGui::GetFrameHeight();
    const int n = detail::push_tone(t);
    const bool r = ImGui::Button(id, ImVec2(h, h));
    const ImU32 col = ImGui::GetColorU32(ImGuiCol_Text);
    ImGui::PopStyleColor(n);
    const ImVec2 lo = ImGui::GetItemRectMin();
    const float s = icon_size_for(h);
    ::gui::draw_icon(ImGui::GetWindowDrawList(), icon,
                     ImVec2(lo.x + 0.5f * (h - s), lo.y + 0.5f * (h - s)), s, col);
    return r;
}
// ... and with `m` naming it, as its id and its tooltip.
inline bool IconButton(const Msg& m, ::gui::Icon icon, Tone t = Tone::Ghost, float side = 0.0f) {
    const bool r = IconButtonRaw(detail::label("", m.id), icon, t, side);
    help_on_hover_raw(m.get(), ImGuiHoveredFlags_AllowWhenDisabled);
    return r;
}

// A screen's name in the header row: larger than the rest, centred on the
// row's buttons so whatever follows on the line lines up with them.
inline void ScreenTitle(const Msg& m) {
    const float fh = ImGui::GetFrameHeight();
    const float size = ImGui::GetFontSize() * 1.32f;
    ImFont* font = BoldFont() ? BoldFont() : ImGui::GetFont();
    const ImVec2 ts = font->CalcTextSizeA(size, FLT_MAX, 0.0f, m.get());
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(ts.x, fh));
    ImGui::GetWindowDrawList()->AddText(font, size, ImVec2(p.x, p.y + 0.5f * (fh - ts.y)),
                                        ImGui::GetColorU32(ImGuiCol_Text), m.get());
}

namespace detail {
inline bool icon_text_button(const char* text, const char* id, ::gui::Icon icon, Tone t,
                             ImVec2 size) {
    if (t == Tone::Primary) PushBold();
    const ImGuiStyle& st = ImGui::GetStyle();
    const float h = ImGui::GetFrameHeight();
    const float is = icon_size_for(h) * 0.9f;
    const float tw = ImGui::CalcTextSize(text, nullptr, true).x;
    const float content = is + st.ItemInnerSpacing.x + tw;
    if (size.x == 0.0f) size.x = content + 2.0f * st.FramePadding.x;
    else if (size.x < 0.0f) size.x = std::max(4.0f, ImGui::GetContentRegionAvail().x + size.x);
    if (size.y <= 0.0f) size.y = h;
    const int n = push_tone(t);
    const bool r = ImGui::Button(label("", id), size);
    const ImU32 col = ImGui::GetColorU32(ImGuiCol_Text);
    ImGui::PopStyleColor(n);
    const ImVec2 lo = ImGui::GetItemRectMin();
    const float x = lo.x + std::max(st.FramePadding.x, 0.5f * (size.x - content));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ::gui::draw_icon(dl, icon, ImVec2(x, lo.y + 0.5f * (size.y - is)), is, col);
    const char* end = std::strstr(text, "##");
    if (!end) end = text + std::strlen(text);
    // A fixed width too narrow for a translation: cut, the whole on hover.
    const float tx = x + is + st.ItemInnerSpacing.x;
    const float room = lo.x + size.x - st.FramePadding.x - tx;
    std::string cut;
    if (tw > room) {
        cut = elide_end(std::string(text, end).c_str(), room);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%.*s", (int)(end - text), text);
        text = cut.c_str();
        end = text + cut.size();
    }
    dl->AddText(ImVec2(tx, lo.y + 0.5f * (size.y - ImGui::GetFontSize())), col, text, end);
    if (t == Tone::Primary) ImGui::PopFont();
    return r;
}
}  // namespace detail

// How wide IconTextButton draws `m` at its natural size.
inline float IconTextButtonWidth(const Msg& m) {
    const ImGuiStyle& st = ImGui::GetStyle();
    return icon_size_for(ImGui::GetFrameHeight()) * 0.9f + st.ItemInnerSpacing.x +
           ImGui::CalcTextSize(m.get()).x + 2.0f * st.FramePadding.x;
}

// A button with `icon` before its words.
inline bool IconTextButton(const Msg& m, ::gui::Icon icon, Tone t = Tone::Normal,
                           const ImVec2& size = ImVec2(0, 0)) {
    return detail::icon_text_button(m.get(), m.id, icon, t, size);
}
inline bool IconTextButton(const Msg& m, std::initializer_list<Arg> a, ::gui::Icon icon,
                           Tone t = Tone::Normal, const ImVec2& size = ImVec2(0, 0)) {
    return detail::icon_text_button(format(m, a).c_str(), m.id, icon, t, size);
}

// ---------------------------------------------------------------------------
// Cards and chips
// ---------------------------------------------------------------------------

// A rounded panel a step lighter than the screen, as tall as what it holds.
// Always pair with EndCard(), whatever this returns.
inline bool BeginCard(const char* id, float width = 0.0f) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ::gui::kCardBg);
    ImGui::PushStyleColor(ImGuiCol_Border, ::gui::kLine);
    const bool open = ImGui::BeginChild(
        id, ImVec2(width, 0.0f),
        ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_Borders |
            ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_NavFlattened,
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleColor(2);
    return open;
}
inline void EndCard() { ImGui::EndChild(); }

// A card's heading: brighter than its rows, with room after it on the line.
inline void CardTitle(const Msg& m) {
    ImGui::AlignTextToFramePadding();
    ImGui::PushStyleColor(ImGuiCol_Text, ::gui::kText);
    ImGui::PushFont(BoldFont(), ImGui::GetStyle().FontSizeBase * 1.08f);
    ImGui::TextUnformatted(m.get());
    ImGui::PopFont();
    ImGui::PopStyleColor();
}
inline void CardTitle(const Msg& m, std::initializer_list<Arg> a) {
    ImGui::AlignTextToFramePadding();
    ImGui::PushStyleColor(ImGuiCol_Text, ::gui::kText);
    ImGui::PushFont(BoldFont(), ImGui::GetStyle().FontSizeBase * 1.08f);
    ImGui::TextUnformatted(format(m, a).c_str());
    ImGui::PopFont();
    ImGui::PopStyleColor();
}

// A tinted box for something that has to be done before a run can use the
// option above it: a model to download. Always pair with EndCallout().
inline bool BeginCallout(const char* id, ImVec4 col = ::gui::kWarn) {
    using namespace ::gui;
    ImGui::PushStyleColor(ImGuiCol_ChildBg, fade(col, 0.09f));
    ImGui::PushStyleColor(ImGuiCol_Border, fade(col, 0.45f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(px(10.0f), px(8.0f)));
    const bool open = ImGui::BeginChild(
        id, ImVec2(0.0f, 0.0f),
        ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_Borders |
            ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_NavFlattened,
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(2);
    return open;
}
inline void EndCallout() { ImGui::EndChild(); }

// The button that fetches a model a run needs: the way forward, so primary.
inline bool DownloadButton(const Msg& m) {
    return IconTextButton(m, ::gui::Icon::Download, Tone::Primary);
}

// A small rounded tag, for a fact (200 cameras) or a state (Done), in `col`
// on a faint wash of it.
inline void ChipRaw(const char* text, ImVec4 col = ::gui::kTextSecondary) {
    const float fh = ImGui::GetFrameHeight();
    const float h = std::round(fh * 0.84f);
    const float pad = std::round(h * 0.42f);
    const ImVec2 ts = ImGui::CalcTextSize(text);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(ts.x + 2.0f * pad, fh));
    const float y0 = p.y + 0.5f * (fh - h);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(ImVec2(p.x, y0), ImVec2(p.x + ts.x + 2.0f * pad, y0 + h),
                      ImGui::GetColorU32(::gui::fade(col, 0.14f)), ::gui::corner_r(0.5f * h));
    dl->AddText(ImVec2(p.x + pad, p.y + 0.5f * (fh - ts.y)), ImGui::GetColorU32(col), text);
}
inline void ChipRaw(const std::string& s, ImVec4 col = ::gui::kTextSecondary) {
    ChipRaw(s.c_str(), col);
}
inline void Chip(const Msg& m, ImVec4 col = ::gui::kTextSecondary) { ChipRaw(m.get(), col); }
inline void Chip(const Msg& m, std::initializer_list<Arg> a, ImVec4 col = ::gui::kTextSecondary) {
    ChipRaw(format(m, a), col);
}

// A large button for a way into the program: an icon in a rounded square,
// the title beside it, and below it `sub` when given. `primary` fills it
// with the accent, for the one a new user should find first.
inline bool TileRaw(const Msg& m, ::gui::Icon icon, const ImVec2& size, bool primary,
                    const char* sub) {
    using namespace ::gui;
    const float rounding = corner_px(12.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, rounding);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, primary ? 0.0f : 1.0f);
    ImGui::PushStyleColor(ImGuiCol_Border, kLine);
    ImGui::PushStyleColor(ImGuiCol_Button, primary ? kAccent : kCardBg);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, primary ? kAccentHovered : kRaisedBg);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, primary ? kAccentActive : kLineStrong);
    const bool r = ImGui::Button(detail::label("", m.id), size);
    ImGui::PopStyleColor(4);
    ImGui::PopStyleVar(2);

    const ImVec2 lo = ImGui::GetItemRectMin(), hi = ImGui::GetItemRectMax();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float pad = px(16.0f), box = px(40.0f);
    const ImVec2 b0(lo.x + pad, sub ? lo.y + pad : lo.y + 0.5f * (hi.y - lo.y - box));
    dl->AddRectFilled(b0, ImVec2(b0.x + box, b0.y + box),
                      ImGui::GetColorU32(primary ? ImVec4(1, 1, 1, 0.16f) : kFieldBg), corner_px(10.0f));
    const float is = px(22.0f);
    draw_icon(dl, icon, ImVec2(b0.x + 0.5f * (box - is), b0.y + 0.5f * (box - is)), is,
              ImGui::GetColorU32(primary ? ImVec4(1, 1, 1, 1) : kAccentText));
    const float tx = b0.x + box + px(14.0f);
    const float wrap = std::max(1.0f, hi.x - pad - tx);
    const ImU32 title = ImGui::GetColorU32(primary ? ImVec4(1, 1, 1, 1) : kText);
    ImFont* font = BoldFont() ? BoldFont() : ImGui::GetFont();
    const float fs = ImGui::GetFontSize();
    const float title_h = font->CalcTextSizeA(fs, FLT_MAX, wrap, m.get()).y;
    float ty = sub ? b0.y + px(1.0f) : lo.y + 0.5f * (hi.y - lo.y - title_h);
    dl->AddText(font, fs, ImVec2(tx, ty), title, m.get(), nullptr, wrap);
    if (sub) {
        ty += title_h + px(3.0f);
        dl->AddText(ImGui::GetFont(), fs * 0.92f, ImVec2(tx, ty),
                    ImGui::GetColorU32(primary ? ImVec4(1, 1, 1, 0.82f) : kTextHint), sub,
                    nullptr, wrap);
    }
    return r;
}
// ... `sub` under the title being a sentence of the catalog's.
inline bool Tile(const Msg& m, ::gui::Icon icon, const ImVec2& size, bool primary = false,
                 const Msg* sub = nullptr) {
    return TileRaw(m, icon, size, primary, sub ? sub->get() : nullptr);
}
// How tall a Tile of `m` (and `sub`) is at `width`, at least `min_h`.
inline float TileHeight(const Msg& m, const Msg* sub, float width, float min_h) {
    using namespace ::gui;
    const float pad = px(16.0f), box = px(40.0f);
    const float wrap = std::max(1.0f, width - 2.0f * pad - box - px(14.0f));
    ImFont* bold = BoldFont() ? BoldFont() : ImGui::GetFont();
    const float fs = ImGui::GetFontSize();
    float h = bold->CalcTextSizeA(fs, FLT_MAX, wrap, m.get()).y;
    if (sub) h += px(3.0f) + ImGui::GetFont()->CalcTextSizeA(fs * 0.92f, FLT_MAX, wrap, sub->get()).y;
    return std::max(min_h, std::max(h, box) + 2.0f * pad);
}

// A dashed outline round `m`, centred: where something can be dropped.
inline void DropZone(const Msg& m, ::gui::Icon icon, const ImVec2& size) {
    using namespace ::gui;
    const ImVec2 lo = ImGui::GetCursorScreenPos(), hi(lo.x + size.x, lo.y + size.y);
    ImGui::Dummy(size);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->PathRect(lo, hi, corner_px(12.0f));
    std::vector<ImVec2> pts(dl->_Path.Data, dl->_Path.Data + dl->_Path.Size);
    dl->PathClear();
    if (!pts.empty()) pts.push_back(pts.front());
    const float dash = px(6.0f), gap = px(5.0f), th = std::max(1.0f, px(1.0f));
    const ImU32 col = ImGui::GetColorU32(kLineStrong);
    float carry = 0.0f;   // length into the current dash or gap
    bool on = true;
    for (size_t i = 1; i < pts.size(); i++) {
        ImVec2 a = pts[i - 1];
        const ImVec2 b = pts[i];
        float len = std::sqrt((b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y));
        const ImVec2 dir = len > 0.0f ? ImVec2((b.x - a.x) / len, (b.y - a.y) / len) : ImVec2(0, 0);
        while (len > 0.0f) {
            const float step = std::min(len, (on ? dash : gap) - carry);
            const ImVec2 e(a.x + dir.x * step, a.y + dir.y * step);
            if (on) dl->AddLine(a, e, col, th);
            a = e;
            len -= step;
            carry += step;
            if (carry >= (on ? dash : gap) - 1e-3f) { carry = 0.0f; on = !on; }
        }
    }
    const float is = px(22.0f), gapx = px(12.0f);
    const float wrap = std::max(1.0f, size.x - 3.0f * gapx - is);
    const ImVec2 ts = ImGui::CalcTextSize(m.get(), nullptr, false, wrap);
    const float x = lo.x + std::max(gapx, 0.5f * (size.x - is - gapx - ts.x));
    const ImU32 txt = ImGui::GetColorU32(kTextHint);
    draw_icon(dl, icon, ImVec2(x, lo.y + 0.5f * (size.y - is)), is, txt);
    dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(),
                ImVec2(x + is + gapx, lo.y + 0.5f * (size.y - ts.y)), txt, m.get(), nullptr, wrap);
}

// ---------------------------------------------------------------------------
// The workspace rail
// ---------------------------------------------------------------------------

// The rail's word size, as a share of the body text.
inline constexpr float kRailTextScale = 0.82f;
// A rail entry's inset and icon size, tighter at the compact density.
inline float RailPad() { return ::gui::px(::gui::appearance().compact ? 4.0f : 6.0f); }
inline float RailIconSize() {
    return std::round(ImGui::GetFontSize() * (::gui::appearance().compact ? 1.3f : 1.45f));
}

// How wide a rail entry has to be for `m` to fit one line.
inline float RailItemWidth(const Msg& m) {
    const float size = ImGui::GetFontSize() * kRailTextScale;
    return ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0.0f, m.get()).x;
}

// How tall RailItem draws `m` at `width`.
inline float RailItemHeight(const Msg& m, float width) {
    const float fs = ImGui::GetFontSize() * kRailTextScale;
    const float pad = RailPad(), is = RailIconSize();
    const float wrap = std::max(1.0f, width - 2.0f * pad);
    const float text_h = ImGui::GetFont()->CalcTextSizeA(fs, FLT_MAX, wrap, m.get()).y;
    return pad + is + ::gui::px(4.0f) + text_h + pad;
}

// One workspace: its icon over its name, lit while it is on screen, with a
// dot while it has work running. `width` is the rail's inner width.
// The selected rail item's pill and spectrum bar, at `p` sized `size`.
inline void RailHighlight(ImVec2 p, ImVec2 size) {
    using namespace ::gui;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 q(p.x + size.x, p.y + size.y);
    dl->AddRectFilled(p, q, ImGui::GetColorU32(kRaisedBg), corner_px(9.0f));
    const float x = p.x - px(7.0f), y0 = p.y + px(10.0f), y1 = q.y - px(10.0f);
    if (y1 <= y0) return;
    dl->AddRectFilledMultiColor(ImVec2(x, y0), ImVec2(x + px(3.0f), y1),
                                ImGui::GetColorU32(kSpectrum[0]), ImGui::GetColorU32(kSpectrum[0]),
                                ImGui::GetColorU32(kSpectrum[2]), ImGui::GetColorU32(kSpectrum[2]));
}
// `draw_active` false: the caller draws the highlight, to move it between items.
inline bool RailItem(const Msg& m, ::gui::Icon icon, bool active, bool working, float width,
                     bool draw_active = true) {
    using namespace ::gui;
    ImFont* font = ImGui::GetFont();
    const float fs = ImGui::GetFontSize() * kRailTextScale;
    const float pad = RailPad(), is = RailIconSize();
    const float wrap = std::max(1.0f, width - 2.0f * pad);
    const char* text = m.get();
    const char* end = text + std::strlen(text);
    const float h = RailItemHeight(m, width);
    const bool r = ImGui::InvisibleButton(detail::label(m), ImVec2(width, h),
                                          ImGuiButtonFlags_EnableNav);
    const bool hot = ImGui::IsItemHovered();
    const ImVec2 lo = ImGui::GetItemRectMin(), hi = ImGui::GetItemRectMax();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (active && draw_active) RailHighlight(lo, ImVec2(width, h));
    else if (hot && !active) dl->AddRectFilled(lo, hi, ImGui::GetColorU32(kCardBg), corner_px(9.0f));
    const ImU32 col = ImGui::GetColorU32(active || hot ? kText : kTextHint);
    const ImVec2 ip(lo.x + 0.5f * (width - is), lo.y + pad);
    draw_icon(dl, icon, ip, is, col);
    if (working) {
        const ImVec2 c(ip.x + is + px(1.0f), ip.y + px(2.0f));
        dl->AddCircleFilled(c, px(4.5f), ImGui::GetColorU32(kFrameBg));
        dl->AddCircleFilled(c, px(3.2f), ImGui::GetColorU32(kOk));
    }
    float y = ip.y + is + px(4.0f);
    for (const char* s = text; s < end;) {
        const char* e = font->CalcWordWrapPosition(fs, s, end, wrap);
        if (e == s) e = s + 1;
        const char* t = e;
        while (t > s && (t[-1] == ' ' || t[-1] == '\n')) t--;
        const float w = font->CalcTextSizeA(fs, FLT_MAX, 0.0f, s, t).x;
        dl->AddText(font, fs, ImVec2(lo.x + 0.5f * (width - w), y), col, s, t);
        y += fs;
        s = e;
        while (s < end && (*s == ' ' || *s == '\n')) s++;
    }
    return r;
}
// How tall a ButtonWrapped of `m` is at `width`; a row of them takes the most.
inline float WrappedButtonHeight(const Msg& m, float width) {
    const ImGuiStyle& st = ImGui::GetStyle();
    const float wrap = std::max(1.0f, width - 2.0f * st.FramePadding.x);
    return ImGui::CalcTextSize(m.get(), nullptr, false, wrap).y + 2.0f * st.FramePadding.y;
}
// A button `width` wide whose label breaks onto more lines, each centred,
// when one is too short for it.
inline bool ButtonWrapped(const Msg& m, float width, float height) {
    const ImGuiStyle& st = ImGui::GetStyle();
    const float wrap = std::max(1.0f, width - 2.0f * st.FramePadding.x);
    const bool r = ImGui::Button(detail::label("", m.id), ImVec2(width, height));
    const ImVec2 lo = ImGui::GetItemRectMin(), hi = ImGui::GetItemRectMax();
    ImFont* font = ImGui::GetFont();
    const float size = ImGui::GetFontSize();
    const char* text = m.get();
    const char* end = text + std::strlen(text);
    const float lines_h = ImGui::CalcTextSize(text, nullptr, false, wrap).y;
    float y = lo.y + 0.5f * (hi.y - lo.y - lines_h);
    const ImU32 col = ImGui::GetColorU32(ImGuiCol_Text);
    for (const char* s = text; s < end;) {
        const char* e = font->CalcWordWrapPosition(size, s, end, wrap);
        if (e == s) e = s + 1;
        const char* t = e;
        while (t > s && (t[-1] == ' ' || t[-1] == '\n')) t--;
        const float w = ImGui::CalcTextSize(s, t).x;
        ImGui::GetWindowDrawList()->AddText(font, size, ImVec2(lo.x + 0.5f * (hi.x - lo.x - w), y),
                                            col, s, t);
        y += ImGui::GetTextLineHeight();
        s = e;
        while (s < end && (*s == ' ' || *s == '\n')) s++;
    }
    return r;
}
inline bool Button(const Msg& m, std::initializer_list<Arg> a,
                   const ImVec2& size = ImVec2(0, 0)) {
    return ImGui::Button(detail::label(format(m, a), m), size);
}
// The key in the corner of the button it belongs to: a modal grammar nobody
// can see is a modal grammar nobody uses. Drawn over the last item, unless it
// would run into the centred label `label_w` wide.
inline void corner_key(const char* key, float label_w = 0.0f) {
    if (!key || !*key) return;
    const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    const ImGuiStyle& st = ImGui::GetStyle();
    const float tw = ImGui::CalcTextSize(key).x;
    if (label_w > 0.0f ? tw + st.FramePadding.x + ::gui::px(3.0f) > 0.5f * (b.x - a.x - label_w)
                       : tw + 2.0f * st.FramePadding.x > b.x - a.x)
        return;   // no room
    ImGui::GetWindowDrawList()->AddText(
        ImVec2(b.x - st.FramePadding.x - tw, a.y + st.FramePadding.y),
        ImGui::GetColorU32(::gui::fade(::gui::kText, 0.35f)), key);
}
// A button with its key in the corner, drawn pressed while `on`.
// A shortcut as a key cap: a quiet rounded box round `s`, its top left at `p`.
inline ImVec2 KeyCapSize(const char* s) {
    const ImVec2 t = ImGui::CalcTextSize(s);
    return ImVec2(std::max(t.x + ::gui::px(12.0f), t.y + ::gui::px(4.0f)), t.y + ::gui::px(4.0f));
}
inline void DrawKeyCap(ImDrawList* dl, ImVec2 p, const char* s) {
    using namespace ::gui;
    const ImVec2 sz = KeyCapSize(s), t = ImGui::CalcTextSize(s);
    const ImVec2 q(p.x + sz.x, p.y + sz.y);
    dl->AddRectFilled(p, q, ImGui::GetColorU32(kFieldBg), corner_px(5.0f));
    dl->AddRect(p, q, ImGui::GetColorU32(kLineStrong), corner_px(5.0f));
    dl->AddText(ImVec2(p.x + 0.5f * (sz.x - t.x), p.y + 0.5f * (sz.y - t.y)),
                ImGui::GetColorU32(kTextSecondary), s);
}
inline void KeyCapRaw(const char* s) {
    const ImVec2 p = ImGui::GetCursorScreenPos(), sz = KeyCapSize(s);
    ImGui::Dummy(sz);
    DrawKeyCap(ImGui::GetWindowDrawList(), p, s);
}
// A tool: its icon over its name, its key in the corner, lit while in hand.
inline bool ToolTile(const Msg& m, ::gui::Icon icon, float w, const char* key, bool on) {
    using namespace ::gui;
    const float h = std::round(ImGui::GetFrameHeight() * 2.0f);
    ImGui::PushStyleColor(ImGuiCol_Button, on ? kAccentSoft : kFieldBg);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, on ? kAccentSoft : kRaisedBg);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, on ? kAccentSoft : kRaisedHovered);
    const bool hit = ImGui::Button(detail::label("", m.id), ImVec2(w, h));
    ImGui::PopStyleColor(3);
    const ImVec2 lo = ImGui::GetItemRectMin(), hi = ImGui::GetItemRectMax();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (on) dl->AddRect(lo, hi, ImGui::GetColorU32(kAccentText), ImGui::GetStyle().FrameRounding, 0, px(1.5f));
    const float is = std::round(h * 0.38f), fs = std::round(ImGui::GetFontSize() * 0.86f);
    const float cx = 0.5f * (lo.x + hi.x);
    const float top = lo.y + 0.5f * (h - is - px(3.0f) - fs);
    draw_icon(dl, icon, ImVec2(cx - 0.5f * is, top), is,
              ImGui::GetColorU32(on ? kAccentText : kTextSecondary));
    const std::string name = detail::elide_end(m.get(), w - px(6.0f));
    const float tw = ImGui::GetFont()->CalcTextSizeA(fs, FLT_MAX, 0.0f, name.c_str()).x;
    dl->AddText(ImGui::GetFont(), fs, ImVec2(cx - 0.5f * tw, top + is + px(3.0f)),
                ImGui::GetColorU32(on ? kText : kTextSecondary), name.c_str());
    if (key && *key) {
        const float kw = ImGui::GetFont()->CalcTextSizeA(fs, FLT_MAX, 0.0f, key).x;
        dl->AddText(ImGui::GetFont(), fs, ImVec2(hi.x - kw - px(5.0f), lo.y + px(3.0f)),
                    ImGui::GetColorU32(kTextHint), key);
    }
    return hit;
}
inline bool KeyButton(const Msg& m, float w, const char* key, bool on = false) {
    if (on) {
        const ImVec4 c = ImGui::GetStyle().Colors[ImGuiCol_ButtonActive];
        ImGui::PushStyleColor(ImGuiCol_Button, c);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, c);
    }
    const bool hit = ImGui::Button(detail::label(m), ImVec2(w, 0));
    if (on) ImGui::PopStyleColor(2);
    corner_key(key, ImGui::CalcTextSize(m.get()).x);
    return hit;
}
namespace detail {
inline bool toggle_button(const char* label, bool* v) {
    const bool on = *v;
    const ImVec4* c = ImGui::GetStyle().Colors;
    ImGui::PushStyleColor(ImGuiCol_Button, on ? c[ImGuiCol_ButtonActive] : c[ImGuiCol_FrameBg]);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
                          on ? c[ImGuiCol_ButtonActive] : c[ImGuiCol_FrameBgHovered]);
    ImGui::PushStyleColor(ImGuiCol_Text, on ? c[ImGuiCol_Text] : c[ImGuiCol_TextDisabled]);
    const bool hit = ImGui::Button(label);
    ImGui::PopStyleColor(3);
    if (hit) *v = !on;
    return hit;
}
}  // namespace detail
// A switch drawn as a button whose label is what it switches: pressed while
// on, greyed while off. Tighter than a checkbox in a row of several.
inline bool ToggleButton(const Msg& m, bool* v) {
    return detail::toggle_button(detail::label(m), v);
}
inline bool ToggleButton(const Msg& m, std::initializer_list<Arg> a, bool* v) {
    return detail::toggle_button(detail::label(format(m, a), m), v);
}
inline bool SmallButton(const Msg& m) {
    return ImGui::SmallButton(detail::label(m));
}
// A button whose face is punctuation or a glyph ("...", "<"), not a word.
inline bool ButtonRaw(const char* id, const ImVec2& size = ImVec2(0, 0)) {
    return ImGui::Button(id, size);
}
// An arrow, which has no words to translate.
inline bool ArrowButtonRaw(const char* id, ImGuiDir dir) {
    return ImGui::ArrowButton(id, dir);
}
// A region that holds the mouse without drawing anything: a canvas that is
// dragged on, which without an item under it would drag the window instead.
inline bool InvisibleButtonRaw(const char* id, const ImVec2& size,
                               ImGuiButtonFlags flags = 0) {
    return ImGui::InvisibleButton(id, size, flags);
}
namespace detail {

// The keyboard's place, drawn round the last item while keys are steering.
inline void focus_ring(float rounding) {
    const ImGuiIO& io = ImGui::GetIO();
    if (!io.NavVisible || !ImGui::IsItemFocused()) return;
    const float g = ::gui::px(2.0f);
    const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    ImGui::GetWindowDrawList()->AddRect(ImVec2(a.x - g, a.y - g), ImVec2(b.x + g, b.y + g),
                                        ImGui::GetColorU32(::gui::kAccentText), rounding + g,
                                        0, ::gui::px(2.0f));
}

// The words of "text###id" or "text##id": everything before the hashes.
inline const char* label_end(const char* label) {
    const char* end = std::strstr(label, "##");
    return end ? end : label + std::strlen(label);
}

// On or off as a switch: a track that fills with the accent and a knob that
// sits at the end it is set to, its words after it. A checkbox's height.
inline bool switch_box(const char* label, bool* v) {
    using namespace ::gui;
    const ImGuiStyle& st = ImGui::GetStyle();
    const float h = ImGui::GetFrameHeight();
    const float th = std::round(h * 0.68f), tw = std::round(th * 1.8f);
    const char* end = label_end(label);
    const float text_w = end > label ? ImGui::CalcTextSize(label, end).x : 0.0f;
    const float w = tw + (text_w > 0.0f ? st.ItemInnerSpacing.x + text_w : 0.0f);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const bool pressed = ImGui::InvisibleButton(label, ImVec2(w, h), ImGuiButtonFlags_EnableNav);
    if (pressed) *v = !*v;
    const bool hot = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 t0(p.x, p.y + 0.5f * (h - th)), t1(p.x + tw, p.y + 0.5f * (h + th));
    const float r = 0.5f * th, tr = corner_r(r), k = r - px(3.0f);
    dl->AddRectFilled(t0, t1, ImGui::GetColorU32(*v ? (hot ? kAccentHovered : kAccent)
                                                    : (hot ? kRaisedBg : kFieldBg)), tr);
    if (!*v) dl->AddRect(t0, t1, ImGui::GetColorU32(kLineStrong), tr);
    const float cx = *v ? t1.x - r : t0.x + r, cy = t0.y + r;
    dl->AddRectFilled(ImVec2(cx - k, cy - k), ImVec2(cx + k, cy + k),
                      ImGui::GetColorU32(*v ? ImVec4(1, 1, 1, 1) : kTextSecondary), corner_r(k));
    if (text_w > 0.0f)
        dl->AddText(ImVec2(t1.x + st.ItemInnerSpacing.x, p.y + 0.5f * (h - ImGui::GetFontSize())),
                    ImGui::GetColorU32(ImGuiCol_Text), label, end);
    focus_ring(tr);
    return pressed;
}

}  // namespace detail

// A setting that is on or off: a switch.
inline bool Checkbox(const Msg& m, bool* v) {
    return detail::switch_box(detail::label(m), v);
}
inline bool Checkbox(const Msg& m, std::initializer_list<Arg> a, bool* v) {
    return detail::switch_box(detail::label(format(m, a), m), v);
}
// One of a list, or a cell of a table: a box with a tick.
inline bool CheckboxRaw(const char* id, bool* v) {
    // ImGui swaps a ticked box's accent for the field's hover colour, where a
    // white tick vanishes on the light theme; a ticked box stays in the accent.
    const bool on = v && *v;
    if (on) {
        ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ::gui::kAccentHovered);
        ImGui::PushStyleColor(ImGuiCol_FrameBgActive, ::gui::kAccentActive);
    }
    const bool changed = ImGui::Checkbox(id, v);
    if (on) ImGui::PopStyleColor(2);
    return changed;
}
namespace detail {
// One of a few choices as a rounded chip: tinted with the accent while it
// is the one chosen, quiet otherwise.
inline bool radio(const char* label, bool active) {
    using namespace ::gui;
    const ImGuiStyle& st = ImGui::GetStyle();
    const float h = ImGui::GetFrameHeight();
    const float w = ImGui::CalcTextSize(label, label_end(label)).x + 2.4f * st.FramePadding.x;
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, corner_r(0.5f * h));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
    ImGui::PushStyleColor(ImGuiCol_Border, active ? fade(kAccentText, 0.55f) : kLineStrong);
    ImGui::PushStyleColor(ImGuiCol_Button, active ? kAccentSoft : ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, active ? kAccentSoft : kRaisedBg);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, kLineStrong);
    ImGui::PushStyleColor(ImGuiCol_Text, active ? kAccentText : kTextSecondary);
    const bool r = ImGui::Button(label, ImVec2(w, h));
    ImGui::PopStyleColor(5);
    ImGui::PopStyleVar(2);
    return r;
}
}  // namespace detail
inline bool RadioButton(const Msg& m, bool active) {
    return detail::radio(detail::label(m), active);
}
inline bool TextLink(const Msg& m) { return ImGui::TextLink(detail::label(m)); }
inline bool Selectable(const Msg& m, bool selected = false) {
    return ImGui::Selectable(detail::label(m), selected);
}
inline bool SelectableRaw(const char* s, bool selected = false) {
    return ImGui::Selectable(s, selected);
}
inline bool SelectableRaw(const std::string& s, bool selected = false) {
    return ImGui::Selectable(s.c_str(), selected);
}
inline bool SelectableRaw(const char* s, bool selected, ImGuiSelectableFlags f) {
    return ImGui::Selectable(s, selected, f);
}
inline bool SelectableRaw(const char* s, bool selected, ImGuiSelectableFlags f,
                          const ImVec2& size) {
    return ImGui::Selectable(s, selected, f, size);
}
inline bool RadioButtonRaw(const char* s, bool active) {
    return detail::radio(s, active);
}

// ---------------------------------------------------------------------------
// Menus, headers, popups
// ---------------------------------------------------------------------------

inline bool BeginMenu(const Msg& m, bool enabled = true) {
    return ImGui::BeginMenu(detail::label(m), enabled);
}
// For the language menu, whose label is an icon plus a language's own name --
// neither of which is translated, and both of which would be wrong to
// translate. Pass detail::label(text, msg) so it still keeps a stable ID.
inline bool BeginMenuRaw(const char* s, bool enabled = true) {
    return ImGui::BeginMenu(s, enabled);
}
inline bool MenuItem(const Msg& m, const char* shortcut = nullptr,
                     bool selected = false, bool enabled = true) {
    return ImGui::MenuItem(detail::label(m), shortcut, selected, enabled);
}
inline bool MenuItem(const Msg& m, const char* shortcut, bool* selected,
                     bool enabled = true) {
    return ImGui::MenuItem(detail::label(m), shortcut, selected, enabled);
}
inline bool MenuItem(const Msg& m, std::initializer_list<Arg> a) {
    return ImGui::MenuItem(detail::label(format(m, a), m));
}
// An entry whose face is a number, not a word: the interface-size percentages.
inline bool MenuItemRaw(const char* s, bool selected = false) {
    return ImGui::MenuItem(s, nullptr, selected);
}
// ... and one with a dim note where a shortcut would go. No defaults, so a
// two-argument call cannot convert the note to `selected`.
inline bool MenuItemRaw(const char* s, const char* note, bool selected, bool enabled) {
    return ImGui::MenuItem(s, note, selected, enabled);
}
inline bool BeginTabItem(const Msg& m, ImGuiTabItemFlags flags = 0) {
    return ImGui::BeginTabItem(detail::label(m), nullptr, flags);
}
// A fold: a chevron and its title in semibold on a quiet bar that only
// shows under the pointer. ImGui draws the arrow and words invisibly.
inline bool CollapsingHeader(const Msg& m, ImGuiTreeNodeFlags flags = 0) {
    using namespace ::gui;
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_Header, fade(kFieldBg, 0.55f));
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, kRaisedBg);
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, kLineStrong);
    const bool open = ImGui::CollapsingHeader(detail::label(m), flags);
    ImGui::PopStyleColor(4);
    const ImGuiStyle& st = ImGui::GetStyle();
    const ImVec2 lo = ImGui::GetItemRectMin(), hi = ImGui::GetItemRectMax();
    const float fs = ImGui::GetFontSize(), cs = std::round(fs * 0.85f);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    draw_icon(dl, open ? Icon::ChevronDown : Icon::ChevronRight,
              ImVec2(lo.x + st.FramePadding.x, lo.y + 0.5f * (hi.y - lo.y - cs)), cs,
              ImGui::GetColorU32(kTextSecondary));
    ImFont* bold = BoldFont() ? BoldFont() : ImGui::GetFont();
    dl->AddText(bold, fs, ImVec2(lo.x + fs + 3.0f * st.FramePadding.x, lo.y + 0.5f * (hi.y - lo.y - fs)),
                ImGui::GetColorU32(kText), m.get());
    return open;
}
inline bool TreeNode(const Msg& m) { return ImGui::TreeNode(detail::label(m)); }
inline bool TreeNodeEx(const Msg& m, ImGuiTreeNodeFlags flags) {
    return ImGui::TreeNodeEx(detail::label(m), flags);
}
inline bool TreeNode(const Msg& m, std::initializer_list<Arg> a) {
    return ImGui::TreeNode(detail::label(format(m, a), m));
}
inline void SeparatorText(const Msg& m) {
    PushBold();
    ImGui::SeparatorText(detail::label(m));
    ImGui::PopFont();
}
inline void OpenPopup(const Msg& m) { ImGui::OpenPopup(detail::label(m)); }
namespace detail {
// Every dialog: roomier, its title in semibold on the dialog's own colour so
// the header and the body read as one card. Undone once Begin has used it.
inline bool begin_dialog(const char* title, bool* open, ImGuiWindowFlags flags) {
    using namespace ::gui;
    if (flags & ImGuiWindowFlags_NoTitleBar) return ImGui::BeginPopupModal(title, open, flags);
    // Sized to fit, the taller title can leave a pixel or two over, which would
    // show a scrollbar; one clamped to the screen keeps it, to reach its end.
    if ((flags & ImGuiWindowFlags_AlwaysAutoResize) && !window_overflows(title))
        flags |= ImGuiWindowFlags_NoScrollbar;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(px(kSpaceXl - kSpaceXs), px(kSpaceL)));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(px(kSpaceL), px(kSpaceM)));
    // A modal takes WindowRounding, not PopupRounding.
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, ::gui::corner_px(14.0f));
    ImGui::PushStyleColor(ImGuiCol_TitleBg, kPopupBg);
    ImGui::PushStyleColor(ImGuiCol_TitleBgActive, kPopupBg);
    ImGui::PushFont(BoldFont(), ImGui::GetStyle().FontSizeBase * 1.08f);
    const bool shown = ImGui::BeginPopupModal(title, open, flags);
    ImGui::PopFont();
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(3);
    return shown;
}
}  // namespace detail

inline bool BeginPopupModal(const Msg& m, bool* open = nullptr,
                            ImGuiWindowFlags flags = 0) {
    return detail::begin_dialog(detail::label(m), open, flags);
}
// A modal whose title the caller already built -- the file dialog is opened
// with a different title depending on what it is picking.
inline bool BeginPopupModalRaw(const char* title, bool* open = nullptr,
                               ImGuiWindowFlags flags = 0) {
    return detail::begin_dialog(title, open, flags);
}

// ---------------------------------------------------------------------------
// Value editors
// ---------------------------------------------------------------------------
// A combo's items are messages too -- pass them as a braced list of pointers:
//   ui::Combo(msg::quality, &q, {&msg::q_fast, &msg::q_balanced});

namespace detail {


inline float combo_chevron() { return std::round(ImGui::GetFrameHeight() * 0.46f); }

// Every dropdown's box: ImGui's frame with a thin outline and a chevron in
// place of its square arrow button, the choice cut short of the chevron.
inline bool begin_combo(const char* label, const char* preview, ImGuiComboFlags flags) {
    using namespace ::gui;
    if (flags & ImGuiComboFlags_NoPreview) return ImGui::BeginCombo(label, preview, flags);
    const ImGuiStyle& st = ImGui::GetStyle();
    const float h = ImGui::GetFrameHeight(), w = ImGui::CalcItemWidth();
    const float chev = combo_chevron();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();   // before an open popup becomes current
    std::string cut;
    if (preview) {
        const float room = w - 2.0f * st.FramePadding.x - chev - st.ItemInnerSpacing.x;
        if (ImGui::CalcTextSize(preview).x > room) {
            cut = elide_end(preview, std::max(0.0f, room));
            preview = cut.c_str();
        }
    }
    const bool open = ImGui::BeginCombo(label, preview, flags | ImGuiComboFlags_NoArrowButton);
    const ImVec2 q(p.x + w, p.y + h);
    const bool hot = open || ImGui::IsMouseHoveringRect(p, q);
    dl->AddRect(p, q, ImGui::GetColorU32(hot ? kAccentText : kLineStrong), st.FrameRounding);
    draw_icon(dl, open ? Icon::ChevronUp : Icon::ChevronDown,
              ImVec2(q.x - st.FramePadding.x - chev, p.y + 0.5f * (h - chev)), chev,
              ImGui::GetColorU32(hot ? kText : kTextSecondary));
    return open;
}

// ImGui::Combo on that box.
inline bool combo_list(const char* label, int* cur, const char* const items[], int count) {
    const char* preview = *cur >= 0 && *cur < count ? items[*cur] : "";
    if (!begin_combo(label, preview, 0)) return false;
    bool changed = false;
    for (int i = 0; i < count; i++) {
        ImGui::PushID(i);
        const bool selected = *cur == i;
        if (ImGui::Selectable(items[i], selected) && !selected) {
            *cur = i;
            changed = true;
        }
        if (selected) ImGui::SetItemDefaultFocus();
        ImGui::PopID();
    }
    ImGui::EndCombo();
    return changed;
}

}  // namespace detail

// A choice with a line under it saying what it does: the name in semibold,
// the line dim and cut to the row, a check on the chosen one. `title` and
// `detail` are shown as given; `id` (a "##" label) is the row's id.
inline bool DetailSelectableRaw(const char* id, const char* title, const char* detail,
                                bool selected) {
    using namespace ::gui;
    const float lh = ImGui::GetTextLineHeight(), pad = px(kSpaceXs);
    const bool two = detail && *detail;
    const float h = lh * (two ? 2.0f : 1.0f) + 2.0f * pad + (two ? px(2.0f) : 0.0f);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float w = ImGui::GetContentRegionAvail().x;
    const bool hit = ImGui::Selectable(id, selected, 0, ImVec2(w, h));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float x = p.x + px(kSpaceS);
    const float right = p.x + w - px(kSpaceS) - (selected ? lh + px(kSpaceXs) : 0.0f);
    PushBold();
    dl->AddText(ImVec2(x, p.y + pad), ImGui::GetColorU32(kText),
                detail::elide_end(title, right - x).c_str());
    ImGui::PopFont();
    if (two)
        dl->AddText(ImVec2(x, p.y + pad + lh + px(2.0f)), ImGui::GetColorU32(kTextHint),
                    detail::elide_end(detail, right - x).c_str());
    if (selected)
        draw_icon(dl, Icon::Check, ImVec2(p.x + w - px(kSpaceS) - lh, p.y + 0.5f * (h - lh)), lh,
                  ImGui::GetColorU32(kAccentText));
    return hit;
}

inline bool Combo(const Msg& m, int* cur, std::initializer_list<const Msg*> its) {
    const auto& v = detail::items(its);
    ::gui::form_label(m.get());
    const char* l = detail::label("", m.id);
    return detail::named_combo(l, [&] { return detail::combo_list(l, cur, v.data(), (int)v.size()); });
}
inline bool ComboRaw(const char* id, int* cur, const char* const items[],
                     int count) {
    id = detail::field_id(id);
    return detail::named_combo(id, [&] { return detail::combo_list(id, cur, items, count); });
}
// Unlabelled combo, translated items: the viewport's toolbar is a single row
// of controls with no room for labels, but what they offer is still words.
inline bool ComboRaw(const char* id, int* cur,
                     std::initializer_list<const Msg*> its) {
    id = detail::field_id(id);
    const auto& v = detail::items(its);
    return detail::named_combo(id, [&] { return detail::combo_list(id, cur, v.data(), (int)v.size()); });
}
inline bool ComboRaw(const char* id, int* cur, const std::vector<const Msg*>& its) {
    id = detail::field_id(id);
    static thread_local std::vector<const char*> v;
    v.clear();
    for (const Msg* m : its) v.push_back(m->get());
    return detail::named_combo(id, [&] { return detail::combo_list(id, cur, v.data(), (int)v.size()); });
}
inline bool BeginCombo(const Msg& m, const char* preview, ImGuiComboFlags flags = 0) {
    ::gui::form_label(m.get());
    const char* l = detail::label("", m.id);
    return detail::named_combo(l, [&] { return detail::begin_combo(l, preview, flags); });
}
inline bool BeginComboRaw(const char* id, const char* preview, ImGuiComboFlags flags = 0) {
    id = detail::field_id(id);
    return detail::named_combo(id, [&] { return detail::begin_combo(id, preview, flags); });
}
// A combo whose box reads `m` and whose popup holds controls rather than a
// choice: a menu that stays open while they are used.
inline bool BeginComboMenu(const Msg& m, ImGuiComboFlags flags = 0) {
    const char* l = detail::label("", m.id);
    return detail::named_combo(l, [&] { return detail::begin_combo(l, m.get(), flags); });
}

struct ComboChoice {
    const Msg& label;
    const Msg& help;
};

inline bool ComboWithHelpRaw(const char* widget, int* value, const Msg& help,
                             std::initializer_list<ComboChoice> choices,
                             const char* automatic_preview = nullptr) {
    widget = detail::field_id(widget);
    const int count = (int)choices.size();
    const char* preview = *value == 0 && automatic_preview ? automatic_preview
                        : *value >= 0 && *value < count ? choices.begin()[*value].label.get()
                        : nullptr;
    if (!detail::named_combo(widget, [&] { return BeginComboRaw(widget, preview); })) {
        help_on_hover(help);
        return false;
    }
    bool changed = false;
    int i = 0;
    for (const ComboChoice& choice : choices) {
        const bool selected = *value == i;
        if (Selectable(choice.label, selected) && !selected) {
            *value = i;
            changed = true;
        }
        help_on_hover(choice.help);
        if (selected) ImGui::SetItemDefaultFocus();
        ++i;
    }
    ImGui::EndCombo();
    return changed;
}

// The narrowest box that shows every choice whole, at most `cap` wide.
inline float combo_fit_width(std::initializer_list<ComboChoice> choices, float cap) {
    const ImGuiStyle& st = ImGui::GetStyle();
    float text = 0.0f;
    for (const ComboChoice& c : choices) text = std::max(text, ImGui::CalcTextSize(c.label.get()).x);
    // A pixel spare, so begin_combo's rounding never cuts the widest.
    const float fit = std::ceil(text + 2.0f * st.FramePadding.x + detail::combo_chevron() +
                                st.ItemInnerSpacing.x) + 1.0f;
    return std::min(fit, cap);
}

inline bool ComboWithHelp(const Msg& label, int* value, const Msg& help,
                          std::initializer_list<ComboChoice> choices,
                          const char* automatic_preview = nullptr) {
    ::gui::form_label(label.get());
    return ComboWithHelpRaw(detail::label("", label.id), value, help, choices, automatic_preview);
}

namespace detail {

// ImGui's slider, its frame and grab drawn as a filled track: the part up to
// the value in the accent, the handle a slim pill. ImGui still does the
// dragging, Ctrl+click typing and keys, and draws the value over the fill.
template <class Slide, class Fraction>
inline bool track_slider(bool integer, double range, Slide&& slide, Fraction&& fraction) {
    using namespace ::gui;
    const ImGuiStyle& st = ImGui::GetStyle();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float w = ImGui::CalcItemWidth(), h = ImGui::GetFrameHeight();
    static thread_local ImDrawListSplitter split;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    split.Split(dl, 2);
    split.SetCurrentChannel(dl, 1);
    const ImVec4 clear(0, 0, 0, 0);
    for (ImGuiCol c : {ImGuiCol_FrameBg, ImGuiCol_FrameBgHovered, ImGuiCol_FrameBgActive,
                       ImGuiCol_SliderGrab, ImGuiCol_SliderGrabActive})
        ImGui::PushStyleColor(c, clear);
    const bool changed = slide();
    ImGui::PopStyleColor(5);
    const bool hot = ImGui::IsItemHovered(), active = ImGui::IsItemActive();
    split.SetCurrentChannel(dl, 0);
    const ImVec2 q(p.x + w, p.y + h);
    dl->AddRectFilled(p, q, ImGui::GetColorU32(active ? kLineStrong : hot ? kRaisedBg : kFieldBg),
                      st.FrameRounding);
    // Where ImGui puts its grab's centre, so the handle is under the mouse.
    const float pad = 2.0f, usable = std::max(1.0f, w - 2.0f * pad);
    float grab = st.GrabMinSize;
    if (integer && range >= 0.0) grab = std::max(usable / (float)(range + 1.0), st.GrabMinSize);
    grab = std::min(grab, usable);
    const float cx = p.x + pad + 0.5f * grab + std::clamp(fraction(), 0.0f, 1.0f) * (usable - grab);
    dl->AddRectFilled(p, ImVec2(cx, q.y), ImGui::GetColorU32(fade(kAccent, active ? 0.6f : 0.42f)),
                      st.FrameRounding, ImDrawFlags_RoundCornersLeft);
    const float gw = std::max(2.0f, px(3.0f));
    dl->AddRectFilled(ImVec2(cx - 0.5f * gw, p.y + px(4.0f)), ImVec2(cx + 0.5f * gw, q.y - px(4.0f)),
                      ImGui::GetColorU32(active ? kText : fade(kText, 0.8f)), 0.5f * gw);
    split.Merge(dl);
    return changed;
}

inline float slider_fraction(double v, double lo, double hi, ImGuiSliderFlags flags) {
    if (hi == lo) return 0.0f;
    if ((flags & ImGuiSliderFlags_Logarithmic) && lo > 0.0 && hi > 0.0 && v > 0.0)
        return (float)(std::log(v / lo) / std::log(hi / lo));
    return (float)((v - lo) / (hi - lo));
}

}  // namespace detail

inline bool SliderInt(const Msg& m, int* v, int lo, int hi) {
    ::gui::form_label(m.get());
    const char* l = detail::label("", m.id);
    return detail::track_slider(true, (double)hi - lo,
        [&] { return ImGui::SliderInt(l, v, lo, hi); },
        [&] { return detail::slider_fraction(*v, lo, hi, 0); });
}
// Unlabelled sliders whose value format string carries the meaning
// ("size x%.2f", "fov %.0f"). The format is a printf pattern ImGui fills in,
// so it cannot be a Msg -- but the words inside it can be, via format().
inline bool SliderIntRaw(const char* id, int* v, int lo, int hi,
                         const char* fmt) {
    id = detail::field_id(id);
    return detail::track_slider(true, (double)hi - lo,
        [&] { return ImGui::SliderInt(id, v, lo, hi, fmt); },
        [&] { return detail::slider_fraction(*v, lo, hi, 0); });
}
inline bool SliderFloatRaw(const char* id, float* v, float lo, float hi,
                           const char* fmt, ImGuiSliderFlags flags = 0) {
    id = detail::field_id(id);
    return detail::track_slider(false, 0.0,
        [&] { return ImGui::SliderFloat(id, v, lo, hi, fmt, flags); },
        [&] { return detail::slider_fraction(*v, lo, hi, flags); });
}
inline bool SliderFloat(const Msg& m, float* v, float lo, float hi,
                        const char* fmt = "%.3f") {
    ::gui::form_label(m.get());
    const char* l = detail::label("", m.id);
    return detail::track_slider(false, 0.0,
        [&] { return ImGui::SliderFloat(l, v, lo, hi, fmt); },
        [&] { return detail::slider_fraction(*v, lo, hi, 0); });
}
inline bool SliderFloat3(const Msg& m, float v[3], float lo, float hi,
                         const char* fmt = "%.3f") {
    ::gui::form_label(m.get());
    return ImGui::SliderFloat3(detail::label("", m.id), v, lo, hi, fmt);
}
inline bool ColorEdit3Raw(const char* id, float v[3],
                          ImGuiColorEditFlags flags = 0) {
    id = detail::field_id(id);
    return ImGui::ColorEdit3(id, v, flags);
}
inline bool InputInt(const Msg& m, int* v, int step = 0, int step_fast = 0) {
    ::gui::form_label(m.get());
    return detail::input_int(detail::label("", m.id), v, step, step_fast);
}
inline bool InputIntRaw(const char* id, int* v, int step = 0, int step_fast = 0) {
    id = detail::field_id(id);
    return detail::input_int(id, v, step, step_fast);
}
inline bool InputFloat(const Msg& m, float* v, float step = 0.0f,
                       float step_fast = 0.0f, const char* fmt = "%.3f") {
    ::gui::form_label(m.get());
    return ImGui::InputFloat(detail::label("", m.id), v, step, step_fast, fmt);
}
inline bool InputText(const Msg& m, std::string* v,
                      ImGuiInputTextFlags flags = 0) {
    ::gui::form_label(m.get());
    return ImGui::InputText(detail::label("", m.id), v, flags);
}
inline bool InputTextWithHint(const Msg& m, const Msg& hint, std::string* v,
                              ImGuiInputTextFlags flags = 0) {
    ::gui::form_label(m.get());
    return ImGui::InputTextWithHint(detail::label("", m.id), hint.get(), v, flags);
}

// A field whose CONTENT is English whatever the interface language is,
// because it is not read by a person: a mask prompt goes to a text encoder
// trained on English (src/app/gui/MaskPrompt.h). The label IS translated --
// it tells the user what the field is for -- but `example` is not, because it
// is an example of what to type into an English box, and translating it would
// be advice to type something that works worse.
inline bool InputTextEnglish(const Msg& m, const char* example, std::string* v,
                             ImGuiInputTextFlags flags = 0) {
    ::gui::form_label(m.get());
    return ImGui::InputTextWithHint(detail::label("", m.id), example, v, flags);
}
inline bool InputTextEnglishRaw(const char* id, const char* example,
                                std::string* v,
                                ImGuiInputTextFlags flags = 0) {
    id = detail::field_id(id);
    return ImGui::InputTextWithHint(id, example, v, flags);
}

// Unlabelled fields ("##outdir"): no text to translate, but they still go
// through here so the lint does not have to special-case them.
inline bool InputTextRaw(const char* id, std::string* v,
                         ImGuiInputTextFlags flags = 0) {
    id = detail::field_id(id);
    return ImGui::InputText(id, v, flags);
}
inline bool InputTextWithHintRaw(const char* id, const Msg& hint,
                                 std::string* v,
                                 ImGuiInputTextFlags flags = 0) {
    id = detail::field_id(id);
    return ImGui::InputTextWithHint(id, hint.get(), v, flags);
}
inline bool InputFloatRaw(const char* id, float* v, const char* fmt) {
    id = detail::field_id(id);
    return ImGui::InputFloat(id, v, 0.0f, 0.0f, fmt);
}
inline bool InputFloatRaw(const char* id, float* v, float step, float step_fast,
                          const char* fmt, ImGuiInputTextFlags flags = 0) {
    id = detail::field_id(id);
    return ImGui::InputFloat(id, v, step, step_fast, fmt, flags);
}
inline bool InputDoubleRaw(const char* id, double* v, double step,
                           double step_fast, const char* fmt) {
    id = detail::field_id(id);
    return ImGui::InputDouble(id, v, step, step_fast, fmt);
}
inline bool InputInt2Raw(const char* id, int v[2], ImGuiInputTextFlags flags = 0) {
    id = detail::field_id(id);
    return ImGui::InputInt2(id, v, flags);
}
inline bool InputInt2(const Msg& m, int v[2], ImGuiInputTextFlags flags = 0) {
    ::gui::form_label(m.get());
    return ImGui::InputInt2(detail::label("", m.id), v, flags);
}
inline bool InputDouble(const Msg& m, double* v, const char* fmt) {
    ::gui::form_label(m.get());
    return ImGui::InputDouble(detail::label("", m.id), v, 0.0, 0.0, fmt);
}
inline bool DragFloatRaw(const char* id, float* v, float speed, float lo,
                         float hi, const char* fmt) {
    id = detail::field_id(id);
    return ImGui::DragFloat(id, v, speed, lo, hi, fmt);
}
inline bool DragFloat3Raw(const char* id, float v[3], float speed, const char* fmt) {
    id = detail::field_id(id);
    return ImGui::DragFloat3(id, v, speed, 0.0f, 0.0f, fmt);
}
// Doubles, for coordinates a geo-referenced model puts beyond float's reach.
inline bool DragDoubleNRaw(const char* id, double* v, int n, float speed, double lo,
                           double hi, const char* fmt) {
    id = detail::field_id(id);
    return ImGui::DragScalarN(id, ImGuiDataType_Double, v, n, speed, &lo, &hi, fmt);
}
inline bool InputTextHintBufRaw(const char* id, const Msg& hint, char* buf,
                                size_t buf_size) {
    id = detail::field_id(id);
    return ImGui::InputTextWithHint(id, hint.get(), buf, buf_size);
}
// A box for text the CALLER sizes, because it grows with what is in it.
inline bool InputTextMultilineRaw(const char* id, std::string* v,
                                  const ImVec2& size,
                                  ImGuiInputTextFlags flags = 0) {
    return ImGui::InputTextMultiline(id, v, size, flags);
}
// The example an empty multi-line box shows: ImGui draws a hint for the
// one-line field and not for this one, so it is drawn where that one's goes.
inline void hint_over_last_item_raw(const char* example) {
    const ImVec2 at = ImGui::GetItemRectMin();
    const ImVec2 pad = ImGui::GetStyle().FramePadding;
    ImGui::GetWindowDrawList()->AddText(
        ImVec2(at.x + pad.x, at.y + pad.y),
        ImGui::GetColorU32(ImGuiCol_TextDisabled), example);
}

// ---------------------------------------------------------------------------
// Tables
// ---------------------------------------------------------------------------
// Only the column headers carry text; BeginTable / TableNextRow /
// TableNextColumn / TableHeadersRow do not, and are called directly.

inline void TableSetupColumn(const Msg& m, ImGuiTableColumnFlags flags = 0,
                             float width = 0.0f) {
    ImGui::TableSetupColumn(detail::label(m), flags, width);
}
// A column whose heading is a glyph or a number ("#"), not a word.
inline void TableSetupColumnRaw(const char* s, ImGuiTableColumnFlags flags = 0,
                                float width = 0.0f) {
    ImGui::TableSetupColumn(s, flags, width);
}

// ---------------------------------------------------------------------------
// Progress
// ---------------------------------------------------------------------------

namespace detail {

// The fill between x0 and x1 of the bar lo..hi, coloured by where each part
// lies on the whole bar: the first of `stops` at the start, the last at the end.
inline void spectrum_fill(ImDrawList* dl, ImVec2 lo, ImVec2 hi, float x0, float x1, float r,
                          const ImVec4* stops = ::gui::kSpectrum) {
    if (x1 <= x0) return;
    const float w = std::max(1.0f, hi.x - lo.x);
    auto col = [&](float x) { return ImGui::GetColorU32(::gui::spectrum_at((x - lo.x) / w, stops)); };
    if (x1 - x0 <= 2.0f * r) {
        // Too thin for its own corners: the start cap, cut at x1, keeps the track's curve.
        dl->PushClipRect(ImVec2(x0, lo.y), ImVec2(x1, hi.y), true);
        dl->AddRectFilled(ImVec2(x0, lo.y), ImVec2(x0 + 2.0f * r, hi.y), col(x1), r);
        dl->PopClipRect();
        return;
    }
    dl->AddRectFilled(ImVec2(x0, lo.y), ImVec2(x0 + 2.0f * r, hi.y), col(x0), r,
                      ImDrawFlags_RoundCornersLeft);
    dl->AddRectFilled(ImVec2(x1 - 2.0f * r, lo.y), ImVec2(x1, hi.y), col(x1), r,
                      ImDrawFlags_RoundCornersRight);
    const float a = x0 + r, b = x1 - r;
    constexpr int kSteps = 3;
    for (int i = 0; i < kSteps; i++) {
        const float s0 = lo.x + w * (float)i / kSteps, s1 = lo.x + w * (float)(i + 1) / kSteps;
        const float u0 = std::max(a, s0), u1 = std::min(b, s1);
        if (u1 <= u0) continue;
        dl->AddRectFilledMultiColor(ImVec2(u0, lo.y), ImVec2(u1, hi.y), col(u0), col(u1),
                                    col(u1), col(u0));
    }
}

// ImGui::ProgressBar's sizing and animation, filled with the spectrum and
// captioned in the middle.
inline void progress_bar(float fraction, const ImVec2& size_arg, const char* overlay) {
    const ImGuiStyle& st = ImGui::GetStyle();
    ImVec2 size = size_arg;
    if (size.x == 0.0f) size.x = ImGui::CalcItemWidth();
    else if (size.x < 0.0f) size.x = std::max(4.0f, ImGui::GetContentRegionAvail().x + size.x);
    if (size.y <= 0.0f) size.y = ImGui::GetFontSize() + st.FramePadding.y * 2.0f;
    const ImVec2 lo = ImGui::GetCursorScreenPos(), hi(lo.x + size.x, lo.y + size.y);
    ImGui::Dummy(size);
    if (!ImGui::IsItemVisible()) return;
    float n0 = 0.0f, n1 = fraction == fraction ? std::clamp(fraction, 0.0f, 1.0f) : 0.0f;
    if (fraction < 0.0f) {
        const float fill = 0.2f;
        n0 = std::fmod(-fraction, 1.0f) * (1.0f + fill) - fill;
        n1 = std::clamp(n0 + fill, 0.0f, 1.0f);
        n0 = std::clamp(n0, 0.0f, 1.0f);
    }
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float r = std::min(st.FrameRounding, 0.5f * size.y);
    dl->AddRectFilled(lo, hi, ImGui::GetColorU32(ImGuiCol_FrameBg), r);
    spectrum_fill(dl, lo, hi, lo.x + n0 * size.x, lo.x + n1 * size.x, r);
    char percent[16];
    if (!overlay && fraction >= 0.0f) {
        std::snprintf(percent, sizeof percent, "%.0f%%", n1 * 100.0f + 0.01f);
        overlay = percent;
    }
    if (!overlay || !*overlay) return;
    const ImVec2 ts = ImGui::CalcTextSize(overlay);
    const ImVec2 at(std::max(lo.x + st.FramePadding.x, lo.x + 0.5f * (size.x - ts.x)),
                    lo.y + 0.5f * (size.y - ts.y));
    dl->PushClipRect(lo, hi, true);
    const ImVec4 halo = ::gui::light_theme() ? ImVec4(1, 1, 1, 0.6f) : ImVec4(0, 0, 0, 0.55f);
    dl->AddText(ImVec2(at.x, at.y + 1.0f), ImGui::GetColorU32(halo), overlay);
    dl->AddText(at, ImGui::GetColorU32(ImGuiCol_Text), overlay);
    dl->PopClipRect();
}

}  // namespace detail

inline void ProgressBar(float frac, const ImVec2& size, const Msg& m) {
    detail::progress_bar(frac, size, m.get());
}
inline void ProgressBar(float frac, const ImVec2& size, const Msg& m,
                        std::initializer_list<Arg> a) {
    detail::progress_bar(frac, size, format(m, a).c_str());
}
inline void ProgressBarRaw(float frac, const ImVec2& size, const char* overlay) {
    detail::progress_bar(frac, size, overlay);
}
// A curve with round joins. AddPolyline mitres every join, which on a noisy
// curve throws spikes up to ten line widths past a sharp turn. For an opaque `col`.
inline void StrokeCurve(ImDrawList* dl, const ImVec2* pts, int count, ImU32 col, float th) {
    for (int i = 1; i < count; i++) dl->AddPolyline(&pts[i - 1], 2, col, th);
    for (int i = 1; i + 1 < count; i++) dl->AddCircleFilled(pts[i], th * 0.5f, col);
}
// A second series on the same axes, drawn as dots in `col`; `marked` as a cross.
struct PlotOverlay {
    const float* xs = nullptr;
    const float* ys = nullptr;
    int count = 0;
    ImU32 col = 0;
    int marked = -1;
};

inline void DrawCross(ImDrawList* dl, ImVec2 c, float r, ImU32 col, float th) {
    dl->AddLine(ImVec2(c.x - r, c.y - r), ImVec2(c.x + r, c.y + r), col, th);
    dl->AddLine(ImVec2(c.x - r, c.y + r), ImVec2(c.x + r, c.y - r), col, th);
}

// The point nearest `mx` across, if closer than `within` pixels; else -1.
inline int NearestAcross(const std::vector<ImVec2>& pts, float mx, float within = FLT_MAX) {
    int hit = -1;
    for (int i = 0; i < (int)pts.size(); i++) {
        const float d = std::fabs(pts[(size_t)i].x - mx);
        if (d < within) { within = d; hit = i; }
    }
    return hit;
}

// ImGui's PlotLines tooltips BOTH ends of the hovered segment and offers no way
// to change that, and it spaces points by index. `xs` carries the x of each
// sample -- the training step -- so the axis means elapsed training, not order.
inline void PlotLinesRaw(const float* xs, const float* ys, int count,
                         const ImVec2& size, bool log_y, const PlotOverlay& over = {}) {
    const ImGuiStyle& st = ImGui::GetStyle();
    ImVec2 frame = size;
    if (frame.x <= 0.0f) frame.x = ImGui::GetContentRegionAvail().x + frame.x;
    if (frame.y <= 0.0f) frame.y = ImGui::GetFrameHeight() + frame.y;
    if (frame.x < 1.0f) frame.x = 1.0f;
    if (frame.y < 1.0f) frame.y = 1.0f;

    const ImVec2 lo = ImGui::GetCursorScreenPos();
    const ImVec2 hi(lo.x + frame.x, lo.y + frame.y);
    ImGui::Dummy(frame);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(lo, hi, ImGui::GetColorU32(ImGuiCol_FrameBg),
                      st.FrameRounding);
    if (st.FrameBorderSize > 0.0f)
        dl->AddRect(lo, hi, ImGui::GetColorU32(ImGuiCol_Border),
                    st.FrameRounding, 0, st.FrameBorderSize);
    if (count < 2) return;

    float y_lo = FLT_MAX, y_hi = -FLT_MAX;
    auto extend = [&](const float* v, int n) {
        for (int i = 0; i < n; i++) {
            float yi = log_y ? std::log(v[i]) : v[i];
            if (yi != yi || std::isinf(yi)) continue;   // NaN, as PlotEx does
            if (yi < y_lo) y_lo = yi;
            if (yi > y_hi) y_hi = yi;
        }
    };
    extend(ys, count);
    extend(over.ys, over.count);
    if (y_lo > y_hi) return;
    // A run that has not moved off its first step yet has no x extent to
    // spread over; index spacing is the only thing left to draw it by.
    const float x_lo = xs[0], x_hi = xs[count - 1];
    const bool by_x = x_hi > x_lo;

    const ImVec2 in_lo(lo.x + st.FramePadding.x, lo.y + st.FramePadding.y);
    const ImVec2 in_hi(hi.x - st.FramePadding.x, hi.y - st.FramePadding.y);
    if (in_hi.x <= in_lo.x || in_hi.y <= in_lo.y) return;
    const float inv_y = (y_hi > y_lo) ? 1.0f / (y_hi - y_lo) : 0.0f;
    const float inv_x = by_x ? 1.0f / (x_hi - x_lo) : 0.0f;
    auto point_at = [&](float x, float y, int i) {
        float yi = log_y ? std::log(y) : y;
        const float v = (yi == yi && !std::isinf(yi)) ? yi : y_lo;
        const float tx = by_x ? std::clamp((x - x_lo) * inv_x, 0.0f, 1.0f)
                              : (float)i / (float)(count - 1);
        const float ty = 1.0f - (v - y_lo) * inv_y;
        return ImVec2(in_lo.x + tx * (in_hi.x - in_lo.x),
                      in_lo.y + ty * (in_hi.y - in_lo.y));
    };

    static thread_local std::vector<ImVec2> pts, over_pts;
    pts.clear();
    pts.reserve((size_t)count);
    for (int i = 0; i < count; i++) pts.push_back(point_at(xs[i], ys[i], i));
    const ImU32 col = ImGui::GetColorU32(ImGuiCol_PlotLines);
    const float th = gui::px(1.5f);
    StrokeCurve(dl, pts.data(), count, col, th);
    over_pts.clear();
    for (int i = 0; i < over.count; i++)
        over_pts.push_back(point_at(over.xs[i], over.ys[i], count - 1));
    for (int i = 0; i < over.count; i++)
        if (i == over.marked) DrawCross(dl, over_pts[(size_t)i], th * 2.6f, over.col, th * 1.2f);
        else dl->AddCircleFilled(over_pts[(size_t)i], th * 1.4f, over.col);

    if (!ImGui::IsItemHovered()) return;
    const float mx = ImGui::GetIO().MousePos.x;
    if (mx < in_lo.x || mx > in_hi.x) return;
    const int hit = NearestAcross(pts, mx);
    // An overlay dot wins within a few pixels: it is sparse, the curve is not.
    if (const int o = NearestAcross(over_pts, mx, gui::px(4.0f)); o >= 0) {
        dl->AddCircleFilled(over_pts[(size_t)o], th * 2.2f, over.col);
        ImGui::SetTooltip("%d: %.4g", (int)over.xs[o], (double)over.ys[o]);
        return;
    }
    dl->AddCircleFilled(pts[(size_t)hit], th * 1.4f,
                        ImGui::GetColorU32(ImGuiCol_PlotLinesHovered));
    ImGui::SetTooltip("%d: %.4g", (int)xs[hit], (double)ys[hit]);
}

}  // namespace ui
