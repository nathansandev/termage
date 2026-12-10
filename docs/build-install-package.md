# Build, install, and package Termage

Use this guide to install Termage as a system library, choose codec
dependencies, or prepare release archives. To compile Termage into an
application from the release bundle, see
[C, C++, Rust, and Go integration](bindings.md).

## Install and link Termage

Download the source archive and its checksum from
[GitHub Releases](https://github.com/nathansandev/termage/releases).
The source build requires CMake 3.21 or newer, a POSIX shell, and a C23-capable
compiler. The commands below install under `~/.local` with the bundled JPEG
and WebP codecs.

```sh
version=0.1.0
archive="termage-$version-source.tar.gz"
release="https://github.com/nathansandev/termage/releases/download/v$version"
curl -fLO "$release/$archive" &&
  curl -fLO "$release/$archive.sha256" &&
  sha256sum -c "$archive.sha256" &&
  tar -xzf "$archive" &&
  cd "termage-$version-source" &&
  cmake -S . -B build -DCMAKE_INSTALL_PREFIX="$HOME/.local" -DTERMAGE_BUILD_TESTS=OFF &&
  cmake --build build --parallel &&
  cmake --install build
```

If your system provides `shasum`, use `shasum -a 256 -c "$archive.sha256"` for
the checksum step. You can also build from a Git checkout. For a system-wide
install, configure with `-DCMAKE_INSTALL_PREFIX=/usr/local` and use elevated
permissions for `cmake --install build` if required.

Include `<termage.h>` in your C program and compile it with:

```sh
cc main.c -o myapp $(pkg-config --cflags --libs termage)
```

If pkg-config cannot find Termage, add the directory containing the installed
`termage.pc` to `PKG_CONFIG_PATH`. For a custom prefix, your system may also
need the installed library directory on its runtime library search path.

## Build and stage an installation

The source CMake build requires CMake 3.21 or newer, a POSIX shell, and a C23-capable compiler. The
shared resolver uses Git metadata when available, and generates the version
header beside its committed fallback during configuration. Its install provides
static and shared libraries, C and C++ public headers, and pkg-config metadata.
It does not install a CMake package config or exported `termage::termage` target.

For a staged install, configure and build with:

```sh
cmake -S . -B build -DCMAKE_INSTALL_PREFIX=/usr \
      -DTERMAGE_JPEG=vendor -DTERMAGE_WEBP=vendor
cmake --build build -j
DESTDIR=/tmp/termage-destdir cmake --install build
```

Installing directly under `/usr` instead of staging requires appropriate
permissions. CMake installs the C headers and `termage/` C++ wrapper headers
under the include directory, static and shared libraries under the library
directory, and `termage.pc` under `pkgconfig/` in the library directory. The shared library `VERSION` is the
Git-derived release version. CMake sets the ABI series independently through
`SOVERSION`. The current Linux SONAME is `libtermage.so.2`.

## Choose codec dependencies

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
silently fall back to a vendored implementation. The selected backends appear in
`probecap --json` as `jpeg_backend` and `webp_backend`.

`TERMAGE_SVG` is an optional boolean setting that defaults to `OFF`. When it is
enabled, termage resolves system librsvg, cairo, and gobject at runtime with
`dlopen` and `dlsym`. If those runtime libraries are absent, SVG loads return
`TERMAGE_STATUS_UNSUPPORTED`; the other codecs remain usable.

## Link against the installed library

Install the configured build before querying pkg-config. The installed
`termage.pc` derives its prefix from its own `pcfiledir`, so staged installs can
be queried using the staged file path. For example:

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

## Build and verify release archives

`make release` creates the amalgamation archive, bundle archive, and source
archive under `dist/release/`, each with a SHA-256 sidecar. The source archive
is included by this target; the release script can omit it when
`TERMAGE_SOURCE_TAR` is disabled. The amalgamation archive contains the
standalone C source and header, `LICENSE`, `THIRD_PARTY_LICENSES.txt`, and a
`README.txt`. The bundle archive contains `termage-<version>-bundle/` as its
top-level directory.

## Publish a GitHub release

Push a release tag such as `v0.1.0` to start the **release** workflow.
It builds and verifies the archives, runs the bundle consumer tests, and
publishes the GitHub release with all three archives and their SHA-256 sidecars.

For a Go module release, also push the matching subdirectory tag, such as
`bindings/go/v0.1.0`, on the same commit.
