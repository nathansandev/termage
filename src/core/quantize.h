#ifndef TERMAGE_QUANTIZE_H
#define TERMAGE_QUANTIZE_H

/* Internal median-cut quantizer (5-bit histogram, ≤256 palette). */

#include "core.h"

#ifdef __cplusplus
extern "C"
{
#endif

typedef struct QuantizeResult
{
    uint8_t palette[256][3]; /* RGB */
    int paletteCount;
    uint8_t *indices; /* caller-owned width*height buffer; filled on success */
} QuantizeResult;

/* Quantize an RGBA8 image into at most 256 palette entries.
 * out->indices must point at a caller-owned buffer of width*height bytes.
 * On failure out is left unchanged (indices pointer not written through).
 * dither enables Floyd–Steinberg with serpentine scanning. */
termage_status Quantize_Rgba(const uint8_t *pixels, uint32_t width,
                             uint32_t height, uint32_t stride, bool dither,
                             QuantizeResult *out);

#ifdef __cplusplus
}
#endif

#endif /* TERMAGE_QUANTIZE_H */
