#include "codec.h"

#include "exif.h"
#include "jpeg_backend.h"

#include <stdlib.h>

termage_status Jpeg_Decode(Context *context, const uint8_t *data, size_t size,
                           Image **out)
{
    int width;
    int height;
    uint8_t *pixels;
    uint8_t *orientedPixels;
    uint32_t orientedWidth;
    uint32_t orientedHeight;
    int orientation;
    Image *image;
    uint64_t pixelCount;
    termage_status status;

    (void)context;

    if (out == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (size == 0u || size > (size_t)TERMAGE_MAX_FILE_BYTES)
    {
        return TERMAGE_STATUS_DECODE;
    }

    if (data == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    width = 0;
    height = 0;

    /* Parse only the header first so oversized images are rejected before the
     * selected backend allocates or decodes scan data. */
    if (Jpeg_Backend_GetInfo(data, size, &width, &height) == 0)
    {
        return TERMAGE_STATUS_DECODE;
    }

    if (width <= 0 || height <= 0 ||
        width > TERMAGE_MAX_IMAGE_DIMENSION ||
        height > TERMAGE_MAX_IMAGE_DIMENSION)
    {
        return TERMAGE_STATUS_DECODE;
    }

    pixelCount = (uint64_t)(unsigned int)width * (uint64_t)(unsigned int)height;

    if (pixelCount > (uint64_t)TERMAGE_MAX_IMAGE_PIXELS)
    {
        return TERMAGE_STATUS_DECODE;
    }

    orientation = Exif_IsEnabled() ? Exif_ReadJpegOrientation(data, size) : 1;
    pixels = Jpeg_Backend_LoadRgba(data, size, &width, &height);

    if (pixels == NULL)
    {
        return TERMAGE_STATUS_DECODE;
    }

    if (width <= 0 || height <= 0)
    {
        Jpeg_Backend_Free(pixels);
        return TERMAGE_STATUS_DECODE;
    }

    pixelCount = (uint64_t)(unsigned int)width * (uint64_t)(unsigned int)height;

    if (pixelCount > (uint64_t)TERMAGE_MAX_IMAGE_PIXELS)
    {
        Jpeg_Backend_Free(pixels);
        return TERMAGE_STATUS_DECODE;
    }

    orientedPixels = NULL;
    orientedWidth = (uint32_t)width;
    orientedHeight = (uint32_t)height;

    status = Exif_TransformRgba(pixels, (uint32_t)width, (uint32_t)height,
                                orientation, &orientedPixels, &orientedWidth,
                                &orientedHeight);

    if (status != TERMAGE_STATUS_OK)
    {
        Jpeg_Backend_Free(pixels);
        return status;
    }

    if (orientedPixels != NULL)
    {
        Jpeg_Backend_Free(pixels);
        pixels = orientedPixels;
        width = (int)orientedWidth;
        height = (int)orientedHeight;
    }

    image = NULL;

    status = Image_CreateOwned(&image, pixels, (uint32_t)width,
                               (uint32_t)height, (uint32_t)width * 4u, false);

    if (status != TERMAGE_STATUS_OK)
    {
        if (orientedPixels != NULL)
        {
            free(pixels);
        }
        else
        {
            Jpeg_Backend_Free(pixels);
        }

        return status;
    }

    *out = image;

    return TERMAGE_STATUS_OK;
}
