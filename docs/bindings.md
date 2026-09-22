# Language bindings and release bundle

Termage can be used from C, C++, Rust, and Go on Unix systems. The release
bundle is a ready-to-copy release of the library for C, C++, and Rust: there
is no system install, no pkg-config, and no publication step. Where an
installed system library exists, an explicit opt-in is documented for Go
below.

## Getting the bundle

C, C++, and Rust all start from the same release bundle placed at
`thirdparty/termage/` inside your project. There are two ways to get it:

**Option 1: generate the bundle folder (fast, recommended)**

```sh
make bundle
```

This writes the plain folder `dist/bundle/`. Copy the folder into your project
as `thirdparty/termage`:

```sh
mkdir -p thirdparty
cp -a dist/bundle thirdparty/termage
```

**Option 2: use the release archive**

Build the complete local release archive set with:

```sh
make release
```

This runs `scripts/make-release.sh` and writes the archives and their
`.sha256` files under `dist/release/`, including the amalgamation, bundle, and
source archives. The bundle archive is
`dist/release/termage-<version>-bundle.tar.gz` (for example
`termage-0.1.0-bundle.tar.gz`). It contains one top-level folder
named `termage-<version>-bundle`, so extract it and then rename that folder:

```sh
mkdir -p thirdparty
tar -xzf dist/release/termage-*-bundle.tar.gz -C thirdparty
mv thirdparty/termage-*-bundle thirdparty/termage
```

Both paths give you the same layout, and neither requires a system install,
pkg-config, or any publication step:

```text
thirdparty/termage/
  termage.c              the complete library as one C file
  termage.h              the public C header
  CMakeLists.txt         optional CMake entry point
  cpp/include/termage/   header-only C++ wrapper
  rust/                  the Rust crate and its low-level sys crate
```

Everything the library needs is already built into `termage.c`, including the
image decoders. You never install termage system-wide.

## C

Compile your application together with the bundled C file in one command:

```c
/* snippet: bindings-c */
#include "termage.h"

const char *consumer_termage_version(void)
{
    return termage_version();
}
```

```sh
cc -std=c17 -Ithirdparty/termage app.c thirdparty/termage/termage.c -lm -o app
```

The `-I` flag points the compiler at `thirdparty/termage` so
`#include "termage.h"` finds the bundled header. The `-lm` flag links the
standard C math functions that ship with your operating system's compiler; it
is not a termage library, and on systems where math already lives in libc the
flag is simply redundant.

## C++

C++ uses a header-only wrapper, so there is nothing extra to build beyond the
same C file. Include the wrapper header and link your program against the
compiled C file:

```cpp
#include <termage/termage.hpp>
```

```sh
cc -std=c17 -Ithirdparty/termage -c thirdparty/termage/termage.c -o termage.o
c++ -std=c++20 -Ithirdparty/termage/cpp/include -Ithirdparty/termage \
    app.cpp termage.o -lm -o app
```

The first command compiles the library once. The second compiles your
application and links it. The `-lm` note from the C section applies here too.

If your project uses CMake, the bundle ships an entry point you can add
directly:

```cmake
add_subdirectory(thirdparty/termage)
target_link_libraries(app PRIVATE termage::termage)
```

## Rust

Add the bundled crate as a plain local dependency. The path never uses `..`:

```toml
[dependencies]
termage = { path = "thirdparty/termage/rust" }
```

```rust
// snippet: bindings-rust
pub fn bundled_version_is_available() {
    assert_eq!(termage::version(), termage::VERSION_STRING);
}
```

The bundled crate compiles `thirdparty/termage/termage.c` automatically during
`cargo build`, so a working C compiler is required. The crates are marked
`publish = false` and stay local: no system install, no pkg-config, and no
publication to crates.io or any other registry.

## Go

Import the module by its path:

```go
import "github.com/nathansandev/termage/bindings/go"
```

The package name is `termage`. By default the package compiles its own copy of
the library (`contrib/termage.c` inside the module) through cgo, so Go needs
CGO enabled and a working C compiler, and it works on Unix only. Windows and
a pure-Go build are not supported.

From a project next to the termage checkout, point Go at your local copy:

```sh
go mod edit -replace github.com/nathansandev/termage/bindings/go=../termage/bindings/go
go get github.com/nathansandev/termage/bindings/go
```

If you already have an installed termage library and pkg-config, you can opt
into linking it instead:

```sh
go test -tags termage_system ./...
```

The default mode has no system install, no pkg-config, and no
`LD_LIBRARY_PATH`, and nothing is published: the module is consumed from your
local checkout or a local replacement.

## Release bundle

`make bundle` runs `python3 tools/make_release_bundle.py` and produces the
default `dist/bundle/` folder. To create the release archives under
`dist/release/`, run `make release`.
Copy the folder, or extract and rename the archive folder, as described in
Getting the bundle. To verify the generated bundle matches the current
sources, run:

```sh
bash scripts/check-release-bundle.sh
```

The bundle is a local release artifact: no system package, no pkg-config
file, and no publication step are part of the workflow.
