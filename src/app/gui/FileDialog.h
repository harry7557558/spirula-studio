#pragma once

// The one picker every screen calls. It shows the DESKTOP's file dialog when
// this session has one (src/app/gui/NativeDialog.h) and falls back to the
// minimal ImGui browser below it when it does not -- a bare X server, a
// container, a machine with neither zenity nor kdialog installed. Callers see
// the same interface either way.

#include "app/gui/NativeDialog.h"

#include <string>
#include <vector>

namespace gui {

class FileDialog {
public:
    // FileOrFolder: a model is a file, a reconstruction a directory. Only
    // macOS's panel returns either; elsewhere the desktop picker takes a FILE
    // and a reconstruction is named by one of its own (a transforms.json).
    enum class Mode { Folder, File, Save, FileOrFolder };

    // Whether to prefer the desktop's picker, for every dialog: a panel's own
    // follows the setting GuiApp persists. The built-in browser is what a user
    // who cannot get the system one to appear (or does not want it) falls back to.
    void use_native(bool on) { s_use_native = on; }
    bool native_enabled() const { return s_use_native; }
    bool native_available() const { return NativeDialog::available(); }

    // Arm the dialog; it opens on the next draw(). `extensions` filters File
    // and Save (lowercase, with dot) and a Save appends the first of them to
    // a name typed without one; `multi_select` is File only.
    void open(const std::string& title, Mode mode,
              const std::vector<std::string>& extensions = {},
              const std::string& start_dir = "", bool multi_select = false,
              const std::string& suggested_name = {});

    // Draw the modal if open. Returns true exactly once when the user
    // confirmed a selection; the picked paths are in results(), the first of
    // them in result().
    bool draw();

    // Armed or on screen. ImGui shows one modal at a time, so a caller that is
    // itself a modal has to step aside for this one and needs to know when it
    // is gone -- whether the user confirmed or cancelled.
    bool is_open() const {
        return _is_open || _want_open || _native.busy() || !_replace_path.empty();
    }

    const std::string& result() const { return _result; }
    const std::vector<std::string>& results() const { return _results; }

private:
    void refresh();
    bool is_selected(const std::string& name) const;
    void toggle(const std::string& name);
    bool with_extension(std::string& path) const;

    struct Entry { std::string name; bool is_dir = false; };

    std::string _title = "Select";
    Mode _mode = Mode::Folder;
    bool _multi = false;
    std::vector<std::string> _extensions;
    std::string _cwd;
    std::string _path_edit;          // editable path bar
    std::string _save_name;          // Save mode's name field
    std::vector<Entry> _entries;
    // Basenames of the highlighted entries, in the order they were clicked.
    // Single-select keeps at most one.
    std::vector<std::string> _selected;
    std::string _result;             // _results[0], or "" -- the common case
    std::vector<std::string> _results;
    bool _want_open = false;
    bool _is_open = false;
    NativeDialog _native;
    static inline bool s_use_native = true;
    // A save whose name gained its extension here and turned out to exist:
    // the system picker asked about a different file, so this asks again.
    std::string _replace_path;
    bool _ask_replace = false;
};

}  // namespace gui
