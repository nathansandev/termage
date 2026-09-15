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

Demo images live in `samples/data/`. The four language samples (C, C++, Rust,
Go under `samples/`) must stay byte-identical — `tools/parity-showpng.sh`
checks that across the forced protocols, `none`, empty env, and piped fallback.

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
Optional protocol scripts (`scripts/{iterm,kitty,tmux,sixel}-conformance.sh`)
use that harness when present and `SKIP:` (exit 77) when tools/ttys are missing.
ABI baseline: `scripts/abi-check.sh` ([docs/abi-review.md](docs/abi-review.md)).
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

# C/C++ vendoring: generate the deterministic single translation unit
python3 tools/amalgamate.py
cp dist/termage.c dist/termage.h third_party/termage/
cc -std=c17 -Ithird_party/termage -c third_party/termage/termage.c -o termage.o
c++ -std=c++20 -Ithird_party/termage -Ibindings/cpp/include app.cpp termage.o \
   -lm -o app

# Rust: use the safe crate; its default `static` feature vendors the C core
cargo add --path bindings/rust/termage

# Go: the Unix cgo package links the installed library via pkg-config
go mod edit -replace github.com/nathansandev/termage/bindings/go/termage=./bindings/go/termage
go get github.com/nathansandev/termage/bindings/go/termage@v0.0.0
```

For a release checkout, replace the local Rust/Go paths with the published
crate/module versions. The complete copy-and-build examples are in
[docs/vendoring.md](docs/vendoring.md), [bindings/cpp/README.md](bindings/cpp/README.md),
[bindings/rust/README.md](bindings/rust/README.md), and
[bindings/go/termage/README.md](bindings/go/termage/README.md).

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
| [docs/sixel-conformance.md](docs/sixel-conformance.md) | SIXEL tests, scroll fallback, and live check |
| [docs/iterm-conformance.md](docs/iterm-conformance.md) | iTerm2 OSC 1337 harness + live smoke |
| [docs/kitty-conformance.md](docs/kitty-conformance.md) | Kitty id cleanup, isolation, verbose probe |
| [docs/tmux-conformance.md](docs/tmux-conformance.md) | tmux passthrough + U=1 checks |
| [docs/abi-review.md](docs/abi-review.md) | ABI soft-freeze review (040/050) |
| [docs/packaging.md](docs/packaging.md) | Install layout, pkg-config, soname, system codecs |
| [docs/vendoring.md](docs/vendoring.md) | Drop-in amalgamation / bindings |
| [docs/SECURITY.md](docs/SECURITY.md) | Threat model, decode limits, fuzz triage, reporting |
| [docs/formats.md](docs/formats.md) | Format notes (incl. SVG policy) |
| [docs/STYLE.md](docs/STYLE.md) | DStyle pointers, naming table, CI/BSD notes |
| [tests/golden/crosslang/README.md](tests/golden/crosslang/README.md) | C/C++/Rust/Go ABI golden contract |

## Language bindings

| Language | Path |
| --- | --- |
| Rust | `bindings/rust/` — `cargo add --path bindings/rust/termage` |
| Go | `bindings/go/termage/` — links installed libtermage via pkg-config; see [`bindings/go/termage/README.md`](bindings/go/termage/README.md) |
| C++20 | `bindings/cpp/include/termage/termage.hpp` — header-only; see [`bindings/cpp/README.md`](bindings/cpp/README.md) |

The Rust package vendors the C core by default; the Go package links the
installed library. The C++ README includes both installed-library and
single-file vendoring examples.

## License

Apache-2.0. See `LICENSE`. Vendored codecs ship their own licenses under
`vendor/*/LICENSE`.
