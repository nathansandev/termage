# API reference

Public C ABI from `include/termage.h`. Naming: DStyle-C-ABI
(`termage_` + snake_case). Status codes on fallible calls; destroy pairs
are NULL-safe.

## Stability (ABI freeze)

Within a minor version (`0.1.x`):

- **Additive only.** New functions, new trailing struct fields (with
  zero-init defaults), and new enum values at the end are allowed.
- **Forbidden without a version/SOVERSION bump:** removing symbols, changing
  signatures, reordering/removing struct fields, renumbering enums,
  changing ownership contracts documented here.

**Shared-object policy:** CMake sets `SOVERSION` to `PROJECT_VERSION_MINOR`
(`TERMAGE_VERSION_MINOR`). For `0.1.0` the SONAME is `libtermage.so.1`.
Additive changes inside `0.1.x` do not bump SOVERSION. This matches Plan 000
(“SOVERSION = minor until the freeze”); a later release may switch to a
major-based scheme only by updating CMake, this section, and
`docs/packaging.md` together.

Baseline symbol list: `scripts/abi-baseline.txt` (every public `termage_*`
function in `include/termage.h`, including animation additions). Enforce with
`scripts/abi-check.sh` (header presence always; shared exports on Linux CI).

**Soft-freeze checkpoint (Plans 040 / 050, 2026-09-11):** after iTerm2 and
Kitty graphics transport completion the still-image + detect + draw surface is
soft-frozen under the rules above. Review notes, ownership locks (including
Kitty per-id cleanup and two-context isolation), and follow-ups are recorded in
the repository's internal ABI stability record.

### Canonical ownership model

Every public handle is caller-owned. A context owns its emit/probe state and
the Kitty graphics IDs it has successfully registered, but it does **not** own
image or animation handles. Images may be destroyed independently, before or
after their context; a live context is required only for drawing. Animations
are also caller-owned, but remain bound to their context for playback and must
be destroyed before that context. Context teardown removes only its own Kitty
IDs, one ID at a time, and never sends Kitty's global delete-all command.

All byte and path arguments are borrowed for the call. Image loaders retain a
private copy of encoded bytes, and file loaders also retain a private path
copy; neither retained allocation changes the public ABI or transfers
ownership of the caller's input.

## Version macros

| Macro | Value | Notes |
| --- | --- | --- |
| `TERMAGE_VERSION_MAJOR` / `_MINOR` / `_PATCH` | `0` / `1` / `0` | Compile-time |
| `TERMAGE_VERSION_STRING` | `"0.1.0"` | Compile-time string |
| `TERMAGE_DEFAULT_PROBE_TIMEOUT_MS` | `200` | |
| `TERMAGE_MAX_IMAGE_DIMENSION` | `16384` | Per axis |
| `TERMAGE_MAX_IMAGE_PIXELS` | `67108864` | 64 MP |
| `TERMAGE_MAX_PNG_UNCOMPRESSED_BYTES` | `268435456` | 256 MiB PNG inflate + RGBA working set; equals `TERMAGE_MAX_IMAGE_PIXELS * 4` (Plan 020) |
| `TERMAGE_DEFAULT_BG_RGBA` | `0xFF000000` | Opaque black |
| `TERMAGE_KITTY_GRAPHICS_MAX_CHUNK_RAW` | `3072` | Kitty graphics protocol APC chunking |

---

## `termage_status`

```c
typedef enum termage_status {
    TERMAGE_STATUS_OK = 0,
    TERMAGE_STATUS_INVALID_ARGUMENT = 1,
    TERMAGE_STATUS_OUT_OF_MEMORY = 2,
    TERMAGE_STATUS_IO = 3,
    TERMAGE_STATUS_TIMEOUT = 4,
    TERMAGE_STATUS_UNSUPPORTED = 5,
    TERMAGE_STATUS_DECODE = 6,
    TERMAGE_STATUS_ENCODE = 7,
    TERMAGE_STATUS_PROTOCOL = 8
} termage_status;
```

Discriminants are stable. Unknown values stringify as a fallback in
`termage_status_string`.

---

## `termage_protocol`

```c
typedef enum termage_protocol {
    TERMAGE_PROTOCOL_NONE = 0,
    TERMAGE_PROTOCOL_HALFBLOCK = 1,
    TERMAGE_PROTOCOL_SIXEL = 2,
    TERMAGE_PROTOCOL_ITERM2 = 3,
    TERMAGE_PROTOCOL_KITTY_GRAPHICS = 4
} termage_protocol;
```

Auto-detect rank: Kitty graphics protocol > iTerm2 > SIXEL > halfblock.

---

## `termage_write_fn`

```c
typedef int (*termage_write_fn)(void *user_data, const void *data, size_t size);
```

| Param | Nullability | Ownership |
| --- | --- | --- |
| `user_data` | nullable | borrow (caller) |
| `data` | non-null when `size > 0` | borrow (library); valid only for the call |
| `size` | — | byte count |

**Returns:** `0` on success, nonzero on error (becomes `TERMAGE_STATUS_IO`). The
callback is all-or-nothing from termage's perspective; it must not report
success after consuming only part of the buffer.

---

## `termage_config`

```c
typedef struct termage_config {
    int write_fd;
    termage_write_fn write_fn;
    void *write_user_data;
    int probe_timeout_ms;
    int protocol_override;
    int color_depth_hint;
    uint32_t background_rgba;
    int sixel_dither;
} termage_config;
```

| Field | Default (zeroed / NULL config) | Notes |
| --- | --- | --- |
| `write_fd` | `-1` effective when `write_fn` set; else caller should set | Ignored if `write_fn` non-NULL |
| `write_fn` | NULL | Preferred sink |
| `write_user_data` | NULL | Passed to `write_fn` |
| `probe_timeout_ms` | `TERMAGE_DEFAULT_PROBE_TIMEOUT_MS` if 0 | |
| `protocol_override` | 0 = auto | `termage_protocol` value |
| `color_depth_hint` | 0 = auto | 24 / 256 / 16 |
| `background_rgba` | opaque black | Alpha composite target |
| `sixel_dither` | 0 off | 1 on |

Layout is frozen for 0.1.x; new fields may only append in a later minor
with zero-meaning defaults.

---

## `termage_cell_metrics`

```c
typedef struct termage_cell_metrics {
    uint32_t cell_width_px;
    uint32_t cell_height_px;
    uint32_t grid_cols;
    uint32_t grid_rows;
} termage_cell_metrics;
```

Filled by detection / probe. All zero if unknown.

---

## `termage_placement`

```c
typedef struct termage_placement {
    uint32_t cols;
    uint32_t rows;
    int preserve_aspect;
    int32_t halign;
    int32_t valign;
    int32_t z_index;
    uint32_t offset_x_px;
    uint32_t offset_y_px;
} termage_placement;
```

| Field | Default when NULL placement | Notes |
| --- | --- | --- |
| `cols` / `rows` | natural size | 0 = natural |
| `preserve_aspect` | nonzero | 0 = stretch |
| `halign` / `valign` | center / middle | -1 / 0 / 1 |
| `z_index` | 0 | Kitty graphics protocol only |
| `offset_*_px` | 0 | Kitty graphics protocol precise placement |

---

## Opaque handles

```c
typedef struct termage_context termage_context;
typedef struct termage_image termage_image;
typedef struct termage_animation termage_animation;
```

---

## `termage_version`

```c
const char *termage_version(void);
```

**Returns:** static NUL-terminated version string (e.g. `"0.1.0"`). Never
NULL. Thread-safe.

---

## `termage_status_string`

```c
const char *termage_status_string(termage_status status);
```

**Returns:** static string for known statuses. Never NULL. Thread-safe.

---

## `termage_context_create`

```c
termage_status termage_context_create(termage_context **context,
                                      const termage_config *config);
```

| Param | Nullability | Ownership |
| --- | --- | --- |
| `context` | non-null | out: caller owns on OK |
| `config` | nullable | borrow; NULL = defaults |

**Status:** `OK`, `INVALID_ARGUMENT`, `OUT_OF_MEMORY`.  
On failure `*context` is left NULL.  
**Threading:** resulting context is not thread-safe.

---

## `termage_context_destroy`

```c
void termage_context_destroy(termage_context *context);
```

NULL-safe. Does not destroy caller-owned images or animations. If the resolved
backend is Kitty graphics, it deletes only the live IDs registered by this
context, using per-ID delete commands; other contexts' IDs are untouched.

---

## `termage_context_get_protocol`

```c
termage_status termage_context_get_protocol(const termage_context *context,
                                            termage_protocol *protocol);
```

| Param | Nullability | Ownership |
| --- | --- | --- |
| `context` | non-null | borrow |
| `protocol` | non-null | out write |

**Status:** `OK`, `INVALID_ARGUMENT`. Returns `TERMAGE_PROTOCOL_NONE` if
not yet detected.

---

## `termage_context_get_cell_metrics`

```c
termage_status termage_context_get_cell_metrics(const termage_context *context,
                                                termage_cell_metrics *metrics);
```

| Param | Nullability | Ownership |
| --- | --- | --- |
| `context` | non-null | borrow |
| `metrics` | non-null | out write |

**Status:** `OK`, `INVALID_ARGUMENT`.

---

## `termage_detect`

```c
termage_status termage_detect(termage_context *context, int tty_fd);
```

Probes `tty_fd` directly (saves/restores termios). Caches protocol and
metrics on the context.

| Param | Nullability | Ownership |
| --- | --- | --- |
| `context` | non-null | borrow / mutate |
| `tty_fd` | open fd | borrow |

**Status:** `OK`, `INVALID_ARGUMENT`, `IO`, `TIMEOUT`, `UNSUPPORTED`.

---

## `termage_probe_begin`

```c
termage_status termage_probe_begin(termage_context *context);
```

Emits probe queries through the configured write sink for host-driven
event loops.

**Status:** `OK`, `INVALID_ARGUMENT`, `IO`, …

---

## `termage_probe_feed`

```c
termage_status termage_probe_feed(termage_context *context,
                                  const void *data, size_t size);
```

| Param | Nullability | Ownership |
| --- | --- | --- |
| `data` | nullable if `size==0` | borrow; copied as needed into parser |

**Status:** `OK`, `INVALID_ARGUMENT`, …

---

## `termage_probe_end`

```c
termage_status termage_probe_end(termage_context *context,
                                 termage_protocol *protocol);
```

Resolves and caches. `protocol` may be NULL if the caller only wants the
side effect on the context.

**Status:** `OK`, `INVALID_ARGUMENT`, `TIMEOUT`, `UNSUPPORTED`, …

---

## `termage_probe_read_passthrough`

```c
termage_status termage_probe_read_passthrough(termage_context *context,
                                              void *data, size_t capacity,
                                              size_t *size);
```

Copies and consumes, in FIFO order, bytes fed during probing that were not
recognized as capability replies. This includes ordinary input, malformed
terminal replies, and an incomplete escape/string flushed by
`termage_probe_end`. `data` may be NULL only when `capacity == 0`; `size` is
required. A zero-capacity call does not consume bytes.

**Status:** `OK`, `INVALID_ARGUMENT`, `OUT_OF_MEMORY` (only reported by the
feed/end operation that could not retain a byte).

---

## `termage_image_load`

```c
termage_status termage_image_load(termage_context *context,
                                  const void *data, size_t size,
                                  termage_image **image);
```

Sniffing loader (magic bytes). Formats: PNG, JPEG, WebP, GIF, QOI, and static
SVG when the optional `TERMAGE_SVG=ON` runtime front end is enabled. SVG
candidates are recognized from a BOM/whitespace/XML prologue followed by
`<svg` within 1 KiB.

| Param | Nullability | Ownership |
| --- | --- | --- |
| `data` | non-null if size>0 | borrow (copied) |
| `image` | non-null | out: caller owns on OK |

**Status:** `OK`, `INVALID_ARGUMENT`, `OUT_OF_MEMORY`, `DECODE`,
`UNSUPPORTED`. An empty, unknown, or invalidly framed input returns
`DECODE`; `UNSUPPORTED` is reserved for a recognized optional feature that is
not available. On failure `*image` unchanged.

---

## `termage_image_load_file`

```c
termage_status termage_image_load_file(termage_context *context,
                                       const char *path,
                                       termage_image **image);
```

Reads up to `TERMAGE_MAX_FILE_BYTES`, then sniffs.

The decoded image owns a copy of the encoded file bytes and a copy of `path`.
The path is used only as a best-effort local Kitty transport optimization and
is validated again when drawing; deleting or changing the file never invalidates
the image because direct byte fallback remains available.

**Status:** includes `IO` on read failure.

With `TERMAGE_SVG=ON`, file-loaded SVG follows the same retained-source and
caller-owned image contract. A disabled build or missing librsvg/cairo/gobject
runtime reports `UNSUPPORTED`; malformed SVG reports `DECODE`.

---

## `termage_image_load_png`

```c
termage_status termage_image_load_png(termage_context *context,
                                      const void *data, size_t size,
                                      termage_image **image);
```

Explicit PNG. Format mismatch → `DECODE`.

**Limits (Plan 020):** dims ≤ `TERMAGE_MAX_IMAGE_DIMENSION`, pixels ≤
`TERMAGE_MAX_IMAGE_PIXELS`, and inflate/RGBA working set ≤
`TERMAGE_MAX_PNG_UNCOMPRESSED_BYTES`. All three are checked **before** the
decoder allocates IDAT, inflate, or RGBA buffers; oversize input returns
`DECODE` without a large allocation.

---

## `termage_image_load_png_file`

```c
termage_status termage_image_load_png_file(termage_context *context,
                                           const char *path,
                                           termage_image **image);
```

Same limits as `termage_image_load_png` after the file read
(`TERMAGE_MAX_FILE_BYTES`).

The image retains the file's encoded PNG bytes and a private copy of `path`.

---

## `termage_image_load_jpeg`

```c
termage_status termage_image_load_jpeg(termage_context *context,
                                       const void *data, size_t size,
                                       termage_image **image);
```

Explicit JPEG loader. The selected CMake backend is either the pinned vendor
decoder or system libjpeg/libjpeg-turbo; the ABI and dimension/pixel limits are
identical. Baseline and progressive JPEG are supported. EXIF orientation 1–8
is applied by default; `TERMAGE_EXIF=off` disables that post-decode transform.
Malformed EXIF is ignored. CMYK/YCCK is converted to unprofiled RGBA8 with a
simple decoder-defined conversion.

**Status:** `OK`, `INVALID_ARGUMENT`, `OUT_OF_MEMORY`, `DECODE`.

---

## `termage_image_load_webp`

```c
termage_status termage_image_load_webp(termage_context *context,
                                       const void *data, size_t size,
                                       termage_image **image);
```

Still WebP (first frame / static). Animated WebP → animation API. The selected
backend is the vendored decode/demux subset or system `libwebp` plus
`libwebpdemux`; feature parsing and common limits happen before the RGBA
allocation.

**Status:** `OK`, `INVALID_ARGUMENT`, `OUT_OF_MEMORY`, `DECODE`.

---

## `termage_image_load_gif`

```c
termage_status termage_image_load_gif(termage_context *context,
                                      const void *data, size_t size,
                                      termage_image **image);
```

Still composite of GIF (first / composed frame as image). Full animation
via `termage_animation_load_gif`.

---

## `termage_image_create_rgba`

```c
termage_status termage_image_create_rgba(termage_context *context,
                                         const uint8_t *rgba,
                                         uint32_t width, uint32_t height,
                                         uint32_t stride,
                                         termage_image **image);
```

| Param | Notes |
| --- | --- |
| `rgba` | borrow; copied into owned buffer |
| `stride` | bytes per row; must be ≥ `width * 4` |

Enforces dimension and pixel limits.

---

## `termage_image_get_size`

```c
termage_status termage_image_get_size(const termage_image *image,
                                      uint32_t *width, uint32_t *height);
```

`width` / `height` nullable individually only if both non-null required —
both must be non-null.

---

## `termage_image_destroy`

```c
void termage_image_destroy(termage_image *image);
```

NULL-safe. The image is caller-owned and may be destroyed before or after its
context. Destroying an image does not emit terminal I/O; any Kitty ID already
registered by a context remains in that context's cleanup set until teardown.

---

## `termage_draw`

```c
termage_status termage_draw(termage_context *context,
                            const termage_image *image,
                            const termage_placement *placement);
```

| Param | Nullability |
| --- | --- |
| `placement` | nullable → defaults |

Requires a resolved protocol (detect or override).  
**Status:** `OK`, `INVALID_ARGUMENT`, `UNSUPPORTED`, `IO`, `ENCODE`,
`PROTOCOL`, `OUT_OF_MEMORY`.

**Half-block (Plan 020):** when the resolved protocol is
`TERMAGE_PROTOCOL_HALFBLOCK`, draw scales/composites to cell metrics and
emits Unicode upper-half-block (`U+2580`) cells with SGR fg/bg pairs.
`termage_config.color_depth_hint` selects truecolor (`24`, default),
xterm-256 (`256`), or VGA 16 (`16`). Output is relative to the current
cursor (no absolute CUP on the first row); each cell row ends with
`SGR 0` + newline so BCE terminals do not bleed the background. Callers
should `termage_flush` after draw. Exact streams are pinned by
`tests/unit/test_halfblock.c` and `tests/golden/halfblock/`.

**iTerm2 / OSC 1337:** an image loaded from PNG, GIF, JPEG, or WebP bytes is
sent with those original encoded bytes, base64-encoded exactly once. This
preserves terminal-side formats such as GIF animation and avoids a local
decode/re-encode round trip. Images created with `termage_image_create_rgba`,
QOI images, SVG images, and any other image without a supported retained source
fall back to the existing scaled, composited PNG encoder. Original-byte
passthrough also means post-decode transforms (for example JPEG EXIF
orientation) are not applied to that iTerm2 payload.

**Kitty graphics:** retained PNGs use `t=f` only on Kitty or Ghostty hosts when
the retained path is a readable regular local file and no SSH environment is
present. Konsole and unknown terminals always use inline `t=d,f=100`. The path
is base64-encoded as required by Kitty. Over SSH, after a path validation
failure, or when no path is retained, termage falls back to direct `t=d,f=100`
PNG bytes (and preserves the existing raw/PNG selection for pixel-created and
non-PNG images). All transmit commands are built before they are appended to
the context emit buffer.

---

## `termage_clear_screen`

```c
termage_status termage_clear_screen(termage_context *context);
```

Backend-appropriate clear (Kitty graphics protocol delete, SIXEL/private modes, halfblock
ANSI clear as applicable).

---

## `termage_clear_region`

```c
termage_status termage_clear_region(termage_context *context,
                                    uint32_t col, uint32_t row,
                                    uint32_t cols, uint32_t rows);
```

Cell-grid region clear where the protocol supports it.

---

## `termage_flush`

```c
termage_status termage_flush(termage_context *context);
```

Pushes buffered emit bytes to `write_fn` / `write_fd`. File-descriptor writes
are retried across short writes and `EINTR`. If a later write fails, the
already-accepted prefix is removed from the pending buffer so retrying flush
does not duplicate it.
**Status:** `OK`, `INVALID_ARGUMENT`, `IO`.

---

## Animation

### Ownership

Create/load → caller owns `termage_animation *`. It is bound to a context for
playback and must be destroyed before that context; context teardown never
destroys the animation handle. NULL-safe destroy. Frames copied on feed/load.

### Playback model

- **Kitty graphics protocol:** `play` transmits frames and starts terminal-driven animation;
  `tick` is a no-op while terminal-driven; `stop` halts; destroy deletes
  the image id.
- **SIXEL / half-block / iTerm2:** host-driven. `play` draws frame 0 and
  returns `next_due_ms`. Host calls `tick` when the clock reaches that
  time. Late ticks skip frames (never queue unbounded).

`loop_count` 0 = infinite. `delay_ms` 0 on feed is stored as 100 ms.

### `termage_animation_create`

```c
termage_status termage_animation_create(termage_context *context,
                                        termage_animation **animation);
```

Empty animation; feed frames manually.

### `termage_animation_destroy`

```c
void termage_animation_destroy(termage_animation *animation);
```

### `termage_animation_feed_frame`

```c
termage_status termage_animation_feed_frame(termage_animation *animation,
                                            const uint8_t *rgba,
                                            uint32_t width, uint32_t height,
                                            uint32_t stride,
                                            uint32_t delay_ms);
```

Copies RGBA. All frames must share dimensions after the first.

### `termage_animation_set_loop`

```c
termage_status termage_animation_set_loop(termage_animation *animation,
                                          uint32_t loop_count);
```

### `termage_animation_load_gif`

```c
termage_status termage_animation_load_gif(termage_context *context,
                                          const void *data, size_t size,
                                          termage_animation **animation);
```

### `termage_animation_load_webp`

```c
termage_status termage_animation_load_webp(termage_context *context,
                                           const void *data, size_t size,
                                           termage_animation **animation);
```

Animated WebP via libwebp demux.

### `termage_animation_get_frame_count`

```c
termage_status termage_animation_get_frame_count(
    const termage_animation *animation, uint32_t *count);
```

### `termage_animation_get_size`

```c
termage_status termage_animation_get_size(const termage_animation *animation,
                                          uint32_t *width, uint32_t *height);
```

### `termage_animation_get_frame_delay`

```c
termage_status termage_animation_get_frame_delay(
    const termage_animation *animation, uint32_t index, uint32_t *delay_ms);
```

### `termage_animation_get_frame_pixels`

```c
termage_status termage_animation_get_frame_pixels(
    const termage_animation *animation, uint32_t index, const uint8_t **rgba,
    uint32_t *stride);
```

`rgba` is a borrow valid until the animation is mutated or destroyed.

### `termage_animation_play`

```c
termage_status termage_animation_play(termage_animation *animation,
                                      const termage_placement *placement,
                                      uint64_t now_ms, uint64_t *next_due_ms);
```

`now_ms` / `next_due_ms` share a caller clock domain (monotonic ms
recommended). `next_due_ms` nullable on Kitty graphics protocol terminal-driven paths.

### `termage_animation_tick`

```c
termage_status termage_animation_tick(termage_animation *animation,
                                      uint64_t now_ms, uint64_t *next_due_ms);
```

### `termage_animation_stop`

```c
termage_status termage_animation_stop(termage_animation *animation);
```

---

## Threading summary

- No global mutable state.
- One context per thread, or external synchronization.
- Returned version/status strings are static and immutable.

---

## Plan 020 API review checkpoint

First real consumer: `samples/c/showpng.c` (path is `samples/`, not
`examples/`). Surface exercised end-to-end:

| Call | Notes |
| --- | --- |
| `termage_context_create` + `termage_config` | `write_fd`, optional `protocol_override`, `color_depth_hint` |
| `termage_detect` / env `TERMAGE_PROTOCOL` | NONE or non-tty → sample forces halfblock |
| `termage_image_load_png_file` | PNG limits above; ownership: caller destroys image |
| `termage_draw` + `termage_placement` | cols/rows/aspect; halfblock path documented above |
| `termage_flush` | required to push the emit buffer |

No ABI renames or ownership changes landed in this checkpoint. New public
constant only: `TERMAGE_MAX_PNG_UNCOMPRESSED_BYTES` (mirrored in C++ as
`termage::k_maxPngUncompressedBytes` and in Rust sys bindings).

The C++, Rust (raw and safe), and Go bindings cover the complete current
function surface, including passthrough reads, the explicit GIF loader, and
all animation create/load/query/playback calls. The parity programs under
`tests/golden/crosslang/` exercise that surface and compare deterministic
FNV-1a output. Rust write callbacks catch panics, Go cgo callbacks recover
panics, and C++ wrapper calls are `noexcept`; failures remain status/results
instead of unwinding through the C ABI.

The compile-time resource constants are mirrored as C++ `k_*` constants, Rust
safe-crate constants (with the raw constants preserved), and Go exported
constants. The Go binding uses its Unix-only vendored C snapshot; it does not
silently substitute a system codec build.

**Plans 040 / 050:** iTerm2 + Kitty graphics backends exercised the full
placement and transport surface without further ABI breaks. Soft-freeze within
`0.1.x` additive-only rules is recorded in the repository's internal ABI
stability record; animation remains additive-only (Plan 070 symbols already
in-tree).
