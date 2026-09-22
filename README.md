# termage

**termage** is one C library that owns terminal image logic for C, C++, Rust,
and Go hosts. It detects terminal image protocols, decodes common formats, and
emits the right escape sequences — so application code does not re-implement
half-block, SIXEL, iTerm2, or Kitty graphics protocol rendering.

| | |
| --- | --- |
| **Version** | 0.1.0 (ABI freeze candidate) |
| **License** | Apache-2.0 |
| **Platforms** | Unix only (Linux, macOS, BSDs) |
| **Backends** | Kitty graphics protocol · iTerm2 · SIXEL · half-block |
| **Codecs** | PNG · QOI · JPEG · WebP · GIF · optional static SVG runtime |
| **Bindings** | C ABI · C++20 · Rust · Go |
| **Animation** | Kitty graphics protocol native · host-driven loops · GIF / animated WebP |

## Quickstart

One binary, any terminal. Build the C sample and render an image:

```sh
cc -std=c17 -Wall -Iinclude samples/c/showpng.c build/libtermage.a -lm -o showpng
./showpng samples/data/chicky_512.png
```

`showpng [--dither] [--format=auto|png|jpeg|webp|gif|qoi] <image> [cols] [rows]`
auto-detects the image format and terminal protocol — Kitty graphics protocol
> iTerm2 > SIXEL — and falls back to halfblock when no supported image
protocol is detected. `--format=` pins the decoder (useful for streams or
extension-less files); the default is `auto`:

With a CMake build configured as `-DTERMAGE_SVG=ON`, the `auto` path also accepts static SVG through the
system librsvg/cairo runtime. SVG is intentionally not a `--format=` pin and
remains unsupported in the default build.

```sh
./showpng samples/data/lena.jpg
./showpng --format=webp image.data 60
./showpng --dither samples/data/gradient.png 40 12
```

Force a terminal protocol explicitly with the documented set:

```sh
TERMAGE_PROTOCOL=kitty ./showpng image.png
# kitty selects the Kitty graphics protocol
# accepted: kitty | iterm2 | sixel | halfblock | auto | none
# none → halfblock fallback (draw still succeeds; source=fallback)
```

Demo images live in `samples/data/`. Language samples live under `samples/`
(C, C++, Rust, Go).

**Path note (Plan 020):** consumer demos live under `samples/` (not
`examples/`). Early plan text referred to `examples/c/showpng.c`; the
canonical tree is `samples/c/showpng.c` plus language mirrors under
`samples/{cpp,rust,go}/`. The Rust crate also exposes the same program as a
Cargo `examples/showpng` entry that sources `samples/rust/showpng.rs`.

## Build

```sh
cmake -B build -DCMAKE_C_COMPILER=clang -DTERMAGE_WARNINGS_AS_ERRORS=ON
cmake --build build -j
ctest --test-dir build --output-on-failure
```

The deterministic PTY probe matrix is opt-in:
`cmake -B build-conformance -DTERMAGE_BUILD_CONFORMANCE=ON` followed by
`ctest --test-dir build-conformance -R conformance_fake_terminal`.
Optional protocol scripts (`scripts/{iterm,tmux,sixel}-conformance.sh`) use
that harness when present and `SKIP:` (exit 77) when tools/ttys are missing.
ABI baseline: `scripts/abi-check.sh` (stability rules in [docs/api.md](docs/api.md)).
Binding ABI coverage: `python3 scripts/check-bindings-abi.py`; cross-language
golden contract: `bash tests/golden/crosslang/run.sh build`.

Static SVG is opt-in and uses system runtime libraries without link-time
librsvg/cairo dependencies:

```sh
cmake -B build-svg -DTERMAGE_SVG=ON
cmake --build build-svg -j
```

If the runtime is absent, SVG loads return `TERMAGE_STATUS_UNSUPPORTED`.

Install (headers, static + shared, pkg-config):

```sh
cmake --install build --prefix /usr/local
pkg-config --cflags --libs termage
```

See [docs/packaging.md](docs/packaging.md) for DESTDIR staging, soname policy,
system-codec knobs, and the optional `TERMAGE_SVG=ON` runtime front end.

## Install and vendor by language

The public ABI is Unix-only and remains the single compatibility contract.
Choose the form that matches the host project:

```sh
# C: install the CMake package
cmake --install build --prefix "$HOME/.local"
cc -std=c17 -I"$HOME/.local/include" app.c \
   -L"$HOME/.local/lib" -ltermage -lm -o app

# C/C++/Rust release bundle: copy one deterministic layout into the application
python3 tools/make_release_bundle.py --out-dir dist/bundle
mkdir -p thirdparty/termage
cp -a dist/bundle/. thirdparty/termage/
cc -std=c17 -Ithirdparty/termage app.c thirdparty/termage/termage.c -lm -o app
cc -std=c17 -Ithirdparty/termage -c thirdparty/termage/termage.c -o termage.o
c++ -std=c++20 -Ithirdparty/termage/cpp/include -Ithirdparty/termage \
   app.cpp termage.o -lm -o app

# Rust: use the safe local crate from the release bundle
# termage = { path = "thirdparty/termage/rust" }

# Go: the Unix cgo package uses its committed amalgamation by default
go mod edit -replace github.com/nathansandev/termage/bindings/go=./bindings/go
go get github.com/nathansandev/termage/bindings/go
```

The Go import is `github.com/nathansandev/termage/bindings/go` and the package
requires cgo, a C compiler, and Unix. The default Go mode needs no system
install, pkg-config, or `LD_LIBRARY_PATH`; `-tags termage_system` is an
explicit opt-in for an installed library. Rust bundle dependencies are local
only and are not published. The complete copy-and-build examples are in
[docs/vendoring.md](docs/vendoring.md), [docs/bindings.md](docs/bindings.md),
[bindings/cpp/README.md](bindings/cpp/README.md),
[bindings/rust/README.md](bindings/rust/README.md), and
[bindings/go/README.md](bindings/go/README.md).

### Amalgamation (single translation unit)

```sh
python3 tools/amalgamate.py
clang -std=c17 -Wall -Wextra -Wpedantic -Werror \
      -DTERMAGE_AMALGAMATION -o /tmp/termage-selftest dist/termage.c -lm
/tmp/termage-selftest   # prints 0.1.0
```

`dist/termage.c` embeds the library plus vendored miniz, stb_image (JPEG), and
libwebp decode/demux. Static SVG is disabled in the default generated
amalgamation; use the CMake build for `TERMAGE_SVG=ON` and system runtime
libraries. Output is byte-stable across runs. `dist/` is generated output and
is never committed — releases ship it in the amalgamation tarball. Without
`-DTERMAGE_AMALGAMATION` the file is a library object (no `main`). Vendoring
guide: [docs/vendoring.md](docs/vendoring.md).

## Example

```c
#include "termage.h"

#include <stdio.h>
#include <unistd.h>

int main(void)
{
    termage_config cfg = {0};
    termage_context *ctx = NULL;
    termage_image *img = NULL;
    termage_status st;

    cfg.write_fd = STDOUT_FILENO;
    st = termage_context_create(&ctx, &cfg);
    if (st != TERMAGE_STATUS_OK)
        return 1;

    (void)termage_detect(ctx, STDOUT_FILENO);

    st = termage_image_load_file(ctx, "image.png", &img);
    if (st != TERMAGE_STATUS_OK) {
        fprintf(stderr, "%s\n", termage_status_string(st));
        termage_context_destroy(ctx);
        return 1;
    }

    st = termage_draw(ctx, img, NULL);
    (void)termage_flush(ctx);

    termage_image_destroy(img);
    termage_context_destroy(ctx);
    return st == TERMAGE_STATUS_OK ? 0 : 1;
}
```

## Documentation

| Doc | Contents |
| --- | --- |
| [docs/api.md](docs/api.md) | Every public symbol: ownership, nullability, status, stability |
| [docs/embedding.md](docs/embedding.md) | Event loops, raw mode, restore-on-exit, animation host loop |
| [docs/terminals.md](docs/terminals.md) | Per-terminal feature matrix and quirks |
| [docs/protocols/sixel.md](docs/protocols/sixel.md) | SIXEL tests, scroll fallback, and live check |
| [docs/protocols/iterm2.md](docs/protocols/iterm2.md) | iTerm2 OSC 1337 harness + live smoke |
| [docs/protocols/kitty-graphics.md](docs/protocols/kitty-graphics.md) | Kitty id cleanup, isolation, verbose probe |
| [docs/protocols/tmux.md](docs/protocols/tmux.md) | tmux passthrough + U=1 checks |
| [docs/packaging.md](docs/packaging.md) | Install layout, pkg-config, soname, system codecs |
| [docs/vendoring.md](docs/vendoring.md) | Drop-in amalgamation / bindings |
| [docs/bindings.md](docs/bindings.md) | C, C++, Rust, and Go consumer forms |
| [docs/SECURITY.md](docs/SECURITY.md) | Threat model, decode limits, fuzz triage, reporting |
| [docs/formats.md](docs/formats.md) | Format notes (incl. SVG policy) |
| [docs/STYLE.md](docs/STYLE.md) | DStyle pointers, naming table, CI/BSD notes |
| [tests/golden/crosslang/README.md](tests/golden/crosslang/README.md) | C/C++/Rust/Go ABI golden contract |

## Language bindings

| Language | Path |
| --- | --- |
| Rust | `bindings/rust/` : `cargo add --path bindings/rust/termage` |
| Go | `bindings/go/` : vendored cgo by default; see [`bindings/go/README.md`](bindings/go/README.md) |
| C++20 | `bindings/cpp/include/termage/termage.hpp` : header-only; see [`bindings/cpp/README.md`](bindings/cpp/README.md) |

The Rust package is local-only and vendors the C core by default. The Go
package uses its committed C snapshot by default, with `termage_system` as an
explicit system-library opt-in. The C++ README includes both installed-library
and single-file vendoring examples.

## License

Apache-2.0. See `LICENSE`. Vendored codecs ship their own licenses under
`vendor/*/LICENSE`.
