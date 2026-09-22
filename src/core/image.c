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

    if (width > UINT32_MAX / 4U)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if ((uint64_t)stride < (uint64_t)width * 4ULL)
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

char *Image_DuplicatePath(const char *path)
{
    size_t length;
    char *copy;

    if (path == NULL)
    {
        return NULL;
    }

    length = strlen(path);

    if (length == SIZE_MAX)
    {
        return NULL;
    }

    copy = malloc(length + 1U);

    if (copy == NULL)
    {
        return NULL;
    }

    memcpy(copy, path, length + 1U);
    return copy;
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
    image->kittyGraphicsId = 0U;
    image->sourceBytes = NULL;
    image->sourceSize = 0U;
    image->sourceFormat = ImageFormat_Unknown;
    image->sourcePath = NULL;
    image->sourceAbsolutePath = NULL;
    memset(&image->sourceFileStat, 0, sizeof image->sourceFileStat);
    image->sourceFileStatValid = false;
    image->kittyGraphicsBindings = NULL;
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

termage_status Image_AttachSourceCopy(Image *image, const uint8_t *bytes,
                                      size_t size, ImageFormat format)
{
    uint8_t *copy = NULL;

    if (image == NULL || (size > 0U && bytes == NULL) ||
        format == ImageFormat_Unknown)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (size > (size_t)TERMAGE_MAX_SOURCE_BYTES)
    {
        return TERMAGE_STATUS_DECODE;
    }

    if (size > 0U)
    {
        copy = malloc(size);

        if (copy == NULL)
        {
            return TERMAGE_STATUS_OUT_OF_MEMORY;
        }

        memcpy(copy, bytes, size);
    }

    Image_AttachSourceOwned(image, copy, size, format, NULL);
    return TERMAGE_STATUS_OK;
}

void Image_AttachSourceOwned(Image *image, uint8_t *bytes, size_t size,
                             ImageFormat format, char *pathOwned)
{
    if (size > (size_t)TERMAGE_MAX_SOURCE_BYTES)
    {
        free(bytes);
        free(pathOwned);
        return;
    }

    if (image == NULL)
    {
        free(bytes);
        free(pathOwned);
        return;
    }

    free(image->sourceBytes);
    free(image->sourcePath);
    free(image->sourceAbsolutePath);
    image->sourceBytes = bytes;
    image->sourceSize = size;
    image->sourceFormat = format;
    image->sourcePath = pathOwned;
    image->sourceAbsolutePath = NULL;
    memset(&image->sourceFileStat, 0, sizeof image->sourceFileStat);
    image->sourceFileStatValid = false;
}

void Image_AttachSourceFileMetadata(Image *image, char *absolutePathOwned,
                                    const struct stat *fileStat)
{
    if (image == NULL || absolutePathOwned == NULL || fileStat == NULL ||
        !S_ISREG(fileStat->st_mode))
    {
        free(absolutePathOwned);
        return;
    }

    free(image->sourceAbsolutePath);
    image->sourceAbsolutePath = absolutePathOwned;
    image->sourceFileStat = *fileStat;
    image->sourceFileStatValid = true;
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

    if (!Termage_SizeMul((size_t)stride, (size_t)height, &needed))
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }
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

    Context_KittyGraphics_DetachImage(image);
    free(image->pixels);
    image->pixels = NULL;
    free(image->sourceBytes);
    image->sourceBytes = NULL;
    image->sourceSize = 0U;
    free(image->sourcePath);
    image->sourcePath = NULL;
    free(image->sourceAbsolutePath);
    image->sourceAbsolutePath = NULL;
    image->sourceFileStatValid = false;
    free(image);
}
