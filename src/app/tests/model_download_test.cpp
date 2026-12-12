#include "app/gui/ModelCache.h"
#include "core/Sha256.h"

#include <chrono>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <stdexcept>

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
            require(e && e->own_weights && !e->family[0] && !never.start(*e) &&
                        never.state() == gui::FileDownload::State::Idle,
                    "a SAM 3 entry is offered for download");
        }
        std::printf("PASS checksum success/failure, cancellation, previous-file preservation, "
                    "no SAM 3 download\n");
        return 0;
    } catch (const std::exception& error) { std::fprintf(stderr,"FAIL: %s\n",error.what()); return 1; }
}
