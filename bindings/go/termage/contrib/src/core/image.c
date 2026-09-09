#include "core.h"

#include <stdlib.h>

termage_status Image_CheckLimits(uint32_t width, uint32_t height,
                                 uint32_t stride)
{
    uint64_t totalPixels;
    uint64_t needed;

    if (width == 0 || height == 0)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (width > TERMAGE_MAX_IMAGE_DIMENSION ||
        height > TERMAGE_MAX_IMAGE_DIMENSION)
    {
        return TERMAGE_STATUS_DECODE;
    }

    totalPixels = (uint64_t)width * (uint64_t)height;

    if (totalPixels > TERMAGE_MAX_IMAGE_PIXELS)
    {
        return TERMAGE_STATUS_DECODE;
    }

    if (stride < width * 4U)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    needed = (uint64_t)stride * (uint64_t)height;

    if (needed > SIZE_MAX)
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    return TERMAGE_STATUS_OK;
}

static bool Image_IsOpaque(const uint8_t *pixels, uint32_t width,
                           uint32_t height, uint32_t stride)
{
    const uint8_t *row;
    uint32_t y;

    row = pixels;

    for (y = 0; y < height; ++y)
    {
        const uint8_t *pixel = row;

        for (uint32_t x = 0; x < width; ++x)
        {
            if (pixel[3] != 255)
            {
                return false;
            }

            pixel += 4;
        }

        row += stride;
    }

    return true;
}

termage_status Image_CreateOwned(Image **out, uint8_t *pixels,
                                 uint32_t width, uint32_t height,
                                 uint32_t stride, bool isOpaque)
{
    Image *image;
    termage_status status;

    if (out == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    status = Image_CheckLimits(width, height, stride);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    image = malloc(sizeof *image);

    if (image == NULL)
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    image->pixels = pixels;
    image->width = width;
    image->height = height;
    image->stride = stride;
    image->kittyGraphicsId = 0;
    image->frameCount = 1U;
    image->delayMs = 0U;

    if (isOpaque)
    {
        image->isOpaque = true;
    }
    else
    {
        image->isOpaque = Image_IsOpaque(pixels, width, height, stride);
    }

    *out = image;

    return TERMAGE_STATUS_OK;
}

termage_status Image_CreateRgba(Image **out, const uint8_t *pixels,
                                uint32_t width, uint32_t height,
                                uint32_t stride)
{
    termage_status status;
    uint8_t *copy;
    size_t needed;
    Image *image;

    if (out == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (pixels == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    status = Image_CheckLimits(width, height, stride);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    needed = (size_t)stride * (size_t)height;
    copy = malloc(needed);

    if (copy == NULL)
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    memcpy(copy, pixels, needed);
    image = NULL;
    status = Image_CreateOwned(&image, copy, width, height, stride, false);

    if (status != TERMAGE_STATUS_OK)
    {
        free(copy);
        return status;
    }

    *out = image;

    return TERMAGE_STATUS_OK;
}

void Image_Destroy(Image *image)
{
    if (image == NULL)
    {
        return;
    }

    free(image->pixels);
    image->pixels = NULL;
    free(image);
}
