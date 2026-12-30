// `spirula export` -- a trained model as PLY, compressed PLY, SPZ, GLB, SOG
// or USD (app/ModelExport.h).

#include "app/ModelExport.h"
#include "app/Tools.h"
#include "app/cli/UsageError.h"
#include "i18n/catalog/Cli.h"
#include "i18n/catalog/ModelExport.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace M = spirula::i18n::msg::model_export;
namespace C = spirula::i18n::msg::cli;
using spirula::i18n::format;

namespace {

void help_row(FILE* out, const char* flags, const std::string& desc, int col = 22) {
    std::string left = std::string("    ") + flags;
    if (spirula::i18n::display_width(left) >= col + 4) {
        std::fprintf(out, "%s\n", left.c_str());
        left.clear();
    }
    left = spirula::i18n::pad_to(left, col + 4);
    for (const std::string& line : spirula::i18n::wrap(desc, 86 - col - 4)) {
        std::fprintf(out, "%s%s\n", left.c_str(), line.c_str());
        left.assign((size_t)col + 4, ' ');
    }
}

void usage(FILE* out) {
    const std::string& prog = app::program_name();
    std::fprintf(out, "%s -- %s\n\n", prog.c_str(), M::summary.get());
    std::fprintf(out, "    %s <run|checkpoint|state.tar|model> <output> [options]\n\n", prog.c_str());
    for (const std::string& line : spirula::i18n::wrap(M::usage_about.get(), 80))
        std::fprintf(out, "    %s\n", line.c_str());
    std::fprintf(out, "\n");
    help_row(out, "--y-up 1|0", M::y_up_help.get());
    help_row(out, "--sh-degree <0..4>", M::sh_degree_help.get());
    help_row(out, "--spz-version 3|4", M::spz_version_help.get());
    help_row(out, "--sog-version 2|3", M::sog_version_help.get());
    help_row(out, "--sh-palette <n>", M::sh_palette_help.get());
    help_row(out, "--disc-thickness <f>", M::disc_thickness_help.get());
}

bool known_option(const std::string& arg) {
    for (const char* o : {"--y-up", "--sh-degree", "--spz-version", "--sog-version", "--sh-palette",
                          "--disc-thickness"})
        if (arg == o) return true;
    return false;
}

}  // namespace

int spirula_export_main(int argc, char** argv) {
    app::set_program_name(argc > 0 ? argv[0] : nullptr, "spirula export");
    std::vector<std::string> paths;
    app::ExportOptions o;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--help" || arg == "-h") {
            usage(stdout);
            return 0;
        }
        if (arg.empty() || arg[0] != '-') {
            if (paths.size() == 2) return app::unexpected_argument(arg);
            paths.push_back(arg);
            continue;
        }
        if (!known_option(arg)) return app::unknown_option(arg);
        if (i + 1 >= argc) return app::missing_value(arg);
        const std::string v = argv[++i];
        char* end = nullptr;
        const long n = std::strtol(v.c_str(), &end, 10);
        const bool number = !v.empty() && end && *end == '\0';
        const double real = std::strtod(v.c_str(), &end);
        const bool is_real = !v.empty() && end && *end == '\0';
        if (arg == "--y-up" && (v == "1" || v == "true" || v == "0" || v == "false")) o.y_up = v == "1" || v == "true";
        else if (arg == "--sh-degree" && number && n >= 0 && n <= 4) o.sh_degree = int(n);
        else if (arg == "--spz-version" && number && (n == 3 || n == 4)) o.spz_version = int(n);
        else if (arg == "--sog-version" && number && (n == 2 || n == 3)) o.sog_version = int(n);
        else if (arg == "--sh-palette" && number && n >= 1 && n <= 64 * 4096) o.sh_palette = int(n);
        else if (arg == "--disc-thickness" && is_real && real > 0 && real <= 1) o.disc_thickness = float(real);
        else return app::unexpected_argument(arg + " " + v);
    }
    if (paths.size() != 2) {
        usage(stderr);
        return 2;
    }
    o.output = paths[1];
    try {
        const app::ExportSource source = app::inspect_export_source(paths[0]);
        const auto f = spirula::splat_format_for_name(o.output);
        if (!f) throw std::runtime_error(format(M::err_format, {o.output}));
        if (const std::string why = app::export_refusal(source, *f, o); !why.empty()) throw std::runtime_error(why);
        std::printf("%s\n", format(M::reading, {source.file}).c_str());
        for (const std::string& w : app::export_warnings(source, *f, o))
            std::fprintf(stderr, "%s\n", w.c_str());
        if (source.has_skybox) {
            std::string bg = app::program_name();
            bg = bg.size() >= 6 && bg.compare(bg.size() - 6, 6, "export") == 0 ? bg + "-bg" : "spirula export-bg";
            std::fprintf(stderr, "%s\n", format(M::skybox_hint, {bg + " \"" + paths[0] + "\""}).c_str());
        }
        const app::ExportResult r = app::export_model(source, o);
        std::printf("%s\n", format(M::saved, {o.output, spirula::splat_format_name(r.format), (long long)r.splats}).c_str());
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s\n", format(C::error_line, {std::string(e.what())}).c_str());
        return 1;
    }
}
