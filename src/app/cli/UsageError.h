#pragma once

// Refusing a command line: what was wrong with it, then where to look. Each
// returns 2, the exit status of a usage error.

#include "app/Tools.h"
#include "i18n/catalog/Cli.h"

#include <cstdio>
#include <string>

namespace app {

inline int usage_error(const std::string& message) {
    std::fprintf(stderr, "%s\n%s\n", message.c_str(),
                 spirula::i18n::format(spirula::i18n::msg::cli::usage_try_help,
                                       {program_name() + " --help"}).c_str());
    return 2;
}

inline int unknown_option(const std::string& option) {
    return usage_error(spirula::i18n::format(spirula::i18n::msg::cli::sam_unknown_option, {option}));
}

// Also a flag with a value it does not take, spelled "--flag value".
inline int unexpected_argument(const std::string& arg) {
    return usage_error(spirula::i18n::format(spirula::i18n::msg::cli::sam_unexpected_argument, {arg}));
}

inline int missing_value(const std::string& flag) {
    return usage_error(spirula::i18n::format(spirula::i18n::msg::cli::sam_flag_needs_value, {flag}));
}

inline int not_command_or_path(const std::string& arg) {
    return usage_error(spirula::i18n::format(spirula::i18n::msg::cli::err_not_command_or_path, {arg}));
}

}  // namespace app
