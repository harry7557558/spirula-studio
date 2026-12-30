#pragma once

// What built the dataset in a workspace, kept beside it: the panel as it was
// when a run last started -- restored when the panel is pointed back at the
// folder -- and, per step, the settings that step's output on disk was made
// with, which is what DatasetPlan.h compares against. docs/notes/dataset-rerun.md

#include "app/gui/DatasetPrep.h"
#include "data/Json.h"

#include <string>
#include <vector>

namespace gui {

// In the workspace root, dotted: no parser looks for it.
inline constexpr const char* kDatasetRecordFile = ".spirula-dataset.json";

enum class Step { Frames, Masks, Model, Dense, Geometry };
inline constexpr int kNumSteps = 5;

// One setting a step's output depends on. `scope` is what it applies to -- an
// input, a camera folder -- and empty for the whole dataset. `value` is
// compared as text, so it is an identifier and never translated.
struct StepField {
    std::string key, scope, value;
    bool operator==(const StepField& o) const {
        return key == o.key && scope == o.scope && value == o.value;
    }
};
using StepFields = std::vector<StepField>;

struct StepRecord {
    bool present = false;
    // New each time the step writes its output, so a step made from an older
    // output of the one before it can tell (`frames_id` and so on).
    std::string id;
    std::string frames_id, masks_id, model_id;
    // False from the moment the step starts until it finishes.
    bool complete = false;
    StepFields fields;
    // Geometry: the kinds of map it finished, "normal" / "depth".
    std::vector<std::string> made;
    // Masks: started over older masks, which resuming would keep where not yet redone.
    bool replaces = false;
    // Frames: the videos they were cut from. Not a field: how the stems were
    // numbered follows from the fields, it does not decide a reuse.
    std::vector<PrepCapture> captures;
};

struct RecordFolders {
    std::string image_dir;
    std::string mask_dir;
    bool mask_flipped = false;
};

struct DatasetRecord {
    bool present = false;
    // DatasetPreset's field table, each setting as the run that made its
    // step left it: one that kept the reconstruction does not speak for it.
    JsonValue settings;
    // encode_record_inputs, as the last run started, and as the run that
    // made each step did; for Masks, as it started making them.
    JsonValue inputs;
    JsonValue step_inputs[kNumSteps];
    StepRecord steps[kNumSteps];
    RecordFolders folders;
    const StepRecord& step(Step s) const { return steps[(int)s]; }
};

// Never throws: an unreadable file is no record.
DatasetRecord read_dataset_record(const std::string& workspace);

enum class RecordSettingsSource { Launch, FrameReview };   // review keeps the launch's Masks draft

// Each rewrites only its own part of the file. `makes` names the steps the run
// starting now makes, which the settings are then recorded as making; Masks'
// copy is written by write_step_record when that step starts.
void write_record_settings(const std::string& workspace,
                           const std::string& settings_json,
                           const std::string& inputs_json,
                           const bool makes[kNumSteps],
                           RecordSettingsSource source = RecordSettingsSource::Launch);
// With `mask_inputs`, also records the inputs and settings the masks are made from.
void write_step_record(const std::string& workspace, Step step,
                       const StepRecord& rec, JsonValue mask_inputs = {},
                       const std::string& mask_settings_json = {});
void write_record_folders(const std::string& workspace,
                          const RecordFolders& folders);
RecordFolders resolve_record_folders(const DatasetRecord& rec,
                                     const std::string& workspace);
std::string new_step_id();

// The input rows' own settings, including the clicks and areas drawn on them.
struct RecordedScan {
    std::string path;
    bool bag = false;
    app::BagSelect select;
    double clip_start = 0.0, clip_end = 0.0;
    app::FrameStencil stencil;
    std::map<std::string, StencilFollow> stencil_follow;
};
struct RecordedScans {
    std::vector<RecordedScan> rows;
    bool photos = true, in_frame = false, keep_poses = true;
};
struct RecordInputs {
    std::vector<PrepInput> rows;
    std::vector<MaskClick> clicks;
    std::vector<bool> has_stencil;
    bool has_motion = false;   // false for a record from before PrepInput::motion
    std::optional<RecordedScans> scans;
};
struct RecordInputView {
    const std::vector<PrepInput>& rows;
    const std::vector<MaskClick>& clicks;
    const RecordedScans* scans = nullptr;
};
std::string encode_record_inputs(RecordInputView in,
                                 const std::string& workspace = {});
struct MaskRecordDraft {
    std::string settings, inputs;
};
JsonValue mask_record_inputs(const std::string& draft, const PrepJob& job,
                             const std::string& workspace);
RecordInputs decode_record_inputs(const JsonValue& v,
                                  const std::string& workspace = {});

// A stamp a workspace written before the record carries -- `.spirula-frames`,
// `.spirula-recon` -- as its tokens: the engine or decoder, then the flags and
// their values. Empty if none.
std::vector<std::string> read_legacy_stamp(const std::string& workspace,
                                           const char* file);

}  // namespace gui
