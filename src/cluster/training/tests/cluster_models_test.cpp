#include "cluster/training/Models.h"

#include "app/OwnWeights.h"
#include "core/HashLedger.h"

#include <cstdlib>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace fs = std::filesystem;
using namespace spirula::cluster;

namespace {

void require(bool condition, const char* why) {
    if (!condition) throw std::runtime_error(why);
}

template<class Function>
void refuses(Function f, const char* why) {
    try { f(); }
    catch (const std::exception&) { return; }
    throw std::runtime_error(why);
}

void write(const fs::path& path, const std::string& data) {
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary);
    out << data;
    out.close();
    require(bool(out), "cannot write model test fixture");
}

void materialize(const fs::path& inputs, const Manifest& manifest, const BlobFiles& blobs) {
    fs::create_directories(inputs);
    for (const auto& entry : manifest) {
        auto dest = resolve_path(inputs, entry.path);
        fs::create_directories(dest.parent_path());
        fs::copy_file(blobs.at(entry.blob.sha256), dest);
    }
}

#ifdef SS_OWN_WEIGHTS
// ModelProto(graph(initializer(external_data(location), data_location=EXTERNAL))).
std::string bytes_field(char tag, const std::string& value) {
    return std::string(1, tag) + static_cast<char>(value.size()) + value;
}

void onnx_dependencies(const fs::path& root, spirula::HashLedger& ledger) {
    const auto local = root / "custom.onnx";
    const std::string reference = "payload/weights.bin";
    const auto location = bytes_field('\x0a', "location") + bytes_field('\x12', reference);
    write(local, std::string("\x08\x08", 2) + bytes_field('\x3a',
        bytes_field('\x2a', bytes_field('\x6a', location) + std::string("\x70\x01", 2))));
    refuses([&] { model_files(local.u8string()); }, "ONNX with missing weights was offered");
    write(root / reference, "external tensor data");
    const auto models = model_files(local.u8string());
    Manifest files;
    BlobFiles blobs;
    append_models(models, files, blobs, ledger);
    const auto primary = model_input_relative(models);
    const auto inputs = root / "onnx-inputs";
    materialize(inputs, files, blobs);
    require(task_model_path(inputs, ManifestPaths(files), primary).filename() == "custom.onnx",
            "ONNX graph could not bind its nested tensor data");
    files.pop_back();
    refuses([&] { task_model_path(inputs, ManifestPaths(files), primary); },
            "ONNX accepted unmanifested external data already on disk");
}
#endif

#ifdef SS_TOOL_SAM
void chosen_sam3(const fs::path& root, spirula::HashLedger& ledger) {
#ifdef _WIN32
    require(_putenv_s("APPDATA", (root / "config").string().c_str()) == 0, "cannot isolate settings");
#else
    require(setenv("XDG_CONFIG_HOME", (root / "config").string().c_str(), 1) == 0, "cannot isolate settings");
#endif
    const auto owner = root / "owner-selected.ggml";
    write(owner, "owner-selects-this-file");
    require(app::remember_weights("sam3-q4_0", owner.u8string(), {}), "cannot set test owner's weights");
    const auto chosen = model_files("sam3-q4_0");
    require(chosen.front().chosen && chosen.front().path == owner,
            "SAM3 did not resolve to the owner's chosen file");
    require(model_input_relative(chosen) == "models/sam3-q4_0.ggml", "SAM3 staging name was not canonical");
    Manifest files;
    BlobFiles blobs;
    append_models(chosen, files, blobs, ledger);
    const auto inputs = root / "sam3-inputs";
    materialize(inputs, files, blobs);
    const auto bound = task_model_path(inputs, ManifestPaths(files), model_input_relative(chosen));
    require(bound != owner && app::own_weights_path("sam3-q4_0") == owner.string(),
            "SAM3 binding did not remain local to a task");
}
#endif

void stage_and_bind(const fs::path& root, spirula::HashLedger& ledger) {
    const auto weights = root / "local-weight.bin";
    const auto vocab = root / "vocab.txt";
    write(weights, "local detector weights");
    write(vocab, "a\nb\n");
    const std::vector<ModelFile> sources = {
        {"test-detector", weights, "models/detector/weights.bin", true},
        {"test-detector", vocab, "models/detector/vocab.txt", true},
        {"test-detector", vocab, "models/bert-cache-vocab.txt", false},
    };
    Manifest files;
    BlobFiles blobs;
    append_models(sources, files, blobs, ledger);
    append_models(sources, files, blobs, ledger);
    require(files.size() == 3 && blobs.size() == 2, "shared dependency was not deduplicated");
    require(encode_manifest(files).find(weights.u8string()) == std::string::npos,
            "manifest leaked a coordinator-local path");
    refuses([&] { append_models({{"test-detector", vocab, "models/detector/weights.bin", true}},
                                files, blobs, ledger); }, "conflicting checkpoint basename was accepted");
    const auto inputs = root / "detector-inputs";
    materialize(inputs, files, blobs);
    const auto& relative = files.front().path;
    require(task_detector_path(inputs, ManifestPaths(files), relative) == resolve_path(inputs, relative),
            "detector did not bind with its staged vocabulary");
    require(task_model_path(inputs, ManifestPaths(files), "models/detector").filename() == "detector",
            "a manifested pack directory could not be bound");
    write(inputs / "models/detector/undeclared.bin", "undeclared");
    refuses([&] { task_model_path(inputs, ManifestPaths(files), "models/detector"); },
            "pack binding accepted an undeclared member");
    files[1].role = FileRole::Startup;
    refuses([&] { task_detector_path(inputs, ManifestPaths(files), relative); },
            "detector accepted a vocabulary not staged as a model");
}

}  // namespace

int main() {
    struct Scratch {
        fs::path root = spirula::reserve_file_directory(fs::temp_directory_path() / "spirula-cluster-models");
        ~Scratch() { std::error_code ec; fs::remove_all(root, ec); }
    } scratch;
    try {
        spirula::HashLedger ledger(scratch.root / "hashes");
        stage_and_bind(scratch.root, ledger);
#ifdef SS_OWN_WEIGHTS
        onnx_dependencies(scratch.root, ledger);
#endif
#ifdef SS_TOOL_SAM
        chosen_sam3(scratch.root, ledger);
#endif
        std::cout << "cluster_models_test passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
