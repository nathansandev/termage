# Image formats, loaders, and limits

Use `termage_image_load_file` for a path and `termage_image_load` for a byte
buffer. Both identify the format from the input. Use an explicit decoder when
your application already knows the expected format, or an animation loader to
play every frame of a GIF or animated WebP.

## Supported formats and loader selection

| Format | Still loader | Animation | Notes | | --- | --- | --- | --- | | PNG |
`termage_image_load_png` | — | In-tree parser/inflate path over vendored miniz;
supports the PNG color types used by the decoder, including interlace. | | JPEG
| `termage_image_load_jpeg` | — | Vendored stb_image JPEG (baseline +
progressive) by default, or system libjpeg/libjpeg-turbo. Output is RGBA8. | |
WebP | `termage_image_load_webp` | `termage_animation_load_webp` | Lossy,
lossless, alpha, and the first frame of an animated file; libwebp decoder +
demux, vendored by default or selected system libraries. | | GIF |
`termage_image_load_gif` | `termage_animation_load_gif` | GIF87a/GIF89a; still
loads return the first composited canvas. | | QOI | `termage_image_load` | — |
Decoded through the sniffing loader; there is no separate public QOI entry
point. | | Static SVG | `termage_image_load` / `termage_image_load_file` when
`TERMAGE_SVG=ON` | — | Optional runtime `librsvg` + cairo front end; see
[SVG](#svg). |

Malformed or over-limit input returns `TERMAGE_STATUS_DECODE`; it does not fall
through to another codec. `TERMAGE_STATUS_UNSUPPORTED` is reserved for a
recognized feature that is intentionally unavailable in the current build. It is
not the result for unknown image bytes.

## Image data and ownership

Still-image loaders produce tightly packed RGBA8. The caller owns the returned
image, which may outlive its context. Termage borrows input bytes during the
call and retains its own copy of encoded data for protocol backends. File
loaders also copy the source path.

## Decode and input limits

| Limit | Value | Applies to | | --- | ---: | --- | | Maximum width or height |
16384 px | Every decoded image/frame | | Maximum canvas pixels | 67108864 (64
MP) | Every decoded image/frame | | Maximum input buffer/file | 512 MiB | Still
and animation loaders | | Maximum animation frames | 4096 | GIF and animated
WebP | | Maximum PNG inflate + RGBA working set | 256 MiB | PNG decoder |

Over-limit values are rejected before the corresponding large output buffer is
allocated.

## How automatic format detection works

`termage_image_load` and `termage_image_load_file` use this ordered magic-byte
table. The order is stable and there is no extension-based dispatch:

| Order | Prefix | Result | | ---: | --- | --- | | 1 | `89 50 4E 47 0D 0A 1A 0A`
| PNG | | 2 | `FF D8 FF` | JPEG | | 3 | `RIFF` + little-endian RIFF size +
`WEBP` | WebP | | 4 | `qoif` | QOI | | 5 | `GIF8` (the decoder then requires
`GIF87a` or `GIF89a`) | GIF | | 6 | UTF-8 BOM/whitespace/XML prologue followed
by `<svg` within 1 KiB | Static SVG |

The WebP candidate is accepted only when the declared RIFF size is at least the
four-byte form type and does not extend beyond the supplied buffer. Trailing
bytes are tolerated for callers that frame a larger stream. A RIFF container
with another form type, an impossible size, an empty buffer, and unknown bytes
all produce `TERMAGE_STATUS_DECODE` from the public sniffing loader. The
internal `Codec_Sniff` result remains `ImageFormat_Unknown` so the dispatch
table can distinguish a miss from a recognized family.

Use an explicit loader when the caller has already selected a format. Explicit
loaders do not trust a filename extension and return `DECODE` for malformed or
wrong-format bytes. PNG and JPEG source bytes are eligible for iTerm2
original-byte passthrough. GIF and WebP inputs use the generated PNG fallback.
SVG is intentionally not eligible: iTerm2 receives a generated PNG so terminals
do not need to interpret XML. Kitty's file-medium optimization is limited to
retained PNG files; all other cases use direct bytes or the normal RGBA
fallback.

## JPEG decoding and orientation

- The default `TERMAGE_JPEG=vendor` build uses the pinned pure-C stb_image JPEG
  implementation documented in `vendor/jpeg/SELECTION.md`.
- `TERMAGE_JPEG=system` selects libjpeg/libjpeg-turbo through the same internal
  RGBA backend seam. It is a CMake-only choice; the public ABI and limits do not
  change.
- Baseline and progressive JPEG are supported. Grayscale and YCbCr are expanded
  to RGBA8. CMYK/YCCK is converted to RGB with the decoder's simple
  channel-times-black policy; there is no ICC color management. Applications
  needing color-managed CMYK should convert before calling termage.
- EXIF orientation 1–8 is applied by default after decode (APP1 / TIFF IFD0 tag
  `0x0112`, little- or big-endian). Set `TERMAGE_EXIF=off` to retain the stored
  pixel orientation; `TERMAGE_EXIF=on` (or any value other than a
  case-insensitive `off`) keeps the default. Missing, foreign, truncated, or
  invalid EXIF metadata is a no-op and never rejects an otherwise decodable
  JPEG. The orientation copy is subject to the same dimension and pixel limits
  as every other loader.

## WebP decoding and animation

- The default `TERMAGE_WEBP=vendor` build embeds the decode-only libwebp v1.4.0
  subset and demux listed in `vendor/webp/SOURCELIST.md`; the build uses scalar
  C fallbacks and no SIMD or decoder threads.
- `TERMAGE_WEBP=system` links both `libwebp` and `libwebpdemux` through
  pkg-config. `WebPGetFeatures`/the equivalent system feature parser runs before
  the RGBA allocation, enforcing the same dimension and pixel limits.
- `termage_image_load_webp` returns the first frame for an animated container.
  Use `termage_animation_load_webp` when frame timing and all composited frames
  are needed; the animation behavior is specified in Plan 070's API chapter.
- RIFF truncation, invalid chunks, and decode errors return `DECODE`.

## SVG

Static SVG is an optional runtime front end. Configure it with
`-DTERMAGE_SVG=ON`; `-DTERMAGE_SVG=OFF` is the default and still recognizes SVG
candidates but returns `TERMAGE_STATUS_UNSUPPORTED` without attempting a runtime
load. The enabled build uses `dlopen`/`dlsym` from `src/codec/svg.c` to find
system `librsvg`, cairo, and gobject at first SVG decode. There are no link-time
librsvg/cairo dependencies and no vendored rasterizer.

The decoder asks librsvg for intrinsic pixel dimensions, falls back to the root
`viewBox` when a document has no explicit width/height, checks the common
16384-axis / 64 MP limits before creating a cairo surface, and converts cairo
ARGB32 premultiplied pixels to owned straight RGBA8. Malformed SVG returns
`TERMAGE_STATUS_DECODE`; an absent runtime or disabled feature returns
`TERMAGE_STATUS_UNSUPPORTED`; no partial image is returned on failure.

Only static SVG is supported. SMIL/CSS animation, external-resource fetching,
and SVG animation playback are out of scope; use animated WebP or GIF, and avoid
untrusted external references in deployment environments that do not restrict
the system librsvg runtime.
