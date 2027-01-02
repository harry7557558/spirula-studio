// The one entry point -- see app/Tools.h for why there is only one. The
// subcommands are the tools() table below; `spirula` alone is the window, and
// `spirula <file-or-folder>` is the window opening what was named.
//
// A first argument that names no subcommand has to be a file or folder that
// exists, which "Open with" and a shell alias hand to the window. Anything else
// is an error: a mistyped command never opens the window.

#include "app/AppPaths.h"
#include "app/CpuThreads.h"
#include "app/CrashLog.h"
#include "app/OwnWeights.h"
#include "app/Tools.h"
#include "app/Version.h"
#include "app/VulkanLayers.h"
#include "app/cli/UsageError.h"
#include "core/LicenseTexts.h"
#include "i18n/Locale.h"
#include "i18n/catalog/Cli.h"
#include "i18n/catalog/Dense.h"
#include "i18n/catalog/Log.h"
#include "i18n/catalog/ModelExport.h"
#include "i18n/catalog/VolumeFit.h"
#include "i18n/catalog/Weights.h"
#ifdef SS_TOOL_TRAIN
#include "checkpoint/BackgroundExport.h"
#include "i18n/catalog/BackgroundExport.h"
#endif
#ifdef SS_HAVE_LPIPS
#include "app/EvalLpips.h"
#endif
#ifdef SS_TOOL_SAM
#include "app/InferenceWorkerDevices.h"
#include "nn/Device.h"
#endif

#include <cctype>
#include <exception>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#ifdef _WIN32
#include "app/WindowsSearchPath.h"
#include <io.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>   // NOMINMAX comes from cmake/SsOptions.cmake
#define isatty _isatty
#define fileno _fileno
#else
#include <unistd.h>
#endif
#include <cstring>
#include <string>
#include <vector>

namespace {

namespace cmsg = spirula::i18n::msg::cli;
namespace lmsg = spirula::i18n::msg::log;

#ifdef _WIN32
UINT g_console_cp = 0;

// A console keeps a code page of its own, which src/app/utf8.manifest does not
// touch: every CJK path this prints into a cp437 window would be mojibake.
// Restored at exit, because cmd.exe keeps whatever code page it is left with.
void use_utf8_console() {
    const UINT prev = GetConsoleOutputCP();
    if (prev == 0 || prev == CP_UTF8 || !SetConsoleOutputCP(CP_UTF8)) return;
    g_console_cp = prev;
    std::atexit([] { SetConsoleOutputCP(g_console_cp); });
}
#endif

// The subcommand NAME is an identifier and prints as it is written; the
// summary is a message, so `spirula --help` follows --lang like everything
// else. It is a pointer rather than a copy because a Msg is immortal .rodata
// and the language may change under it (it cannot here, but the habit is what
// keeps a cached `const char*` from ever appearing).
struct Tool {
    const char* name;
    const spirula::i18n::Msg* summary;
    int (*run)(int, char**);
};

#ifdef SS_TOOL_GUI
void print_usage();

// One that cannot be looked at counts as there: opening it says why.
bool path_exists(const std::string& path) {
    std::error_code ec;
    return std::filesystem::exists(path, ec) || ec;
}

// Checked before the window starts, which gives up its console on Windows.
int run_gui(int argc, char** argv) {
    for (int i = 1; i < argc; i++) {
        const std::string a = argv[i];
        if (a.empty() || path_exists(a)) continue;
        if (a == "--help" || a == "-h") {
            print_usage();
            return 0;
        }
        if (a[0] == '-') return app::unknown_option(a);
        return app::usage_error(spirula::i18n::format(cmsg::err_no_such_path, {a}));
    }
    return spirula_gui_main(argc, argv);
}
#endif

#ifdef SS_TOOL_TRAIN
int run_export_bg(int argc, char** argv) {
    namespace bgmsg = spirula::i18n::msg::background_export;
    using spirula::i18n::format;
    const std::string usage = format(bgmsg::usage,
        {"spirula export-bg <checkpoint_dir|run_dir|state.tar> [output.webp] [--y-up 1|0]"});
    auto bad = [&](const spirula::i18n::Msg& why, const std::string& what) {
        std::fprintf(stderr, "%s\n%s\n", format(why, {what}).c_str(), usage.c_str());
        return 1;
    };
    std::vector<std::string> paths;
    bool y_up = true;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--help" || arg == "-h") {
            std::printf("%s\n", usage.c_str());
            return 0;
        } else if (arg == "--y-up") {
            if (i + 1 >= argc) return bad(cmsg::sam_flag_needs_value, arg);
            const std::string v = argv[++i];
            y_up = v == "1" || v == "true";
            if (!y_up && v != "0" && v != "false")
                return bad(cmsg::sam_unexpected_argument, arg + " " + v);
        } else if (!arg.empty() && arg[0] == '-') {
            return bad(cmsg::sam_unknown_option, arg);
        } else if (paths.size() == 2) {
            return bad(cmsg::sam_unexpected_argument, arg);
        } else {
            paths.push_back(arg);
        }
    }
    if (paths.empty()) {
        std::fprintf(stderr, "%s\n", usage.c_str());
        return 1;
    }
    std::filesystem::path ckpt_dir = paths[0];
    std::filesystem::path out_path = paths.size() > 1 ? std::filesystem::path(paths[1])
        : (ckpt_dir.extension() == ".tar" ? ckpt_dir.parent_path() : ckpt_dir) / "background.webp";
    if (ckpt::export_background_from_checkpoint(ckpt_dir, out_path, 1024, 512, y_up)) {
        std::printf("%s\n", format(bgmsg::saved, {out_path.string()}).c_str());
        return 0;
    }
    std::fprintf(stderr, "%s\n", format(bgmsg::failed, {ckpt_dir.string(), out_path.string()}).c_str());
    return 1;
}
#endif

const std::vector<Tool>& tools() {
    static const std::vector<Tool> kTools = {
#ifdef SS_TOOL_GUI
        {app::kToolGui, &cmsg::tool_gui, run_gui},
        {app::kToolRender, &cmsg::tool_render, spirula_render_main},
#endif
#ifdef SS_TOOL_SFM
        {app::kToolSfm, &cmsg::tool_sfm, spirula_sfm_main},
#endif
#ifdef SS_TOOL_TRAIN
        {app::kToolTrain, &cmsg::tool_train, spirula_train_main},
#endif
#ifdef SS_TOOL_SAM
        {app::kToolSam, &cmsg::tool_sam, spirula_sam_main},
#endif
#ifdef SS_TOOL_GEOMETRY
        {app::kToolGeometry, &cmsg::tool_geometry, spirula_geometry_main},
#endif
#ifdef SS_TOOL_DENSE
        {app::kToolDense, &spirula::i18n::msg::dense::title, spirula_dense_main},
#endif
#ifdef SS_TOOL_MESH
        {app::kToolMesh, &cmsg::tool_mesh, spirula_mesh_main},
#endif
#ifdef SS_TOOL_E57
        {app::kToolE57, &cmsg::tool_e57, spirula_e57_main},
        {app::kToolLidar, &cmsg::tool_lidar, spirula_lidar_main},
#endif
#ifdef SS_TOOL_ROSBAG
        {app::kToolRosbag, &cmsg::tool_rosbag, spirula_rosbag_main},
#endif
#ifdef SS_TOOL_ENCODE
        {app::kToolEncode, &cmsg::tool_encode, spirula_encode_main},
#endif
#ifdef SS_TOOL_PARTITION
        {app::kToolPartition, &cmsg::tool_partition, spirula_partition_main},
#endif
#ifdef SS_TOOL_MARKER
        {app::kToolMarker, &cmsg::tool_marker, spirula_marker_main},
#endif
#ifdef SS_TOOL_EXPORT
        {app::kToolExport, &spirula::i18n::msg::model_export::summary, spirula_export_main},
#endif
#ifdef SS_TOOL_FIT_VOLUME
        {app::kToolFitVolume, &spirula::i18n::msg::volume_fit::summary, spirula_volume_main},
#endif
#ifdef SS_OWN_WEIGHTS
        {app::kToolWeights, &spirula::i18n::msg::weights::tagline, app::weights_main},
#endif
#ifdef SS_TOOL_TRAIN
        {"export-bg", &spirula::i18n::msg::background_export::summary, run_export_bg},
#endif
    };
    return kTools;
}

const Tool* find_tool(const char* name) {
    if (!name) return nullptr;
    if (std::strcmp(name, "export_bg") == 0) name = "export-bg";
    for (const Tool& t : tools())
        if (std::strcmp(t.name, name) == 0) return &t;
    return nullptr;
}

// argv[0] as a tool name: a copy or symlink called spirula-sfm runs the SfM
// tool, which is how the separately-named executables of earlier releases keep
// working. Only the basename matters, and only the part after the prefix.
// "ssplat-" is the pre-rename spelling and still resolves.
const Tool* tool_from_argv0(const char* argv0) {
    if (!argv0) return nullptr;
    std::string s = argv0;
    const size_t slash = s.find_last_of("/\\");
    if (slash != std::string::npos) s = s.substr(slash + 1);
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    if (s.size() > 4 && s.compare(s.size() - 4, 4, ".exe") == 0)
        s.resize(s.size() - 4);
    for (const char* prefix : {"spirula-", "ssplat-"})
        if (s.rfind(prefix, 0) == 0)
            return find_tool(s.c_str() + std::strlen(prefix));
    return nullptr;
}

void print_usage() {
    std::printf("Spirula Studio %s\n\n", spirula::kVersion);
#ifdef SS_TOOL_GUI
    std::printf("  spirula                        %s\n",
                cmsg::usage_open_app.get());
    std::printf("  spirula <file-or-folder>       %s\n",
                cmsg::usage_open_target.get());
#endif
    std::printf("  spirula <command> [options]\n\n");
    std::printf("  spirula --licenses             %s\n\n", cmsg::usage_licenses.get());
    std::printf("%s\n", cmsg::usage_commands.get());
    for (const Tool& t : tools())
        std::printf("  %-10s %s\n", t.name, t.summary->get());
    std::printf("\n%s\n", cmsg::usage_per_command_help.get());
    std::printf("\n%s\n", cmsg::usage_cpu_threads.get());
    std::printf("\n%s\n\n%s", cmsg::usage_lang.get(),
                spirula::i18n::language_list().c_str());
}

// A tool says so on stderr; the window puts it in its log (GuiApp).
void print_layers_turned_off() {
    for (const std::string& product : app::vulkan_layers_turned_off())
        std::fprintf(stderr, "%s\n",
                     spirula::i18n::format(lmsg::vk_layer_turned_off, {product}).c_str());
}

// The inference device must go before static destructors run: a validation
// layer's own statics are gone by then, and it aborts on the first call.
int finish_tool(int rc) {
#ifdef SS_TOOL_SAM
    nn::shutdown();
#endif
    return rc;
}

// A licence as published, in the terminal's ASCII spelling (i18n/AsciiPunctuation.inc).
void print_licence(const char* name, const char* text) {
    std::printf("\n%s\n\n%s", name, spirula::i18n::ascii_copy(text));
}

#if defined(SS_TOOL_SAM) || defined(SS_TOOL_GEOMETRY)
// The terms of the weights the inference layer downloads. Shown here, never put
// to the user to accept: GPLv3 allows no further restrictions, and these ask none.
void print_model_licenses() {
    namespace lic = spirula::license;
    std::printf("\n%s\n", cmsg::licenses_models_heading.get());
    print_licence("Spirula geometry and masks (Apache-2.0)\n"
                  "https://github.com/harry7557558/spirula-vision-models\n"
                  "Part of their weights start from LingBot-Vision:\n"
                  "https://github.com/Robbyant/lingbot-vision/blob/main/LICENSE",
                  lic::kLingbotVisionApache);
#ifdef SS_TOOL_SAM
    print_licence("SAM 2.1 (Meta)\nhttps://github.com/facebookresearch/sam2/blob/main/LICENSE",
                  lic::kSam2Apache);
    print_licence("Grounding DINO (IDEA Research)\n"
                  "https://github.com/IDEA-Research/GroundingDINO/blob/main/LICENSE",
                  lic::kGdinoApache);
    print_licence("BiRefNet\nhttps://github.com/ZhengPeng7/BiRefNet/blob/main/LICENSE",
                  lic::kBirefnetMit);
#endif
}
#endif

// The notices of third-party code compiled into this build, then the licences
// of the weights it can download.
void print_licenses() {
    namespace lic = spirula::license;
    std::printf("AprilTag\n\n%s", spirula::i18n::ascii_copy(lic::kAprilTagBsd));
    std::printf("\nArUco (OpenCV)\nCopyright 2025 OpenCV\n\n%s",
                spirula::i18n::ascii_copy(lic::kAprilTagOpenCvApache));
    print_licence("Zstandard", lic::kZstdBsd);
    print_licence("GP-Log2 LUT generator (GoPro Labs)", lic::kGoProLabsApache);
#ifdef SS_HAVE_ROMA
    print_licence("RoMa v2", lic::kRomaV2Mit);
#endif
#if defined(SS_HAVE_FLEXGLUE) && SS_HAVE_FLEXGLUE
    print_licence("FlexGlue", lic::kFlexGlueMit);
#endif
#ifdef SS_TOOL_SAM
    print_licence("libnpy (npy.hpp)", lic::kNpyMit);
#endif
#ifdef SS_TOOL_GUI
    // The fonts' own files carry these notices too; Noto's licence file lacks its line.
    print_licence("Dear ImGui", lic::kImGuiMit);
    print_licence("Source Sans 3 (interface font)", lic::kOflSourceSans);
    print_licence("Source Code Pro (log font)", lic::kOflSourceCodePro);
    print_licence("Noto Sans CJK (CJK fonts)\nCopyright 2014-2021 Adobe (http://www.adobe.com/).",
                  lic::kOflNotoSansCjk);
#endif
#if defined(SS_TOOL_SAM) || defined(SS_TOOL_GEOMETRY)
    print_model_licenses();
#endif
}

#ifdef _WIN32
void keep_absolute_path_entries() {
    const wchar_t* path = _wgetenv(L"PATH");
    if (!path) return;
    std::wstring kept;
    for (const auto entry : spirula::absolute_windows_path_entries(path)) {
        if (!kept.empty()) kept += L';';
        kept += entry;
    }
    _wputenv_s(L"PATH", kept.c_str());
}
#endif

}  // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
    // Suppress the implicit working-directory search for bare program names.
    _putenv_s("NoDefaultCurrentDirectoryInExePath", "1");
    keep_absolute_path_entries();
#endif
#ifdef __APPLE__
    // macOS 26 kills a long GPU command buffer the window server is waiting on
    // ("Impacting Interactivity"). Apple's GPU driver reads this when the first
    // Metal device opens; children inherit it, and a value already set is kept.
    setenv("AGX_RELAX_CDM_CTXSTORE_TIMEOUT", "1", 0);
#endif
    // Pipes feed the GUI's live log. Windows has no line buffering, and only
    // _IONBF accepts a zero buffer size without aborting in its CRT.
    if (!isatty(fileno(stdout))) {
#ifdef _WIN32
        std::setvbuf(stdout, nullptr, _IONBF, 0);
#else
        std::setvbuf(stdout, nullptr, _IOLBF, 0);
#endif
    }
#ifdef _WIN32
    use_utf8_console();
#endif

    const char* lang = spirula::i18n::take_lang_arg(&argc, argv);
    spirula::i18n::init(lang, nullptr);
    spirula::i18n::set_terminal_output(true);

    // Before any pool is sized, and for every tool: the GUI's jobs are children too.
    if (std::string error; !app::init_cpu_threads(&argc, argv, &error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 2;
    }

    if (argc > 1 && std::strcmp(argv[1], "--licenses") == 0) {
        if (argc > 2) return app::unexpected_argument(argv[2]);
        print_licenses();
        return std::fflush(stdout) == 0 ? 0 : 1;
    }

#ifdef SS_TOOL_SAM
    try {
        app::workers_per_gpu();   // a malformed SS_WORKERS_PER_GPU fails every command here
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s\n", e.what());
        return 2;
    }
#endif
#ifdef SS_HAVE_LPIPS
    spirula::install_eval_lpips();
#endif
    app::install_weights_lookup();

    // Before anything opens Vulkan, and before the crash log so that even its
    // SS_CRASH_TEST report names the layers.
    app::prepare_vulkan_layers();

    // Every tool, not only the window: the GUI runs reconstruction, masking
    // and meshing as child processes, and a child that dies of a fault leaves
    // its parent an exit status and nothing else.
    app::install_crash_log(app::config_dir());

    // `help <command>` is `<command> --help`.
    auto is_help = [](const std::string& a) { return a == "help" || a == "--help" || a == "-h"; };
    static char help_flag[] = "--help";
    if (argc == 3 && is_help(argv[1]) && find_tool(argv[2])) {
        argv[1] = argv[2];
        argv[2] = help_flag;
    }

    // Explicit subcommands take precedence over the argv[0] alias.
    if (argc > 1) {
        if (const Tool* t = find_tool(argv[1])) {
            print_layers_turned_off();
            // The tool sees "spirula sfm" as its program name, so its own usage
            // text prints a command line that can be pasted back.
            std::string prog = std::string(argv[0] ? argv[0] : "spirula") + " " + t->name;
            app::set_crash_note(prog);
            std::vector<char*> sub;
            sub.push_back(prog.data());
            for (int i = 2; i < argc; i++) sub.push_back(argv[i]);
            sub.push_back(nullptr);
            return finish_tool(t->run((int)sub.size() - 1, sub.data()));
        }
    }

    // Named as a tool: hand it everything, --help and --version included, so a
    // spirula-sfm symlink behaves exactly as the separate executable did.
    if (const Tool* t = tool_from_argv0(argc > 0 ? argv[0] : nullptr)) {
        print_layers_turned_off();
        app::set_crash_note(t->name);
        return finish_tool(t->run(argc, argv));
    }

    if (argc > 1) {
        const std::string a = argv[1];
        const auto unknown_command = [](const char* name) {
            return app::usage_error(spirula::i18n::format(cmsg::err_unknown_command, {name}));
        };
        if (is_help(a)) {
            if (argc > 2) return unknown_command(argv[2]);
            print_usage();
            return 0;
        }
        if (a == "--version" || a == "-v") {
            if (argc > 2) return app::unexpected_argument(argv[2]);
            std::printf("%s\n", spirula::kVersion);
            return 0;
        }
        // What take_lang_arg() leaves behind: the flag with no value after it.
        if (a == "--lang") return app::missing_value(a);
#ifdef SS_TOOL_GUI
        if (!a.empty() && a[0] != '-' && !path_exists(a)) return app::not_command_or_path(a);
#else
        return !a.empty() && a[0] == '-' ? app::unknown_option(a) : unknown_command(argv[1]);
#endif
    }

#ifdef SS_TOOL_GUI
    return run_gui(argc, argv);
#else
    std::fprintf(stderr, "%s\n\n", cmsg::err_no_gui.get());
    print_usage();
    return 2;
#endif
}
