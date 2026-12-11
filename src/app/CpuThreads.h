#pragma once

// Where the CPU thread limit of core/HardwareThreads.h comes from: --cpu-threads,
// else SS_CPU_THREADS, else the cpu_threads= line Settings > General writes to
// gui.conf. 0 or absent is every logical processor. The value is put back into
// SS_CPU_THREADS, so a child process uses its parent's limit.

#include <optional>
#include <string>

namespace app {

// Takes --cpu-threads <n> or --cpu-threads=<n> out of argv, wherever it is, and
// applies the chain above. False, with the message, for a value that is not a count.
bool init_cpu_threads(int* argc, char** argv, std::string* error);

// The process limit, and SS_CPU_THREADS for the processes started after this.
void use_cpu_threads(unsigned n);

// A whole number, 0 included; nullopt for anything else.
std::optional<unsigned> parse_cpu_threads(const char* text);

// gui.conf's cpu_threads=, 0 when it is absent or not a count.
unsigned saved_cpu_threads();

}  // namespace app
