# termage

**termage** is a Unix-only C library for detecting terminal image protocols,
decoding common image formats, and rendering images in terminal applications.
It provides a C ABI with C++, Rust, and Go bindings.

## Quickstart

For application developers, the recommended integration is to vendor
termage's bundle and compile its amalgamated source with the application. The
bundle provides `termage.c` and `termage.h`; see [Bindings and consumer
integration](docs/bindings.md) for how to obtain and use it.

For distro packaging or system integration, configure and build the library
with CMake:

`cmake -S . -B build`\
`cmake --build build -j`

See [System integration and release packaging](docs/system-integration.md)
for the CMake install workflow. Demo images are in `samples/data/`, with
language samples under `samples/`.

Run the 4+2 gallery in an interactive terminal with `./scripts/gallery.sh`.
Set `TERMAGE_PROTOCOL=kitty`, `iterm2`, `sixel`, or `halfblock` to compare
renderers. The gallery detects terminal cell size automatically when the
terminal reports it; `./scripts/gallery.sh --help` lists layout options.

The screenshot below is the gallery rendered with Kitty graphics in Konsole.
See the [gallery example guide](docs/gallery.md) for screenshots of
all four rendering protocols and commands to run each one.

![The 4+2 termage gallery rendered with Kitty graphics](docs/images/gallery-kitty.png)

## Load and display an image

This complete program loads the image path passed on the command line and
displays it in the terminal:

```c
#include <stdio.h>
#include <unistd.h>
#include "termage.h"

int main(int argc, char **argv)
{
    termage_config config = {.write_fd = STDOUT_FILENO};
    termage_context *context = NULL;
    termage_image *image = NULL;
    termage_status status;

    if (argc != 2)
    {
        fprintf(stderr, "Usage: %s image\n", argv[0]);
        return 2;
    }

    status = termage_context_create(&context, &config);
    if (status == TERMAGE_STATUS_OK)
        status = termage_detect(context, STDOUT_FILENO);
    if (status == TERMAGE_STATUS_OK)
        status = termage_image_load_file(context, argv[1], &image);
    if (status == TERMAGE_STATUS_OK)
        status = termage_draw(context, image, NULL);
    if (status == TERMAGE_STATUS_OK)
        status = termage_flush(context);

    if (status != TERMAGE_STATUS_OK)
        fprintf(stderr, "termage: %s\n", termage_status_string(status));

    termage_image_destroy(image);
    termage_context_destroy(context);
    return status == TERMAGE_STATUS_OK ? 0 : 1;
}
```

Save it as `show-image.c`, then build and run it from the repository root:

```sh
make lib
cc -Iinclude show-image.c build/libtermage.a -lm -o show-image
./show-image samples/data/building.jpg
```

## Documentation

- [Bindings and consumer integration](docs/bindings.md)
- [System integration and release packaging](docs/system-integration.md)
- [Public API and ABI stability](docs/api.md)
- [C library usage flow](docs/library-usage.md)
- [Embedding, event loops, and animation](docs/embedding.md)
- [Terminal support and protocol guides](docs/terminals.md), [SIXEL](docs/protocols/sixel.md), [iTerm2](docs/protocols/iterm2.md), [Kitty graphics](docs/protocols/kitty-graphics.md), and [tmux](docs/protocols/tmux.md)
- [Supported image formats](docs/formats.md)
- [Interactive gallery example and protocol screenshots](docs/gallery.md)

Language-specific details are available in the [Go](bindings/go/README.md),
[Rust](bindings/rust/README.md), and [C++](bindings/cpp/README.md) binding guides.

## License

Apache-2.0. See `LICENSE`. Vendored codecs ship their own licenses under
`vendor/*/LICENSE`.
