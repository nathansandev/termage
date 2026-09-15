#include "jpeg_backend.h"

#if !defined(TERMAGE_CODEC_JPEG_SYSTEM)

#include "stb_image.h"

#include <limits.h>

int Jpeg_Backend_GetInfo(const uint8_t *data, size_t size, int *width,
                         int *height)
{
    int channels = 0;

    if (data == NULL || width == NULL || height == NULL || size == 0u ||
        size > (size_t)INT_MAX)
    {
        return 0;
    }

    return stbi_info_from_memory(data, (int)size, width, height, &channels);
}

uint8_t *Jpeg_Backend_LoadRgba(const uint8_t *data, size_t size, int *width,
                               int *height)
{
    int channels = 0;

    if (data == NULL || width == NULL || height == NULL || size == 0u ||
        size > (size_t)INT_MAX)
    {
        return NULL;
    }

    return stbi_load_from_memory(data, (int)size, width, height, &channels, 4);
}

void Jpeg_Backend_Free(void *pixels)
{
    stbi_image_free(pixels);
}

const char *Jpeg_Backend_Name(void)
{
    return "vendor";
}

#endif /* !TERMAGE_CODEC_JPEG_SYSTEM */
