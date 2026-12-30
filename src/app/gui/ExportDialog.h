#pragma once

// The viewer's Export dialog: the open model written as another splat format
// (app/ModelExport.h) on a worker thread, with its options and progress.

#include "app/ModelExport.h"

#include <atomic>
#include <functional>
#include <future>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

namespace gui {

class ExportDialog {
public:
    // Asks for a save path: (extension, folder, suggested name).
    using Pick = std::function<void(const std::string&, const std::string&, const std::string&)>;

    // How an export ended, for the owner's notification. A success also closes
    // the dialog; a failure it shows, or a cancel, is not sent.
    struct Finished {
        bool ok = false;
        std::string output, message;
    };

    ~ExportDialog() { stop(); }
    // Opens on the next draw() for `source`: a run, checkpoint or splat file.
    void open(const std::string& source);
    // Shows it again as it was, running or not.
    void show() { _want_open = !_source.empty(); }
    // Steps aside while the owner's picker is up and comes back with picked().
    void draw(bool picker_open, const Pick& pick);
    void picked(const std::string& path);
    bool busy() const { return _busy.load(); }
    float progress() const { return _progress.load(); }
    std::optional<Finished> take_finished();
    // Cancel a running export and wait for it.
    void stop();

private:
    void start();
    // `rename` changes the extension even where the name already suits the format.
    void follow_format(bool rename = false);
    void follow_name();
    const char* extension() const;
    app::ExportOptions options() const;

    std::string _source;
    std::future<app::ExportSource> _inspecting;
    std::optional<app::ExportSource> _info;
    std::string _inspect_error;
    int _format = 2, _frame = 0, _sh = 0, _spz = 0, _sog = 0, _usd = 0;  // SPZ first: the widest-read small format
    float _disc = 0.01f;
    std::string _output;
    bool _output_auto = true;  // named after the source until the user names it
    bool _want_open = false, _shown = false, _reopen = false;

    std::thread _worker;
    std::atomic<bool> _busy{false}, _cancel{false};
    std::atomic<float> _progress{0.0f};
    std::mutex _mu;
    std::string _result, _error;  // under _mu
    std::optional<Finished> _finished;  // under _mu
    bool _close = false;                // under _mu: a success closes the dialog
};

}  // namespace gui
