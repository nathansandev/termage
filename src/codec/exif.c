#include "exif.h"

#include <stdlib.h>
#include <string.h>

static bool Exif_RangeFits(size_t offset, size_t length, size_t size)
{
    return offset <= size && length <= size - offset;
}

static uint16_t Exif_ReadU16(const uint8_t *data, bool littleEndian)
{
    if (littleEndian)
    {
        return (uint16_t)data[0] | (uint16_t)((uint16_t)data[1] << 8U);
    }

    return (uint16_t)((uint16_t)data[0] << 8U) | (uint16_t)data[1];
}

static uint32_t Exif_ReadU32(const uint8_t *data, bool littleEndian)
{
    if (littleEndian)
    {
        return (uint32_t)data[0] | ((uint32_t)data[1] << 8U) |
               ((uint32_t)data[2] << 16U) | ((uint32_t)data[3] << 24U);
    }

    return ((uint32_t)data[0] << 24U) | ((uint32_t)data[1] << 16U) |
           ((uint32_t)data[2] << 8U) | (uint32_t)data[3];
}

static size_t Exif_TypeSize(uint16_t type)
{
    switch (type)
    {
    case 1:  /* BYTE */
    case 2:  /* ASCII */
    case 7:  /* UNDEFINED */
        return 1u;
    case 3:  /* SHORT */
        return 2u;
    case 4:  /* LONG */
    case 9:  /* SLONG */
    case 11: /* FLOAT */
        return 4u;
    case 5:  /* RATIONAL */
    case 10: /* SRATIONAL */
    case 12: /* DOUBLE */
        return 8u;
    default:
        return 0u;
    }
}

static int Exif_ReadTiffOrientation(const uint8_t *data, size_t size)
{
    const uint8_t *tiff;
    const uint8_t *entry;
    const uint8_t *value;
    uint32_t ifdOffset;
    uint32_t valueOffset;
    uint32_t count;
    uint16_t entryCount;
    uint16_t type;
    size_t entriesBytes;
    size_t valueBytes;
    size_t typeSize;
    size_t index;
    bool littleEndian;

    if (size < 14u || memcmp(data, "Exif\0\0", 6u) != 0)
    {
        return 0;
    }

    tiff = data + 6u;
    size -= 6u;

    if (tiff[0] == (uint8_t)'I' && tiff[1] == (uint8_t)'I')
    {
        littleEndian = true;
    }
    else if (tiff[0] == (uint8_t)'M' && tiff[1] == (uint8_t)'M')
    {
        littleEndian = false;
    }
    else
    {
        return 0;
    }

    if (Exif_ReadU16(tiff + 2u, littleEndian) != 42u)
    {
        return 0;
    }

    ifdOffset = Exif_ReadU32(tiff + 4u, littleEndian);

    if ((uint64_t)ifdOffset > (uint64_t)size ||
        !Exif_RangeFits((size_t)ifdOffset, 2u, size))
    {
        return 0;
    }

    entryCount = Exif_ReadU16(tiff + (size_t)ifdOffset, littleEndian);

    entriesBytes = (size_t)entryCount * 12u;

    if (!Exif_RangeFits((size_t)ifdOffset + 2u, entriesBytes, size))
    {
        return 0;
    }

    for (index = 0u; index < (size_t)entryCount; ++index)
    {
        entry = tiff + (size_t)ifdOffset + 2u + index * 12u;

        if (Exif_ReadU16(entry, littleEndian) != 0x0112u)
        {
            continue;
        }

        type = Exif_ReadU16(entry + 2u, littleEndian);
        count = Exif_ReadU32(entry + 4u, littleEndian);
        typeSize = Exif_TypeSize(type);

        if (type != 3u || count == 0u || typeSize == 0u ||
            (uint64_t)count > (uint64_t)SIZE_MAX / (uint64_t)typeSize)
        {
            continue;
        }

        valueBytes = (size_t)count * typeSize;

        if (valueBytes <= 4u)
        {
            value = entry + 8u;
        }
        else
        {
            valueOffset = Exif_ReadU32(entry + 8u, littleEndian);

            if ((uint64_t)valueOffset > (uint64_t)size ||
                !Exif_RangeFits((size_t)valueOffset, valueBytes, size))
            {
                continue;
            }

            value = tiff + (size_t)valueOffset;
        }

        {
            uint16_t orientation = Exif_ReadU16(value, littleEndian);

            if (orientation >= 1u && orientation <= 8u)
            {
                return (int)orientation;
            }
        }
    }

    return 0;
}

static bool Exif_IsMarkerWithoutLength(uint8_t marker)
{
    return marker == 0x01u || marker == 0xD8u ||
           (marker >= 0xD0u && marker <= 0xD7u);
}

int Exif_ReadJpegOrientation(const uint8_t *data, size_t size)
{
    size_t position;

    if (data == NULL || size < 2u || data[0] != 0xFFu || data[1] != 0xD8u)
    {
        return 1;
    }

    position = 2u;

    while (position < size)
    {
        uint8_t marker;
        uint16_t segmentLength;
        size_t payloadLength;
        int orientation;

        if (data[position] != 0xFFu)
        {
            return 1;
        }

        while (position < size && data[position] == 0xFFu)
        {
            position += 1u;
        }

        if (position >= size)
        {
            return 1;
        }

        marker = data[position++];

        /* SOS begins entropy-coded data; APP1 metadata after it is not part
         * of the header and must not be interpreted as a marker stream. */
        if (marker == 0xDAu || marker == 0xD9u)
        {
            return 1;
        }

        if (Exif_IsMarkerWithoutLength(marker))
        {
            continue;
        }

        if (!Exif_RangeFits(position, 2u, size))
        {
            return 1;
        }

        segmentLength = (uint16_t)(((uint16_t)data[position] << 8U) |
                                   (uint16_t)data[position + 1u]);
        position += 2u;

        if (segmentLength < 2u)
        {
            return 1;
        }

        payloadLength = (size_t)segmentLength - 2u;

        if (!Exif_RangeFits(position, payloadLength, size))
        {
            return 1;
        }

        if (marker == 0xE1u)
        {
            orientation = Exif_ReadTiffOrientation(data + position,
                                                   payloadLength);

            if (orientation >= 1 && orientation <= 8)
            {
                return orientation;
            }
        }

        position += payloadLength;
    }

    return 1;
}

static bool Exif_EqualsIgnoreCase(const char *left, const char *right)
{
    size_t index;

    if (left == NULL || right == NULL)
    {
        return false;
    }

    for (index = 0u; left[index] != '\0' && right[index] != '\0'; ++index)
    {
        char leftChar = left[index];
        char rightChar = right[index];

        if (leftChar >= 'A' && leftChar <= 'Z')
        {
            leftChar = (char)(leftChar - 'A' + 'a');
        }

        if (rightChar >= 'A' && rightChar <= 'Z')
        {
            rightChar = (char)(rightChar - 'A' + 'a');
        }

        if (leftChar != rightChar)
        {
            return false;
        }
    }

    return left[index] == '\0' && right[index] == '\0';
}

bool Exif_IsEnabled(void)
{
    const char *value = getenv("TERMAGE_EXIF");

    return value == NULL || !Exif_EqualsIgnoreCase(value, "off");
}

static void Exif_SourceCoordinates(int orientation, uint32_t sourceWidth,
                                   uint32_t sourceHeight, uint32_t destX,
                                   uint32_t destY, uint32_t *sourceX,
                                   uint32_t *sourceY)
{
    switch (orientation)
    {
    case 2:
        *sourceX = sourceWidth - 1u - destX;
        *sourceY = destY;
        break;
    case 3:
        *sourceX = sourceWidth - 1u - destX;
        *sourceY = sourceHeight - 1u - destY;
        break;
    case 4:
        *sourceX = destX;
        *sourceY = sourceHeight - 1u - destY;
        break;
    case 5:
        *sourceX = destY;
        *sourceY = destX;
        break;
    case 6:
        *sourceX = destY;
        *sourceY = sourceHeight - 1u - destX;
        break;
    case 7:
        *sourceX = sourceWidth - 1u - destY;
        *sourceY = sourceHeight - 1u - destX;
        break;
    case 8:
        *sourceX = sourceWidth - 1u - destY;
        *sourceY = destX;
        break;
    default:
        *sourceX = destX;
        *sourceY = destY;
        break;
    }
}

termage_status Exif_TransformRgba(const uint8_t *pixels, uint32_t width,
                                  uint32_t height, int orientation,
                                  uint8_t **outPixels, uint32_t *outWidth,
                                  uint32_t *outHeight)
{
    uint32_t destinationWidth;
    uint32_t destinationHeight;
    uint64_t pixelCount;
    size_t byteCount;
    uint8_t *oriented;
    uint32_t y;

    if (pixels == NULL || outPixels == NULL || outWidth == NULL ||
        outHeight == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    *outPixels = NULL;
    *outWidth = width;
    *outHeight = height;

    if (width == 0u || height == 0u ||
        width > TERMAGE_MAX_IMAGE_DIMENSION ||
        height > TERMAGE_MAX_IMAGE_DIMENSION)
    {
        return TERMAGE_STATUS_DECODE;
    }

    if (orientation < 1 || orientation > 8 || orientation == 1)
    {
        return TERMAGE_STATUS_OK;
    }

    destinationWidth = (orientation >= 5) ? height : width;
    destinationHeight = (orientation >= 5) ? width : height;
    pixelCount = (uint64_t)destinationWidth * (uint64_t)destinationHeight;

    if (pixelCount > (uint64_t)TERMAGE_MAX_IMAGE_PIXELS ||
        pixelCount > (uint64_t)SIZE_MAX / 4u)
    {
        return TERMAGE_STATUS_DECODE;
    }

    byteCount = (size_t)pixelCount * 4u;
    oriented = (uint8_t *)malloc(byteCount);

    if (oriented == NULL)
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    for (y = 0u; y < destinationHeight; ++y)
    {
        uint32_t x;

        for (x = 0u; x < destinationWidth; ++x)
        {
            uint32_t sourceX;
            uint32_t sourceY;
            size_t sourceOffset;
            size_t destinationOffset;

            Exif_SourceCoordinates(orientation, width, height, x, y,
                                   &sourceX, &sourceY);
            sourceOffset = ((size_t)sourceY * (size_t)width + sourceX) * 4u;
            destinationOffset =
                ((size_t)y * (size_t)destinationWidth + x) * 4u;
            memcpy(oriented + destinationOffset, pixels + sourceOffset, 4u);
        }
    }

    *outPixels = oriented;
    *outWidth = destinationWidth;
    *outHeight = destinationHeight;
    return TERMAGE_STATUS_OK;
}
