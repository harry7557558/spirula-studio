#pragma once
// The weights files users chose for models Spirula does not download, by model
// id. Kept as `model_weights.<id>=<path>` lines of gui.conf (the file
// core/LicenseConsent.h reads), so the GUI, the CLI and the children the GUI
// launches all resolve an id to the same file.

#include <string>
#include <utility>
#include <vector>

namespace spirula::weights {

inline constexpr const char* kKeyPrefix = "model_weights.";

// The remembered file, or empty. The file may have moved since.
std::string remembered(const std::string& id);
// Every remembered pair, in file order.
std::vector<std::pair<std::string, std::string>> remembered_all();
// Every other line of gui.conf is kept. False when it could not be written.
bool remember(const std::string& id, const std::string& path);
bool forget(const std::string& id);

}  // namespace spirula::weights
