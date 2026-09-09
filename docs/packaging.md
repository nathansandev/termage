# Packaging termage

How distro packagers and system integrators should build, install, and
consume libtermage.

## Default build (vendored codecs)

```sh
cmake -B build -DCMAKE_C_COMPILER=clang -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_INSTALL_PREFIX=/usr
cmake --build build -j
ctest --test-dir build --output-on-failure
cmake --install build
```

Install layout (GNUInstallDirs):

| Artifact | Destination |
| --- | --- |
| `termage.h` | `${includedir}/termage.h` |
| `libtermage.a` | `${libdir}/libtermage.a` |
| `libtermage.so` | `${libdir}/libtermage.so` (SONAME `libtermage.so.0`) |
| `termage.pc` | `${libdir}/pkgconfig/termage.pc` |

Shared library versioning: `VERSION` = project version (`0.1.0`),
`SOVERSION` = major (`0`). Within a minor series the ABI is additive-only
(see `docs/api.md` stability section).

## pkg-config

```sh
pkg-config --cflags termage   # → -I…/include
pkg-config --libs termage     # → -L…/lib -ltermage -lm
```

Link a consumer:

```sh
clang -std=c17 $(pkg-config --cflags termage) consumer.c \
      $(pkg-config --libs termage) -o consumer
```

Configure `CMAKE_INSTALL_PREFIX` to the **final** install root before
generating `termage.pc` (the `prefix=` line is baked at configure time).
Stage packages with `DESTDIR`:

```sh
cmake -B build -DCMAKE_INSTALL_PREFIX=/usr
cmake --build build -j
DESTDIR=/tmp/termage-destdir cmake --install build
PKG_CONFIG_PATH=/tmp/termage-destdir/usr/lib/pkgconfig \
  pkg-config --cflags --libs termage
```

Plain prefix install (reconfigure so the pc file matches):

```sh
cmake -B build -DCMAKE_INSTALL_PREFIX=/tmp/termage-stage
cmake --build build -j
cmake --install build
PKG_CONFIG_PATH=/tmp/termage-stage/lib/pkgconfig \
  pkg-config --cflags --libs termage
# non-system prefixes also need:
#   export LD_LIBRARY_PATH=/tmp/termage-stage/lib
```

## System codecs (distro preferred)

Default builds vendor decode-only codecs (miniz PNG inflate, stb_image
JPEG, libwebp decode/demux) so a C compiler is the only build dependency.
Distros that already ship hardened system libraries should flip the knobs:

| CMake option | Values | Default | System library |
| --- | --- | --- | --- |
| `TERMAGE_JPEG` | `vendor` \| `system` | `vendor` | libjpeg-turbo ≥ 2.0 (or libjpeg ≥ 8) |
| `TERMAGE_WEBP` | `vendor` \| `system` | `vendor` | libwebp ≥ 1.2 (decode + demux) |

```sh
cmake -B build -DTERMAGE_JPEG=system -DTERMAGE_WEBP=system \
      -DCMAKE_INSTALL_PREFIX=/usr
```

ABI and behavior are identical across vendor/system paths. Decode-parity
tests keep both configurations honest. When `=system` is not
yet wired in a given tree, the vendored path remains the supported
default — do not patch the amalgamation to link system codecs; use the
CMake multi-TU build.

> Note: as of the 0.1.0 freeze the public CMake surface always compiles
> the vendored set. The `TERMAGE_JPEG` / `TERMAGE_WEBP` knobs are the
> documented packaging contract; wire-up lands as a patch release if
> absent. Prefer reporting a packaging bug over forking the vendor tree.

## Amalgamation package

For embedders who do not want a shared library, the release ships
`termage-<ver>-amalgamation.tar.gz` containing:

- `termage.c` / `termage.h` — complete standalone link unit
- `LICENSE` (Apache-2.0) plus vendored `LICENSE` files (miniz, stb, libwebp)

```sh
clang -std=c17 -Wall -Wextra -Wpedantic -Werror \
      -DTERMAGE_AMALGAMATION -o termage-selftest termage.c -lm
./termage-selftest   # prints the version string
```

Without `-DTERMAGE_AMALGAMATION` the file is a single-TU library object
(no `main`).

Regenerate from a source checkout:

```sh
python3 tools/amalgamate.py
# output is byte-stable across runs
```

## Soname policy

- `SOVERSION` tracks `TERMAGE_VERSION_MAJOR`.
- Additive ABI changes (new functions, new enum values at the end) do not
  bump SOVERSION.
- Removing or changing the layout of a public struct, changing enum
  discriminants, or changing function signatures requires a major bump.

`scripts/abi-check.sh` diffs the public symbol set against the frozen
ABI baseline (see `include/termage.h`).
