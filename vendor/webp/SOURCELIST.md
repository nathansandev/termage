# Vendored libwebp source list

## Provenance

The decoder is pinned to the **libwebp v1.4.0** release archive:

<https://github.com/webmproject/libwebp/archive/refs/tags/v1.4.0.tar.gz>

The upstream source layout is preserved under `vendor/webp/`. `LICENSE` is a
verbatim copy of the release `COPYING` notice. `src/webp/config.h` is the
termage build configuration overlay: it disables SIMD and threading for the
portable scalar amalgamation/build and is not a second decoder implementation.
No upstream C source is patched.

## C translation units compiled by the vendored backend

This is the complete decode-only + demux list (31 C translation units). CMake
and the amalgamation generator must stay in lockstep with it. The list is
intentionally limited to the decoder and animation demux; it does not provide
a public encoder or mux implementation.

### Decoder (`src/dec/`)

```text
src/dec/alpha_dec.c
src/dec/buffer_dec.c
src/dec/frame_dec.c
src/dec/idec_dec.c
src/dec/io_dec.c
src/dec/quant_dec.c
src/dec/tree_dec.c
src/dec/vp8_dec.c
src/dec/vp8l_dec.c
src/dec/webp_dec.c
```

### Scalar DSP (`src/dsp/`)

```text
src/dsp/alpha_processing.c
src/dsp/cpu.c
src/dsp/dec.c
src/dsp/dec_clip_tables.c
src/dsp/filters.c
src/dsp/lossless.c
src/dsp/rescaler.c
src/dsp/upsampling.c
src/dsp/yuv.c
```

### Utilities (`src/utils/`)

```text
src/utils/bit_reader_utils.c
src/utils/color_cache_utils.c
src/utils/filters_utils.c
src/utils/huffman_utils.c
src/utils/palette.c
src/utils/quant_levels_dec_utils.c
src/utils/random_utils.c
src/utils/rescaler_utils.c
src/utils/thread_utils.c
src/utils/utils.c
```

### Animation demux (`src/demux/`)

```text
src/demux/anim_decode.c
src/demux/demux.c
```

The two demux files are required by Plan 070's animated-WebP path. The
vendored backend uses `MODE_RGBA` and sets `use_threads=0` so static and
animated decoding share the same deterministic scalar path. The system build
uses the same `webp_backend.h` seam and links `libwebp` plus `libwebpdemux`, so
selecting system libraries does not remove animation support.

## Retained but not compiled

Headers needed by the listed translation units are retained, including
`src/webp/{types.h,mux_types.h,decode.h,demux.h,format_constants.h,config.h}`
and the decoder/DSP/utility headers. The public encoder/mux declaration
headers are retained as upstream header dependencies, but no encoder or mux C
source is compiled. The two encoder headers needed by shared lossless headers
are also retained:

```text
src/enc/backward_references_enc.h
src/enc/histogram_enc.h
```

All encoder C files, encoder DSP C files, mux C files, and unrelated tools are
omitted. This keeps the default artifact decode-only without claiming that the
public libwebp encoder/mux ABI is present.

## Update rule

Security fixes are pulled from an upstream release/tag as a termage patch
release. Update the pin, this exact list, `README.md`, `LICENSE` when needed,
the WebP fixtures, and the parity/fuzz review in one change. If upstream ever
requires a source patch, record the complete patch and reason here before
merging; the current v1.4.0 tree has none.
