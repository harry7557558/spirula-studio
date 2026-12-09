#pragma once
// Getting a checkpoint onto disk: the shared cache directory, the download,
// and the SHA-256 that has to match before a parser sees the bytes.
//
// The URL tables stay with the models (aliked/model/Fetch.h,
// metric3d/model/Fetch.h) because which artifact to fetch is a model decision.
// Everything below that -- where it lands, how it is verified, what happens to
// a half-finished download -- is not, and there is one copy of it here.
//
// Nothing is bundled: the upstream URL is tried first, so the bytes we run are
// the bytes the reference implementation runs. The fallback mirror
// (core/ModelMirror.h) holds identical files, and the SHA-256 holds it to that.

#include <cstdint>
#include <functional>
#include <string>

namespace nn {

// One artifact. `sha256` is lowercase hex, checked after download and again on
// a load whenever the cached file's size or modification time differs from its
// last check -- a truncated or rewritten artifact must not reach the parser.
struct FetchFile {
    const char* file = nullptr;    // basename in the cache directory
    const char* url = nullptr;
    const char* sha256 = nullptr;
    uint64_t    bytes = 0;         // approximate, for the "downloading N MB" line
    // A second host that already carries the same bytes; null for the
    // project's own mirror (core/ModelMirror.h), which re-hosts under `file`.
    const char* mirror = nullptr;
    // Licences the user must have accepted before this file is DOWNLOADED
    // (core/LicenseConsent.h): one family or a comma list; null for none. A copy
    // already in the cache is returned as it is.
    const char* license_family = nullptr;
};

// Where `f` is fetched from when `url` fails.
std::string mirror_url(const FetchFile& f);

// <cache>/spirula-studio/models. Mirrors src/app/AppPaths.cpp's
// cache_dir(); duplicated rather than shared because src/nn/ sits below
// src/app/ in the layering and may not include it.
std::string model_cache_dir();
std::string cached_path(const FetchFile& f);

// A verified local copy, fetched with the system `curl` from `url`, then the
// mirror, if missing; `tag` prefixes its progress lines. Throws nn::Error naming
// both URLs (or, with SS_NO_AUTO_FETCH set, refusing to download) or on a refusal.
std::string ensure_file(const FetchFile& f, const char* tag);

// The licence gate: the application installs it (terms, prompt and record are
// its business) and it throws to refuse a family list. With none installed a file
// that names a family is refused, so forgetting one cannot let it through.
using LicenseGate = std::function<void(const char* families)>;
void set_license_gate(LicenseGate gate);
// The same gate for a file that is not downloaded: a model whose every
// checkpoint carries licensed weights asks before it opens a path the user named.
void require_licenses(const char* families);

// Lowercase hex SHA-256 of a file's contents. Empty when it cannot be read.
std::string sha256_file(const std::string& path);

}  // namespace nn
