#pragma once
// Choosing the weights file for a model (app/OwnWeights.h), one Spirula does
// not download or one in place of a download: the rows under a model choice,
// the check that runs on the picked file, and the dialog that warns about it
// or offers to switch to the model it holds. One per window; GuiApp opens the
// file dialog for it.

#include "app/OwnWeights.h"

#include <functional>
#include <future>
#include <string>
#include <vector>

namespace gui {

// How a screen moves its selection to another model the file holds. Empty:
// it cannot, and a file for another model is refused.
struct OwnWeightsSwitch {
    std::function<bool(const std::string& id)> can;
    std::function<void(const std::string& id)> to;
};

// A downloadable model a screen offers a file for.
struct WeightsChoice {
    std::string id;
    OwnWeightsSwitch sw;
};

class OwnWeightsPicker {
public:
    // How the file (or folder) dialog is opened, starting in `dir`, and whether
    // it still is; a confirmed answer comes back through picked().
    using Open = std::function<void(const std::string& title, const std::string& dir, bool folder)>;
    void set_dialog(Open open, std::function<bool()> is_open) {
        _open = std::move(open);
        _is_open = std::move(is_open);
    }

    // `then` runs once a file is remembered for `id` or the id switched to.
    void choose(const std::string& id, OwnWeightsSwitch sw = {}, std::function<void()> then = {});
    void picked(const std::string& path);   // empty: the dialog was cancelled

    // "Choose weights file…" while none is chosen, else the file and "Change…".
    void draw_row(const std::string& id, const OwnWeightsSwitch& sw = {});
    // A downloadable model: with a file chosen, it, "Change…" and "Use the
    // download", and true; else nothing and false.
    bool draw_chosen(const std::string& id, const OwnWeightsSwitch& sw = {});
    // Beside a download button: choose a file (or folder) for `id` instead.
    // `compact`: "Use a file…", where the model's name does not fit.
    void draw_choose(const std::string& id, const OwnWeightsSwitch& sw = {},
                     bool compact = false);
    // Beside "ready": a small "Use a file…", a menu of names when several.
    void draw_use_file(const std::vector<WeightsChoice>& choices);
    // Every frame, before the file dialog is drawn.
    void draw_modal();
    bool busy() const { return !_id.empty(); }
    const std::string& pending() const { return _id; }   // the id being chosen for

    // What the log shows when a file is taken, for GuiApp to print.
    std::vector<std::string> drain_log();

private:
    void use(const std::string& id);
    void finish();

    Open _open;
    std::function<bool()> _is_open;
    std::string _id, _path;
    OwnWeightsSwitch _switch;
    std::function<void()> _then;
    std::future<app::WeightsCheck> _check;
    app::WeightsCheck _result;
    bool _have_result = false, _dialog_open = false;
    std::vector<std::string> _log;
};

}  // namespace gui
