# Language integration quickstarts

Use these examples to integrate Termage into a Unix application. For installation
commands and prerequisites, see the [installation guide](installation.md). For
source builds and system libraries, see the [build guide](build-install-package.md).

## Prepare the release bundle

The C, C++, and Rust bundle examples assume the bundle is located at
`thirdparty/termage/` inside your project.

Download `termage-<version>-bundle.tar.gz` and its SHA-256 sidecar from
[GitHub Releases](https://github.com/davidson-nathan/termage/releases), verify the checksum, extract the archive,
and move the extracted `termage-<version>-bundle` directory to
`thirdparty/termage`. From a source checkout, you can instead run `make bundle`
and copy `dist/bundle` to `thirdparty/termage`.

For the quickstarts below, copy a sample from the matching source release or
checkout into your application and use any local PNG as input. Run the viewer in
an interactive terminal.

```text
thirdparty/termage/
  termage.c                  complete library as one C file
  termage.h                  public C header
  CMakeLists.txt             optional CMake entry point
  cpp/include/termage/       header-only C++ wrapper
  rust/                      Rust crate and low-level sys crate
  THIRD_PARTY_LICENSES.txt    vendored dependency licenses
```

The bundle's CMake entry point defines a static target. For installed libraries,
headers, and pkg-config metadata, use the source build described in the
[build guide](build-install-package.md). The amalgamation includes vendored image
decoders and does not use system JPEG, WebP, or SVG selections.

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
the option values and behavior. The
[embedded surface guide](embedding.md#embedded-images-video-and-animations)
shows how to reserve an independent rectangle and submit frames.

## Rust

Add the Git dependency to your project's `Cargo.toml`:

```toml
[dependencies]
termage = { git = "https://github.com/davidson-nathan/termage.git" }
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
For caller-paced output in a reserved terminal rectangle, see the
[embedded surface guide](embedding.md#embedded-images-video-and-animations).

## Go

From your project's Go module, fetch the Unix cgo binding:

```sh
go get github.com/davidson-nathan/termage/bindings/go
```

Import `github.com/davidson-nathan/termage/bindings/go` in your code. Go records
the selected version in `go.mod`.

To run the sample with a local checkout instead, download and extract
GitHub’s **Source code (tar.gz)** for the release or clone the repository.
From that source tree, run the existing viewer with Go 1.22 or newer and a C
compiler:

```sh
cd samples/go/showpng
go get github.com/davidson-nathan/termage/bindings/go@latest
CGO_ENABLED=1 go run -mod=mod . ../../data/gradient.png
```

The sample's `go get` command updates `go.mod` and `go.sum` to the latest stable
published binding. The repository's `make go-sample-build` target also refreshes
the dependency before building. Local integration tests use the separate
`tests/integration/go/go.work` workspace. The default build compiles the module's bundled
C source. The optional
`termage_system` build tag uses an installed library through pkg-config.
See the [Go binding guide](../bindings/go/README.md) for details.

Go `Config` supports per-context cell-renderer options through its
`CellResolution`, `CellDither`, `BlockfitGrid`, and `BlockfitGlyphs` fields. See
[Cell renderers](renderers.md) for option values and behavior.
The [embedded surface guide](embedding.md#embedded-images-video-and-animations)
covers direct frame submission and Go's automatic animation helper.

## Python

The `termage` Python package is an out-of-line cffi API-mode binding for CPython
3.10+ and PyPy. It compiles the bundled Termage amalgamation locally, so install
a C compiler first. From a source checkout:

```sh
python -m pip install ./bindings/python
```

Run the sample in an interactive terminal:

```sh
TERMAGE_PROTOCOL=halfblock python samples/python/showpng.py samples/data/gradient.png 20
```

The high-level API wraps contexts, images, placements, surfaces, and animations:

```python
import termage

with termage.Context(termage.Config(write_fd=1)) as context:
    image = context.load_file("picture.png")
    try:
        context.detect(0)
        context.draw(image, termage.Placement(cols=40))
        context.flush()
    finally:
        image.close()
```

Threading contract:

- A `Context` is not thread-safe. Serialize access or use one context per
  thread.
- cffi releases the GIL around native calls. Write callbacks run on the calling
  thread.
- An exception raised by a write callback is captured and raised as
  `TermageIoError` on the next native operation. It never unwinds through C.
- Images may outlive their context. Animations and surfaces must be closed
  before their parent context.

`Context.detect(tty_fd)` is synchronous and blocks the calling thread. Finite
animation playback uses host-clock deadlines: `Animation.play(now_ms)` returns
the next due time and `Animation.tick(now_ms)` advances it. Streaming animation
uses bounded native queues and copied frame submissions. See the
[Python binding guide](../bindings/python/README.md).

## JavaScript and TypeScript

The `@nathansan/termage` npm package provides CommonJS and ESM APIs over a
Node-API 8 native addon. Its `index.d.ts` declares the TypeScript surface, so
JavaScript and TypeScript callers use the same classes, option objects, and
numeric enum values. Termage supports Unix only; Windows is not supported.
Install Node.js 18 or newer, a C compiler, `make`, and Python 3, then:

```sh
npm install @nathansan/termage
```

Installation runs `node-gyp rebuild` and compiles the bundled amalgamation.
node-gyp downloads Node headers from nodejs.org unless `npm_config_nodedir`
points at a local copy. From a source checkout, run `npm install` in
`bindings/nodejs` instead.

From a source checkout, run the sample from the repository root:

```sh
TERMAGE_PROTOCOL=halfblock node samples/nodejs/showpng.js samples/data/gradient.png 20
```

For CommonJS, load the package with `require`:

```js
const { Context } = require('@nathansan/termage');
const context = new Context({ writeFd: 1 });

async function show() {
  try {
    await context.detect(0);
    const image = context.loadImage('picture.png');
    try {
      context.draw(image, { cols: 40 });
      context.flush();
    } finally {
      image.close();
    }
  } finally {
    context.close();
  }
}
show().catch((error) => { console.error(error); process.exitCode = 1; });
```

Detection is asynchronous. In an ES module or async function:

```js
import { Context } from '@nathansan/termage';

const context = new Context({ writeFd: 1 });
await context.detect(0);
const image = context.loadImage('picture.png');
context.draw(image, { cols: 40 });
context.flush();
image.close();
context.close();
```

Threading and async contract:

- `detect(fd)` returns a Promise. Native detection runs on libuv's worker pool,
  so the JavaScript event loop stays responsive.
- Asynchronous detection requires a file-descriptor sink or no writer.
  A JavaScript `write` callback is rejected before the worker starts. Use
  `writeFd: 1` for terminal output during detection.
- While detection is in flight, other calls on the same context reject with
  `Context is busy`. Await the Promise before reusing the context.
- Every other method is synchronous on the JavaScript thread. Contexts
  serialize calls; do not share one context across concurrent async operations.
- Write callback exceptions return a failure to C instead of unwinding into
  the addon.

TypeScript consumers read the declarations from the same package. When
`skipLibCheck` is off, install `@types/node` and use TypeScript 5.2 or newer:
the declarations reference `Buffer` and declare `[Symbol.dispose]`, which
requires the `ESNext.Disposable` library.

Animation timestamps accept safe-integer `number` values or non-negative
`bigint` values. `pushFrameCopy` copies pixels before returning.
`pushFrameRef` borrows the buffer until Termage invokes its release callback, so
do not mutate queued pixels. See the
[JavaScript binding guide](../bindings/nodejs/README.md).

## Release bundle contents

The release bundle is named `termage-<version>-bundle.tar.gz` and contains a
top-level `termage-<version>-bundle` folder. The standalone amalgamation archive
provides `termage.c`, `termage.h`, licenses, and `README.txt`. Both archives use
the [public release version](api.md#abi-compatibility-and-release-versions).
