#pragma once

#include "cluster/Manifest.h"

#include <map>

namespace spirula::cluster::jobs_detail {

void atomic_text(const std::filesystem::path& path, std::string_view bytes);
Blob register_bytes(std::map<std::string, std::filesystem::path>& files, const std::filesystem::path& path,
                    std::string_view bytes);
std::string read_small(const std::filesystem::path& path, std::size_t limit);
void copy_verified(const std::filesystem::path& source, const Blob& blob, const std::filesystem::path& path);
void restore_time(const std::filesystem::path& path, std::int64_t ns);

}  // namespace spirula::cluster::jobs_detail
