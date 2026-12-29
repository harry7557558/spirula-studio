#pragma once

#include "cluster/jobs/Jobs.h"
#include "cluster/store/ManifestPaths.h"

namespace spirula::cluster {

using StageArgs = std::vector<std::string>(const std::filesystem::path& executable, const TaskSpec& task,
    const ChildPaths& child, const ManifestPaths& files, const std::string& device, const JsonValue& options);
using CheckStage = void(const TaskSpec& task, const JsonValue& options, const Manifest& result);

StageArgs sfm_stage_args, image_stage_args;
CheckStage check_sfm_stage, check_image_stage;

}  // namespace spirula::cluster
