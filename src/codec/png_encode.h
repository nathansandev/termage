#ifndef TERMAGE_PNG_ENCODE_H
#define TERMAGE_PNG_ENCODE_H

/* Internal RGBA8 → PNG encoder used by the iTerm2 and Kitty graphics
 * protocol backends.
 * Appends a complete PNG bitstream to out. DStyle-C naming. */

#include "core.h"

#ifdef __cplusplus
extern "C"
{
#endif

/* Encodes width*height RGBA8 pixels (row stride in bytes) as a PNG with
 * 8-bit depth, color type 6 (RGBA), non-interlaced. On failure returns
 * TERMAGE_STATUS_ENCODE (or INVALID_ARGUMENT for null/zero dims) and leaves
 * out unmodified beyond any prior content (append-only; partial append is
 * rolled back by restoring out->count). */
termage_status PngEncode_RgbaToPng(const uint8_t *rgba, uint32_t width,
                                    uint32_t height, uint32_t stride,
                                    Buffer *out);

termage_status PngEncode_RgbaToPngLevel(const uint8_t *rgba, uint32_t width,
                                        uint32_t height, uint32_t stride,
                                        int compressionLevel, Buffer *out);

#ifdef __cplusplus
}
#endif

#endif /* TERMAGE_PNG_ENCODE_H */
