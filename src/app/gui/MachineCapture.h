#pragma once

#include <filesystem>
#include <string>

namespace gui {

struct PrepJob;
struct PrepInput;

// `input` is a row of job.inputs. False with no error delegates the clip to
// native preparation; a probe failure reports its error instead.
bool machine_clip_selection(const PrepJob& job, const PrepInput& input,
                            int& skip, int& keep, std::string& error);

// Coordinator only. The request, dataset and workspace are trusted local
// paths. Only the portable capture and its media are inputs to the solve.
void prepare_machine_capture(const std::filesystem::path& request,
                             const std::filesystem::path& workspace);
void align_machine_capture(const std::filesystem::path& workspace,
                           const std::filesystem::path& dataset);

}  // namespace gui
