#!/bin/bash
# Structural tripwire over the GUI's settings file and downloads, which have no
# unit seam (they need ImGui): save_settings writes beside and renames over, every
# download resolves its mirror in one place, and a batch fetches before its first
# row. Text only, never behaviour; the exit status is the number of lines that missed.

cd "$(dirname "$0")/../.." || exit 1
FAILS=0
has() {   # min-count file(s) text
    local n
    n=$(cat $2 | command grep -cF -- "$3")
    if [ "$n" -ge "$1" ]; then echo "ok   $n >= $1: $3"; else echo "FAIL $n >= $1 in $2: $3"; FAILS=$((FAILS + 1)); fi
}
none() {  # file(s) text
    local n
    n=$(cat $1 | command grep -cF -- "$2")
    if [ "$n" -eq 0 ]; then echo "ok   0 == 0: $2"; else echo "FAIL $n == 0 in $1: $2"; FAILS=$((FAILS + 1)); fi
}
G=src/app/gui/GuiApp.cpp
GA='src/app/gui/*.cpp'
# save_settings writes beside and renames over, after reading what the CLI added.
has 1 $G 'const std::string tmp = spirula::scratch_path_for(settings_path());'
has 1 $G 'if (ok && closed) fs::rename(tmp, settings_path(), ec);'
none "$GA" 'std::fopen(settings_path().c_str(), "w")'
read_at=$(command grep -nF 'spirula::weights::remembered_all();' $G | head -1 | cut -d: -f1)
open_at=$(command grep -nF 'std::fopen(tmp.c_str(), "w")' $G | head -1 | cut -d: -f1)
if [ -n "$read_at" ] && [ -n "$open_at" ] && [ "$read_at" -lt "$open_at" ]; then
    echo "ok   remembered_all() ($read_at) precedes the open ($open_at)"
else
    echo "FAIL remembered_all() must be read before save_settings writes gui.conf"; FAILS=$((FAILS + 1))
fi
# Every download goes through the one queue and resolves its mirror there.
has 1 src/app/gui/ModelCache.cpp '_dl.start(d);'
none src/app/gui/ModelCache.cpp 'model_mirror_url'
none src/app/gui/SfmRunner.cpp 'model_mirror_url'
none src/app/gui/GeometryRunner.cpp 'model_mirror_url'
# A batch fetches up front, in one place, before its first row.
has 2 "$GA" 'begin_batch('
none "$GA" 'case Pending::StartBatch: start_batch('
exit $FAILS
