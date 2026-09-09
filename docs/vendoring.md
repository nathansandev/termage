# Vendoring termage

Drop termage into a C, C++, Rust, or Go project without a system package.

## Option A — single-file amalgamation (C / C++)

1. Copy `dist/termage.c` and `dist/termage.h` (or the release
   `termage-<ver>-amalgamation.tar.gz` contents) into your tree.
2. Compile `termage.c` as one translation unit; link with `-lm`.

```sh
clang -std=c17 -Wall -Wextra -Wpedantic -c termage.c -o termage.o
clang your_app.c termage.o -lm -o your_app
```

Self-test (optional):

```sh
clang -std=c17 -Wall -Wextra -Wpedantic -Werror \
      -DTERMAGE_AMALGAMATION -o termage-selftest termage.c -lm
./termage-selftest
```

The amalgamation already embeds miniz, stb_image (JPEG), and the libwebp
decode/demux subset. No other libraries are required.

Regenerate from a full checkout (deterministic):

```sh
python3 tools/amalgamate.py
```

## Option B — CMake package

```sh
cmake -B build -DCMAKE_INSTALL_PREFIX=$PWD/stage
cmake --build build -j
cmake --install build
export PKG_CONFIG_PATH=$PWD/stage/lib/pkgconfig
pkg-config --cflags --libs termage
```

## Option C — language bindings

| Language | Path | Notes |
| --- | --- | --- |
| Rust | `bindings/rust/` | `termage-sys` (ffi) + `termage` (safe API) |
| Go | `bindings/go/termage/` | cgo; `scripts/sync-amalgamation.sh` snapshots sources into `contrib/` |
| C++ | `bindings/cpp/include/termage/termage.hpp` | Header-only C++20 RAII over the C ABI |

Bindings do not change the C ABI. Point them at a built `libtermage` or,
for Go, at the contrib source snapshot.

## What you must not do

- Do not edit symbols in `termage.h` and expect compatibility.
- Do not compile random subsets of `src/` without the vendor codecs the
  CMake lists — missing JPEG/WebP/PNG inflate will fail at link or decode
  time.
- Do not enable libwebp SIMD in the amalgamation; `HAVE_CONFIG_H` keeps
  the scalar path (matches the default library build).
