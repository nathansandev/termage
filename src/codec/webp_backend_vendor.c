#include "webp_backend.h"

#if !defined(TERMAGE_CODEC_WEBP_SYSTEM)

#include "src/webp/decode.h"
#include "src/webp/demux.h"

#include <stdlib.h>

struct WebpBackendDecoder
{
    WebPAnimDecoder *decoder;
};

int Webp_Backend_GetFeatures(const uint8_t *data, size_t size, int *width,
                             int *height)
{
    WebPBitstreamFeatures features;

    if (data == NULL || width == NULL || height == NULL || size == 0u ||
        WebPGetFeatures(data, size, &features) != VP8_STATUS_OK)
    {
        return 0;
    }

    *width = features.width;
    *height = features.height;
    return 1;
}

uint8_t *Webp_Backend_DecodeRgba(const uint8_t *data, size_t size, int *width,
                                 int *height)
{
    if (data == NULL || width == NULL || height == NULL)
    {
        return NULL;
    }

    return WebPDecodeRGBA(data, size, width, height);
}

void Webp_Backend_Free(void *pixels)
{
    WebPFree(pixels);
}

const char *Webp_Backend_Name(void)
{
    return "vendor";
}

WebpBackendDecoder *Webp_Backend_AnimNew(const uint8_t *data, size_t size)
{
    WebPAnimDecoderOptions options;
    WebPData webpData;
    WebpBackendDecoder *backend;

    if (data == NULL || size == 0u || !WebPAnimDecoderOptionsInit(&options))
    {
        return NULL;
    }

    options.color_mode = MODE_RGBA;
    options.use_threads = 0;
    webpData.bytes = data;
    webpData.size = size;

    backend = (WebpBackendDecoder *)malloc(sizeof *backend);
    if (backend == NULL)
    {
        return NULL;
    }

    backend->decoder = WebPAnimDecoderNew(&webpData, &options);
    if (backend->decoder == NULL)
    {
        free(backend);
        return NULL;
    }

    return backend;
}

int Webp_Backend_AnimGetInfo(WebpBackendDecoder *decoder,
                             WebpBackendAnimInfo *info)
{
    WebPAnimInfo backendInfo;

    if (decoder == NULL || decoder->decoder == NULL || info == NULL ||
        !WebPAnimDecoderGetInfo(decoder->decoder, &backendInfo))
    {
        return 0;
    }

    info->canvasWidth = backendInfo.canvas_width;
    info->canvasHeight = backendInfo.canvas_height;
    info->frameCount = backendInfo.frame_count;
    info->loopCount = backendInfo.loop_count;
    return 1;
}

int Webp_Backend_AnimHasMoreFrames(WebpBackendDecoder *decoder)
{
    return decoder != NULL && decoder->decoder != NULL &&
           WebPAnimDecoderHasMoreFrames(decoder->decoder) != 0;
}

int Webp_Backend_AnimGetNext(WebpBackendDecoder *decoder, uint8_t **pixels,
                             int *timestamp)
{
    if (decoder == NULL || decoder->decoder == NULL || pixels == NULL ||
        timestamp == NULL)
    {
        return 0;
    }

    return WebPAnimDecoderGetNext(decoder->decoder, pixels, timestamp);
}

void Webp_Backend_AnimDelete(WebpBackendDecoder *decoder)
{
    if (decoder == NULL)
    {
        return;
    }

    WebPAnimDecoderDelete(decoder->decoder);
    free(decoder);
}

#endif /* !TERMAGE_CODEC_WEBP_SYSTEM */
