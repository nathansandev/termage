# Use Termage from C, C++, Rust, and Go

Termage provides a C library and bindings for C++, Rust, and Go on Unix. For C,
C++, or Rust, start with the release bundle. For Go, follow the
[module setup](#go). For a shared or static system installation, see
[Build, install, and package Termage](build-install-package.md).

## Prepare the release bundle

C, C++, and Rust all start from the same release bundle placed at
`thirdparty/termage/` inside your project. There are two ways to get it:

**Generate the bundle folder (recommended)**

```sh
make bundle
```

This writes the plain folder `dist/bundle/`. Copy the folder into your project
as `thirdparty/termage`:

```sh
mkdir -p thirdparty
cp -a dist/bundle thirdparty/termage
```

The bundle can also be extracted from the release archive. It contains one
top-level folder named `termage-<version>-bundle`:

```text
thirdparty/termage/
  termage.c              the complete library as one C file
  termage.h              the public C header
  CMakeLists.txt         optional CMake entry point
  cpp/include/termage/   header-only C++ wrapper
  rust/                  the Rust crate and its low-level sys crate
  vendor-licenses/       vendored dependency licenses
```

The bundle's CMake entry point defines a static target. It is not the source
project's system install, which provides libraries, a header, and pkg-config
metadata. The amalgamation includes vendored image decoders and does not use
system JPEG, WebP, or SVG selections.

## C

For a C application, compile the bundled amalgamation with the application. This
self-contained example builds and runs without producing output:

```sh
cat > app.c <<'EOF'
#include "termage.h"

int main(void)
{
    return termage_version() == NULL;
}
EOF
cc -std=c17 -Ithirdparty/termage app.c thirdparty/termage/termage.c -lm -o app
./app
```

The `-lm` flag links the standard C math library. The bundle's CMake entry point
can instead be added to a consumer project with
`add_subdirectory(thirdparty/termage)`, then linked using
`target_link_libraries(app PRIVATE termage::termage)`.

## C++

The bundle includes a header-only C++20 wrapper at `<termage/termage.hpp>`. This
self-contained example compiles the C source as C17, compiles the C++
application as C++20, and runs without output:

```sh
cat > app.cpp <<'EOF'
#include <termage/termage.hpp>
int main() { return 0; }
EOF
cc -std=c17 -Ithirdparty/termage -c thirdparty/termage/termage.c -o termage.o
c++ -std=c++20 -Ithirdparty/termage/cpp/include -Ithirdparty/termage \
    app.cpp termage.o -lm -o app
./app
```

The `-lm` link requirement is the same as in the C example.

The C++ `Config` wrapper exposes the cell-renderer options with
`CellResolution`, `CellDither`, `BlockfitGrid`, and `BlockfitGlyphs`. Its
`Protocol` values include BlockFit and DotCell. Default wrapper values inherit
the C defaults and environment settings. See [Cell renderers](renderers.md) for
the option values and behavior.

## Rust

The bundle provides local Rust crates under `thirdparty/termage/rust/`. Add
`termage = { path = "thirdparty/termage/rust" }` as a local dependency. The
bundled crate compiles `thirdparty/termage/termage.c` during `cargo build`, so a
working C compiler is required. The crates are marked `publish = false` and are
not published to a registry. See the
[Rust binding guide](../bindings/rust/README.md) for API details.

Rust `Config` supports per-context cell-renderer options through the
`cell_resolution`, `cell_dither`, `blockfit_grid`, and `blockfit_glyphs`
builders. See [Cell renderers](renderers.md) for option values and behavior.

## Go

The Go package is a Unix-only cgo module imported as
`github.com/nathansandev/termage/bindings/go`. Its default mode compiles the
module's committed amalgamation and requires CGO and a C compiler. A local
replacement can point to the module in a termage checkout. The optional
`termage_system` build tag links an installed library through pkg-config. The
release bundle covers C, C++, and Rust, not Go. See the
[Go binding guide](../bindings/go/README.md) for module setup.

Go `Config` supports per-context cell-renderer options through its
`CellResolution`, `CellDither`, `BlockfitGrid`, and `BlockfitGlyphs` fields. See
[Cell renderers](renderers.md) for option values and behavior.

## Release bundle contents

The release bundle is named `termage-<version>-bundle.tar.gz` and contains a
top-level `termage-<version>-bundle` folder. The standalone amalgamation archive
provides `termage.c`, `termage.h`, licenses, and `README.txt`. Both archives use
the [public release version](api.md#abi-compatibility-and-release-versions).
