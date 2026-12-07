# Vendored libwebp decoder

This directory contains the decode-only source subset from **libwebp v1.4.0**.

`SOURCELIST.md` is the source-of-truth inventory for the pinned release,
compiled translation units, retained headers, and update policy.

- Pinned version: `v1.4.0`
- Source URL:
  <https://github.com/webmproject/libwebp/archive/refs/tags/v1.4.0.tar.gz>
- License: `LICENSE` (BSD-3-Clause, copied from the release's `COPYING` file)
- Required include directory: `vendor/webp` (the wrapper includes
  `src/webp/decode.h`, and libwebp's internal headers use the same prefix)

The source layout is preserved because libwebp uses includes such as
`src/dec/vp8_dec.h`. The `src/enc/` directory contains only the two headers
needed by the shared lossless DSP header; no encoder source is compiled.

Build the vendored files with `HAVE_CONFIG_H` defined so the generated
`src/webp/config.h` disables every SIMD and thread feature. Do not define
`WEBP_USE_SSE2`, `WEBP_USE_SSE41`, `WEBP_USE_AVX2`, `WEBP_USE_NEON`,
`WEBP_USE_MSA`, or any other SIMD feature macro.

## C files compiled by termage

The coordinator must compile exactly these files:

### `src/dec/`

- `src/dec/alpha_dec.c`
- `src/dec/buffer_dec.c`
- `src/dec/frame_dec.c`
- `src/dec/idec_dec.c`
- `src/dec/io_dec.c`
- `src/dec/quant_dec.c`
- `src/dec/tree_dec.c`
- `src/dec/vp8_dec.c`
- `src/dec/vp8l_dec.c`
- `src/dec/webp_dec.c`

### `src/dsp/`

- `src/dsp/alpha_processing.c`
- `src/dsp/cpu.c`
- `src/dsp/dec.c`
- `src/dsp/dec_clip_tables.c`
- `src/dsp/filters.c`
- `src/dsp/lossless.c`
- `src/dsp/rescaler.c`
- `src/dsp/upsampling.c`
- `src/dsp/yuv.c`

### `src/utils/`

- `src/utils/bit_reader_utils.c`
- `src/utils/color_cache_utils.c`
- `src/utils/filters_utils.c`
- `src/utils/huffman_utils.c`
- `src/utils/palette.c`
- `src/utils/quant_levels_dec_utils.c`
- `src/utils/random_utils.c`
- `src/utils/rescaler_utils.c`
- `src/utils/thread_utils.c`
- `src/utils/utils.c`

### `src/demux/`

- `src/demux/anim_decode.c`
- `src/demux/demux.c`

The optimized DSP source files, encoder DSP files, encoder sources, and mux
sources are intentionally omitted. `src/webp/*.h`, all decoder/DSP/utility
headers, and `src/enc/{backward_references_enc.h,histogram_enc.h}` are retained
as source-compatible header dependencies; they are not compiled separately.
