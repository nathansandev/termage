# Packaging termage

How distro packagers and system integrators should build, install, and consume
libtermage.

## Default build (vendored codecs)

```sh
cmake -B build -DCMAKE_C_COMPILER=clang -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_INSTALL_PREFIX=/usr \
      -DTERMAGE_JPEG=vendor -DTERMAGE_WEBP=vendor
cmake --build build -j
ctest --test-dir build --output-on-failure
cmake --install build
```

The default is self-contained apart from the C compiler and the normal math
library. It embeds miniz for PNG inflate, the pinned stb_image JPEG decoder,
and the pinned decode/demux-only libwebp subset. SVG support is also disabled
by default, so no librsvg, cairo, or GLib package is consulted in this mode.
No system JPEG or WebP development package is consulted either.

Install layout (GNUInstallDirs):

| Artifact | Destination |
| --- | --- |
| `termage.h` | `${includedir}/termage.h` |
| `libtermage.a` | `${libdir}/libtermage.a` |
| `libtermage.so` | `${libdir}/libtermage.so` (SONAME `libtermage.so.1`) |
| `termage.pc` | `${libdir}/pkgconfig/termage.pc` |

Shared library versioning: `VERSION` = project version (`0.1.0`),
`SOVERSION` = minor (`1`) until a post-freeze policy change. Within a minor
series the ABI is additive-only (see `docs/api.md`).

## Codec selection knobs

Both knobs are CMake cache strings and default to `vendor`:

| CMake variable | `vendor` | `system` |
| --- | --- | --- |
| `TERMAGE_JPEG` | Pinned pure-C stb_image JPEG | `find_package(JPEG)`; libjpeg-turbo or libjpeg development package (libjpeg API ≥ 8) |
| `TERMAGE_WEBP` | Pinned libwebp v1.4.0 decoder + demux | pkg-config `libwebp >= 1.2` and `libwebpdemux >= 1.2` |

Examples:

```sh
# JPEG system, WebP vendor
cmake -B build -DTERMAGE_JPEG=system -DTERMAGE_WEBP=vendor

# WebP system, JPEG vendor
cmake -B build -DTERMAGE_JPEG=vendor -DTERMAGE_WEBP=system

# Both system libraries (typical distro build)
cmake -B build -DTERMAGE_JPEG=system -DTERMAGE_WEBP=system
```

Requesting `system` without the required header/library/module is a configure
error with the missing dependency named; CMake never silently falls back to a
vendored implementation. `TERMAGE_ZLIB` is reserved and is not a supported
knob yet. The selected implementation is visible in
`probecap --json` as `jpeg_backend` and `webp_backend`.

### Optional SVG runtime

`TERMAGE_SVG` is a boolean option and defaults to `OFF`:

```sh
cmake -B build-svg -DTERMAGE_SVG=ON
cmake --build build-svg -j
```

When enabled, the SVG translation unit resolves `librsvg`, cairo, and gobject
with `dlopen`/`dlsym` at first use. CMake links only the platform dynamic-loader
shim (`${CMAKE_DL_LIBS}` when one is required); it never links against the
SVG runtime libraries or requires their development headers. Install the
runtime packages separately, for example `librsvg2-2`, `libcairo2`, and
`libglib2.0-0` on Debian-family systems. If they are absent, SVG loads
return `TERMAGE_STATUS_UNSUPPORTED` while all other codecs remain usable.

The context-owned SVG runtime snapshot is released during context destruction,
but the process-pinned runtime DSOs are not unloaded. Decoded images own only
their RGBA pixels and retained source bytes, so they remain destroyable after
that teardown.

For example, a default build reports the codec portion of its stable JSON
schema as:

```json
{"jpeg_backend":"vendor","webp_backend":"vendor"}
```

The adapters behind both selections enforce the same termage dimension, pixel,
file, animation, and RGBA output contract — including JPEG EXIF orientation
(`TERMAGE_EXIF=off` to disable; see [formats.md](formats.md)). System libraries
are linked at build time, never loaded with `dlopen`; the public C ABI is
unchanged. The system WebP selection includes **both** decoder and demux
libraries so animated WebP remains available to the Plan 070 API.

## pkg-config

```sh
pkg-config --cflags termage   # → -I…/include
pkg-config --libs termage     # → -L…/lib -ltermage
pkg-config --static --libs termage
                               # → also -lm and Requires.private codec deps
```

The generated `termage.pc` puts `libjpeg`, `libwebp`, and `libwebpdemux` in
`Requires.private` only when the corresponding `system` knob is selected.
Vendored builds have no codec requirements; `-lm` remains a private static
link requirement. A shared-library consumer therefore does not acquire codec
libraries from an ordinary `pkg-config --libs` invocation, while a static
consumer receives the complete dependency closure from
`pkg-config --static --libs`.

The generated `termage.pc` is relocatable: its `prefix=` is derived from the
installed file's `pcfiledir`. Stage packages with `DESTDIR`; no regeneration is
needed just to change the install prefix:

```sh
cmake -B build -DCMAKE_INSTALL_PREFIX=/usr \
      -DTERMAGE_JPEG=system -DTERMAGE_WEBP=system
cmake --build build -j
DESTDIR=/tmp/termage-destdir cmake --install build
PKG_CONFIG_PATH=/tmp/termage-destdir/usr/lib/pkgconfig \
  pkg-config --cflags --static --libs termage
```

For a non-system prefix, configure and install as usual:

```sh
cmake -B build -DCMAKE_INSTALL_PREFIX=/tmp/termage-stage
cmake --build build -j
cmake --install build
PKG_CONFIG_PATH=/tmp/termage-stage/lib/pkgconfig \
  pkg-config --cflags --libs termage
# non-system prefixes also need:
#   export LD_LIBRARY_PATH=/tmp/termage-stage/lib
```

## Amalgamation package

The release ships `termage-<ver>-amalgamation.tar.gz` containing:

- `termage.c` / `termage.h` — complete standalone link unit;
- `LICENSE` (Apache-2.0) plus the vendored `LICENSE` files (miniz, stb_image,
  and libwebp).

The amalgamation **always uses the vendored codecs**, regardless of the CMake
knobs used for a multi-translation-unit build. It must not acquire a system
library dependency or change behavior based on the machine that generates it.

```sh
clang -std=c17 -Wall -Wextra -Wpedantic -Werror \
      -DTERMAGE_AMALGAMATION -o termage-selftest termage.c -lm
./termage-selftest   # prints the version string
```

Without `-DTERMAGE_AMALGAMATION` the file is a single-TU library object (no
`main`). Regenerate from a source checkout with:

```sh
python3 tools/amalgamate.py
# output is byte-stable across runs
```

## C, C++, and Rust release bundle

Generate the deterministic drop-in release bundle with:

```sh
python3 tools/make_release_bundle.py --out-dir dist/bundle
mkdir -p thirdparty/termage
cp -a dist/bundle/. thirdparty/termage/
```

The bundle contains the C amalgamation, the header-only C++ wrapper under
`cpp/include/termage`, and local Rust crates under `rust` and `rust/sys`.
The Rust consumer dependency is exactly:

```toml
termage = { path = "thirdparty/termage/rust" }
```

The path contains no `..` segment. Both vendored Rust manifests set
`publish = false`. C and C++ consumers compile the bundle directly, while the
Rust `cc` build requires a C compiler. This workflow uses no system install or
pkg-config and performs no publication.

The release package includes `termage-<ver>-bundle.tar.gz` and its
`termage-<ver>-bundle.tar.gz.sha256` sidecar. Check the generated bundle with
`bash scripts/check-release-bundle.sh` before packaging.

## Soname policy

- `SOVERSION` tracks `TERMAGE_VERSION_MINOR` / CMake `PROJECT_VERSION_MINOR`
  (Plan 000 foundation policy). For the `0.1.x` series the SONAME is
  `libtermage.so.1`.
- Additive ABI changes (new functions, new enum values at the end) do not bump
  SOVERSION.
- Removing/changing a public struct layout, changing enum discriminants, or
  changing function signatures requires a new SOVERSION and a documented
  policy update in this file and `docs/api.md`.

The vendoring pins and update procedure are in `docs/vendoring.md`,
`vendor/jpeg/SELECTION.md`, and `vendor/webp/SOURCELIST.md`.

## CI cross-compile and release dry-run policy

The Unix CI matrix cross-compiles the static library for AArch64 and ARM
hard-float when the runner can install the target toolchain. An unavailable
compiler is reported as an explicit `SKIP:`; target binaries are never run on
the host. Rust target checks follow the same loud-skip rule.

`scripts/publish-dry-run.sh` exercises amalgamation determinism, the source and
vendor archives, and all SHA-256 sidecars without credentials or a network
upload. It prints the exact artifacts a future publish job would upload and
exits successfully only after all six expected files exist.
