#ifndef TERMAGE_QUANTIZE_H
#define TERMAGE_QUANTIZE_H

/* Internal median-cut quantizer (5-bit histogram, ≤256 palette). */

#include "core.h"

#ifdef __cplusplus
extern "C"
{
#endif

/* Quantize an RGBA8 image into at most 256 palette entries.
 * out->indices must point at a caller-owned buffer of width*height bytes.
 * On failure out is left unchanged (indices pointer not written through).
 * dither enables Floyd–Steinberg with serpentine scanning. */
termage_status Quantize_Rgba(const uint8_t *pixels, uint32_t width,
                             uint32_t height, uint32_t stride, bool dither,
                             QuantizeResult *out);

/* Reuses caller-owned histogram and diffusion storage across frames. The
 * palette limit is clamped to the supported range 1..256. */
void QuantizeWorkspace_Destroy(QuantizeWorkspace *workspace);
termage_status Quantize_RgbaWithWorkspace(const uint8_t *pixels,
                                          uint32_t width, uint32_t height,
                                          uint32_t stride, bool dither,
                                          int paletteLimit,
                                          QuantizeWorkspace *workspace,
                                          QuantizeResult *out);

#ifdef __cplusplus
}
#endif

#endif /* TERMAGE_QUANTIZE_H */
