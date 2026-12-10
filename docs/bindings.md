# Use Termage from C, C++, Rust, and Go

Termage provides a C library and bindings for C++, Rust, and Go on Unix. For C and C++, start with the release bundle. Rust and Go can fetch their
bindings from GitHub. For a shared or static system installation, see
[Build, install, and package Termage](build-install-package.md).

## Prepare the release bundle

C, C++, and Rust all start from the same release bundle placed at
`thirdparty/termage/` inside your project. There are two ways to get it:

Download `termage-<version>-bundle.tar.gz` from
[GitHub Releases](https://github.com/nathansandev/termage/releases), extract it,
and move the extracted `termage-<version>-bundle` directory to
`thirdparty/termage`. From a source checkout, you can instead run `make bundle`
and copy `dist/bundle` to `thirdparty/termage`.

For the quickstarts below, copy a sample from the matching source release or
checkout into your application and use any local PNG as input. Run the viewer in
an interactive terminal.

```text
thirdparty/termage/
  termage.c              the complete library as one C file
  termage.h              the public C header
  CMakeLists.txt         optional CMake entry point
  cpp/include/termage/   header-only C++ wrapper
  rust/                  the Rust crate and its low-level sys crate
  THIRD_PARTY_LICENSES.txt  vendored dependency licenses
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

## C++ quickstart

The bundle includes a header-only C++20 wrapper. Save
[`samples/cpp/showpng.cpp`](../samples/cpp/showpng.cpp) as `showpng.cpp` in
your project root. Compile the library as C17 and the viewer as C++20:

```sh
cc -std=c17 -Ithirdparty/termage -c thirdparty/termage/termage.c -o termage.o
c++ -std=c++20 -Ithirdparty/termage/cpp/include -Ithirdparty/termage \
    showpng.cpp termage.o -lm -o showpng
./showpng image.png
```

The C++ `Config` wrapper exposes the cell-renderer options with
`CellResolution`, `CellDither`, `BlockfitGrid`, and `BlockfitGlyphs`. Its
`Protocol` values include BlockFit and DotCell. Default wrapper values inherit
the C defaults and environment settings. See [Cell renderers](renderers.md) for
the option values and behavior.

## Rust

Add the Git dependency to your project's `Cargo.toml`:

```toml
[dependencies]
termage = { git = "https://github.com/nathansandev/termage.git" }
```

Cargo fetches the repository and builds the C library from source. You can
pin a commit by adding `rev = "COMMIT_SHA"`. For a local bundle instead, place
it at `thirdparty/termage` and use this dependency entry:

```toml
termage = { path = "thirdparty/termage/rust" }
```

Save [`samples/rust/showpng.rs`](../samples/rust/showpng.rs) as `src/main.rs`
and run:

```sh
cargo run -- image.png
```

Both setups require a working C compiler. The Git build also uses a POSIX shell. See the
[Rust binding guide](../bindings/rust/README.md) for API details.

Rust `Config` supports per-context cell-renderer options through the
`cell_resolution`, `cell_dither`, `blockfit_grid`, and `blockfit_glyphs`
builders. See [Cell renderers](renderers.md) for option values and behavior.

## Go

From your project's Go module, fetch the Unix cgo binding:

```sh
go get github.com/nathansandev/termage/bindings/go@latest
```

Import `github.com/nathansandev/termage/bindings/go` in your code. Go resolves
`@latest` and records the selected version in `go.mod`. To select a specific
version or commit, replace `latest` with the version or commit SHA. If the
repository requires authentication, configure Git credentials and set
`GOPRIVATE=github.com/nathansandev/termage` for the fetch.

To run the sample with a local checkout instead, download and extract
`termage-<version>-source.tar.gz` from GitHub Releases or clone the repository.
From that source tree, run the existing viewer with Go 1.22 or newer and a C
compiler:

```sh
cd samples/go/showpng
CGO_ENABLED=1 go run . ../../data/gradient.png
```

To use the same setup in your own Go project, require
`github.com/nathansandev/termage/bindings/go` at `v0.0.0` and add a
`replace` pointing to `bindings/go` in your extracted source tree or checkout.
The [sample go.mod](../samples/go/showpng/go.mod) shows both directives. The
default build compiles the module's bundled C source. The optional
`termage_system` build tag uses an installed library through pkg-config.
See the [Go binding guide](../bindings/go/README.md) for details.

Go `Config` supports per-context cell-renderer options through its
`CellResolution`, `CellDither`, `BlockfitGrid`, and `BlockfitGlyphs` fields. See
[Cell renderers](renderers.md) for option values and behavior.

## Release bundle contents

The release bundle is named `termage-<version>-bundle.tar.gz` and contains a
top-level `termage-<version>-bundle` folder. The standalone amalgamation archive
provides `termage.c`, `termage.h`, licenses, and `README.txt`. Both archives use
the [public release version](api.md#abi-compatibility-and-release-versions).
