#include "app/OwnWeights.h"
#include "app/gui/ModelCache.h"
#include "core/ModelWeights.h"
#include "core/Sha256.h"

#include <chrono>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

namespace fs = std::filesystem;

namespace {
void require(bool value, const char* message) { if (!value) throw std::runtime_error(message); }

struct Fixture {
    fs::path root = fs::temp_directory_path() /
        ("spirula-download-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Fixture() { fs::create_directories(root); }
    ~Fixture() { std::error_code error; fs::remove_all(root,error); }
};

void wait(gui::FileDownload& download) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
    while (download.state() == gui::FileDownload::State::Running) {
        require(std::chrono::steady_clock::now() < deadline,"download fixture timed out");
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
}

std::string file_url(const fs::path& path) {
    const auto source = fs::absolute(path).generic_string();
    std::string encoded;
    for (const unsigned char c : source) {
        if (std::isalnum(c) || c == '/' || c == ':' || c == '-' || c == '_' || c == '.') encoded += (char)c;
        else { char escape[4]; std::snprintf(escape,sizeof escape,"%%%02X",c); encoded += escape; }
    }
    return "file://" + std::string(source.front() == '/' ? "" : "/") + encoded;
}

gui::PendingDownload verified(std::string url, std::string dest, uint64_t bytes, std::string sha256) {
    gui::PendingDownload download{std::move(url),std::move(dest),bytes};
    download.sha256 = std::move(sha256);
    return download;
}
}

int main() {
    try {
        Fixture fixture;
        const auto source = fixture.root / "source.bin", destination = fixture.root / "verified.bin";
        { std::ofstream output(source,std::ios::binary); output << "verified fixture bytes"; }
        const auto digest = spirula::sha256_file(source.string());
        gui::FileDownload download;
        download.start(verified(file_url(source),destination.string(),fs::file_size(source),digest));
        wait(download);
        require(download.state() == gui::FileDownload::State::Done && download.path() == destination.string() &&
                spirula::sha256_file(destination.string()) == digest,"valid download was not verified and published");
        download.start(verified(file_url(source),destination.string(),fs::file_size(source),std::string(64,'0')));
        wait(download);
        require(download.state() == gui::FileDownload::State::Failed &&
                spirula::sha256_file(destination.string()) == digest && !fs::exists(destination.string() + ".part"),
                "checksum failure replaced a verified file or retained corrupt partial bytes");
        download.start(verified(file_url(source),destination.string(),fs::file_size(source),digest));
        download.cancel(); wait(download);
        require(download.state() == gui::FileDownload::State::Cancelled &&
                spirula::sha256_file(destination.string()) == digest,"cancelled download replaced the previous verified file");
        // SAM 3 is the user's file: no catalog entry of it ever starts a download.
        for (const char* id : {"sam3-q4_0", "sam3-f16"}) {
            const gui::ModelEntry* e = gui::find_model(id);
            gui::FileDownload never;
            require(e && e->own_weights && !never.start(*e) &&
                        never.state() == gui::FileDownload::State::Idle,
                    "a SAM 3 entry is offered for download");
        }
        // Spirula's class packs head the list, each a download held to its SHA-256.
        const auto& catalog = gui::model_catalog();
        require(std::string(catalog.front().id) == "spirula-masks-base",
                "Spirula masks is not the first entry");
        int packs = 0;
        for (const gui::ModelEntry& e : catalog) {
            if (e.kind != gui::MaskModelKind::Classes) continue;
            ++packs;
            require(!e.own_weights && e.url && e.sha256 && std::string(e.sha256).size() == 64,
                    "a Spirula masks entry is not a checked download");
            // A fast entry fetches its full-size base first.
            const gui::ModelEntry* base = e.base_id ? gui::find_model(e.base_id) : nullptr;
            require(!e.base || (base && base->base == nullptr &&
                                std::string(base->file) == e.base->file),
                    "a fast Spirula masks entry does not name its listed base");
        }
        require(packs == 4 && gui::find_model("spirula-masks-small") &&
                    gui::find_model("spirula-masks-small-fast"),
                "Spirula mask base and small, full and fast, are not all listed");
        // A file chosen for a downloadable entry stands in for its download.
        const fs::path conf = fixture.root / "config";
#ifdef _WIN32
        _putenv_s("APPDATA", conf.string().c_str());
#else
        setenv("XDG_CONFIG_HOME", conf.string().c_str(), 1);
#endif
        const auto chosen = fixture.root / "mine" / "tiny.ggml";
        fs::create_directories(chosen.parent_path());
        { std::ofstream output(chosen, std::ios::binary); output << "a SAM 2.1 of my own"; }
        const gui::ModelEntry* tiny = gui::find_model("sam2.1-tiny");
        const gui::TextDetector* gd = gui::find_detector("gdino-tiny");
        require(tiny && gd && app::remember_weights(tiny->id, chosen.string(), {}) &&
                    app::remember_weights(gd->id, chosen.string(), {}),
                "could not remember a chosen file");
        gui::FileDownload never;
        require(gui::model_path(*tiny) == chosen.string() && gui::model_is_cached(*tiny) &&
                    gui::detector_path(*gd) == chosen.string() &&
                    gui::detector_weights_ready(*gd) && !never.start(*tiny),
                "a chosen file did not take the download's place");
        // The detector reads the vocab.txt beside its file, so nothing is left to fetch.
        { std::ofstream output(chosen.parent_path() / "vocab.txt"); output << "[PAD]\n"; }
        require(gui::detector_is_cached(*gd) && gui::missing_download_bytes(*tiny, gd) == 0,
                "a chosen detector with its vocab beside it still wants a download");
        fs::remove(chosen);
        std::this_thread::sleep_for(std::chrono::milliseconds(1100));   // own_weights_path's 1 s
        require(gui::model_path(*tiny) != chosen.string(),
                "a chosen file that is gone is still used");
        require(app::forget_weights(tiny->id) && spirula::weights::remembered(tiny->id).empty(),
                "forgetting a chosen file did not go back to the download");
        std::printf("PASS checksum success/failure, cancellation, previous-file preservation, "
                    "no SAM 3 download, chosen files in place of downloads\n");
        return 0;
    } catch (const std::exception& error) { std::fprintf(stderr,"FAIL: %s\n",error.what()); return 1; }
}
