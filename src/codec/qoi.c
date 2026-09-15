#include "codec.h"

#include <stdlib.h>

typedef struct QoiPixel
{
    uint8_t red;
    uint8_t green;
    uint8_t blue;
    uint8_t alpha;
} QoiPixel;

static uint32_t Qoi_ReadU32(const uint8_t *data)
{
    return ((uint32_t)data[0] << 24U) |
           ((uint32_t)data[1] << 16U) |
           ((uint32_t)data[2] << 8U) |
           (uint32_t)data[3];
}

static uint32_t Qoi_Hash(QoiPixel pixel)
{
    return ((uint32_t)pixel.red * 3U +
            (uint32_t)pixel.green * 5U +
            (uint32_t)pixel.blue * 7U +
            (uint32_t)pixel.alpha * 11U) & 63U;
}

static uint8_t Qoi_AddDelta(uint8_t value, int delta)
{
    return (uint8_t)((int)value + delta);
}

static void Qoi_StorePixel(uint8_t *output, size_t offset, QoiPixel pixel)
{
    output[offset] = pixel.red;
    output[offset + 1u] = pixel.green;
    output[offset + 2u] = pixel.blue;
    output[offset + 3u] = pixel.alpha;
}

static void Qoi_UpdateIndex(QoiPixel index[64], QoiPixel pixel)
{
    index[Qoi_Hash(pixel)] = pixel;
}

termage_status Qoi_Decode(Context *context, const uint8_t *data, size_t size,
                           Image **out)
{
    static const uint8_t k_magic[] = {'q', 'o', 'i', 'f'};
    static const uint8_t k_endMarker[] = {0, 0, 0, 0, 0, 0, 0, 1};
    QoiPixel index[64] = {{0, 0, 0, 0}};
    QoiPixel pixel = {0, 0, 0, 255};
    uint8_t *pixels;
    Image *image;
    uint32_t width;
    uint32_t height;
    uint64_t pixelCount64;
    size_t pixelCount;
    size_t position;
    size_t pixelIndex;
    size_t outputSize;
    uint8_t channels;
    uint8_t colorspace;

    (void)context;

    if (out == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (data == NULL || size > (size_t)TERMAGE_MAX_FILE_BYTES || size < 14u ||
        memcmp(data, k_magic, sizeof k_magic) != 0)
    {
        return TERMAGE_STATUS_DECODE;
    }

    width = Qoi_ReadU32(data + 4u);
    height = Qoi_ReadU32(data + 8u);
    channels = data[12];
    colorspace = data[13];

    if (width == 0 || height == 0 ||
        width > TERMAGE_MAX_IMAGE_DIMENSION ||
        height > TERMAGE_MAX_IMAGE_DIMENSION ||
        (channels != 3u && channels != 4u) || colorspace > 1u)
    {
        return TERMAGE_STATUS_DECODE;
    }

    pixelCount64 = (uint64_t)width * (uint64_t)height;

    if (pixelCount64 > TERMAGE_MAX_IMAGE_PIXELS || pixelCount64 > SIZE_MAX)
    {
        return TERMAGE_STATUS_DECODE;
    }

    pixelCount = (size_t)pixelCount64;

    if (pixelCount > SIZE_MAX / 4u)
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    outputSize = pixelCount * 4u;
    pixels = malloc(outputSize);

    if (pixels == NULL)
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    position = 14u;
    pixelIndex = 0;

    while (pixelIndex < pixelCount)
    {
        uint8_t op;

        if (position >= size)
        {
            free(pixels);
            return TERMAGE_STATUS_DECODE;
        }

        op = data[position++];

        if (op == 0xFEu)
        {
            if (size - position < 3u)
            {
                free(pixels);
                return TERMAGE_STATUS_DECODE;
            }

            pixel.red = data[position++];
            pixel.green = data[position++];
            pixel.blue = data[position++];
            Qoi_UpdateIndex(index, pixel);
            Qoi_StorePixel(pixels, pixelIndex * 4u, pixel);
            ++pixelIndex;
        }
        else if (op == 0xFFu)
        {
            if (size - position < 4u)
            {
                free(pixels);
                return TERMAGE_STATUS_DECODE;
            }

            pixel.red = data[position++];
            pixel.green = data[position++];
            pixel.blue = data[position++];
            pixel.alpha = data[position++];
            Qoi_UpdateIndex(index, pixel);
            Qoi_StorePixel(pixels, pixelIndex * 4u, pixel);
            ++pixelIndex;
        }
        else if ((op & 0xC0u) == 0x00u)
        {
            pixel = index[op & 0x3Fu];
            Qoi_StorePixel(pixels, pixelIndex * 4u, pixel);
            ++pixelIndex;
        }
        else if ((op & 0xC0u) == 0x40u)
        {
            pixel.red = Qoi_AddDelta(pixel.red, (int)((op >> 4U) & 0x03u) - 2);
            pixel.green = Qoi_AddDelta(pixel.green, (int)((op >> 2U) & 0x03u) - 2);
            pixel.blue = Qoi_AddDelta(pixel.blue, (int)(op & 0x03u) - 2);
            Qoi_UpdateIndex(index, pixel);
            Qoi_StorePixel(pixels, pixelIndex * 4u, pixel);
            ++pixelIndex;
        }
        else if ((op & 0xC0u) == 0x80u)
        {
            uint8_t second;
            int greenDelta;
            int redDelta;
            int blueDelta;

            if (size - position < 1u)
            {
                free(pixels);
                return TERMAGE_STATUS_DECODE;
            }

            second = data[position++];
            greenDelta = (int)(op & 0x3Fu) - 32;
            redDelta = (int)((second >> 4U) & 0x0Fu) - 8 + greenDelta;
            blueDelta = (int)(second & 0x0Fu) - 8 + greenDelta;
            pixel.red = Qoi_AddDelta(pixel.red, redDelta);
            pixel.green = Qoi_AddDelta(pixel.green, greenDelta);
            pixel.blue = Qoi_AddDelta(pixel.blue, blueDelta);
            Qoi_UpdateIndex(index, pixel);
            Qoi_StorePixel(pixels, pixelIndex * 4u, pixel);
            ++pixelIndex;
        }
        else
        {
            size_t runLength = (size_t)(op & 0x3Fu) + 1u;
            size_t remaining = pixelCount - pixelIndex;

            if (runLength > remaining)
            {
                free(pixels);
                return TERMAGE_STATUS_DECODE;
            }

            while (runLength > 0)
            {
                Qoi_StorePixel(pixels, pixelIndex * 4u, pixel);
                ++pixelIndex;
                --runLength;
            }

            Qoi_UpdateIndex(index, pixel);
        }
    }

    if (size - position != sizeof k_endMarker ||
        memcmp(data + position, k_endMarker, sizeof k_endMarker) != 0)
    {
        free(pixels);
        return TERMAGE_STATUS_DECODE;
    }

    image = NULL;

    if (Image_CreateOwned(&image, pixels, width, height, width * 4u, false) !=
        TERMAGE_STATUS_OK)
    {
        free(pixels);
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    *out = image;

    return TERMAGE_STATUS_OK;
}
