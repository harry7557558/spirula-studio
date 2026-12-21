#pragma once
// Getting a checkpoint onto disk.
//
// The artifacts are COLMAP's, fetched from COLMAP's release URLs and verified
// against COLMAP's SHA-256. Nothing is
// bundled, nothing is committed, and nothing of ours is hosted anywhere -- so
// there is no converter to keep in step with an upstream re-export, and the
// bytes we run are the bytes the reference implementation runs.
//
// It never downloads behind the user's back: `spirula sfm` prints what it is
// fetching and from where, and --aliked-model points at a file instead.

#include "nn/io/Fetch.h"
#include "nn/io/OwnWeights.h"

#include <cstddef>
#include <string>

namespace aliked {

// A checkpoint we know how to fetch. The download, the cache directory and the
// SHA-256 check are nn::ensure_file's; what is model-specific is which
// artifact and what to call it.
struct ModelSource {
    const char*   id;    // "aliked-n16rot" -- what --features spells
    nn::FetchFile onnx;
};

// Null when `id` is not one of ours.
const ModelSource* find_model_source(const std::string& id);

// Where a cached checkpoint lives: <cache>/spirula-studio/models/<file>.
// Mirrors src/app/AppPaths.cpp's cache_dir(), duplicated because src/aliked/
// sits below src/app/ in the layering and may not include it.
std::string model_cache_path(const ModelSource& src);

// The published files, and what a file the user chose in place of one holds.
// identify() never throws.
const nn::KnownWeights* known_weights(size_t& n);
nn::WeightsIdentity identify(const std::string& path);

// The file chosen for the id (nn::chosen_weights), else a verified copy fetched
// with `curl` if needed. Throws nn::Error naming the URL to fetch by hand when
// curl is missing, the download fails, or the hash does not match.
std::string ensure_model(const ModelSource& src);

// Resolve what the user asked for: an explicit path is used as-is (and, when
// it happens to be one of the known files, still hash-checked), otherwise the
// id is fetched.
std::string resolve_model(const std::string& id_or_path);

// Lowercase hex SHA-256 of a file's contents. Empty when it cannot be read.
std::string sha256_file(const std::string& path);

}  // namespace aliked
