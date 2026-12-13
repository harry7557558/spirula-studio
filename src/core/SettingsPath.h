#pragma once
// Where gui.conf is, for code that cannot reach app::config_dir() (core/ and
// the CLI read the GUI's settings too), and how a writer replaces it safely.

#include <string>

namespace spirula {

// <config>/spirula-studio/gui.conf. Empty when neither XDG_CONFIG_HOME nor HOME
// is set (APPDATA on Windows): app::config_dir() falls back to the working
// directory there, and settings read from there are not the user's.
std::string settings_path();

// A name for a file written beside `path` and renamed over it. Different for every
// caller, so two writers (the GUI and a CLI) cannot trample each other's half-written copy.
std::string scratch_path_for(const std::string& path);

}  // namespace spirula
