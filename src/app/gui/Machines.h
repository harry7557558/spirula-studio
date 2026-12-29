#pragma once

#include "app/gui/BatchProcess.h"
#include "cluster/Controller.h"

#include <future>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace gui {

namespace machine_ui {
inline const JsonValue& field(const JsonValue& obj, const char* key) {
    static const JsonValue none;
    const auto* value = obj.find(key);
    return value ? *value : none;
}
std::string byte_size(double bytes);
const char* capability_name(const std::string& capability);
}  // namespace machine_ui

// One request at a time, shared by Machines and Batch. No worker accesses
// ImGui, the queue being edited, or any other state owned by the GUI thread.
class Machines {
public:
    int target = 0; // Batch: this machine / machines
    std::string job_file;

    void tick(bool machines, bool batch);
    void shutdown();
    void draw();
    bool draw_batch(const std::vector<BatchRow>& rows); // open the JSON picker
    void draw_row_status(int index, const BatchRow& row) const;
    bool active() const { return running_; }
    bool sharing() const;
    bool lock_batch() const;
    void rows_changed() { row_job_.clear(); }

private:
    using Action = spirula::cluster::Action;
    using Request = spirula::cluster::Request;
    using Reply = spirula::cluster::Reply;
    struct Operation {
        Request request{};
        std::vector<BatchRow> rows;
        int split_parts = 0;
        std::string snapshot;
    };
    struct Result {
        Reply reply;
        std::string snapshot;
    };
    static Result execute(Operation op);
    void submit(Operation op, bool poll = false);
    void send(Action action, const std::string& name = {});
    void receive(Result result);
    bool busy() const { return pending_.has_value() || (flight_.valid() && !polling_); }
    void feedback() const;
    void pairing();
    void draw_card(const JsonValue& node, float width);
    void benchmarks(float width);
    void models(const std::string& name);
    void inspect(const JsonValue& node, float width);
    void limits(const JsonValue& node);
    void confirm(Action action, const std::string& name = {});
    void confirmation();
    void select_node(const JsonValue& node, bool label);
    void preview_dialog();
    void job_progress(float width = 0);

    std::future<Result> flight_;
    std::optional<Operation> pending_;
    Action action_ = Action::Nodes;
    bool polling_ = false, job_action_ = false;
    double nodes_due_ = 0, status_due_ = 0;
    std::string error_, poll_error_;
    JsonValue inventory_, found_, job_, preview_, models_;
    std::string selected_, address_, local_name_, host_address_, shown_code_, entered_code_;
    int port_ = spirula::cluster::kDefaultPort;
    double code_until_ = 0;
    bool showing_code_ = false, joining_ = false, joined_ = false;
    std::optional<Request> confirm_;
    struct LimitDraft {
        double disk = 0, ram = 0;
        int cores = 0;
        std::vector<unsigned> gpus;
        bool restrict_gpus = false;
        struct {
            bool disk = false, ram = false, cores = false, gpus = false;
        } edited;
        void refresh(const JsonValue& node);
    };
    std::map<std::string, LimitDraft> limit_drafts_;
    std::string saving_limits_;
    bool all_ = true;
    std::vector<std::string> nodes_;
    std::vector<spirula::cluster::Benchmark> benchmarks_{
        spirula::cluster::kRecommendedBenchmarks.begin(), spirula::cluster::kRecommendedBenchmarks.end()};
    bool from_file_ = false, mixed_gpus_ = false, show_preview_ = false, running_ = false;
    bool split_training_ = false;
    int split_parts_ = 2;
    std::string job_lookup_, row_job_;
    Operation plan_;
};

}  // namespace gui
