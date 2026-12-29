#pragma once

#include "cluster/Task.h"

#include <functional>
#include <initializer_list>

namespace spirula::cluster::jobs_detail {

void validate_id(std::string_view id);
void validate_attempt(const Attempt& attempt);
void validate_settings(const TaskSpec& task,
                       const std::function<void(std::string_view)>& check_path = {});
JsonValue parse_record(std::string_view bytes, std::size_t limit);
void check_fields(const JsonValue& value, std::initializer_list<std::string_view> fields);
const JsonValue& field(const JsonValue& value, const char* key, JsonValue::Type type);
std::uint64_t decimal(const JsonValue& value);
unsigned count(const JsonValue& value, unsigned limit);

} // namespace spirula::cluster::jobs_detail
