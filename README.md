# termage

![Bindings: C++, Rust, Go](https://img.shields.io/badge/Bindings-C%2B%2B%20%7C%20Rust%20%7C%20Go-blue)
[![License: Apache-2.0](https://img.shields.io/badge/License-Apache--2.0-blue.svg)](LICENSE)

**termage** is a Unix-only C library for detecting terminal image protocols,
decoding common image formats, and rendering images in terminal applications. It
provides a C ABI with C++, Rust, and Go bindings.

Termage supports six renderers, automatic terminal detection, common still-image
formats and GIF/WebP animation, and reusable bindings for C++, Rust, and Go.
Choose Kitty graphics, iTerm2, or SIXEL for pixel output, or use Halfblock,
Dot-cell, and BlockFit when terminal graphics are unavailable.

## Gallery

Compare Kitty graphics, iTerm2, SIXEL, Halfblock, Dot-cell, and BlockFit on the
same six sample images.

![Six Termage renderer panels, each showing the same six sample images](docs/images/renderer-gallery.png)

To run the gallery, open an interactive terminal at the repository root:

```sh
./scripts/gallery.sh
```

The gallery uses the terminal's cell size when the terminal reports it. Run
`./scripts/gallery.sh --help` for layout options and renderer names.

## Get started

### Install

Install the latest C library and its C and C++ headers under `~/.local`:

```sh
curl -fsSL https://github.com/nathansandev/termage/releases/latest/download/install.sh | sh
```

To choose a release or install prefix, pass installer options:

```sh
curl -fsSL https://github.com/nathansandev/termage/releases/latest/download/install.sh \
  | sh -s -- --version 0.2.0 --prefix "$HOME/.local"
```

See the [installation guide](docs/build-install-package.md#install-and-link-termage)
for prerequisites and system-wide installation.

### C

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

To install Termage as a system library and link with `pkg-config`, see
[Install and link Termage](docs/build-install-package.md#install-and-link-termage).

### C++

The C++20 wrapper is header-only and links against the C library. Download
`termage-<version>-bundle.tar.gz` from [GitHub Releases](https://github.com/nathansandev/termage/releases),
then follow the [C++ quickstart](docs/bindings.md#c-quickstart) to build an
example that displays a PNG.

### Rust

Add Termage to your project's `Cargo.toml`:

```toml
[dependencies]
termage = { git = "https://github.com/nathansandev/termage.git" }
```

The crate builds the bundled C library and requires a C compiler. Follow the
[Rust quickstart](docs/bindings.md#rust) for a runnable example.

### Go

Run this from your Go module:

```sh
go get github.com/nathansandev/termage/bindings/go@latest
```

The module builds the bundled C library. Install a C compiler and enable cgo,
then follow the [Go quickstart](docs/bindings.md#go) for a runnable example.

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
