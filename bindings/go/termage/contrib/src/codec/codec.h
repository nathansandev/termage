#ifndef TERMAGE_CODEC_H
#define TERMAGE_CODEC_H

/* Image codec contracts. Each codec lives in src/codec/, decodes untrusted
 * bytes into an owned RGBA8 Image, enforces TERMAGE limits, and returns
 * TERMAGE_STATUS_DECODE on malformed input. DStyle-C naming. */

#include "core.h"

#ifdef __cplusplus
extern "C"
{
#endif

typedef enum ImageFormat
{
    ImageFormat_Unknown = 0,
    ImageFormat_Png,
    ImageFormat_Jpeg,
    ImageFormat_Webp,
    ImageFormat_Gif,
    ImageFormat_Qoi
} ImageFormat;

/* Magic-byte sniffing. Never reads past `size` bytes. */
ImageFormat Codec_Sniff(const uint8_t *data, size_t size);

/* Each decoder transfers a freshly allocated RGBA8 buffer into *out on
 * success; on failure *out is untouched. context may be used for limits
 * (currently constant) and is never written to. */
termage_status Png_Decode(Context *context, const uint8_t *data, size_t size,
                          Image **out);
termage_status Qoi_Decode(Context *context, const uint8_t *data, size_t size,
                          Image **out);
termage_status Jpeg_Decode(Context *context, const uint8_t *data, size_t size,
                           Image **out);
termage_status Webp_Decode(Context *context, const uint8_t *data, size_t size,
                           Image **out);
termage_status Gif_Decode(Context *context, const uint8_t *data, size_t size,
                          Image **out);

/* Multi-frame GIF → Animation (full-canvas RGBA + per-frame delay_ms,
 * disposal 0–3 composited). loopCount follows NETSCAPE2.0 (0 = infinite). */
termage_status Gif_DecodeAnimation(Context *context, const uint8_t *data,
                                   size_t size, Animation **out);

/* Multi-frame WebP via libwebp demux WebPAnimDecoder. */
termage_status Webp_DecodeAnimation(Context *context, const uint8_t *data,
                                    size_t size, Animation **out);

/* Reads a whole file into a heap buffer (caller frees). Size capped at
 * TERMAGE_MAX_FILE_BYTES. */
#define TERMAGE_MAX_FILE_BYTES (512u * 1024u * 1024u)
termage_status File_Read(const char *path, uint8_t **outData,
                         size_t *outSize);

#ifdef __cplusplus
}
#endif

#endif /* TERMAGE_CODEC_H */
