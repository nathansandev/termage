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
| **Codecs** | PNG · QOI · JPEG · WebP · GIF (+ optional SVG via librsvg) |
| **Bindings** | C ABI · C++20 · Rust · Go |
| **Animation** | Kitty graphics protocol native · host-driven loops · GIF / animated WebP |

## Quickstart

One binary, any terminal. Build the C example and render an image:

```sh
cc -std=c17 -Wall -Iinclude samples/c/showpng.c build/libtermage.a -lm -o showpng
./showpng samples/data/chicky_512.png
```

`showpng <image> [cols]` auto-detects the protocol — Kitty graphics protocol >
iTerm2 > SIXEL — and falls back to halfblock when no supported image protocol
is detected. Force a protocol explicitly with the documented set:

```sh
TERMAGE_PROTOCOL=kitty ./showpng image.png
# kitty selects the Kitty graphics protocol
# accepted: kitty | iterm2 | sixel | halfblock | auto | none
# none → halfblock fallback (draw still succeeds; source=fallback)
```

Demo images live in `samples/data/`. The four language samples (C, C++, Rust,
Go under `samples/`) must stay byte-identical — `tools/parity-showpng.sh`
checks that across the forced protocols, `none`, empty env, and piped fallback.

## Build

```sh
cmake -B build -DCMAKE_C_COMPILER=clang -DTERMAGE_WARNINGS_AS_ERRORS=ON
cmake --build build -j
ctest --test-dir build --output-on-failure
```

Install (headers, static + shared, pkg-config):

```sh
cmake --install build --prefix /usr/local
pkg-config --cflags --libs termage
```

See [docs/packaging.md](docs/packaging.md) for DESTDIR staging, soname policy,
and system-codec knobs.

### Amalgamation (single translation unit)

```sh
python3 tools/amalgamate.py
clang -std=c17 -Wall -Wextra -Wpedantic -Werror \
      -DTERMAGE_AMALGAMATION -o /tmp/termage-selftest dist/termage.c -lm
/tmp/termage-selftest   # prints 0.1.0
```

`dist/termage.c` embeds the library plus vendored miniz, stb_image (JPEG), and
libwebp decode/demux. Output is byte-stable across runs. Without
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
| [docs/packaging.md](docs/packaging.md) | Install layout, pkg-config, soname, system codecs |
| [docs/vendoring.md](docs/vendoring.md) | Drop-in amalgamation / bindings |
| [docs/SECURITY.md](docs/SECURITY.md) | Threat model, decode limits, fuzz triage, reporting |
| [docs/formats.md](docs/formats.md) | Format notes (incl. SVG policy) |
| [CHANGELOG.md](CHANGELOG.md) | Release notes |

## Language bindings

| Language | Path |
| --- | --- |
| Rust | `bindings/rust/` |
| Go | `bindings/go/termage/` |
| C++20 | `bindings/cpp/include/termage/termage.hpp` |

## License

Apache-2.0. See `LICENSE`. Vendored codecs ship their own licenses under
`vendor/*/LICENSE`.
