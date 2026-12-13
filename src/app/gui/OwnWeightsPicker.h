#pragma once
// Choosing the weights file for a model Spirula does not download
// (app/OwnWeights.h): the row under a model choice, the check that runs on
// the picked file, and the dialog that warns about it or offers to switch to
// the model it holds. One per window; GuiApp opens the file dialog for it.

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

class OwnWeightsPicker {
public:
    // How the file dialog is opened, starting in `dir`, and whether it still
    // is; a confirmed answer comes back through picked().
    void set_dialog(std::function<void(const std::string& title, const std::string& dir)> open,
                    std::function<bool()> is_open) {
        _open = std::move(open);
        _is_open = std::move(is_open);
    }

    // `then` runs once a file is remembered for `id` or the id switched to.
    void choose(const std::string& id, OwnWeightsSwitch sw = {}, std::function<void()> then = {});
    void picked(const std::string& path);   // empty: the dialog was cancelled

    // "Choose weights file…" while none is chosen, else the file and "Change…".
    void draw_row(const std::string& id, const OwnWeightsSwitch& sw = {});
    // Every frame, before the file dialog is drawn.
    void draw_modal();
    bool busy() const { return !_id.empty(); }
    const std::string& pending() const { return _id; }   // the id being chosen for

    // What the log shows when a file is taken, for GuiApp to print.
    std::vector<std::string> drain_log();

private:
    void use(const std::string& id);
    void finish();

    std::function<void(const std::string&, const std::string&)> _open;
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
