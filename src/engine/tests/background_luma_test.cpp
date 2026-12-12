// background_luma -- the PPISP exposure the luminance-matched background reads
// per camera slot (engine/BackgroundLuma.h). Without PPISP the parameter table
// is empty and the exposure is 0; reading it anyway crashed the first step of
// `--background-match-luminance 1 --use-ppisp 0`.

#include "engine/BackgroundLuma.h"

#include <cstdio>
#include <string>
#include <vector>

namespace {

int g_failures = 0;

void expect(bool ok, const std::string& what) {
    std::printf("%s  %s\n", ok ? "ok  " : "BAD ", what.c_str());
    if (!ok) g_failures++;
}

}  // namespace

int main() {
    const std::vector<float> none;
    expect(ppisp_exposure(none, 0, 0) == 0.0f, "no PPISP: exposure 0");
    expect(ppisp_exposure(none, 3, 0) == 0.0f, "no PPISP, later slot: exposure 0");

    const std::vector<float> two = {0.5f, 9.0f, -1.0f, 9.0f};  // 2 slots, 2 params each
    expect(ppisp_exposure(two, 0, 2) == 0.5f, "slot 0: its first parameter");
    expect(ppisp_exposure(two, 1, 2) == -1.0f, "slot 1: its first parameter");
    expect(ppisp_exposure(two, 2, 2) == 0.0f, "slot past the table: exposure 0");

    std::printf("%s\n", g_failures ? "FAILED" : "all passed");
    return g_failures ? 1 : 0;
}
