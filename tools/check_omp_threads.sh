#!/bin/bash
# Fail if an OpenMP parallel region does not name its team size.
#
# A thread's default team is its own: omp_set_num_threads reaches no other
# thread, so the CPU thread limit (src/core/HardwareThreads.h) reaches a GUI
# worker's region only through num_threads(spirula::omp_threads()).
#
# Usage:  bash tools/check_omp_threads.sh

cd "$(dirname "$0")/.." || exit 1

hits=$(git grep -nI --untracked -E '^\s*#\s*pragma\s+omp\s+parallel\b' -- \
    '*.c' '*.cc' '*.cpp' '*.h' '*.hpp' ':!src/external/' | grep -v 'num_threads(')

if [ -n "$hits" ]; then
    echo "OpenMP parallel regions without num_threads():"
    echo ""
    echo "$hits"
    echo ""
    echo "Add num_threads(spirula::omp_threads()) -- #include \"core/HardwareThreads.h\"."
    exit 1
fi

echo "OK: every OpenMP parallel region names its team size."
