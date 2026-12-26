# termage

![Language: C23](https://img.shields.io/badge/Language-C23-blue)
![Bindings: C++, Rust, Go, Python, JavaScript, TypeScript](https://img.shields.io/badge/Bindings-C%2B%2B%20%7C%20Rust%20%7C%20Go%20%7C%20Python%20%7C%20JavaScript%20%7C%20TypeScript-blue)
[![License: Apache-2.0](https://img.shields.io/badge/License-Apache--2.0-blue.svg)](LICENSE)

**termage** is a Unix-only C library for detecting terminal image protocols,
decoding common image formats, and rendering images in terminal applications. It
provides a C ABI with C++, Rust, Go, Python, JavaScript, and TypeScript
bindings. Linux is covered by CI.

Termage supports six renderers, automatic terminal detection, common still-image
formats and GIF/WebP animation, and reusable bindings for C++, Rust, Go, Python,
JavaScript, and TypeScript.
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

#### C and C++

Install the release library and headers with the curl installer.

```sh
curl -fsSL https://raw.githubusercontent.com/davidson-nathan/termage/main/scripts/install.sh | sh
```

If pkg-config cannot find Termage, add its default install directory to the
search path in your shell.

```sh
export PKG_CONFIG_PATH="$HOME/.local/lib/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"
```

#### Rust

```sh
cargo add termage --git https://github.com/davidson-nathan/termage.git --tag v0.3.1
```

#### Go

```sh
go get github.com/davidson-nathan/termage/bindings/go
```

#### Python

```sh
python -m pip install "git+https://github.com/davidson-nathan/termage.git@v0.3.1#subdirectory=bindings/python"
```

#### JavaScript and TypeScript

```sh
npm install @nathansan/termage
```

See the [installation guide](docs/installation.md) for prerequisites, C/C++
vendoring, version selection, and linking instructions.

### C quickstart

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

For installed-library linking, see the [installation guide](docs/installation.md).

### More language examples

See the [C++, Rust, Go, Python, JavaScript and TypeScript quickstarts](docs/bindings.md)
for runnable examples and language-specific guidance.

## Documentation

### Display images

- [Draw a still image](docs/embedding.md#draw-a-still-image)
- [Terminal graphics protocols and text-cell renderers](docs/renderers.md)
- [Compare renderers with the image gallery](docs/gallery.md)
- [Terminal compatibility and protocol detection](docs/terminals.md)

### Integrate Termage

- [C, C++, Rust, Go, Python, JavaScript, and TypeScript integration](docs/bindings.md)
- [Embed Termage in a terminal application](docs/embedding.md)
- [Play video and animations](docs/playback.md)
- [C API reference](docs/api.md)
- [Image formats, loaders, and limits](docs/image-formats.md)
- [Installation guide](docs/installation.md)
- [Build, install, and package Termage](docs/build-install-package.md)

Static SVG decoding is optional. Enable it in the source CMake build with
`-DTERMAGE_SVG=ON` and install the SVG runtime libraries listed in the
[image format guide](docs/image-formats.md#svg).

### Protocol details

- [Kitty graphics](docs/protocols/kitty-graphics.md),
  [iTerm2](docs/protocols/iterm2.md), [SIXEL](docs/protocols/sixel.md), and
  [tmux passthrough](docs/protocols/tmux.md)

Language-specific details are available in the [Go](bindings/go/README.md),
[Rust](bindings/rust/README.md), [C++](bindings/cpp/README.md),
[Python](bindings/python/README.md), and
[Node.js and TypeScript](bindings/nodejs/README.md) binding guides.
