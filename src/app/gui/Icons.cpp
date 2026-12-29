// Icons.cpp -- see Icons.h.

#include "app/gui/Icons.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <vector>

namespace gui {

namespace {

// Each icon is SVG path data, plus two shorthands this parser adds:
// `O cx cy r` is a circle and `R x y w h r` a rounded rectangle.
const char* const kPaths[(int)Icon::Count] = {
    /* Home */ "M3 10.5 12 3l9 7.5V20a1 1 0 0 1-1 1h-5v-6H9v6H4a1 1 0 0 1-1-1z",
    /* Dataset */ "R3 7 14 12 2 M7 7V5a1 1 0 0 1 1-1h12a1 1 0 0 1 1 1v10a1 1 0 0 1-1 1h-3"
                  " M3 16l4-4 3 3 2-2 5 5",
    /* Train */ "M3 12h4l3-8 4 16 3-8h4",
    /* Viewer */ "M12 2.5 3.5 7v10l8.5 4.5 8.5-4.5V7z M3.5 7l8.5 4.5L20.5 7 M12 11.5v10",
    /* Mesh */ "M12 3.5 3 20h18z M7.5 11.7h9 M12 20l-4.5-8.3 M12 20l4.5-8.3",
    /* Batch */ "M12 3l-9 5 9 5 9-5z M3 12l9 5 9-5 M3 16l9 5 9-5",
    /* Settings */ "M4 6h9.8 M18.2 6H20 O16 6 2.2 M4 12h3.8 M12.2 12H20 O10 12 2.2"
                   " M4 18h11.8 O18 18 2.2",
    /* Back */ "M19 12H5 M11 6l-6 6 6 6",
    /* Forward */ "M5 12h14 M13 6l6 6-6 6",
    /* Up */ "M12 19V5 M6 11l6-6 6 6",
    /* Down */ "M12 5v14 M6 13l6 6 6-6",
    /* ChevronDown */ "M6 9l6 6 6-6",
    /* ChevronRight */ "M9 6l6 6-6 6",
    /* ChevronLeft */ "M15 6l-6 6 6 6",
    /* ChevronUp */ "M6 15l6-6 6 6",
    /* Play */ "M7 4.5v15l12-7.5z",
    /* Pause */ "M8.5 5v14 M15.5 5v14",
    /* Stop */ "R6 6 12 12 2",
    /* Record */ "O12 12 6",
    /* Resume */ "M4 12a8 8 0 1 0 2.6-5.9 M4 4v5h5 M10.5 9l4.5 3-4.5 3z",
    /* Folder */ "M3 7a2 2 0 0 1 2-2h4l2 2.5h8a2 2 0 0 1 2 2V18a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2z",
    /* File */ "M6 3h8l4 4v14H6z M14 3v4h4",
    /* Save */ "M5 4h11l3 3v13H5z M8 4v5h7 M8 20v-6h8v6",
    /* Download */ "M12 4v11 M7 10.5l5 5 5-5 M4 20h16",
    /* Upload */ "M12 16V5 M7 9.5l5-5 5 5 M4 20h16",
    /* Trash */ "M4 7h16 M9 7V4h6v3 M6 7l1 13h10l1-13 M10 11v5 M14 11v5",
    /* Copy */ "R8 8 12 12 2 M16 8V5a1 1 0 0 0-1-1H5a1 1 0 0 0-1 1v10a1 1 0 0 0 1 1h3",
    /* Link */ "M8 16l8-8 M9 8h7v7",
    /* Plus */ "M12 5v14 M5 12h14",
    /* Minus */ "M5 12h14",
    /* Close */ "M6 6l12 12 M18 6L6 18",
    /* Check */ "M5 12.5l4.5 4.5L19 7.5",
    /* Search */ "O11 11 6.5 M20 20l-4.3-4.3",
    /* Filter */ "M4 5h16l-6 7.5V19l-4-2v-4.5z",
    /* Dots */ "O5.5 12 1 O12 12 1 O18.5 12 1",
    /* Menu */ "M4 7h16 M4 12h16 M4 17h16",
    /* Info */ "O12 12 9 M12 11v5.5 M12 7.6v.4",
    /* Warning */ "M12 4L2.8 19.5h18.4z M12 10v4.5 M12 16.8v.4",
    /* Error */ "O12 12 9 M9 9l6 6 M15 9l-6 6",
    /* Help */ "O12 12 9 M9.6 9.4a2.5 2.5 0 1 1 3.6 2.3c-.8.5-1.2 1-1.2 1.9 M12 16.8v.4",
    /* Clock */ "O12 12 9 M12 7v5l3.2 2",
    /* Camera */ "M4 8h3l1.5-2.5h7L17 8h3v11H4z O12 13.2 3.2",
    /* Screenshot */ "M4 9V5h4 M16 5h4v4 M20 15v4h-4 M8 19H4v-4 O12 12 3",
    /* Film */ "R3 5 18 14 2 M7.5 5v14 M16.5 5v14 M3 9.7h4.5 M3 14.3h4.5 M16.5 9.7H21"
               " M16.5 14.3H21",
    /* Image */ "R3 5 18 14 2 M3 16l5-5 4 4 3-3 6 6 O15.5 9.5 1.5",
    /* Grid */ "R4 4 16 16 2 M4 12h16 M12 4v16",
    /* Reset */ "M4 12a8 8 0 1 0 2.6-5.9 M4 4v5h5",
    /* Eye */ "M2.5 12c2.5-4.3 5.7-6.5 9.5-6.5s7 2.2 9.5 6.5c-2.5 4.3-5.7 6.5-9.5 6.5"
              "s-7-2.2-9.5-6.5z O12 12 3",
    /* EyeOff */ "M2.5 12c2.5-4.3 5.7-6.5 9.5-6.5s7 2.2 9.5 6.5c-2.5 4.3-5.7 6.5-9.5 6.5"
                 "s-7-2.2-9.5-6.5z O12 12 3 M4 4l16 16",
    /* Target */ "O12 12 8 O12 12 2.5 M12 2v3 M12 19v3 M2 12h3 M19 12h3",
    /* Pencil */ "M4 20l1-4L16 5l3 3L8 19z M14 7l3 3",
    /* Mask */ "O12 12 8.5 M12 3.5v17 M12 8h7.5 M12 12h8.5 M12 16h7.5",
    /* Region */ "M6 3v15h15 M3 6h15v15",
    /* Partition */ "R3.5 3.5 7 7 1.5 R13.5 3.5 7 7 1.5 R3.5 13.5 7 7 1.5 R13.5 13.5 7 7 1.5",
    /* Points */ "O6 7 1.3 O12 5 1.3 O18 8 1.3 O8 13 1.3 O15 13 1.3 O5 18 1.3 O12 19 1.3"
                 " O19 17 1.3",
    /* Layers */ "M12 3l-9 5 9 5 9-5z M3 12l9 5 9-5 M3 16l9 5 9-5",
    /* Ruler */ "M3 16L16 3l5 5L8 21z M7.5 11.5l2 2 M10.5 8.5l2 2 M13.5 5.5l2 2",
    /* Marker */ "M12 21c-4-4.5-6-7.6-6-10.5a6 6 0 0 1 12 0c0 2.9-2 6-6 10.5z O12 10.5 2.2",
    /* Move */ "M12 3v18 M3 12h18 M9 6l3-3 3 3 M9 18l3 3 3-3 M6 9l-3 3 3 3 M18 9l3 3-3 3",
    /* Rotate */ "M20 12a8 8 0 1 1-2.6-5.9 M20 4v5h-5",
    /* Scale */ "M4 20h7 M4 20v-7 M4 20L20 4 M13 4h7v7",
    /* Chip */ "R6 6 12 12 2 M9.5 2.5V6 M14.5 2.5V6 M9.5 18v3.5 M14.5 18v3.5 M2.5 9.5H6"
               " M2.5 14.5H6 M18 9.5h3.5 M18 14.5h3.5",
    /* Memory */ "R3 7 18 10 1.5 M7 11v2 M11 11v2 M15 11v2 M6 17v3 M10 17v3 M14 17v3 M18 17v3",
    /* Terminal */ "R3 5 18 14 2 M7.5 10l3 2.5-3 2.5 M13 15h3.5",
    /* Globe */ "O12 12 9 M3 12h18 M12 3c3 3.2 3 14.8 0 18 M12 3c-3 3.2-3 14.8 0 18",
    /* Undo */ "M8 5L4 9l4 4 M4 9h10a5 5 0 0 1 0 10h-3",
    /* Redo */ "M16 5l4 4-4 4 M20 9H10a5 5 0 0 0 0 10h3",
    /* Lock */ "R5 11 14 9 2 M8 11V8a4 4 0 0 1 8 0v3",
    /* Unlock */ "R5 11 14 9 2 M8 11V8a4 4 0 0 1 7.5-2",
    /* Pin */ "M9 4h6l-1 6 3 3H7l3-3z M12 13v7",
    /* Sparkle */ "M12 3l1.8 5.2L19 10l-5.2 1.8L12 17l-1.8-5.2L5 10l5.2-1.8z M19 16v4 M17 18h4",
    /* Bell */ "M6 9a6 6 0 0 1 12 0c0 6 2.5 8 2.5 8h-17S6 15 6 9z M10 20.5a2.2 2.2 0 0 0 4 0",
    /* SkipBack */ "M6 5v14 M18 6l-9 6 9 6z",
    /* SkipForward */ "M18 5v14 M6 6l9 6-9 6z",
    /* Pointer */ "M6 3l12 9.5-5.5 1L15.5 20l-2.5 1.2-3-6.6L6 19z",
    /* Ellipse */ "M12 5.5c4.7 0 8.5 2.9 8.5 6.5s-3.8 6.5-8.5 6.5-8.5-2.9-8.5-6.5S7.3 5.5 12 5.5z",
    /* Lasso */ "M12 4c4.7 0 8 2.5 8 5.5S16.7 15 12 15c-1.6 0-3-.3-4.2-.8 M5.4 12.6C4.5 11.7 4 10.6 4 9.5 "
                "4 6.5 7.3 4 12 4 M7.8 14.2c-1.1 1.4-1 3.6.7 4.6 1.4.8 3.2.4 3.8-.9",
    /* Polygon */ "M12 3l8.5 6.2-3.2 10H6.7L3.5 9.2z",
    /* Brush */ "M20 4l-9 9 M11 13l-2.5-.5C6 12.5 4.5 14 4.5 16.5c0 1.5-.5 2.5-1.5 3 3 .5 6-.5 7-3z",
    /* Machines */ "R9 2 6 5 1 R2 16 6 5 1 R16 16 6 5 1 M12 7v4 M5 16v-5h14v5",
    /* Monitor */ "R2 4 20 13 2 M12 17v4 M8 21h8",
    /* Server */ "R5 2 14 20 2 M5 9h14 M5 15h14 M8 6h2 M8 12h2 M8 18h2",
};

struct Subpath {
    std::vector<ImVec2> pts;
    bool closed = false;
};

constexpr float kPi = 3.14159265358979f;

void add_arc(std::vector<ImVec2>& out, ImVec2 c, float rx, float ry, float a0, float da) {
    const int n = std::max(2, (int)std::ceil(std::fabs(da) / (kPi / 14.0f)));
    for (int i = 1; i <= n; i++) {
        const float t = a0 + da * (float)i / (float)n;
        out.push_back(ImVec2(c.x + rx * std::cos(t), c.y + ry * std::sin(t)));
    }
}

// SVG's endpoint arc with no axis rotation, which is all these icons use.
void add_svg_arc(std::vector<ImVec2>& out, ImVec2 p0, float rx, float ry, bool large,
                 bool sweep, ImVec2 p1) {
    rx = std::fabs(rx);
    ry = std::fabs(ry);
    if (rx < 1e-4f || ry < 1e-4f) { out.push_back(p1); return; }
    const float dx = (p0.x - p1.x) * 0.5f, dy = (p0.y - p1.y) * 0.5f;
    const float lam = dx * dx / (rx * rx) + dy * dy / (ry * ry);
    if (lam > 1.0f) { rx *= std::sqrt(lam); ry *= std::sqrt(lam); }
    const float num = rx * rx * ry * ry - rx * rx * dy * dy - ry * ry * dx * dx;
    const float den = rx * rx * dy * dy + ry * ry * dx * dx;
    float k = den > 0.0f ? std::sqrt(std::max(0.0f, num / den)) : 0.0f;
    if (large == sweep) k = -k;
    const float cxp = k * rx * dy / ry, cyp = -k * ry * dx / rx;
    const ImVec2 c(cxp + (p0.x + p1.x) * 0.5f, cyp + (p0.y + p1.y) * 0.5f);
    const float a0 = std::atan2((dy - cyp) / ry, (dx - cxp) / rx);
    const float a1 = std::atan2((-dy - cyp) / ry, (-dx - cxp) / rx);
    float da = a1 - a0;
    if (!sweep && da > 0.0f) da -= 2.0f * kPi;
    if (sweep && da < 0.0f) da += 2.0f * kPi;
    add_arc(out, c, rx, ry, a0, da);
}

void add_cubic(std::vector<ImVec2>& out, ImVec2 p0, ImVec2 c1, ImVec2 c2, ImVec2 p1) {
    const int n = 10;
    for (int i = 1; i <= n; i++) {
        const float t = (float)i / (float)n, u = 1.0f - t;
        const float a = u * u * u, b = 3.0f * u * u * t, c = 3.0f * u * t * t, d = t * t * t;
        out.push_back(ImVec2(a * p0.x + b * c1.x + c * c2.x + d * p1.x,
                             a * p0.y + b * c1.y + c * c2.y + d * p1.y));
    }
}

std::vector<Subpath> parse(const char* s) {
    std::vector<Subpath> paths;
    ImVec2 cur(0, 0), start(0, 0), last_c2(0, 0);
    char cmd = 0, prev = 0;
    auto skip = [&] { while (*s == ' ' || *s == ',') s++; };
    auto more = [&] {
        skip();
        return *s == '-' || *s == '+' || *s == '.' || (*s >= '0' && *s <= '9');
    };
    auto num = [&] {
        skip();
        char* end = nullptr;
        const float v = std::strtof(s, &end);
        s = end;
        return v;
    };
    auto path = [&]() -> Subpath& {
        if (paths.empty()) paths.emplace_back();
        return paths.back();
    };
    auto begin = [&](ImVec2 p) {
        paths.emplace_back();
        paths.back().pts.push_back(p);
        cur = start = p;
    };
    for (;;) {
        skip();
        if (!*s) break;
        if ((*s >= 'A' && *s <= 'Z') || (*s >= 'a' && *s <= 'z')) cmd = *s++;
        else if (!cmd) break;
        const bool rel = cmd >= 'a';
        const ImVec2 o = rel ? cur : ImVec2(0, 0);
        switch (cmd) {
            case 'M': case 'm': {
                const float x = num(), y = num();
                begin(ImVec2(o.x + x, o.y + y));
                cmd = rel ? 'l' : 'L';   // further pairs are line-tos
                break;
            }
            case 'L': case 'l': {
                const float x = num(), y = num();
                cur = ImVec2(o.x + x, o.y + y);
                path().pts.push_back(cur);
                break;
            }
            case 'H': case 'h': cur.x = o.x + num(); path().pts.push_back(cur); break;
            case 'V': case 'v': cur.y = o.y + num(); path().pts.push_back(cur); break;
            case 'C': case 'c': case 'S': case 's': {
                ImVec2 c1;
                if (cmd == 'C' || cmd == 'c') {
                    const float x = num(), y = num();
                    c1 = ImVec2(o.x + x, o.y + y);
                } else {
                    const bool smooth = prev == 'C' || prev == 'c' || prev == 'S' || prev == 's';
                    c1 = smooth ? ImVec2(2 * cur.x - last_c2.x, 2 * cur.y - last_c2.y) : cur;
                }
                const float x2 = num(), y2 = num(), x = num(), y = num();
                const ImVec2 c2(o.x + x2, o.y + y2), p(o.x + x, o.y + y);
                add_cubic(path().pts, cur, c1, c2, p);
                last_c2 = c2;
                cur = p;
                break;
            }
            case 'A': case 'a': {
                const float rx = num(), ry = num();
                num();   // axis rotation, always 0 here
                const bool large = num() != 0.0f, sweep = num() != 0.0f;
                const float x = num(), y = num();
                const ImVec2 p(o.x + x, o.y + y);
                add_svg_arc(path().pts, cur, rx, ry, large, sweep, p);
                cur = p;
                break;
            }
            case 'Z': case 'z':
                path().closed = true;
                cur = start;
                cmd = 0;
                break;
            case 'O': {
                const float cx = num(), cy = num(), r = num();
                begin(ImVec2(cx + r, cy));
                add_arc(paths.back().pts, ImVec2(cx, cy), r, r, 0.0f, 2.0f * kPi);
                paths.back().pts.pop_back();   // the closing point repeats the first
                paths.back().closed = true;
                cmd = 0;
                break;
            }
            case 'R': {
                const float x = num(), y = num(), w = num(), h = num(), r = num();
                begin(ImVec2(x + r, y));
                std::vector<ImVec2>& p = paths.back().pts;
                p.push_back(ImVec2(x + w - r, y));
                add_arc(p, ImVec2(x + w - r, y + r), r, r, -kPi * 0.5f, kPi * 0.5f);
                p.push_back(ImVec2(x + w, y + h - r));
                add_arc(p, ImVec2(x + w - r, y + h - r), r, r, 0.0f, kPi * 0.5f);
                p.push_back(ImVec2(x + r, y + h));
                add_arc(p, ImVec2(x + r, y + h - r), r, r, kPi * 0.5f, kPi * 0.5f);
                p.push_back(ImVec2(x, y + r));
                add_arc(p, ImVec2(x + r, y + r), r, r, kPi, kPi * 0.5f);
                p.pop_back();
                paths.back().closed = true;
                cmd = 0;
                break;
            }
            default:
                return paths;   // not a command this subset knows
        }
        prev = cmd;
        if (cmd && !more()) cmd = 0;
    }
    return paths;
}

const std::vector<Subpath>& outline(Icon icon) {
    static std::vector<Subpath> cache[(int)Icon::Count];
    static bool parsed[(int)Icon::Count] = {};
    const int i = (int)icon;
    if (!parsed[i]) {
        cache[i] = parse(kPaths[i]);
        parsed[i] = true;
    }
    return cache[i];
}

}  // namespace

float icon_stroke(float size) {
    return std::max(1.2f, size * (1.7f / 24.0f));
}

void draw_icon(ImDrawList* dl, Icon icon, ImVec2 p, float size, ImU32 col) {
    if ((int)icon < 0 || icon >= Icon::Count || size <= 0.0f) return;
    const float k = size / 24.0f, w = icon_stroke(size);
    for (const Subpath& sp : outline(icon)) {
        if (sp.pts.size() < 2) continue;
        for (const ImVec2& q : sp.pts) dl->PathLineTo(ImVec2(p.x + q.x * k, p.y + q.y * k));
        dl->PathStroke(col, sp.closed ? ImDrawFlags_Closed : ImDrawFlags_None, w);
    }
}

}  // namespace gui
