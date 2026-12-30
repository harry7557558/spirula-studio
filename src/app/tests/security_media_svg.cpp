// SVG path data with a number after a closepath is an error, not an endless
// parse; a command after it still reads.

#include "app/FrameMaskSvg.h"

#include <cstdio>
#include <string>
#include <vector>

int main() {
    std::vector<app::SvgSubpath> out;
    std::string error;
    const bool two = app::parse_svg_path("M0 0 L1 0 1 1 Z M2 2 L3 2 3 3 Z", out, error) && out.size() == 2;
    std::printf("%s  two closed subpaths load\n", two ? "ok  " : "BAD ");
    std::fflush(stdout);
    const bool bad = !app::parse_svg_path("M0 0 L1 0 1 1 Z 5", out, error) && !error.empty();
    std::printf("%s  a number after Z is an error\n", bad ? "ok  " : "BAD ");
    return two && bad ? 0 : 1;
}
