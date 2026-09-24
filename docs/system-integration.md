# System integration and release packaging

This guide covers building and installing termage for distro packaging and
system integration. Application developers who want to build termage with
their application should use the vendored bundle instead; see
[Language bindings and consumer integration](bindings.md).

## Build and install

The source CMake build requires a POSIX shell and a C23-capable compiler. The
shared resolver uses Git metadata when available, and generates the version
header beside its committed fallback during configuration. Its install
provides static and shared libraries, public headers, and pkg-config metadata.
It does not install a CMake package config or exported `termage::termage`
target.

For a staged install, configure and build with:

```sh
cmake -S . -B build -DCMAKE_INSTALL_PREFIX=/usr \
      -DTERMAGE_JPEG=vendor -DTERMAGE_WEBP=vendor
cmake --build build -j
DESTDIR=/tmp/termage-destdir cmake --install build
```

Installing directly under `/usr` instead of staging requires appropriate
permissions. CMake installs `termage.h` under the include directory, static and
shared libraries under the library directory, and `termage.pc` under
`pkgconfig/` in the library directory. The shared library `VERSION` is the
Git-derived release version. `SOVERSION` is currently the independent constant
`1`, yielding Linux SONAME `libtermage.so.1` regardless of the release version.
A release tag changes the library version and package metadata, but does not by
itself change the ABI series.

## Codec selection

`TERMAGE_JPEG` and `TERMAGE_WEBP` are CMake cache strings, default to `vendor`,
and accept `vendor` or `system`:

| CMake option | `vendor` | `system` |
| --- | --- | --- |
| `TERMAGE_JPEG` | Pinned stb_image JPEG decoder | `find_package(JPEG)` |
| `TERMAGE_WEBP` | Pinned libwebp v1.4.0 decoder and demux subset | pkg-config modules `libwebp>=1.2` and `libwebpdemux>=1.2` |

For example, select system libraries with:

```sh
cmake -S . -B build-system \
      -DTERMAGE_JPEG=system -DTERMAGE_WEBP=system
```

Requesting a missing system dependency is a configure error; CMake does not
silently fall back to a vendored implementation. The selected backends appear
in `probecap --json` as `jpeg_backend` and `webp_backend`.

`TERMAGE_SVG` is an optional boolean setting that defaults to `OFF`. When it is
enabled, termage resolves system librsvg, cairo, and gobject at runtime with
`dlopen` and `dlsym`. If those runtime libraries are absent, SVG loads return
`TERMAGE_STATUS_UNSUPPORTED`; the other codecs remain usable.

## pkg-config

Install the configured build before querying pkg-config. The installed
`termage.pc` derives its prefix from its own `pcfiledir`, so staged installs
can be queried using the staged file path. For example:

```sh
cmake -S . -B build-stage -DCMAKE_INSTALL_PREFIX=/usr \
      -DTERMAGE_JPEG=system -DTERMAGE_WEBP=system
cmake --build build-stage -j
DESTDIR=/tmp/termage-destdir cmake --install build-stage
PKG_CONFIG_PATH=/tmp/termage-destdir/usr/lib/pkgconfig \
  pkg-config --cflags --static --libs termage
```

The `.pc` file lists `-lm` in `Libs.private`. System codec dependencies appear
in `Requires.private` only when their corresponding `system` options are
selected. Use `pkg-config --static` to obtain this private dependency closure.

## Release packaging

`make release` creates the amalgamation archive, bundle archive, and source
archive under `dist/release/`, each with a SHA-256 sidecar. The source archive
is included by this target; the release script can omit it when
`TERMAGE_SOURCE_TAR` is disabled. The amalgamation archive contains the
standalone C source and header, the project and vendored license files, and a
`README.txt`. The bundle archive contains `termage-<version>-bundle/` as its
top-level directory.

The Unix CI matrix cross-compiles static libraries for AArch64 and ARM
hard-float when the runner can install the target toolchain; it does not run
those target binaries on the host. `scripts/publish-dry-run.sh` checks release
archives and SHA-256 sidecars without credentials or an upload.

## Vendored codec provenance

The default source build and the amalgamation use vendored codec sources.
Source pins and update records are maintained in
[`vendor/jpeg/SELECTION.md`](../vendor/jpeg/SELECTION.md) and
[`vendor/webp/SOURCELIST.md`](../vendor/webp/SOURCELIST.md); each vendor
directory carries its license. Security and correctness updates to vendored
codecs ship as termage patch releases. Preserve the recorded source selection,
license, and source-list details when updating those copies. Distributors using
system JPEG or WebP libraries receive codec updates through their system
packages.

## Release archives

`make release` creates local amalgamation, bundle, and source archives with
SHA-256 sidecars under `dist/release/`; it does not publish them. The bundle is
for application developers vendoring termage; see
[Language bindings and consumer integration](bindings.md). Run
`bash scripts/check-release-bundle.sh` to check generated bundle freshness and
version coupling.
