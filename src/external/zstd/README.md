# Zstandard 1.6.0

The single-file library from the release tarball
`zstd-1.6.0.tar.gz` (SHA-256
`2ba599ae2a257976278e7e71e998433a387bfd18aa7b78678229fd5d84f5e9b8`),
unmodified. SPZ version 4 compresses each attribute stream with it.

- `zstd.c`: generated in `build/single_file_libs/` with
  `python3 combine.py -r ../../lib -x legacy/zstd_legacy.h -o zstd.c zstd-in.c`
  (what `create_single_file_library.sh` runs).
- `zstd.h`: `lib/zstd.h`, the public API that `zstd.c` also inlines.
- `zstd_errors.h`: `lib/zstd_errors.h`, which `zstd.h` includes.

Licence: BSD, in [LICENSES/BSD-3-Clause-zstd.txt](../../../LICENSES/BSD-3-Clause-zstd.txt).
The web viewer compiles the same file; Emscripten builds leave out its
multithreading.
