# termage

**termage** is a Unix-only C library for detecting terminal image protocols,
decoding common image formats, and rendering images in terminal applications. It
provides a C ABI with C++, Rust, and Go bindings.

## Get started

- **Embed in your application.** Download `termage-<version>-bundle.tar.gz`
  from [GitHub Releases](https://github.com/nathansandev/termage/releases) for
  C, C++, or Rust. Go uses the cgo module, which builds its bundled C source.
  Follow the [C++](docs/bindings.md#c-quickstart), [Go](docs/bindings.md#go), or
  [Rust](docs/bindings.md#rust) quickstart to display a PNG in your terminal.
- **Install as a system library.** Download `termage-<version>-source.tar.gz`
  from the same release or clone this repository. Build and install with
  CMake, then use `pkg-config` to link your application.
  See [Install and link Termage](docs/build-install-package.md#install-and-link-termage).

Demo images are in `samples/data/`, with language samples under `samples/`.

Run the 4+2 gallery in an interactive terminal with `./scripts/gallery.sh`. The
gallery detects terminal cell size when the terminal reports it. Use
`./scripts/gallery.sh --help` for layout options and renderer names.

### Add from GitHub

The C++20 wrapper is header-only and links against the C library. See the
[C++ quickstart](docs/bindings.md#c-quickstart) for the bundle and build commands.

For Rust, add this to your project's `Cargo.toml`:

```toml
[dependencies]
termage = { git = "https://github.com/nathansandev/termage.git" }
```

For Go, run this from your Go module:

```sh
go get github.com/nathansandev/termage/bindings/go@main
```

Both builds compile the C library for you on Unix. Install a C compiler, and
enable cgo for Go. See the [Rust](docs/bindings.md#rust) and
[Go](docs/bindings.md#go) quickstarts for runnable examples and local setup.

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

### Display images

- [Draw a still image](docs/embedding.md#draw-a-still-image)
- [Terminal graphics protocols and text-cell renderers](docs/renderers.md)
- [Compare renderers with the image gallery](docs/gallery.md)
- [Terminal compatibility and protocol detection](docs/terminals.md)

### Integrate Termage

- [C, C++, Rust, and Go integration](docs/bindings.md)
- [Embed Termage in a terminal application](docs/embedding.md)
- [C API reference](docs/api.md)
- [Image formats, loaders, and limits](docs/image-formats.md)
- [Build, install, and package Termage](docs/build-install-package.md)

Static SVG decoding is optional. Enable it in the source CMake build with
`-DTERMAGE_SVG=ON` and install the SVG runtime libraries listed in the
[image format guide](docs/image-formats.md#svg).

### Protocol details

- [Kitty graphics](docs/protocols/kitty-graphics.md),
  [iTerm2](docs/protocols/iterm2.md), [SIXEL](docs/protocols/sixel.md), and
  [tmux passthrough](docs/protocols/tmux.md)

Language-specific details are available in the [Go](bindings/go/README.md),
[Rust](bindings/rust/README.md), and [C++](bindings/cpp/README.md) binding
guides.

## License

Apache-2.0. See `LICENSE`. Vendored codecs ship their own licenses under
`vendor/*/LICENSE`.
