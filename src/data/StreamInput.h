#pragma once

#include "core/ImageFile.h"
#include "data/DownscaleCache.h"
#include "data/ImageProbe.h"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace spirula::stream_input {

struct Exposure {
    unsigned parts;
    double ev;
};

struct ImageFacts {
    int width, height, channels;
    PixelDType dtype;
    dscache::Format cache_format;
    bool has_transparency;
    int orientation;
    std::optional<Exposure> exposure;
    std::optional<imagefile::DeclaredColor> color;
    std::string format;
};

// One task per training child. Metadata is immutable; the provider may be
// called from parser and decoder workers. Install before starting any work
// and keep it alive until all workers using it have joined.
class Input {
public:
    virtual ~Input() = default;
    virtual const ImageFacts* image(const std::string& path) const = 0;
    // nullopt means outside the manifest's scope; not_found is authoritative.
    virtual std::optional<std::filesystem::file_type> type(const std::filesystem::path& path) const = 0;
    // Immediate, non-hidden regular file names, or null outside the scope.
    virtual std::shared_ptr<const std::vector<std::string>> files(const std::filesystem::path& dir) const = 0;
    virtual std::vector<std::filesystem::path> list(const std::filesystem::path& dir, bool recursive) const = 0;
    virtual std::filesystem::path reference(const std::filesystem::path& base, const std::string& relative) const = 0;
    // Hold the verified source until the decoder closes it. Missing inputs throw.
    virtual std::shared_ptr<const void> ensure_local(const std::string& path) const = 0;
};

namespace detail {
inline std::atomic<const Input*> input{nullptr};
}

class Scope {
public:
    explicit Scope(const Input& input) {
        const Input* expected = nullptr;
        if (!detail::input.compare_exchange_strong(expected, &input))
            throw std::logic_error("a streamed training input is already installed");
    }
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;
    ~Scope() { detail::input.store(nullptr, std::memory_order_release); }
};

inline const Input* active() { return detail::input.load(std::memory_order_acquire); }

inline const ImageFacts* image(const std::string& path) {
    if (const auto* input = active()) return input->image(path);
    return nullptr;
}

[[nodiscard]] inline std::shared_ptr<const void> ensure_local(const std::string& path) {
    if (const auto* input = active()) return input->ensure_local(path);
    return {};
}

inline bool is_regular_file(const std::filesystem::path& path, std::error_code& ec) {
    if (const auto* input = active())
        if (const auto type = input->type(path)) {
            ec.clear();
            return *type == std::filesystem::file_type::regular;
        }
    return std::filesystem::is_regular_file(path, ec);
}

inline bool is_directory(const std::filesystem::path& path, std::error_code& ec) {
    if (const auto* input = active())
        if (const auto type = input->type(path)) {
            ec.clear();
            return *type == std::filesystem::file_type::directory;
        }
    return std::filesystem::is_directory(path, ec);
}

inline bool exists(const std::filesystem::path& path, std::error_code& ec) {
    if (const auto* input = active())
        if (const auto type = input->type(path)) {
            ec.clear();
            return *type != std::filesystem::file_type::not_found;
        }
    return std::filesystem::exists(path, ec);
}

}  // namespace spirula::stream_input
