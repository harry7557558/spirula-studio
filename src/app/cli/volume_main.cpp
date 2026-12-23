// `spirula fit-volume` -- an edited model's view volume (app/VolumeFit.h).

#include "app/Tools.h"
#include "app/VolumeFit.h"
#include "backend/api/BackendRuntime.h"
#include "i18n/catalog/Cli.h"
#include "i18n/catalog/Mesh.h"
#include "i18n/catalog/VolumeFit.h"

#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>

namespace V = spirula::i18n::msg::volume_fit;
namespace C = spirula::i18n::msg::cli;
namespace mmsg = spirula::i18n::msg::mesh;
using spirula::i18n::format;

namespace {

void help_row(FILE* out, const char* flags, const std::string& desc) {
    constexpr int kCol = 22;
    std::string left = spirula::i18n::pad_to(std::string("    ") + flags, kCol);
    for (const std::string& line : spirula::i18n::wrap(desc, 86 - kCol)) {
        std::fprintf(out, "%s%s\n", left.c_str(), line.c_str());
        left.assign((size_t)kCol, ' ');
    }
}

void usage(FILE* out) {
    const std::string& prog = app::program_name();
    std::fprintf(out, "%s -- %s\n\n", prog.c_str(), V::summary.get());
    std::fprintf(out, "    %s <model|run> [options]\n\n", prog.c_str());
    for (const std::string& line : spirula::i18n::wrap(V::usage_about.get(), 80))
        std::fprintf(out, "    %s\n", line.c_str());
    std::fprintf(out, "\n");
    help_row(out, "--run <folder>", V::run_help.get());
    help_row(out, "--data <folder>", V::data_help.get());
    help_row(out, "--output <file>", V::output_help.get());
#ifdef SS_BACKEND_VULKAN
    help_row(out, "--device <sel>", mmsg::help_device.get());
#else
    help_row(out, "--device <index>", mmsg::help_device_cuda.get());
#endif
}

int bad_usage(const std::string& why) {
    std::fprintf(stderr, "%s\n\n", format(C::error_line, {why}).c_str());
    usage(stderr);
    return 2;
}

void select_device(const std::string& device) {
    if (device.empty()) return;
#ifdef SS_BACKEND_VULKAN
    const bool ok = backend::device_select_identity(device.c_str());
#else
    char* end = nullptr;
    const long index = std::strtol(device.c_str(), &end, 10);
    const bool ok = *end == '\0' && index >= 0 && backend::device_select((int)index);
#endif
    if (!ok) throw std::runtime_error("--device " + device + ": no usable device matches");
}

}  // namespace

int spirula_volume_main(int argc, char** argv) {
    app::set_program_name(argc > 0 ? argv[0] : nullptr, "spirula fit-volume");
    app::VolumeFitOptions o;
    std::string device;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--help" || arg == "-h") {
            usage(stdout);
            return 0;
        }
        if (arg.rfind("--", 0) != 0) {
            if (!o.model.empty()) return bad_usage(format(C::sam_unexpected_argument, {arg}));
            o.model = arg;
            continue;
        }
        std::string* to = arg == "--run" ? &o.run : arg == "--data" ? &o.data : arg == "--output" ? &o.output
                        : arg == "--device" ? &device : nullptr;
        if (!to) return bad_usage(format(C::sam_unknown_option, {arg}));
        if (i + 1 >= argc) return bad_usage(format(C::sam_flag_needs_value, {arg}));
        *to = argv[++i];
    }
    if (o.model.empty()) {
        usage(stderr);
        return 2;
    }
    try {
        select_device(device);
        const app::VolumeFitResult r = app::fit_view_volume(o, [](const std::string& line) {
            std::printf("%s\n", line.c_str());
            std::fflush(stdout);
        });
        char size[32];
        std::snprintf(size, sizeof size, "%.1f", 100 * r.size);
        std::printf("%s\n", format(V::saved, {r.output, size}).c_str());
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s\n", format(C::error_line, {std::string(e.what())}).c_str());
        return 1;
    }
}
