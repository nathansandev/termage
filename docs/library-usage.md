# C library usage flow

The C viewer in `samples/c/showpng.c` demonstrates how an application can
combine protocol detection, image loading, drawing, and output flushing. The
sample accepts PNG, JPEG, WebP, GIF, and QOI files, detects a terminal protocol
when possible, and falls back to half-block rendering when detection resolves
to `NONE`, or when no `TERMAGE_PROTOCOL` selector is set and detection fails or
stdout is not a tty. A supplied `TERMAGE_PROTOCOL` selection is respected
unless it resolves to `NONE`.

```mermaid
flowchart TD
    A[Parse format, path, and placement arguments] --> B[Create context with stdout sink]
    B --> C[Detect protocol]
    C --> D{Resolved protocol usable?}
    D -- no --> E[Recreate context with half-block override]
    D -- yes --> F[Load image]
    E --> F
    F --> G[Set columns, rows, and aspect preservation]
    G --> H[Draw into context emit buffer]
    H --> I[Flush buffered bytes to stdout]
    I --> J[Destroy image]
    J --> K[Exit, leaving successful Kitty image visible]
```

The `auto` format path uses `termage_image_load_file`; `--format` selects an
explicit loader. For QOI, the sample checks the `qoif` signature before using
the sniffing loader because there is no separate public QOI loader. The input
file is read with a 512 MiB ceiling. The image and context are separate caller-
owned handles. Drawing appends output to the context, so the sample calls
`termage_flush` before destroying the image. On its success path it deliberately
does not destroy the context: Kitty context teardown deletes that context's
registered image IDs, while this viewer leaves the displayed image in place
after the process exits.

The sample sends diagnostics to stderr and image protocol bytes to stdout. Its
argument list, defaults, format selection, and error paths are implemented in
[`samples/c/showpng.c`](../samples/c/showpng.c); the corresponding ownership,
draw, and flush contracts are in the [API reference](api.md).

## Configured checks

The CI workflow defines checks for the sample's documented consumer surface.
These are configured checks, not a report of execution results:

| Workflow check | Configured coverage |
| --- | --- |
| `readme-sample` | Compiles the C sample, checks its help and wrong-format rejection behavior, and checks the shared ABI |
| `build` | Builds and runs the configured unit test suite on Linux and macOS |
| `conformance` | Builds the fake-terminal harness and runs its labeled pseudo-terminal profiles |
| `release-bundle` | Checks generated bundle freshness and builds release consumers |

See [CI configuration](../.github/workflows/ci.yml) for the commands and
conditions attached to these checks.
