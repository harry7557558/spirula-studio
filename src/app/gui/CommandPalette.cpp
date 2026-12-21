// CommandPalette.cpp -- see CommandPalette.h.

#include "app/gui/CommandPalette.h"

#include "app/gui/Layout.h"
#include "app/gui/Ui.h"
#include "i18n/catalog/Gui.h"

#include <algorithm>
#include <cfloat>
#include <cstring>

namespace msg = spirula::i18n::msg::gui;

namespace gui {

namespace {

std::string fold(const std::string& s) {
    std::string o = s;
    for (char& c : o)
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return o;
}

// 0: no match. Higher is better: the start of the name, then the start of a
// word, then anywhere. Every word of the query has to be found.
int score(const PaletteEntry& e, const std::string& query) {
    const std::string name = fold(e.name), also = fold(e.also), q = fold(query);
    int best = 3;
    size_t i = 0;
    bool any = false;
    while (i < q.size()) {
        while (i < q.size() && q[i] == ' ') i++;
        size_t j = i;
        while (j < q.size() && q[j] != ' ') j++;
        if (j == i) break;
        const std::string w = q.substr(i, j - i);
        any = true;
        int s = 0;
        for (const std::string* h : {&name, &also}) {
            const size_t at = h->find(w);
            if (at == std::string::npos) continue;
            const bool word_start = at == 0 || (*h)[at - 1] == ' ' || (*h)[at - 1] == '/';
            s = std::max(s, at == 0 ? 3 : word_start ? 2 : 1);
        }
        if (s == 0) return 0;
        best = std::min(best, s);
        i = j;
    }
    return any ? best : 1;
}

}  // namespace

std::string chord_label(ImGuiKeyChord chord) {
    const ImGuiKey key = ImGuiKey(chord & ~ImGuiMod_Mask_);
    std::string k;
    switch (key) {
        case ImGuiKey_Comma:      k = ","; break;
        case ImGuiKey_Period:     k = "."; break;
        case ImGuiKey_Slash:      k = "/"; break;
        case ImGuiKey_Space:      k = msg::key_space.get(); break;
        case ImGuiKey_LeftArrow:  k = "\xE2\x86\x90"; break;
        case ImGuiKey_RightArrow: k = "\xE2\x86\x92"; break;
        case ImGuiKey_UpArrow:    k = "\xE2\x86\x91"; break;
        case ImGuiKey_DownArrow:  k = "\xE2\x86\x93"; break;
        case ImGuiKey_Escape:     k = "Esc"; break;
        default:                  k = ImGui::GetKeyName(key); break;
    }
#ifdef __APPLE__
    // ImGui's Ctrl is the Command key here.
    std::string m;
    if (chord & ImGuiMod_Super) m += "\xE2\x8C\x83";   // ⌃
    if (chord & ImGuiMod_Alt) m += "\xE2\x8C\xA5";     // ⌥
    if (chord & ImGuiMod_Shift) m += "\xE2\x87\xA7";   // ⇧
    if (chord & ImGuiMod_Ctrl) m += "\xE2\x8C\x98";    // ⌘
    return m + k;
#else
    std::string m;
    if (chord & ImGuiMod_Ctrl) m += ctrl_key_label() + "+";
    if (chord & ImGuiMod_Shift) m += "Shift+";
    if (chord & ImGuiMod_Alt) m += "Alt+";
    if (chord & ImGuiMod_Super) m += "Super+";
    return m + k;
#endif
}

std::string ctrl_key_label() {
#ifdef __APPLE__
    return "\xE2\x8C\x98";   // ⌘
#else
    return msg::key_ctrl.get();
#endif
}

void CommandPalette::draw(const std::vector<PaletteEntry>& all) {
    const char* id = "##palette";
    const bool opening = _want_open;
    if (_want_open) {
        _want_open = false;
        _query.clear();
        _sel = 0;
        _focus = true;
        ImGui::OpenPopup(id);
    }

    // What the query keeps, best first; with no query, the commands in
    // their own order and then a few recent items.
    std::vector<int> shown;
    {
        std::vector<std::pair<int, int>> hits;
        int recent = 0;
        for (int i = 0; i < (int)all.size(); i++) {
            const int s = score(all[i], _query);
            if (!s) continue;
            if (all[i].recent && ++recent > (_query.empty() ? 5 : 8)) continue;
            hits.push_back({s, i});
        }
        std::stable_sort(hits.begin(), hits.end(), [&](const auto& a, const auto& b) {
            if (all[a.second].recent != all[b.second].recent) return !all[a.second].recent;
            return a.first > b.first;
        });
        for (const auto& h : hits) shown.push_back(h.second);
    }

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float w = std::min(px(640.0f), vp->WorkSize.x * 0.9f);
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + 0.5f * vp->WorkSize.x,
                                   vp->WorkPos.y + 0.14f * vp->WorkSize.y),
                            ImGuiCond_Always, ImVec2(0.5f, 0.0f));
    ImGui::SetNextWindowSizeConstraints(ImVec2(w, 0.0f), ImVec2(w, FLT_MAX));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(px(kSpaceS), px(kSpaceS)));
    ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, corner_px(14.0f));
    const bool up = ui::BeginPopupModalRaw(id, nullptr,
                                           ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove |
                                               ImGuiWindowFlags_NoSavedSettings |
                                               ImGuiWindowFlags_AlwaysAutoResize |
                                               ImGuiWindowFlags_NoScrollbar |
                                               ImGuiWindowFlags_NoNavInputs);
    ImGui::PopStyleVar(2);
    _open = up;
    if (!up) return;

    const PaletteEntry* chosen = nullptr;
    // Esc, the same keys again, or a click outside it. Not on the frame that
    // opened it: that frame's key or click was the one asking for it.
    bool close = false;
    if (!opening) {
        close = ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
                ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_K);
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
            !ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows |
                                    ImGuiHoveredFlags_AllowWhenBlockedByActiveItem))
            close = true;
    }

    // The search field: an icon, and a frameless field a step larger than body text.
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float field_h = px(40.0f);
    {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float is = std::round(ImGui::GetFontSize() * 1.2f);
        draw_icon(dl, Icon::Search, ImVec2(p.x + px(10.0f), p.y + 0.5f * (field_h - is)), is,
                  ImGui::GetColorU32(kTextHint));
        ImGui::SetCursorScreenPos(ImVec2(p.x + px(10.0f) + is + px(6.0f), p.y));
        ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 1.12f);
        const float pad_y = std::max(0.0f, 0.5f * (field_h - ImGui::GetFontSize()));
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(px(6.0f), pad_y));
        ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_FrameBgActive, ImVec4(0, 0, 0, 0));
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (_focus) {
            ImGui::SetKeyboardFocusHere();
            _focus = false;
        }
        if (ui::InputTextWithHintRaw("##q", msg::palette_hint, &_query)) {
            _sel = 0;
            _scroll = true;
        }
        ImGui::PopStyleColor(3);
        ImGui::PopStyleVar();
        ImGui::PopFont();
        const ImVec2 a(ImGui::GetWindowPos().x, ImGui::GetItemRectMax().y + px(kSpaceXs));
        dl->AddLine(a, ImVec2(a.x + ImGui::GetWindowWidth(), a.y), ImGui::GetColorU32(kLine));
        ImGui::Dummy(ImVec2(0.0f, px(kSpaceXs)));
    }

    const int n = (int)shown.size();
    if (n) {
        if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) _sel = (_sel + 1) % n, _scroll = true;
        if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) _sel = (_sel + n - 1) % n, _scroll = true;
        if (ImGui::IsKeyPressed(ImGuiKey_PageDown)) _sel = std::min(n - 1, _sel + 8), _scroll = true;
        if (ImGui::IsKeyPressed(ImGuiKey_PageUp)) _sel = std::max(0, _sel - 8), _scroll = true;
        _sel = std::clamp(_sel, 0, n - 1);
        if (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)) {
            if (all[shown[_sel]].enabled) chosen = &all[shown[_sel]];
        }
    }

    const float row_h = std::round(ImGui::GetFontSize() * 2.3f);
    const float head_h = std::round(ImGui::GetFontSize() * 1.9f);
    bool has_recent = false;
    for (int i : shown) has_recent |= all[i].recent;
    const float list_h = std::min(9.5f * row_h, n * row_h + (has_recent ? head_h : 0.0f));
    if (!n) {
        ImGui::Dummy(ImVec2(0.0f, px(kSpaceS)));
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + px(kSpaceM));
        ui::TextDisabled(msg::palette_empty);
        ImGui::Dummy(ImVec2(0.0f, px(kSpaceS)));
    } else {
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 0.0f));
        ImGui::BeginChild("##hits", ImVec2(0.0f, list_h), ImGuiChildFlags_None,
                          ImGuiWindowFlags_NoNavInputs);
        ImDrawList* ldl = ImGui::GetWindowDrawList();
        const float width = ImGui::GetContentRegionAvail().x;
        const bool mouse_moved = ImGui::GetIO().MouseDelta.x != 0.0f || ImGui::GetIO().MouseDelta.y != 0.0f;
        bool header_done = false;
        for (int k = 0; k < n; k++) {
            const PaletteEntry& e = all[shown[k]];
            if (e.recent && !header_done) {
                header_done = true;
                const ImVec2 p = ImGui::GetCursorScreenPos();
                ImGui::Dummy(ImVec2(width, head_h));
                ldl->AddText(ImVec2(p.x + px(10.0f), p.y + head_h - ImGui::GetFontSize() - px(4.0f)),
                             ImGui::GetColorU32(kTextHint), msg::home_recent.get());
            }
            ImGui::PushID(k);
            const ImVec2 p = ImGui::GetCursorScreenPos();
            ui::InvisibleButtonRaw("##row", ImVec2(width, row_h));
            const bool hovered = ImGui::IsItemHovered();
            if (hovered && mouse_moved) _sel = k;
            if (ImGui::IsItemClicked() && e.enabled) chosen = &e;
            if (k == _sel && _scroll) {
                ImGui::SetScrollHereY();
                _scroll = false;
            }
            const ImVec2 q(p.x + width, p.y + row_h);
            if (k == _sel) {
                ldl->AddRectFilled(p, q, ImGui::GetColorU32(kAccentSoft), corner_px(8.0f));
                ldl->AddRectFilled(ImVec2(p.x, p.y + px(8.0f)), ImVec2(p.x + px(3.0f), q.y - px(8.0f)),
                                   ImGui::GetColorU32(kAccentText), corner_px(2.0f));
            }
            const float alpha = e.enabled ? 1.0f : 0.45f;
            const float is = std::round(ImGui::GetFontSize() * 1.15f);
            const float cy = p.y + 0.5f * row_h;
            draw_icon(ldl, e.icon, ImVec2(p.x + px(12.0f), cy - 0.5f * is), is,
                      ImGui::GetColorU32(fade(k == _sel ? kAccentText : kTextSecondary, alpha)));
            // The right side: key caps, a check, or a note.
            float right = q.x - px(10.0f);
            if (e.chord) {
                const std::string cap = chord_label(e.chord);
                const ImVec2 cs = ui::KeyCapSize(cap.c_str());
                right -= cs.x;
                ui::DrawKeyCap(ldl, ImVec2(right, cy - 0.5f * cs.y), cap.c_str());
                right -= px(kSpaceS);
            }
            if (e.checked) {
                const float cs = std::round(ImGui::GetFontSize());
                right -= cs;
                draw_icon(ldl, Icon::Check, ImVec2(right, cy - 0.5f * cs), cs, ImGui::GetColorU32(kOk));
                right -= px(kSpaceS);
            }
            if (!e.note.empty()) {
                const float tw = ImGui::CalcTextSize(e.note.c_str()).x;
                right -= tw;
                ldl->AddText(ImVec2(right, cy - 0.5f * ImGui::GetFontSize()),
                             ImGui::GetColorU32(fade(kTextHint, alpha)), e.note.c_str());
                right -= px(kSpaceS);
            }
            const float x0 = p.x + px(12.0f) + is + px(10.0f);
            const std::string name = elide_middle(e.name, std::max(px(40.0f), right - x0));
            ldl->AddText(ImVec2(x0, cy - 0.5f * ImGui::GetFontSize()),
                         ImGui::GetColorU32(fade(kText, alpha)), name.c_str());
            ImGui::PopID();
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
    }

    if (chosen || close) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
    if (chosen) {
        _open = false;
        const std::function<void()> run = chosen->run;
        if (run) run();
    } else if (close) {
        _open = false;
    }
}

}  // namespace gui
