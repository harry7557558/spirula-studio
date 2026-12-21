// frame_clock -- the `select` expression ffmpeg is handed for an adaptive plan
// (app/FrameClock.h) passes exactly the frames the clock calls candidates. A
// wrong answer here is silent: the decoder pairs the k-th picture out of
// ffmpeg with the clock's k-th candidate, so one frame too many or too few
// renames every frame after it. The expression is evaluated here by a small
// reader of its own, frame by frame, against the clock.

#include "app/FrameClock.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace {

int g_failures = 0;

void expect(bool ok, const std::string& what) {
    std::printf("%s  %s\n", ok ? "ok  " : "BAD ", what.c_str());
    if (!ok) g_failures++;
}

// The three functions and two atoms select_expr writes, as ffmpeg defines
// them: if() evaluates one branch, lt() and between() give 1 or 0.
struct Expr {
    struct Node {
        char kind = '#';   // 'i'f, 'l't, 'b'etween, 'n', or a number
        int64_t value = 0;
        int arg[3] = {-1, -1, -1};
    };
    std::vector<Node> nodes;
    int root = -1, deepest = 0;
    bool bad = false;

    explicit Expr(const std::string& text) : _s(text) {
        root = parse(1);
        if (_at != _s.size()) bad = true;
    }
    int64_t at(int64_t n) const { return eval(root, n); }

private:
    bool take(const char* word) {
        const size_t len = std::char_traits<char>::length(word);
        if (_s.compare(_at, len, word) != 0) return false;
        _at += len;
        return true;
    }
    int parse(int depth) {
        deepest = std::max(deepest, depth);
        Node d;
        if (take("if(")) d.kind = 'i';
        else if (take("lt(")) d.kind = 'l';
        else if (take("between(")) d.kind = 'b';
        else if (take("n")) d.kind = 'n';
        else {
            const size_t start = _at;
            while (_at < _s.size() && _s[_at] >= '0' && _s[_at] <= '9')
                d.value = d.value * 10 + (_s[_at++] - '0');
            if (_at == start) bad = true;
        }
        const int args = d.kind == 'l' ? 2 : d.kind == 'i' || d.kind == 'b' ? 3 : 0;
        for (int k = 0; k < args && !bad; k++) {
            d.arg[k] = parse(depth + 1);
            const char close = k + 1 < args ? ',' : ')';
            if (_at < _s.size() && _s[_at] == close) _at++;
            else bad = true;
        }
        nodes.push_back(d);
        return (int)nodes.size() - 1;
    }
    int64_t eval(int k, int64_t n) const {
        const Node& d = nodes[(size_t)k];
        if (d.kind == 'n') return n;
        if (d.kind == '#') return d.value;
        const int64_t x = eval(d.arg[0], n);
        if (d.kind == 'i') return eval(d.arg[x ? 1 : 2], n);
        if (d.kind == 'l') return x < eval(d.arg[1], n) ? 1 : 0;
        return x >= eval(d.arg[1], n) && x <= eval(d.arg[2], n) ? 1 : 0;
    }

    std::string _s;
    size_t _at = 0;
};

struct Verdict {
    bool same = true;      // the expression and the clock agree on every frame
    int64_t passed = 0;    // frames the expression lets through
    int deepest = 0;
};

// Every frame from the clip's start to well past the plan's last window.
Verdict compare(const app::SelectClock& clock) {
    const std::vector<app::FrameRun> runs = app::plan_runs(clock);
    const int64_t origin = clock.span.first;
    const std::string text = app::select_expr(runs, origin);
    Verdict v;
    // It goes inside quotes in a filter chain, unescaped.
    if (text.find_first_not_of("ifltbetwn(),0123456789") != std::string::npos)
        v.same = false;
    const Expr expr(text);
    if (expr.bad) {
        v.same = false;
        return v;
    }
    v.deepest = expr.deepest;
    app::SelectClock walk = clock;
    const int64_t stop = clock.ends.empty() ? 200 : clock.ends.back() + 50;
    for (int64_t i = origin; i < stop; i++) {
        const bool pass = expr.at(i - origin) != 0;
        if (pass != walk.candidate(i)) v.same = false;
        v.passed += pass ? 1 : 0;
    }
    return v;
}

app::SelectClock plan(int keep, std::vector<int64_t> ends, int64_t first = 0,
                      int64_t end = -1) {
    app::SelectClock c;
    c.keep = keep;
    c.skip = 15;
    c.ends = std::move(ends);
    c.span.first = first;
    c.span.end = end;
    return c;
}

std::string show(const std::vector<app::FrameRun>& runs) {
    std::string out;
    for (const app::FrameRun& r : runs)
        out += std::to_string(r.first) + "-" + std::to_string(r.last) + " ";
    return out;
}

void test_runs() {
    expect(app::plan_runs(plan(3, {})).empty(),
           "a fixed rate has no runs: its select is arithmetic");
    expect(app::select_expr({}, 0) == "0", "no runs pass no frame");
    expect(show(app::plan_runs(plan(3, {10, 30, 31, 60}))) == "8-10 28-31 58-60 ",
           "windows of 3, and two that touch become one run");
    expect(show(app::plan_runs(plan(0, {10, 30}))) == "10-10 30-30 ",
           "keep 0 is the window's last frame alone");
    expect(show(app::plan_runs(plan(8, {3, 40}))) == "0-3 33-40 ",
           "a window that would start before the video starts at frame 0");
    expect(show(app::plan_runs(plan(3, {10, 30, 60}, 29, 59))) == "29-30 58-58 ",
           "a clip cuts the windows at both of its ends");
    expect(app::plan_runs(plan(3, {10, 30}, 100)).empty(),
           "a clip past the last window has nothing to read");
    expect(app::select_expr(app::plan_runs(plan(3, {10, 30}, 5)), 5) ==
               "if(lt(n,23),between(n,3,5),between(n,23,25))",
           "n counts from the clip's first frame");
}

void test_expression() {
    for (int keep : {0, 1, 3, 8}) {
        const Verdict v = compare(plan(keep, {4, 19, 21, 22, 40, 77, 78, 140}));
        expect(v.same && v.passed > 0,
               "keep " + std::to_string(keep) + ": the expression is the clock");
    }
    expect(compare(plan(3, {50})).same, "one window");
    expect(compare(plan(8, {4, 19, 21, 22, 40, 77, 78, 140}, 20, 78)).same,
           "inside a clip");
    expect(compare(plan(3, {4, 19}, 300)).passed == 0, "a clip after the plan");

    // Uneven gaps, as a motion plan has: 5,000 windows over 130,000 frames.
    std::vector<int64_t> ends;
    uint32_t seed = 12345;
    for (int64_t at = 2; ends.size() < 5000;) {
        seed = seed * 1664525u + 1013904223u;
        at += 3 + (seed >> 24) % 48;
        ends.push_back(at);
    }
    const Verdict big = compare(plan(3, ends));
    expect(big.same && big.passed > 14000, "5,000 windows: the expression is the clock");
    std::printf("      nested %d deep\n", big.deepest);
    expect(big.deepest <= 20, "...nested far short of the 100 ffmpeg allows");
    expect(compare(plan(8, ends, 40000, 90000)).same, "...and inside a clip");
}

}  // namespace

int main() {
    test_runs();
    test_expression();
    std::printf("%s\n", g_failures ? "FAILED" : "all passed");
    return g_failures ? 1 : 0;
}
