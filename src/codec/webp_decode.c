#include "codec.h"

#include "src/webp/decode.h"
#include "src/webp/demux.h"

#include <stdlib.h>

termage_status Webp_Decode(Context *context, const uint8_t *data, size_t size,
                           Image **out)
{
    WebPBitstreamFeatures features;
    uint8_t *buffer;
    Image *image;
    int width;
    int height;
    uint64_t pixelCount;
    termage_status status;

    (void)context;

    if (out == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (size == 0u)
    {
        return TERMAGE_STATUS_DECODE;
    }

    if (data == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (WebPGetFeatures(data, size, &features) != VP8_STATUS_OK)
    {
        return TERMAGE_STATUS_DECODE;
    }

    if (features.width <= 0 || features.height <= 0 ||
        features.width > TERMAGE_MAX_IMAGE_DIMENSION ||
        features.height > TERMAGE_MAX_IMAGE_DIMENSION)
    {
        return TERMAGE_STATUS_DECODE;
    }

    pixelCount = (uint64_t)features.width * (uint64_t)features.height;

    if (pixelCount > TERMAGE_MAX_IMAGE_PIXELS)
    {
        return TERMAGE_STATUS_DECODE;
    }

    /* WebPDecodeRGBA decodes the first frame of an animated WebP. Full
     * animation support is Webp_DecodeAnimation via the demux API. */
    width = 0;
    height = 0;
    buffer = WebPDecodeRGBA(data, size, &width, &height);

    if (buffer == NULL || width <= 0 || height <= 0 ||
        width > TERMAGE_MAX_IMAGE_DIMENSION ||
        height > TERMAGE_MAX_IMAGE_DIMENSION ||
        (uint64_t)width * (uint64_t)height > TERMAGE_MAX_IMAGE_PIXELS)
    {
        WebPFree(buffer);
        return TERMAGE_STATUS_DECODE;
    }

    image = NULL;
    status = Image_CreateOwned(&image, buffer, (uint32_t)width,
                               (uint32_t)height, (uint32_t)width * 4u, false);

    if (status != TERMAGE_STATUS_OK)
    {
        WebPFree(buffer);
        return status;
    }

    *out = image;

    return TERMAGE_STATUS_OK;
}

termage_status Webp_DecodeAnimation(Context *context, const uint8_t *data,
                                    size_t size, Animation **out)
{
    WebPAnimDecoderOptions options;
    WebPData webpData;
    WebPAnimDecoder *decoder = NULL;
    WebPAnimInfo info;
    Animation *animation = NULL;
    termage_status status;
    int prevTimestamp = 0;
    uint32_t produced = 0u;

    if (out == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (size == 0u)
    {
        return TERMAGE_STATUS_DECODE;
    }

    if (data == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (size > TERMAGE_MAX_FILE_BYTES)
    {
        return TERMAGE_STATUS_DECODE;
    }

    if (!WebPAnimDecoderOptionsInit(&options))
    {
        return TERMAGE_STATUS_DECODE;
    }

    options.color_mode = MODE_RGBA;
    options.use_threads = 0;

    webpData.bytes = data;
    webpData.size = size;
    decoder = WebPAnimDecoderNew(&webpData, &options);

    if (decoder == NULL)
    {
        return TERMAGE_STATUS_DECODE;
    }

    if (!WebPAnimDecoderGetInfo(decoder, &info))
    {
        WebPAnimDecoderDelete(decoder);
        return TERMAGE_STATUS_DECODE;
    }

    if (info.canvas_width == 0u || info.canvas_height == 0u ||
        info.canvas_width > (uint32_t)TERMAGE_MAX_IMAGE_DIMENSION ||
        info.canvas_height > (uint32_t)TERMAGE_MAX_IMAGE_DIMENSION ||
        (uint64_t)info.canvas_width * (uint64_t)info.canvas_height >
            TERMAGE_MAX_IMAGE_PIXELS ||
        info.frame_count == 0u || info.frame_count > 4096u)
    {
        WebPAnimDecoderDelete(decoder);
        return TERMAGE_STATUS_DECODE;
    }

    status = Animation_Create(context, &animation);

    if (status != TERMAGE_STATUS_OK)
    {
        WebPAnimDecoderDelete(decoder);
        return status;
    }

    /* WebP loop_count: 0 = infinite (matches our Animation loopCount). */
    (void)Animation_SetLoop(animation, info.loop_count);

    while (WebPAnimDecoderHasMoreFrames(decoder) != 0)
    {
        uint8_t *buf = NULL;
        int timestamp = 0;
        uint32_t delayMs;

        if (!WebPAnimDecoderGetNext(decoder, &buf, &timestamp) || buf == NULL)
        {
            Animation_Destroy(animation);
            WebPAnimDecoderDelete(decoder);
            return TERMAGE_STATUS_DECODE;
        }

        if (timestamp < prevTimestamp)
        {
            Animation_Destroy(animation);
            WebPAnimDecoderDelete(decoder);
            return TERMAGE_STATUS_DECODE;
        }

        delayMs = (uint32_t)(timestamp - prevTimestamp);
        prevTimestamp = timestamp;

        if (produced >= 4096u)
        {
            Animation_Destroy(animation);
            WebPAnimDecoderDelete(decoder);
            return TERMAGE_STATUS_DECODE;
        }

        /* buf is owned by the decoder until the next GetNext/Delete. */
        status = Animation_FeedFrame(animation, buf, info.canvas_width,
                                     info.canvas_height,
                                     info.canvas_width * 4u, delayMs);

        if (status != TERMAGE_STATUS_OK)
        {
            Animation_Destroy(animation);
            WebPAnimDecoderDelete(decoder);
            return status;
        }

        produced += 1u;
    }

    WebPAnimDecoderDelete(decoder);

    if (produced == 0u)
    {
        Animation_Destroy(animation);
        return TERMAGE_STATUS_DECODE;
    }

    *out = animation;
    return TERMAGE_STATUS_OK;
}
