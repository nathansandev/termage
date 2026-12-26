# Build, install, and package Termage

Use this guide to build Termage from source, select codecs, and prepare release
archives. For application setup, see the [installation guide](installation.md).
For examples, see the [language quickstarts](bindings.md).

## Install and link Termage

Use GitHub’s **Source code (tar.gz)** download for the release tag.
The source build requires CMake 3.21 or newer, a POSIX shell, and a C23-capable
compiler. The commands below install under `~/.local` with the bundled JPEG
and WebP codecs.

```sh
version=0.3.1
curl -fL "https://github.com/davidson-nathan/termage/archive/refs/tags/v$version.tar.gz" -o termage.tar.gz &&
  mkdir "termage-$version" &&
  tar -xzf termage.tar.gz -C "termage-$version" --strip-components=1 &&
  cd "termage-$version" &&
  printf '%s\n' "$version" > .termage-version &&
  cmake -S . -B build -DCMAKE_INSTALL_PREFIX="$HOME/.local" -DTERMAGE_BUILD_TESTS=OFF &&
  cmake --build build --parallel &&
  cmake --install build
```

You can also build from a Git checkout. For a system-wide
install, configure with `-DCMAKE_INSTALL_PREFIX=/usr/local` and use elevated
permissions for `cmake --install build` if required.

Include `<termage.h>` in your C program and compile it with:

```sh
cc main.c -o myapp $(pkg-config --cflags --libs termage)
```

If pkg-config cannot find Termage, add the directory containing the installed
`termage.pc` to `PKG_CONFIG_PATH`. For a custom prefix, your system may also
need the installed library directory on its runtime library search path.

## Build and install language bindings

The Python and Node.js bindings are Unix-only and build from source in this
repository. Each requires a C compiler for the bundled Termage amalgamation.
The binding packages do not ship prebuilt binaries; build them locally.

### Python

```sh
python -m pip install ./bindings/python
```

Use `python -m pip install -e ./bindings/python` for an editable checkout
install. The package uses cffi out-of-line API mode and requires CPython 3.10+
or PyPy. Build and check distribution artifacts with:

```sh
python -m build bindings/python
twine check bindings/python/dist/*
```

### Node.js and TypeScript

```sh
cd bindings/nodejs
npm install
npm pack --dry-run
```

Node.js 18 or newer is required. `npm install` runs `node-gyp rebuild`, which
compiles the Node-API addon and the bundled amalgamation. The same
`@nathansan/termage` package serves JavaScript and TypeScript; `index.d.ts` is
the TypeScript surface, and TypeScript consumers need `@types/node` and
TypeScript 5.2 or newer when `skipLibCheck` is off. Install the published
package with `npm install @nathansan/termage`.

## Build and stage an installation

The source build requires CMake 3.21 or newer, a POSIX shell, and a C23-capable
compiler. The version resolver uses Git metadata when available and generates
the version header beside its committed fallback during configuration. The install provides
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
directory, and `termage.pc` under `pkgconfig/` in the library directory. The shared
library `VERSION` comes from Git metadata. CMake sets the ABI series through
`SOVERSION`. The current Linux SONAME is `libtermage.so.3`.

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

## Release archives

The source tree keeps third-party notices in
`licenses/THIRD_PARTY_LICENSES.txt`. Installed and bundled copies retain the
filename `THIRD_PARTY_LICENSES.txt`.

GitHub Releases provides the following downloads. Each has a matching
`.sha256` file.

| Download | Filename |
| --- | --- |
| Standalone C | `termage-<version>-amalgamation.tar.gz` |
| C, C++ and Rust bundle | `termage-<version>-bundle.tar.gz` |
| Node.js | `termage-<version>-npm.tgz` |
| Native SDK | `termage-<version>-<os>-<arch>.tar.gz` |

SDK names use `linux` or `macos` and `x64` or `arm64`. GitHub provides the
full source tree separately as ZIP and tar.gz downloads.

The amalgamation archive contains the
standalone C source and header, `LICENSE`, `THIRD_PARTY_LICENSES.txt`, and a
`README.txt`. The bundle archive contains `termage-<version>-bundle/` as its
top-level directory.
