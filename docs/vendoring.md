# Vendoring termage

Drop termage into a C, C++, Rust, or Go project without a system package.

## Option A — single-file amalgamation (C / C++)

1. Generate `dist/termage.c` and `dist/termage.h` with
   `python3 tools/amalgamate.py` (or unpack the release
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

The amalgamation already embeds miniz, stb_image's JPEG decoder, and the
libwebp decode/demux subset. Static SVG is **not** vendored: the generated
source contains the disabled SVG stub by default and therefore needs no
runtime SVG libraries. The current checkout footprint is approximately
`290 kB` for `vendor/jpeg` and `885 kB` for `vendor/webp` (decimal bytes,
including their
licenses and source metadata); the generated single C file grows accordingly.
No other codec libraries are required.

Regenerate from a full checkout (deterministic):

```sh
python3 tools/amalgamate.py
```

The generator always emits the vendor implementations. CMake `=system`
selections are deliberately multi-translation-unit only and never leak into
the amalgamation.

The amalgamation keeps SVG disabled, matching the CMake default. Applications
that need the optional runtime should use the multi-translation-unit CMake
build with `-DTERMAGE_SVG=ON`; this keeps the system dynamic-loader boundary
and its platform link requirements explicit.

## Option B — CMake package

```sh
cmake -B build -DCMAKE_INSTALL_PREFIX=$PWD/stage
cmake --build build -j
cmake --install build
export PKG_CONFIG_PATH=$PWD/stage/lib/pkgconfig
pkg-config --cflags --libs termage
```

For distributor builds, select `TERMAGE_JPEG=system` and/or
`TERMAGE_WEBP=system`. See [packaging.md](packaging.md) for dependency
discovery, `Requires.private`, static linking, and the deliberate configure
failure when a requested system dependency is absent.

## Vendored sources and licenses

| Component | Pin / license | Scope |
| --- | --- | --- |
| miniz | Existing in-tree pin / MIT | PNG inflate |
| JPEG | stb_image commit recorded in `vendor/jpeg/SELECTION.md` / MIT or public domain | JPEG decode only, baseline + progressive |
| WebP | libwebp v1.4.0 recorded in `vendor/webp/SOURCELIST.md` / BSD-3-Clause | Scalar decoder + animation demux only |
| SVG runtime | System librsvg/cairo/gobject, never vendored | Optional static SVG rasterization via `TERMAGE_SVG=ON` |

Each vendor directory carries its license verbatim. The JPEG selection record
and WebP source list are the source of truth for the files, upstream URLs, and
update review. Do not remove those records when refreshing a vendor snapshot.

## Codec bump policy

Security and correctness bumps for vendored codecs ship as **termage patch
releases**. The procedure is mechanical and does not change the public ABI:

1. Update the pin in `vendor/jpeg/SELECTION.md` or `vendor/webp/SOURCELIST.md`
   (version/commit, upstream URL, date, and any file-list delta).
2. Replace only the listed source files; keep the decode-only / demux-only
   subset and the scalar (`HAVE_CONFIG_H`, no SIMD) WebP build.
3. Keep each vendor `LICENSE` verbatim; refresh it only when upstream does.
4. Re-run the JPEG/WebP unit goldens, fuzz smoke, and (when system packages are
   available) the vendor-vs-system parity job under `tests/parity/`.
5. Regenerate the amalgamation (`python3 tools/amalgamate.py`) so the release
   tarball stays in lockstep with `src/`.

Track upstream advisories (especially libwebp heap issues in the
CVE-2023-4863 class) via release notes; do not wait for a termage minor
release. Distributors that build with `TERMAGE_JPEG=system` /
`TERMAGE_WEBP=system` inherit their package security updates directly — see
[packaging.md](packaging.md). Additional security context lives in
[SECURITY.md](SECURITY.md).

Amalgamation growth is expected and accepted (sqlite-style single-file
distribution). The JPEG and WebP vendor trees dominate the size; do not strip
provenance records or licenses to shrink the blob.

## Option C: manual release bundle

Generate the deterministic bundle with the make target (it runs
`python3 tools/make_release_bundle.py`, which writes `dist/bundle/`) and copy the
resulting folder into the consumer tree:

```sh
make bundle
mkdir -p thirdparty
cp -a dist/bundle thirdparty/termage
```

Alternatively, unpack the release archive
`termage-<ver>-bundle.tar.gz`, which contains one top-level
`termage-<ver>-bundle` folder to rename:

```sh
mkdir -p thirdparty
tar -xzf dist/release/termage-*-bundle.tar.gz -C thirdparty
mv thirdparty/termage-*-bundle thirdparty/termage
```

The bundle layout is:

```text
thirdparty/termage/
  termage.c
  termage.h
  CMakeLists.txt
  cpp/include/termage/termage.hpp
  rust/Cargo.toml
  rust/sys/Cargo.toml
```

The C consumer command is `cc -std=c17 -Ithirdparty/termage app.c
thirdparty/termage/termage.c -lm -o app`. C++ consumers include
`<termage/termage.hpp>` with `-Ithirdparty/termage/cpp/include` and
`-Ithirdparty/termage`, then link the amalgamation object and `-lm`. CMake
consumers use `add_subdirectory(thirdparty/termage)` and link
`termage::termage`.

Rust consumers use the parent-free path dependency
`termage = { path = "thirdparty/termage/rust" }`. The vendored Rust manifests
use `publish = false`, and the child `sys` crate builds the bundled C source
with the `cc` crate. Rust bundle use is local only. It does not require a
system install or pkg-config and is not published.

Run `make release` to create the local archives under `dist/release/`. The
release bundle archive is `termage-<ver>-bundle.tar.gz` with a matching
`.sha256` sidecar. Run `bash scripts/check-release-bundle.sh` to check bundle
freshness and version coupling.

## Option D: language bindings

| Language | Path | Notes |
| --- | --- | --- |
| Rust | `bindings/rust/` | `termage-sys` (ffi) + `termage` (safe API) |
| Go | `bindings/go/` | cgo; vendored by default, system mode is an explicit opt-in |
| C++ | `bindings/cpp/include/termage/termage.hpp` | Header-only C++20 RAII over the C ABI |

Bindings do not change the C ABI. The Go package uses the exact import
`github.com/nathansandev/termage/bindings/go`, requires cgo, a C compiler, and
Unix, and uses its committed amalgamation in the default mode. The opt-in
`termage_system` build tag selects an installed library through pkg-config.

### C++20 header-only wrapper

Install or vendor the C++ header directory alongside either the CMake library
or the amalgamation. The public entry point remains
`#include <termage/termage.hpp>` (umbrella over the module headers):

```sh
mkdir -p third_party/termage/include
cp -r bindings/cpp/include/termage third_party/termage/include/
cc -std=c17 -Ithird_party/termage -c third_party/termage/termage.c -o termage.o
c++ -std=c++20 -Ithird_party/termage/include -Ithird_party/termage \
    app.cpp termage.o -lm -o app
```

`Context`, `Image`, and `Animation` are move-only. Animation destruction must
precede context destruction; the wrapper exposes the same status-returning
contract and does not translate failures into exceptions.

### Rust workspace

From a checkout, use the safe crate as a local path dependency. Its default
feature vendors and compiles the C implementation:

```sh
cargo add --path bindings/rust/termage
cargo build -p termage
```

The safe `Animation<'ctx>` lifetime enforces the C ABI's destroy-before-context
rule; `Image` remains independently owned. Rust is local only and is not
published.

### Go cgo package

The Go package is Unix-only and uses the committed amalgamation by default:

```sh
go mod edit -replace github.com/nathansandev/termage/bindings/go=./bindings/go
go get github.com/nathansandev/termage/bindings/go
```

The package requires cgo and a C compiler. The default build needs no system
install, pkg-config, or `LD_LIBRARY_PATH`. Use `-tags termage_system` only when
the installed-library workflow is explicitly desired.

The vendored implementation is committed as `bindings/go/contrib/termage.c`
with its matching header. See [docs/bindings.md](bindings.md) for the
binding-specific consumption details.

## What you must not do

- Do not edit symbols in `termage.h` and expect compatibility.
- Do not compile random subsets of `src/` without the vendor codecs the CMake
  lists — missing JPEG/WebP/PNG inflate will fail at link or decode time.
- Do not enable libwebp SIMD in the amalgamation; `HAVE_CONFIG_H` keeps the
  scalar path (matching the default library build).
- Do not replace a vendored file with a newer upstream file without updating
  its provenance record, license, fixtures, fuzz corpus, and parity review.
