#include "app/OwnWeights.h"

#include "app/Tools.h"
#include "app/cli/UsageError.h"
#include "core/ModelWeights.h"
#include "core/SettingsPath.h"
#include "i18n/Message.h"
#include "i18n/catalog/Weights.h"

#ifdef SS_OWN_WEIGHTS
#include "nn/core/Error.h"
#include "nn/core/Log.h"
#include "nn/io/OwnWeights.h"
#endif
#ifdef SS_TOOL_GEOMETRY
#include "marigold/model/Fetch.h"
#include "metric3d/model/Variants.h"
#include "moge/model/Variants.h"
#endif
#ifdef SS_TOOL_SAM
#include "birefnet/BiRefNet.h"
#include "gdino/GroundingDino.h"
#include "sam/model/Variants.h"
#endif
#if defined(SS_TOOL_GEOMETRY) || defined(SS_TOOL_SAM)
#include "ssnet/Ssnet.h"
#endif
#ifdef SS_HAVE_ROMA
#include "roma/model/Variants.h"
#endif
#ifdef SS_OWN_WEIGHTS_SFM
#include "aliked/model/Fetch.h"
#include "flexglue/model/Variants.h"
#include "loma/model/Variants.h"
#endif

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <map>
#include <mutex>
#include <set>

#ifdef _WIN32
#include <io.h>
#define ss_isatty _isatty
#define ss_fileno _fileno
#else
#include <unistd.h>
#define ss_isatty isatty
#define ss_fileno fileno
#endif

namespace fs = std::filesystem;
namespace W = spirula::i18n::msg::weights;
using spirula::i18n::format;

namespace app {
namespace {

#ifdef SS_OWN_WEIGHTS
// One family's readers: the published files it knows, and what its tensors say.
struct Source {
    const char* family;
    const nn::KnownWeights* (*known)(size_t&);
    nn::WeightsIdentity (*identify)(const std::string&);
};
const std::vector<Source>& sources() {
    static const std::vector<Source> k = {
#ifdef SS_TOOL_GEOMETRY
        {"geometry", moge::known_weights, moge::identify},
        {"geometry", metric3d::known_weights, metric3d::identify},
        {"geometry", ssnet::known_weights, ssnet::identify},
#endif
#ifdef SS_TOOL_SAM
        {"sam3", sam::known_weights, sam::identify},
        {"spirula-masks", ssnet::known_weights, ssnet::identify},
        {"sam2", sam::sam2_known_weights, sam::identify_sam2},
        {"birefnet", birefnet::known_weights, birefnet::identify},
        {"gdino", gdino::known_weights, gdino::identify},
#endif
#ifdef SS_HAVE_ROMA
        {"roma", spirula::roma::known_weights, spirula::roma::identify},
#endif
#ifdef SS_OWN_WEIGHTS_SFM
        {"loma", loma::known_weights, loma::identify},
        {"flexglue", flexglue::known_weights, flexglue::identify},
        {"aliked", aliked::known_weights, aliked::identify},
#endif
    };
    return k;
}
#endif

bool exists(const std::string& path) {
    std::error_code ec;
    return fs::is_regular_file(path, ec) || fs::is_directory(path, ec);
}

}  // namespace

const std::vector<OwnModel>& own_models() {
    static const std::vector<OwnModel> k = {
#ifdef SS_TOOL_GEOMETRY
        {"moge2-vits", "MoGe-2 ViT-S", "geometry", "geometry"},
        {"moge2-vitb", "MoGe-2 ViT-B", "geometry", "geometry"},
        {"moge2-vitl", "MoGe-2 ViT-L", "geometry", "geometry"},
        {"moge3-vitl", "MoGe-3 ViT-L", "geometry", "geometry"},
        {"metric3d-vit-small", "Metric3D v2 ViT-S", "geometry", "geometry"},
        {"metric3d-vit-large", "Metric3D v2 ViT-L", "geometry", "geometry"},
        {"metric3d-vit-giant2", "Metric3D v2 ViT-giant2", "geometry", "geometry"},
        {"spirula-geometry-base", "Spirula base", "geometry", "geometry", true},
        {"spirula-geometry-small", "Spirula small", "geometry", "geometry", true},
        // Marigold v2's sources: local copies of its two repositories.
        {marigold::kBaseRepo, "Qwen-Image-Edit-2509", "marigold", "base", true, true},
        {marigold::kTaskRepo, "Marigold v2", "marigold", "tasks", true, true},
#endif
#ifdef SS_TOOL_SAM
        {"sam3-q4_0", "SAM 3 (quantized)", "sam3", "sam3"},
        {"sam3-f16", "SAM 3 (full precision)", "sam3", "sam3"},
        {"spirula-masks-base", "Spirula mask base", "spirula-masks", "masks", true},
        {"spirula-masks-small", "Spirula mask small", "spirula-masks", "masks", true},
        {"sam2.1-tiny", "SAM 2.1 Tiny", "sam2", "sam2", true},
        {"sam2.1-small", "SAM 2.1 Small", "sam2", "sam2", true},
        {"sam2.1-base-plus", "SAM 2.1 Base+", "sam2", "sam2", true},
        {"sam2.1-large", "SAM 2.1 Large", "sam2", "sam2", true},
        {"birefnet", "BiRefNet", "birefnet", "subject", true},
        {"birefnet-lite", "BiRefNet Lite", "birefnet", "subject", true},
        {"gdino-tiny", "Grounding DINO Tiny", "gdino", "detector", true},
        {"gdino-base", "Grounding DINO Base", "gdino", "detector", true},
#endif
#ifdef SS_HAVE_ROMA
        {"romav2.0.1", "RoMa v2", "roma", "roma"},
#endif
#ifdef SS_OWN_WEIGHTS_SFM
        {"loma-dad", "LoMa DaD detector", "loma", "detector"},
        {"loma-dedode-b", "LoMa DeDoDe-B descriptor", "loma", "descriptor"},
        {"loma-dedode-g", "LoMa DeDoDe-G descriptor", "loma", "descriptor"},
        {"loma-b128", "LoMa-B128 matcher", "loma", "matcher"},
        {"loma-b", "LoMa-B matcher", "loma", "matcher"},
        {"loma-r", "LoMa-R matcher", "loma", "matcher"},
        {"loma-l", "LoMa-L matcher", "loma", "matcher"},
        {"loma-g", "LoMa-G matcher", "loma", "matcher"},
        {"flexglue", "FlexGlue", "flexglue", "flexglue"},
        {"aliked-n16rot", "ALIKED N16-rot", "aliked", "detector", true},
        {"aliked-n32", "ALIKED N32", "aliked", "detector", true},
        {"aliked-lightglue", "LightGlue (ALIKED)", "aliked", "matcher", true},
#endif
    };
    return k;
}

const OwnModel* find_own_model(const std::string& id) {
    for (const OwnModel& m : own_models())
        if (id == m.id) return &m;
    return nullptr;
}

const char* own_model_name(const std::string& id) {
    const OwnModel* m = find_own_model(id);
    return m ? m->name : id.c_str();
}

bool WeightsCheck::fits(const std::string& id) const {
    for (const std::string& s : serves)
        if (s == id) return true;
    return false;
}

std::string WeightsCheck::alternative(const std::string& id) const {
    const OwnModel* want = find_own_model(id);
    if (!want) return {};
    for (const std::string& s : serves) {
        const OwnModel* m = find_own_model(s);
        if (m && s != id && std::strcmp(m->family, want->family) == 0 &&
            std::strcmp(m->role, want->role) == 0)
            return s;
    }
    return {};
}

WeightsCheck check_weights(const std::string& id, const std::string& path) {
    WeightsCheck c;
    const OwnModel* m = find_own_model(id);
    std::error_code ec;
    if (!m) {
        c.what = format(W::unknown_model, {id, ""});
        return c;
    }
    if (m->folder) {
        if (!fs::is_directory(path, ec)) {
            c.what = format(W::not_a_folder, {path});
            return c;
        }
#ifdef SS_TOOL_GEOMETRY
        c.what = marigold::folder_problem(id, path);
        if (c.what.empty()) {
            c.serves = {id};
            c.known = m->name;
        }
#endif
        return c;
    }
    if (!fs::is_regular_file(path, ec)) {
        c.what = format(W::not_a_file, {path});
        return c;
    }
#ifdef SS_OWN_WEIGHTS
    c.sha256 = nn::weights_sha256(path);
    for (const Source& s : sources()) {
        if (std::strcmp(s.family, m->family) != 0) continue;
        size_t n = 0;
        const nn::KnownWeights* table = s.known(n);
        for (const nn::KnownWeights* k : nn::find_known(table, n, c.sha256)) {
            if (!c.fits(k->id)) c.serves.push_back(k->id);
            if (c.known.empty()) c.known = k->source;
        }
    }
    if (!c.serves.empty()) return c;
    for (const Source& s : sources()) {
        if (std::strcmp(s.family, m->family) != 0) continue;
        const nn::WeightsIdentity who = s.identify(path);
        if (who.family || !who.ids.empty()) {
            c.serves = who.ids;
            c.what = who.what;
            return c;
        }
        if (c.what.empty()) c.what = who.what;
    }
#endif
    return c;
}

namespace {

// Draw code asks every frame; gui.conf and the files are looked at once a second.
std::mutex g_seen_mu;
std::map<std::string, std::string> g_seen;
std::chrono::steady_clock::time_point g_seen_at;
bool g_seen_valid = false;

void forget_seen() {
    std::lock_guard<std::mutex> lk(g_seen_mu);
    g_seen_valid = false;
}

}  // namespace

std::string own_weights_path(const std::string& id) {
    std::lock_guard<std::mutex> lk(g_seen_mu);
    const auto now = std::chrono::steady_clock::now();
    if (!g_seen_valid || now - g_seen_at > std::chrono::seconds(1)) {
        g_seen.clear();
        for (const auto& [k, p] : spirula::weights::remembered_all())
            if (exists(p)) g_seen[k] = p;
        g_seen_at = now;
        g_seen_valid = true;
    }
    const auto it = g_seen.find(id);
    return it == g_seen.end() ? std::string() : it->second;
}

bool remember_weights(const std::string& id, const std::string& path, const WeightsCheck& c) {
    std::error_code ec;
    const std::string abs = fs::absolute(path, ec).string();
    const std::string file = ec ? path : abs;
    forget_seen();
    if (!spirula::weights::remember(id, file)) return false;
    const OwnModel* want = find_own_model(id);
    for (const std::string& s : c.serves) {
        const OwnModel* m = find_own_model(s);
        if (want && m && s != id && std::strcmp(m->family, want->family) == 0 &&
            std::strcmp(m->role, want->role) != 0 && !spirula::weights::remember(s, file))
            return false;
    }
    return true;
}

bool forget_weights(const std::string& id) {
    forget_seen();
    return spirula::weights::forget(id);
}

bool downloads(const std::string& id) {
    const OwnModel* m = find_own_model(id);
    return m && m->download;
}

void install_weights_lookup() {
#ifdef SS_OWN_WEIGHTS
    nn::set_weights_lookup([](const std::string& id, bool required) {
        const std::string chosen = spirula::weights::remembered(id);
        if (!chosen.empty() && exists(chosen)) return chosen;
        if (!required) {
            // A downloadable model goes back to its download, once said so.
            static std::mutex mu;
            static std::set<std::string> said;
            std::lock_guard<std::mutex> lk(mu);
            if (!chosen.empty() && said.insert(id).second)
                NN_LOG_WARN("%s\n", format(W::chosen_gone, {own_model_name(id), chosen}).c_str());
            return std::string();
        }
        const std::string cmd = "spirula weights set " + id + " <file>";
        if (chosen.empty())
            nn::fail("%s", format(W::lookup_none, {own_model_name(id), cmd}).c_str());
        nn::fail("%s", format(W::lookup_gone, {own_model_name(id), chosen, cmd}).c_str());
    });
#endif
}

// ---------------------------------------------------------------------------
// spirula weights
// ---------------------------------------------------------------------------

namespace {

void usage() {
    const std::string prog = program_name();
    std::fprintf(stderr, "%s -- %s\n\n", prog.c_str(), W::tagline.get());
    std::fprintf(stderr, "  %s [list]\n        %s\n", prog.c_str(), W::usage_list.get());
    std::fprintf(stderr, "  %s set <model> <file> [--yes]\n        %s\n", prog.c_str(),
                 W::usage_set.get());
    std::fprintf(stderr, "  %s check <model> <file>\n        %s\n", prog.c_str(),
                 W::usage_check.get());
    std::fprintf(stderr, "  %s forget <model>\n        %s\n\n", prog.c_str(),
                 W::usage_forget.get());
    std::fprintf(stderr, "%s\n", W::notice_file.get());
}

std::string id_list() {
    std::string s;
    for (const OwnModel& m : own_models()) s += (s.empty() ? "" : ", ") + std::string(m.id);
    return s;
}

bool known_id(const std::string& id) {
    if (find_own_model(id)) return true;
    std::fprintf(stderr, "%s\n", format(W::unknown_model, {id, id_list()}).c_str());
    return false;
}

int list() {
    int id_w = 0, name_w = 0;
    for (const OwnModel& m : own_models()) {
        id_w = std::max(id_w, (int)std::strlen(m.id));
        name_w = std::max(name_w, (int)std::strlen(m.name));
    }
    for (const OwnModel& m : own_models()) {
        const std::string p = spirula::weights::remembered(m.id);
        const std::string state = p.empty() ? (m.download ? W::uses_download : W::not_chosen).get()
                                  : exists(p) ? p
                                              : format(W::file_gone, {p});
        std::printf("  %-*s %-*s %s\n", id_w, m.id, name_w, m.name, state.c_str());
    }
    std::printf("\n%s\n", W::notice_file.get());
    return 0;
}

bool ask_yes(const std::string& question) {
    if (!ss_isatty(ss_fileno(stdin)) || !ss_isatty(ss_fileno(stderr))) return false;
    std::fprintf(stderr, "%s", question.c_str());
    std::fflush(stderr);
    std::string answer;
    if (!std::getline(std::cin, answer)) return false;
    return !answer.empty() && (answer[0] == 'y' || answer[0] == 'Y');
}

// `set` and `check`: the same verdict, remembered only by `set`.
int set_or_check(const std::string& id, const std::string& path, bool remember, bool yes) {
    if (!known_id(id)) return 2;
    const WeightsCheck c = check_weights(id, path);
    std::string use = id;
    if (!c.fits(id)) {
        const std::string alt = c.alternative(id);
        if (alt.empty()) {
            const std::string why =
                !c.serves.empty() ? format(W::holds_other, {path, own_model_name(c.serves[0]),
                                                            own_model_name(id)})
                                  : c.what;
            std::fprintf(stderr, "%s\n", format(W::cannot_use, {path, own_model_name(id), why}).c_str());
            return 1;
        }
        std::fprintf(stderr, "%s\n",
                     format(W::holds_other, {path, own_model_name(alt), own_model_name(id)}).c_str());
        if (!remember) return 1;
        if (!yes && !ask_yes(format(W::switch_prompt, {own_model_name(alt)}))) {
            const std::string cmd = program_name() + " set " + alt + " \"" + path + "\"";
            std::fprintf(stderr, "%s\n", format(W::switch_hint, {own_model_name(alt), cmd}).c_str());
            return 1;
        }
        use = alt;
    }
    if (c.known.empty())
        std::fprintf(stderr, "%s\n",
                     format(W::unknown_hash, {path, own_model_name(use)}).c_str());
    else
        std::printf("%s\n", format(W::known_as, {c.known}).c_str());
    if (!remember) {
        std::printf("%s\n", format(W::check_ok, {path, own_model_name(use)}).c_str());
        return 0;
    }
    if (!remember_weights(use, path, c)) {
        std::fprintf(stderr, "%s\n", format(W::not_saved, {spirula::settings_path()}).c_str());
        return 1;
    }
    std::printf("%s\n", format(W::set_ok, {path, own_model_name(use)}).c_str());
    std::string also;
    for (const std::string& s : c.serves)
        if (s != use && spirula::weights::remembered(s) == spirula::weights::remembered(use))
            also += (also.empty() ? "" : ", ") + std::string(own_model_name(s));
    if (!also.empty()) std::printf("%s\n", format(W::also_for, {also}).c_str());
    std::printf("%s\n", (downloads(use) ? W::notice_file : W::notice).get());
    return 0;
}

}  // namespace

int weights_main(int argc, char** argv) {
    set_program_name(argc > 0 ? argv[0] : nullptr, "spirula weights");
    std::vector<std::string> args;
    bool yes = false;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--yes" || a == "-y") yes = true;
        else if (a == "--help" || a == "-h") {
            usage();
            return 0;
        } else if (!a.empty() && a[0] == '-') return unknown_option(a);
        else args.push_back(a);
    }
    if (args.empty() || (args[0] == "list" && args.size() == 1)) return list();
    if ((args[0] == "set" || args[0] == "check") && args.size() == 3)
        return set_or_check(args[1], args[2], args[0] == "set", yes);
    if (args[0] == "forget" && args.size() == 2) {
        if (!known_id(args[1])) return 2;
        if (!forget_weights(args[1])) {
            std::fprintf(stderr, "%s\n", format(W::not_saved, {spirula::settings_path()}).c_str());
            return 1;
        }
        std::printf("%s\n", format(W::forgot, {own_model_name(args[1])}).c_str());
        return 0;
    }
    // The words each command takes, its own name included.
    const size_t words = args[0] == "list" ? 1 : args[0] == "forget" ? 2
                       : args[0] == "set" || args[0] == "check" ? 3 : 0;
    if (!words) return usage_error(format(spirula::i18n::msg::cli::err_unknown_command, {args[0]}));
    if (args.size() > words) return unexpected_argument(args[words]);
    usage();
    return 2;
}

}  // namespace app
