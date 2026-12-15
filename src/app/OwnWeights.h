#pragma once
// The weights file the user chooses for a model: which models take one,
// whether a chosen file suits the model it was chosen for, and remembering it
// (core/ModelWeights.h). Most are never downloaded; for those Spirula can
// download, a chosen file takes the download's place. The GUI's picker and
// `spirula weights` share all of it; the loaders find the file through the
// lookup installed here.

#include <string>
#include <vector>

// Set when this build runs any of those models.
#if defined(SS_HAVE_LOMA) && SS_HAVE_LOMA && defined(SS_TOOL_SFM)
#define SS_OWN_WEIGHTS_SFM 1
#endif
#if defined(SS_TOOL_GEOMETRY) || defined(SS_TOOL_SAM) || defined(SS_HAVE_ROMA) || \
    defined(SS_OWN_WEIGHTS_SFM)
#define SS_OWN_WEIGHTS 1
#endif

namespace app {

struct OwnModel {
    const char* id;       // what --model, --matcher and the settings say
    const char* name;     // "MoGe-2 ViT-B", for messages
    // A file of one family can be offered as another id of it in the same role:
    // a Metric3D file picked for MoGe-2 ViT-B, never a LoMa descriptor for its matcher.
    const char* family;
    const char* role;
    bool download = false;   // Spirula can also download it
    bool folder = false;     // a folder of the published files, not one file
};
// Only the families this build runs.
const std::vector<OwnModel>& own_models();
const OwnModel* find_own_model(const std::string& id);
const char* own_model_name(const std::string& id);   // the id itself when unknown

struct WeightsCheck {
    std::vector<std::string> serves;   // ids it can be used for, best first
    std::string known;                 // the published download it is, or empty
    std::string sha256;
    std::string what;                  // with `serves` empty: why it cannot be used
    bool fits(const std::string& id) const;
    // Another id of `id`'s family and role the file serves, or empty.
    std::string alternative(const std::string& id) const;
};
// Hashes the file (seconds for a large one, then remembered by size and mtime)
// and reads its tensors: keep it off a UI thread.
WeightsCheck check_weights(const std::string& id, const std::string& path);

// The remembered file (or folder) for `id` when it still exists, else empty.
std::string own_weights_path(const std::string& id);
// For `id`, and for the other roles of its family the file serves (a LoMa
// bundle's detector and descriptor). False when the settings file is not written.
bool remember_weights(const std::string& id, const std::string& path, const WeightsCheck& c);
// Forgets the file for `id` alone: back to the download, or to none.
bool forget_weights(const std::string& id);
// Whether Spirula can also download `id`.
bool downloads(const std::string& id);

// How a loader resolves an id: the remembered file, or an error naming how to
// choose one. Once, before any model loads.
void install_weights_lookup();

// `spirula weights`.
int weights_main(int argc, char** argv);

}  // namespace app
