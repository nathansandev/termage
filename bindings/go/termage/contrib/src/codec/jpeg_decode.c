#include "codec.h"

#include <limits.h>
#include <stdlib.h>

/* stb_image implementation lives in vendor/jpeg/stb_image_impl.c
 * (compiled with vendor warning rules); this TU only uses its API. */
#include "stb_image.h"

termage_status Jpeg_Decode(Context *context, const uint8_t *data, size_t size,
                           Image **out)
{
    int width;
    int height;
    int channels;
    uint8_t *pixels;
    Image *image;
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

    /* stb_image's memory API takes an int length. Do not narrow an untrusted
     * size outside the API's representable range. */
    if (size > (size_t)INT_MAX)
    {
        return TERMAGE_STATUS_DECODE;
    }

    width = 0;
    height = 0;
    channels = 0;

    /* Parse only the header first so oversized images are rejected before
     * stb_image allocates or decodes anything (limits-before-allocation,
     * matching the other decoders). stbi_info_from_memory fills width,
     * height and channels without decoding scan data. */
    if (stbi_info_from_memory(data, (int)size, &width, &height, &channels) == 0)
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

    pixels = stbi_load_from_memory(data, (int)size, &width, &height,
                                   &channels, 4);

    if (pixels == NULL)
    {
        return TERMAGE_STATUS_DECODE;
    }

    if (width <= 0 || height <= 0)
    {
        stbi_image_free(pixels);
        return TERMAGE_STATUS_DECODE;
    }

    pixelCount = (uint64_t)(unsigned int)width * (uint64_t)(unsigned int)height;

    if (pixelCount > (uint64_t)TERMAGE_MAX_IMAGE_PIXELS)
    {
        stbi_image_free(pixels);
        return TERMAGE_STATUS_DECODE;
    }

    image = NULL;

    /* EXIF orientation is intentionally not applied yet; it is future work. */
    status = Image_CreateOwned(&image, pixels, (uint32_t)width,
                               (uint32_t)height, (uint32_t)width * 4u, false);

    if (status != TERMAGE_STATUS_OK)
    {
        stbi_image_free(pixels);
        return status;
    }

    *out = image;

    return TERMAGE_STATUS_OK;
}
