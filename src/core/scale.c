#include "geometry.h"

#include <stdlib.h>

static void Scale_SampleNearest(const Image *src, uint32_t dstW, uint32_t dstH,
                                uint8_t *dst)
{
    uint32_t y;
    uint32_t dstStride = dstW * 4U;

    for (y = 0U; y < dstH; ++y)
    {
        uint32_t srcY = (uint32_t)(((uint64_t)y * (uint64_t)src->height) /
                                   (uint64_t)dstH);
        const uint8_t *srcRow = src->pixels + (size_t)srcY * (size_t)src->stride;
        uint8_t *dstRow = dst + (size_t)y * (size_t)dstStride;
        uint32_t x;

        if (srcY >= src->height)
        {
            srcY = src->height - 1U;
            srcRow = src->pixels + (size_t)srcY * (size_t)src->stride;
        }

        for (x = 0U; x < dstW; ++x)
        {
            uint32_t srcX = (uint32_t)(((uint64_t)x * (uint64_t)src->width) /
                                       (uint64_t)dstW);
            const uint8_t *sp;
            uint8_t *dp = dstRow + (size_t)x * 4U;

            if (srcX >= src->width)
            {
                srcX = src->width - 1U;
            }

            sp = srcRow + (size_t)srcX * 4U;
            dp[0] = sp[0];
            dp[1] = sp[1];
            dp[2] = sp[2];
            dp[3] = sp[3];
        }
    }
}

static void Scale_SampleBox(const Image *src, uint32_t dstW, uint32_t dstH,
                            uint8_t *dst)
{
    uint32_t y;
    uint32_t dstStride = dstW * 4U;

    for (y = 0U; y < dstH; ++y)
    {
        uint32_t y0 =
            (uint32_t)(((uint64_t)y * (uint64_t)src->height) / (uint64_t)dstH);
        uint32_t y1 = (uint32_t)(((uint64_t)(y + 1U) * (uint64_t)src->height) /
                                 (uint64_t)dstH);
        uint8_t *dstRow = dst + (size_t)y * (size_t)dstStride;
        uint32_t x;

        if (y1 <= y0)
        {
            y1 = y0 + 1U;
        }

        if (y1 > src->height)
        {
            y1 = src->height;
        }

        for (x = 0U; x < dstW; ++x)
        {
            uint32_t x0 =
                (uint32_t)(((uint64_t)x * (uint64_t)src->width) / (uint64_t)dstW);
            uint32_t x1 =
                (uint32_t)(((uint64_t)(x + 1U) * (uint64_t)src->width) /
                           (uint64_t)dstW);
            uint64_t sumR = 0;
            uint64_t sumG = 0;
            uint64_t sumB = 0;
            uint64_t sumA = 0;
            uint64_t count = 0;
            uint32_t sy;
            uint8_t *dp = dstRow + (size_t)x * 4U;

            if (x1 <= x0)
            {
                x1 = x0 + 1U;
            }

            if (x1 > src->width)
            {
                x1 = src->width;
            }

            for (sy = y0; sy < y1; ++sy)
            {
                const uint8_t *srcRow =
                    src->pixels + (size_t)sy * (size_t)src->stride;
                uint32_t sx;

                for (sx = x0; sx < x1; ++sx)
                {
                    const uint8_t *sp = srcRow + (size_t)sx * 4U;

                    sumR += sp[0];
                    sumG += sp[1];
                    sumB += sp[2];
                    sumA += sp[3];
                    count += 1ULL;
                }
            }

            if (count == 0ULL)
            {
                dp[0] = 0;
                dp[1] = 0;
                dp[2] = 0;
                dp[3] = 0;
            }
            else
            {
                /* Round-nearest integer average per channel. */
                dp[0] = (uint8_t)((sumR + count / 2ULL) / count);
                dp[1] = (uint8_t)((sumG + count / 2ULL) / count);
                dp[2] = (uint8_t)((sumB + count / 2ULL) / count);
                dp[3] = (uint8_t)((sumA + count / 2ULL) / count);
            }
        }
    }
}

termage_status Scale_BoxTo(const Image *src, uint32_t width, uint32_t height,
                           Image **out)
{
    termage_status status;
    uint8_t *pixels;
    uint32_t stride;
    size_t bytes;
    Image *image;
    bool upscale;

    if (out == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (src == NULL || src->pixels == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (width == 0U || height == 0U)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (width > TERMAGE_MAX_IMAGE_DIMENSION ||
        height > TERMAGE_MAX_IMAGE_DIMENSION)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    status = Image_CheckLimits(width, height, width * 4U);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    stride = width * 4U;
    bytes = (size_t)stride * (size_t)height;
    pixels = malloc(bytes);

    if (pixels == NULL)
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    upscale = (width >= src->width && height >= src->height);

    if (upscale)
    {
        Scale_SampleNearest(src, width, height, pixels);
    }
    else
    {
        Scale_SampleBox(src, width, height, pixels);
    }

    image = NULL;
    status = Image_CreateOwned(&image, pixels, width, height, stride, false);

    if (status != TERMAGE_STATUS_OK)
    {
        free(pixels);
        return status;
    }

    *out = image;

    return TERMAGE_STATUS_OK;
}

void Composite_OverBg(Image *image, uint32_t bgRgba)
{
    uint8_t bgR;
    uint8_t bgG;
    uint8_t bgB;
    uint32_t y;

    if (image == NULL || image->pixels == NULL)
    {
        return;
    }

    if (image->isOpaque)
    {
        return;
    }

    /* Background is treated as opaque; channel layout is 0xAARRGGBB. */
    bgR = (uint8_t)((bgRgba >> 16) & 0xFFu);
    bgG = (uint8_t)((bgRgba >> 8) & 0xFFu);
    bgB = (uint8_t)(bgRgba & 0xFFu);

    for (y = 0U; y < image->height; ++y)
    {
        uint8_t *row = image->pixels + (size_t)y * (size_t)image->stride;
        uint32_t x;

        for (x = 0U; x < image->width; ++x)
        {
            uint8_t *px = row + (size_t)x * 4U;
            uint32_t a = px[3];
            uint32_t inv = 255U - a;

            if (a == 255U)
            {
                continue;
            }

            if (a == 0U)
            {
                px[0] = bgR;
                px[1] = bgG;
                px[2] = bgB;
                px[3] = 255;
                continue;
            }

            /* out = (src * a + bg * (255 - a) + 127) / 255 */
            px[0] = (uint8_t)(((uint32_t)px[0] * a + (uint32_t)bgR * inv + 127U) /
                              255U);
            px[1] = (uint8_t)(((uint32_t)px[1] * a + (uint32_t)bgG * inv + 127U) /
                              255U);
            px[2] = (uint8_t)(((uint32_t)px[2] * a + (uint32_t)bgB * inv + 127U) /
                              255U);
            px[3] = 255;
        }
    }

    image->isOpaque = true;
}
