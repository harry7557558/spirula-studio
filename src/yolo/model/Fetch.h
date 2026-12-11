#pragma once
// Which Ultralytics export to fetch for an id. The files are Ultralytics' own
// ONNX exports, fetched from its assets release only (never the project mirror)
// and verified by SHA-256; the download, the cache directory and the licence
// gate are nn/io/Fetch.h's.

#include "nn/io/Fetch.h"

#include <string>

namespace yolo {

// The consent family every YOLO checkpoint names. Ultralytics releases the
// weights under AGPL-3.0; the text is registered in app/ModelLicenses.h.
inline constexpr const char* kLicenseFamily = "yolo";
inline constexpr const char* kLicenseUrl =
    "https://github.com/ultralytics/ultralytics/blob/main/LICENSE";

struct ModelSource {
    const char*   id;   // "yolo26n-seg", what --model spells
    nn::FetchFile onnx;
};

// Null when `id` is not one of ours.
const ModelSource* find_model_source(const std::string& id);
std::string model_id_list();

// A verified local copy of a known id, else `id_or_path` itself when it is a
// file that exists. Throws nn::Error.
std::string resolve_model(const std::string& id_or_path);

}  // namespace yolo
