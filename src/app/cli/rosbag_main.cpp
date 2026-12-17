// spirula rosbag -- what a ROS bag holds (data/rosbag/BagScan.h): its topics,
// their rates and clocks, and what is wrong with their stamps. Frames are
// written by `spirula sam extract <bag>` (app/BagDecode.h).

#include "app/Tools.h"
#include "data/rosbag/BagScan.h"
#include "i18n/Message.h"
#include "i18n/catalog/Cli.h"
#include "i18n/catalog/Rosbag.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace {

namespace R = spirula::i18n::msg::rosbag;
namespace C = spirula::i18n::msg::cli;
using spirula::i18n::format;

void usage() {
    std::fprintf(stderr, "%s rosbag <bag> [options]\n\n", app::program_name().c_str());
    for (const std::string& l : spirula::i18n::wrap(R::help_about.get(), 80))
        std::fprintf(stderr, "%s\n", l.c_str());
    std::fprintf(stderr, "\n");
    const std::string left = spirula::i18n::pad_to("    --threads <n>", 24);
    std::fprintf(stderr, "%s%s\n", left.c_str(), R::help_threads.get());
}

}  // namespace

int spirula_rosbag_main(int argc, char** argv) {
    std::string path;
    unsigned threads = 0;
    for (int i = 1; i < argc; i++) {
        const std::string a = argv[i];
        if (a == "-h" || a == "--help") {
            usage();
            return 0;
        } else if (a == "--threads" && i + 1 < argc) {
            threads = (unsigned)std::max(0, std::atoi(argv[++i]));
        } else if (!a.empty() && a[0] == '-') {
            std::fprintf(stderr, "%s\n", format(C::sam_unknown_option, {a}).c_str());
            usage();
            return 2;
        } else if (path.empty()) {
            path = a;
        } else {
            std::fprintf(stderr, "%s\n", format(C::sam_unexpected_argument, {a}).c_str());
            return 2;
        }
    }
    if (path.empty()) {
        usage();
        return 2;
    }
    namespace rb = spirula::rosbag;
    rb::Bag bag;
    rb::BagScan scan;
    rb::ScanOptions opt;
    opt.threads = threads;
    std::string error;
    if (!bag.open(path, error) || !rb::scan_bag(bag, scan, error, opt)) {
        std::fprintf(stderr, "%s\n", format(C::error_line, {error}).c_str());
        return 1;
    }
    std::printf("%s", rb::scan_report(scan).c_str());
    return 0;
}
