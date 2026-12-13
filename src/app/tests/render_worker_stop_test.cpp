#include "app/webviewer/RenderWorker.h"

#include <chrono>
#include <cstdio>
#include <future>

int main() {
    using namespace std::chrono_literals;
    RenderWorker worker;
    worker.start({}, {});

    auto wait = std::async(std::launch::async, [&] {
        ViewResult result;
        return worker.wait_result(42, result, 10.0);
    });
    auto take = std::async(std::launch::async, [&] {
        ViewResult result;
        return worker.take_result(43, result, 10.0);
    });
    const bool waiting = wait.wait_for(100ms) == std::future_status::timeout &&
                         take.wait_for(100ms) == std::future_status::timeout;
    worker.stop();
    const bool woken = wait.wait_for(1s) == std::future_status::ready &&
                       take.wait_for(1s) == std::future_status::ready;
    const bool no_result = !wait.get() && !take.get();
    if (!waiting || !woken || !no_result) {
        std::fputs("render worker stop did not wake result waiters\n", stderr);
        return 1;
    }
    return 0;
}
