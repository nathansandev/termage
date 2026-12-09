# Build, install, and package Termage

Use this guide to install Termage as a system library, choose codec
dependencies, or prepare release archives. To compile Termage into an
application from the release bundle, see
[C, C++, Rust, and Go integration](bindings.md).

## Install and link Termage

For a quick user-local install of the latest release on Unix, run:

```sh
curl -fsSL https://github.com/nathansandev/termage/releases/latest/download/install.sh | sh
```

The installer downloads the versioned source release, checks its SHA-256
checksum, builds Termage with the bundled JPEG and WebP codecs, and installs
the static and shared C libraries, C headers, C++ wrapper headers, and
pkg-config file under `~/.local`. It requires `curl`, `tar`, CMake, a C23
compiler, and `sha256sum` or `shasum`.

Choose a version or installation prefix with:

```sh
curl -fsSL https://github.com/nathansandev/termage/releases/latest/download/install.sh \
  | sh -s -- --version 0.2.0 --prefix "$HOME/.local"
```

For a system-wide installation, use a privileged shell and an explicit prefix:

```sh
curl -fsSL https://github.com/nathansandev/termage/releases/latest/download/install.sh \
  | sudo sh -s -- --prefix /usr/local
```

You can also download `install.sh` from a specific GitHub Release and inspect
it before running it. The source archives remain available for manual builds.

Download `termage-<version>-source.tar.gz` from
[GitHub Releases](https://github.com/nathansandev/termage/releases) and extract
it, or clone this repository. From the source directory, run the following with
CMake, a POSIX shell, and a C23-capable compiler:

```sh
cmake -S . -B build -DCMAKE_INSTALL_PREFIX=/usr/local -DTERMAGE_BUILD_TESTS=OFF
cmake --build build -j
sudo cmake --install build
```

Use `sudo` if your install prefix requires elevated permissions. For a
user-owned install, configure with a prefix such as `"$HOME/.local"` and run
`cmake --install build` directly.

Include `<termage.h>` in your C program and compile it with:

```sh
cc main.c -o myapp $(pkg-config --cflags --libs termage)
```

If pkg-config cannot find Termage, add the directory containing the installed
`termage.pc` to `PKG_CONFIG_PATH`. For a custom prefix, your system may also
need the installed library directory on its runtime library search path.

## Build and stage an installation

The source CMake build requires a POSIX shell and a C23-capable compiler. The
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
standalone C source and header, the project and vendored license files, and a
`README.txt`. The bundle archive contains `termage-<version>-bundle/` as its
top-level directory.
