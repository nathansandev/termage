#ifndef TERMAGE_WEBP_BACKEND_H
#define TERMAGE_WEBP_BACKEND_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

typedef struct WebpBackendDecoder WebpBackendDecoder;

typedef struct WebpBackendAnimInfo
{
    uint32_t canvasWidth;
    uint32_t canvasHeight;
    uint32_t frameCount;
    uint32_t loopCount;
} WebpBackendAnimInfo;

typedef struct WebpBackendFrameMeta
{
    uint32_t x;
    uint32_t y;
    uint32_t width;
    uint32_t height;
    uint8_t dispose; /* WebPMuxAnimDispose: 0 none, 1 background */
    uint8_t blend; /* WebPMuxAnimBlend: 0 blend, 1 no-blend */
    bool valid;
} WebpBackendFrameMeta;

/* Internal WebP backend seam. The decoder owns limits and animation storage;
 * the selected backend owns only libwebp API adaptation and decode buffers. */
int Webp_Backend_GetFeatures(const uint8_t *data, size_t size, int *width,
                             int *height);
uint8_t *Webp_Backend_DecodeRgba(const uint8_t *data, size_t size, int *width,
                                 int *height);
void Webp_Backend_Free(void *pixels);
const char *Webp_Backend_Name(void);

WebpBackendDecoder *Webp_Backend_AnimNew(const uint8_t *data, size_t size);
int Webp_Backend_AnimGetInfo(WebpBackendDecoder *decoder,
                             WebpBackendAnimInfo *info);
int Webp_Backend_AnimHasMoreFrames(WebpBackendDecoder *decoder);
int Webp_Backend_AnimGetNext(WebpBackendDecoder *decoder, uint8_t **pixels,
                             int *timestamp);
/* 1-based frame number. Fills *meta from the demux iterator when available. */
int Webp_Backend_AnimGetFrameMeta(WebpBackendDecoder *decoder,
                                  uint32_t frameNumber,
                                  WebpBackendFrameMeta *meta);
void Webp_Backend_AnimDelete(WebpBackendDecoder *decoder);

#ifdef __cplusplus
}
#endif

#endif /* TERMAGE_WEBP_BACKEND_H */
