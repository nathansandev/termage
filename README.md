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

## Example

Create a context with the default configuration, then release it:

```c
#include <stdio.h>
#include "termage.h"

int main(void)
{
    termage_context *context = NULL;
    if (termage_context_create(&context, NULL) != TERMAGE_STATUS_OK)
        return 1;

    puts("context created");
    termage_context_destroy(context);
    return 0;
}
```

Output:

```text
context created
```

## Documentation

- [Bindings and consumer integration](docs/bindings.md)
- [System integration and release packaging](docs/system-integration.md)
- [Public API and ABI stability](docs/api.md)
- [C library usage flow](docs/library-usage.md)
- [Embedding, event loops, and animation](docs/embedding.md)
- [Terminal support and protocol guides](docs/terminals.md), [SIXEL](docs/protocols/sixel.md), [iTerm2](docs/protocols/iterm2.md), [Kitty graphics](docs/protocols/kitty-graphics.md), and [tmux](docs/protocols/tmux.md)
- [Supported image formats](docs/formats.md)

Language-specific details are available in the [Go](bindings/go/README.md),
[Rust](bindings/rust/README.md), and [C++](bindings/cpp/README.md) binding guides.

## License

Apache-2.0. See `LICENSE`. Vendored codecs ship their own licenses under
`vendor/*/LICENSE`.
