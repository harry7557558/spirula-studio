#include "app/gui/render/FrameSink.h"

#include <chrono>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

static bool check_stop(const char* executable, bool cancel) {
    using namespace std::chrono_literals;
    auto sink = gui::render::open_pipe_sink({executable, "child"});
    // Four frames fill the three-slot queue only after the writer takes one.
    for (int i = 0; i < 4; ++i) {
        if (!sink->push(std::vector<uint8_t>(8 * 1024 * 1024))) {
            std::fputs("could not fill encoder queue\n", stderr);
            return false;
        }
    }
    if (!sink->full() || sink->written() != 0) {
        std::fputs("encoder fixture did not block the writer\n", stderr);
        return false;
    }
    const auto start = std::chrono::steady_clock::now();
    if (cancel) sink->cancel();
    else sink.reset();
    if (std::chrono::steady_clock::now() - start > 4s) {
        std::fputs("cancelling a blocked encoder took too long\n", stderr);
        return false;
    }
    return true;
}

int main(int argc, char** argv) {
    using namespace std::chrono_literals;
    if (argc > 1 && std::string(argv[1]) == "child") {
        std::this_thread::sleep_for(15s);
        return 0;
    }
    const bool cancelled = check_stop(argv[0], true);
    const bool destroyed = check_stop(argv[0], false);
    return cancelled && destroyed ? 0 : 1;
}
