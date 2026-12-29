#include "app/cluster/Streaming.h"

#include "cluster/store/ManifestPaths.h"
#include "core/ExrImage.h"
#include "core/Sha256.h"
#include "core/TiffImage.h"
#include "data/ImageDiscovery.h"
#include "sfm/core/Exif.h"

#include <algorithm>
#include <mutex>
#include <utility>

namespace spirula::cluster {
namespace {
namespace fs = std::filesystem;
using stream_input::ImageFacts;
using Names = std::vector<std::string>;

bool hidden(const fs::path& path) {
    return std::any_of(path.begin(), path.end(), image_discovery::is_hidden);
}

fs::path absolute_path(const fs::path& path) {
    auto out = fs::absolute(path).lexically_normal();
    if (out.has_relative_path() && !out.has_filename()) out = out.parent_path();
    return out;
}

std::optional<ImageFacts> probe(const std::string& path) {
    imagefile::Info info;
    if (!probe_image_header(path.c_str(), info) || info.width <= 0 || info.height <= 0 ||
        info.channels < 1 || info.channels > 4)
        return std::nullopt;
    const auto cache = dscache::format_of(path);
    const bool is_exr = cache == dscache::Format::None && exr::is_exr(path);
    const bool is_tiff = cache == dscache::Format::None && !is_exr && tiff::is_tiff(path);
    const char* format = cache == dscache::Format::Jpeg ? "JPEG"
                       : cache == dscache::Format::Png ? "PNG"
                       : is_exr ? "EXR" : is_tiff ? "TIFF" : "STB";
    ImageFacts facts{info.width, info.height, info.channels, probe_training_pixel_dtype(path),
                     cache, (info.channels == 2 || info.channels == 4) && image_has_transparency(path),
                     1, std::nullopt, std::nullopt, format};
    if (cache == dscache::Format::Jpeg || is_tiff) {
        const auto exif = sfm::readExif(path);
        facts.orientation = exif.orientation;
        double ev;
        if (sfm::exifExposureEv(exif, ev))
            facts.exposure = stream_input::Exposure{sfm::exifExposureParts(exif), ev};
    }
    if (is_exr || is_tiff) {
        imagefile::DeclaredColor color;
        if (imagefile::declared_color_space(path, color)) facts.color = std::move(color);
    }
    return facts;
}

struct StagedView {
    std::mutex mutex;
    size_t readers = 0;
    fs::path temporary;

    void remove_temporary() {
        if (temporary.empty()) return;
        std::error_code ec;
        const auto type = fs::symlink_status(temporary, ec).type();
        if (type == fs::file_type::regular) fs::remove(temporary, ec);
        if (!ec || type == fs::file_type::not_found) temporary.clear();
    }
};

struct Lease {
    explicit Lease(std::shared_ptr<StagedView> view) : view(std::move(view)) {}
    ~Lease() {
        if (!held) return;
        std::lock_guard<std::mutex> lock(view->mutex);
        if (--view->readers == 0) view->remove_temporary();
    }
    const std::shared_ptr<StagedView> view;
    bool held = false;
};

class StreamedDataset final : public stream_input::Input {
public:
    StreamedDataset(fs::path root, Manifest files, ProbeTable facts, Materialize materialize)
        : root_(absolute_path(root)), paths_(std::move(files)), facts_(std::move(facts)),
          materialize_(std::move(materialize)), views_(paths_.files().size()) {
        std::map<std::string, Names, std::less<>> names;
        for (size_t i = 0; i < views_.size(); ++i) {
            const auto& entry = paths_.files()[i];
            if (entry.role == FileRole::View) {
                if (facts_.find(entry.blob.sha256) == facts_.end() || !materialize_)
                    throw std::invalid_argument("missing streamed view source or facts: " + entry.path);
                views_[i] = std::make_shared<StagedView>();
            }
            const auto path = fs::u8path(entry.path);
            if (!hidden(path)) names[path.parent_path().generic_u8string()].push_back(path.filename().string());
        }
        for (auto& [dir, entries] : names) {
            std::sort(entries.begin(), entries.end());
            names_.emplace(dir, std::make_shared<const Names>(std::move(entries)));
        }
    }

    const ImageFacts* image(const std::string& path) const override {
        const auto rel = key(path);
        if (!rel) return nullptr;
        const auto* entry = paths_.file(*rel);
        if (!entry) return nullptr;
        const auto facts = facts_.find(entry->blob.sha256);
        return facts == facts_.end() ? nullptr : &facts->second;
    }

    std::optional<fs::file_type> type(const fs::path& path) const override {
        const auto rel = key(path);
        if (!rel) return std::nullopt;
        if (paths_.file(*rel)) return fs::file_type::regular;
        return paths_.is_directory(*rel) ? fs::file_type::directory : fs::file_type::not_found;
    }

    std::shared_ptr<const Names> files(const fs::path& dir) const override {
        const auto rel = key(dir);
        if (!rel) return {};
        const auto it = names_.find(*rel);
        if (it != names_.end()) return it->second;
        static const auto empty = std::make_shared<const Names>();
        return empty;
    }

    std::vector<fs::path> list(const fs::path& dir, bool recursive) const override {
        const auto rel = key(dir);
        std::vector<fs::path> out;
        if (!rel || !paths_.is_directory(*rel)) return out;
        for (const auto& entry : paths_.list(*rel, recursive)) {
            if (entry.directory) continue;
            const auto path = fs::u8path(entry.path);
            if (!hidden(path)) out.push_back(root_ / path);
        }
        return out;
    }

    fs::path reference(const fs::path& base, const std::string& relative) const override {
        const auto dir = key(base);
        if (!dir) throw std::invalid_argument("streamed input reference is outside the dataset");
        const auto* entry = paths_.file(dir->empty() ? relative : *dir + "/" + relative);
        if (entry && entry->role == FileRole::View) {
            const auto& view = views_[entry - paths_.files().data()];
            std::lock_guard<std::mutex> lock(view->mutex);
            return paths_.resolve_reference(root_, *dir, relative);
        }
        return paths_.resolve_reference(root_, *dir, relative);
    }

    std::shared_ptr<const void> ensure_local(const std::string& path) const override {
        const auto rel = key(path);
        if (!rel) return {};  // e.g. a mask generated under this run's output directory
        const auto* entry = paths_.file(*rel);
        if (!entry) {
            if (image_discovery::generated_cache(root_ / fs::u8path(*rel))) return {};
            throw std::runtime_error("cannot read undeclared streamed input: " + *rel);
        }
        if (entry->role != FileRole::View) {
            if (!fs::is_regular_file(resolve_path(root_, entry->path)))
                throw std::runtime_error("missing streamed startup input: " + entry->path);
            return {};
        }

        const auto& view = views_[entry - paths_.files().data()];
        auto lease = std::make_shared<Lease>(view);
        std::lock_guard<std::mutex> lock(view->mutex);
        if (view->readers == 0) {
            try {
                auto local = resolve_path(root_, entry->path);
                if (!fs::exists(local)) {
                    // Record ownership before transfer in case publication
                    // succeeds but the callback fails before acknowledging it.
                    view->temporary = local;
                    materialize_(*entry);
                    local = resolve_path(root_, entry->path);
                }
                // Existing originals are verified but never owned by this gate.
                if (!fs::is_regular_file(local) || fs::file_size(local) != entry->blob.size ||
                    sha256_file(local) != entry->blob.sha256)
                    throw std::runtime_error("streamed view failed verification: " + entry->path);
            } catch (...) {
                view->remove_temporary();
                throw;
            }
        }
        ++view->readers;
        lease->held = true;
        return lease;
    }

private:
    std::optional<std::string> key(const fs::path& path) const {
        if (path.empty()) return std::nullopt;
        const auto rel = absolute_path(path).lexically_relative(root_);
        if (rel.empty() || rel.has_root_path() || *rel.begin() == "..") return std::nullopt;
        return rel == "." ? std::string() : rel.generic_u8string();
    }

    fs::path root_;
    ManifestPaths paths_;
    ProbeTable facts_;
    Materialize materialize_;
    std::vector<std::shared_ptr<StagedView>> views_;
    std::map<std::string, std::shared_ptr<const Names>, std::less<>> names_;
};
}  // namespace

ProbeTable probe_training_files(const fs::path& root, Manifest& files) {
    // Derived files can be reconstructed from their verified source and must
    // never shadow that source in the task namespace.
    validate_manifest(files);
    files.erase(std::remove_if(files.begin(), files.end(), [&](const ManifestEntry& entry) {
        return image_discovery::generated_cache(root / fs::u8path(entry.path));
    }), files.end());
    ProbeTable facts;
    for (auto& entry : files) {
        if (entry.role != FileRole::Startup && entry.role != FileRole::View) continue;
        if (facts.find(entry.blob.sha256) == facts.end()) {
            if (auto f = probe(resolve_path(root, entry.path).string()))
                facts.emplace(entry.blob.sha256, std::move(*f));
        }
        if (facts.find(entry.blob.sha256) != facts.end()) entry.role = FileRole::View;
        else if (entry.role == FileRole::View)
            throw std::runtime_error("cannot probe streamed view: " + entry.path);
    }
    return facts;
}

std::unique_ptr<stream_input::Input> stream_dataset(const fs::path& root, Manifest files,
                                                   ProbeTable facts, Materialize materialize) {
    return std::make_unique<StreamedDataset>(root, std::move(files), std::move(facts), std::move(materialize));
}

}  // namespace spirula::cluster
