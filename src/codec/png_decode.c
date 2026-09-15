#include "codec.h"

#include "../../vendor/miniz/miniz.h"

#include <stdlib.h>

/* Optional heap seam for bomb/limit tests. Defaults to libc. */
static Png_MallocFn s_pngMallocFn = NULL;
static Png_FreeFn s_pngFreeFn = NULL;

void Png_SetAllocator(Png_MallocFn mallocFn, Png_FreeFn freeFn)
{
    /* Never pair allocations from one heap with a deallocator from another. */
    if (mallocFn == NULL || freeFn == NULL)
    {
        s_pngMallocFn = NULL;
        s_pngFreeFn = NULL;
    }
    else
    {
        s_pngMallocFn = mallocFn;
        s_pngFreeFn = freeFn;
    }
}

static void *Png_Malloc(size_t size)
{
    if (s_pngMallocFn != NULL)
    {
        return s_pngMallocFn(size);
    }

    return malloc(size);
}

static void Png_Free(void *ptr)
{
    if (s_pngFreeFn != NULL)
    {
        s_pngFreeFn(ptr);
        return;
    }

    free(ptr);
}

typedef struct PngHeader
{
    uint32_t width;
    uint32_t height;
    uint32_t bitsPerPixel;
    uint8_t bitDepth;
    uint8_t colorType;
    uint8_t interlace;
} PngHeader;

typedef struct PngMetadata
{
    PngHeader header;
    uint8_t palette[256u * 3u];
    uint8_t paletteAlpha[256];
    size_t paletteEntries;
    size_t paletteAlphaEntries;
    uint16_t transparentGray;
    uint16_t transparentRed;
    uint16_t transparentGreen;
    uint16_t transparentBlue;
    bool headerSeen;
    bool paletteSeen;
    bool transparencySeen;
    bool idatSeen;
    bool idatEnded;
    bool iendSeen;
    size_t idatSize;
} PngMetadata;

static uint32_t Png_ReadU32(const uint8_t *data)
{
    return ((uint32_t)data[0] << 24U) |
           ((uint32_t)data[1] << 16U) |
           ((uint32_t)data[2] << 8U) |
           (uint32_t)data[3];
}

static uint16_t Png_ReadU16(const uint8_t *data)
{
    return (uint16_t)(((uint16_t)data[0] << 8U) | (uint16_t)data[1]);
}

static uint32_t Png_CrcUpdate(uint32_t crc, const uint8_t *data, size_t size)
{
    size_t index;

    for (index = 0; index < size; ++index)
    {
        uint32_t bit;

        crc ^= data[index];

        for (bit = 0; bit < 8u; ++bit)
        {
            if ((crc & 1u) != 0u)
            {
                crc = (crc >> 1U) ^ 0xEDB88320u;
            }
            else
            {
                crc >>= 1U;
            }
        }
    }

    return crc;
}

static uint32_t Png_Crc(const uint8_t *type, const uint8_t *chunkData,
                        size_t chunkSize)
{
    uint32_t crc = 0xFFFFFFFFu;

    crc = Png_CrcUpdate(crc, type, 4u);
    crc = Png_CrcUpdate(crc, chunkData, chunkSize);

    return ~crc;
}

static bool Png_IsChunkType(const uint8_t *type, const char *name)
{
    return memcmp(type, name, 4u) == 0;
}

static bool Png_IsValidChunkType(const uint8_t *type)
{
    size_t index;

    for (index = 0; index < 4u; ++index)
    {
        if (!((type[index] >= (uint8_t)'A' && type[index] <= (uint8_t)'Z') ||
              (type[index] >= (uint8_t)'a' && type[index] <= (uint8_t)'z')))
        {
            return false;
        }
    }

    return true;
}

static bool Png_IsCritical(const uint8_t *type)
{
    return type[0] >= (uint8_t)'A' && type[0] <= (uint8_t)'Z';
}

static bool Png_ChunkSizeFits(uint32_t chunkSize)
{
#if SIZE_MAX < UINT32_MAX
    return chunkSize <= (uint32_t)SIZE_MAX;
#else
    (void)chunkSize;
    return true;
#endif
}

static bool Png_IsValidBitDepth(uint8_t colorType, uint8_t bitDepth)
{
    switch (colorType)
    {
    case 0:
    case 4:
        return bitDepth == 8u || bitDepth == 16u;
    case 2:
    case 6:
        return bitDepth == 8u || bitDepth == 16u;
    case 3:
        return bitDepth == 1u || bitDepth == 2u || bitDepth == 4u ||
               bitDepth == 8u;
    default:
        return false;
    }
}

static uint32_t Png_BitsPerPixel(uint8_t colorType, uint8_t bitDepth)
{
    uint32_t channels;

    switch (colorType)
    {
    case 0:
        channels = 1u;
        break;
    case 2:
        channels = 3u;
        break;
    case 3:
        channels = 1u;
        break;
    case 4:
        channels = 2u;
        break;
    case 6:
        channels = 4u;
        break;
    default:
        channels = 0u;
        break;
    }

    return channels * (uint32_t)bitDepth;
}

/* Central limit gate used before every large PNG allocation.
 * uncompressedBytes == 0 skips the inflate/RGBA working-set check (used at
 * IHDR time when the scanline budget is not yet known). */
static termage_status Png_CheckLimits(uint32_t width, uint32_t height,
                                      uint64_t uncompressedBytes)
{
    uint64_t pixelCount;
    uint64_t rgbaBytes;

    if (width == 0u || height == 0u)
    {
        return TERMAGE_STATUS_DECODE;
    }

    if (width > TERMAGE_MAX_IMAGE_DIMENSION ||
        height > TERMAGE_MAX_IMAGE_DIMENSION)
    {
        return TERMAGE_STATUS_DECODE;
    }

    pixelCount = (uint64_t)width * (uint64_t)height;

    if (pixelCount == 0u || pixelCount > (uint64_t)TERMAGE_MAX_IMAGE_PIXELS)
    {
        return TERMAGE_STATUS_DECODE;
    }

    if (pixelCount > (uint64_t)SIZE_MAX / 4u)
    {
        return TERMAGE_STATUS_DECODE;
    }

    rgbaBytes = pixelCount * 4u;

    if (rgbaBytes > (uint64_t)TERMAGE_MAX_PNG_UNCOMPRESSED_BYTES)
    {
        return TERMAGE_STATUS_DECODE;
    }

    if (uncompressedBytes > 0u &&
        uncompressedBytes > (uint64_t)TERMAGE_MAX_PNG_UNCOMPRESSED_BYTES)
    {
        return TERMAGE_STATUS_DECODE;
    }

    return TERMAGE_STATUS_OK;
}

static bool Png_ParseHeader(PngMetadata *metadata, const uint8_t *chunkData,
                            size_t chunkSize)
{
    uint8_t compression;
    uint8_t filter;

    if (chunkSize != 13u || metadata->headerSeen)
    {
        return false;
    }

    metadata->header.width = Png_ReadU32(chunkData);
    metadata->header.height = Png_ReadU32(chunkData + 4u);
    metadata->header.bitDepth = chunkData[8];
    metadata->header.colorType = chunkData[9];
    compression = chunkData[10];
    filter = chunkData[11];
    metadata->header.interlace = chunkData[12];

    if (!Png_IsValidBitDepth(metadata->header.colorType,
                             metadata->header.bitDepth) ||
        compression != 0u || filter != 0u || metadata->header.interlace > 1u)
    {
        return false;
    }

    /* Dims + pixel budget before any later allocation. */
    if (Png_CheckLimits(metadata->header.width, metadata->header.height, 0u) !=
        TERMAGE_STATUS_OK)
    {
        return false;
    }

    metadata->header.bitsPerPixel =
        Png_BitsPerPixel(metadata->header.colorType, metadata->header.bitDepth);
    metadata->headerSeen = true;

    return true;
}

static bool Png_ParsePalette(PngMetadata *metadata, const uint8_t *chunkData,
                             size_t chunkSize)
{
    if (metadata->paletteSeen || metadata->idatSeen ||
        (metadata->header.colorType != 2u && metadata->header.colorType != 3u &&
         metadata->header.colorType != 6u) ||
        chunkSize == 0 || chunkSize % 3u != 0u || chunkSize > sizeof metadata->palette)
    {
        return false;
    }

    if (metadata->header.colorType == 3u &&
        chunkSize / 3u > (size_t)(1u << metadata->header.bitDepth))
    {
        return false;
    }

    memcpy(metadata->palette, chunkData, chunkSize);
    metadata->paletteEntries = chunkSize / 3u;
    metadata->paletteSeen = true;

    return true;
}

static bool Png_ParseTransparency(PngMetadata *metadata,
                                  const uint8_t *chunkData, size_t chunkSize)
{
    if (metadata->transparencySeen || metadata->idatSeen)
    {
        return false;
    }

    switch (metadata->header.colorType)
    {
    case 0:
        if (chunkSize != 2u)
        {
            return false;
        }

        metadata->transparentGray = Png_ReadU16(chunkData);
        break;
    case 2:
        if (chunkSize != 6u)
        {
            return false;
        }

        metadata->transparentRed = Png_ReadU16(chunkData);
        metadata->transparentGreen = Png_ReadU16(chunkData + 2u);
        metadata->transparentBlue = Png_ReadU16(chunkData + 4u);
        break;
    case 3:
        if (!metadata->paletteSeen || chunkSize > 256u)
        {
            return false;
        }

        memcpy(metadata->paletteAlpha, chunkData, chunkSize);
        metadata->paletteAlphaEntries = chunkSize;
        break;
    default:
        return false;
    }

    metadata->transparencySeen = true;

    return true;
}

static bool Png_ValidateChunks(const uint8_t *data, size_t size,
                               PngMetadata *metadata)
{
    size_t position;

    memset(metadata, 0, sizeof *metadata);
    position = 8u;

    while (position < size)
    {
        const uint8_t *type;
        const uint8_t *chunkData;
        uint32_t chunkSize32;
        uint32_t expectedCrc;
        uint32_t actualCrc;
        size_t chunkSize;
        bool isIdat;

        if (size - position < 12u)
        {
            return false;
        }

        chunkSize32 = Png_ReadU32(data + position);
        chunkSize = (size_t)chunkSize32;

        if (!Png_ChunkSizeFits(chunkSize32) ||
            chunkSize > size - position - 12u)
        {
            return false;
        }

        type = data + position + 4u;
        chunkData = data + position + 8u;
        expectedCrc = Png_ReadU32(chunkData + chunkSize);

        if (!Png_IsValidChunkType(type))
        {
            return false;
        }

        actualCrc = Png_Crc(type, chunkData, chunkSize);

        if (actualCrc != expectedCrc)
        {
            return false;
        }

        if (metadata->iendSeen || (!metadata->headerSeen && !Png_IsChunkType(type, "IHDR")))
        {
            return false;
        }

        isIdat = Png_IsChunkType(type, "IDAT");

        if (metadata->idatSeen && !isIdat)
        {
            metadata->idatEnded = true;
        }

        if (isIdat && metadata->idatEnded)
        {
            return false;
        }

        if (Png_IsChunkType(type, "IHDR"))
        {
            if (!Png_ParseHeader(metadata, chunkData, chunkSize))
            {
                return false;
            }
        }
        else if (Png_IsChunkType(type, "PLTE"))
        {
            if (!Png_ParsePalette(metadata, chunkData, chunkSize))
            {
                return false;
            }
        }
        else if (Png_IsChunkType(type, "tRNS"))
        {
            if (!Png_ParseTransparency(metadata, chunkData, chunkSize))
            {
                return false;
            }
        }
        else if (isIdat)
        {
            if (metadata->header.colorType == 3u && !metadata->paletteSeen)
            {
                return false;
            }

            if (chunkSize > SIZE_MAX - metadata->idatSize)
            {
                return false;
            }

            metadata->idatSize += chunkSize;
            metadata->idatSeen = true;
        }
        else if (Png_IsChunkType(type, "IEND"))
        {
            if (chunkSize != 0u || !metadata->idatSeen)
            {
                return false;
            }

            metadata->iendSeen = true;
        }
        else if (Png_IsCritical(type))
        {
            return false;
        }

        position += 12u + chunkSize;
    }

    if (!metadata->headerSeen || !metadata->idatSeen || !metadata->iendSeen ||
        position != size)
    {
        return false;
    }

    if (metadata->header.colorType == 3u && !metadata->paletteSeen)
    {
        return false;
    }

    if (metadata->transparencySeen && metadata->header.colorType == 3u &&
        metadata->paletteAlphaEntries > metadata->paletteEntries)
    {
        return false;
    }

    return true;
}

static bool Png_CalculateRowBytes(uint32_t width, uint32_t bitsPerPixel,
                                  size_t *outRowBytes)
{
    uint64_t rowBits;
    uint64_t rowBytes;

    rowBits = (uint64_t)width * (uint64_t)bitsPerPixel;
    rowBytes = (rowBits + 7u) / 8u;

    if (rowBytes > (uint64_t)SIZE_MAX)
    {
        return false;
    }

    *outRowBytes = (size_t)rowBytes;

    return true;
}

static bool Png_CalculateInflatedSize(const PngMetadata *metadata,
                                      size_t *outSize)
{
    static const uint32_t k_startX[7] = {0, 4, 0, 2, 0, 1, 0};
    static const uint32_t k_startY[7] = {0, 0, 4, 0, 2, 0, 1};
    static const uint32_t k_stepX[7] = {8, 8, 4, 4, 2, 2, 1};
    static const uint32_t k_stepY[7] = {8, 8, 8, 4, 4, 2, 2};
    uint64_t total;
    size_t rowBytes;

    total = 0;

    if (metadata->header.interlace == 0u)
    {
        if (!Png_CalculateRowBytes(metadata->header.width,
                                   metadata->header.bitsPerPixel, &rowBytes))
        {
            return false;
        }

        total = ((uint64_t)rowBytes + 1u) * (uint64_t)metadata->header.height;
    }
    else
    {
        uint32_t pass;

        for (pass = 0; pass < 7u; ++pass)
        {
            uint32_t passWidth;
            uint32_t passHeight;
            uint64_t passSize;

            if (metadata->header.width <= k_startX[pass] ||
                metadata->header.height <= k_startY[pass])
            {
                continue;
            }

            passWidth = (metadata->header.width - k_startX[pass] + k_stepX[pass] - 1u) /
                        k_stepX[pass];
            passHeight = (metadata->header.height - k_startY[pass] + k_stepY[pass] - 1u) /
                         k_stepY[pass];

            if (!Png_CalculateRowBytes(passWidth, metadata->header.bitsPerPixel,
                                       &rowBytes))
            {
                return false;
            }

            passSize = ((uint64_t)rowBytes + 1u) * (uint64_t)passHeight;

            if (passSize > UINT64_MAX - total)
            {
                return false;
            }

            total += passSize;
        }
    }

    /* Reject before any caller allocates the inflate working set.
     * Route the uncompressed ceiling through Png_CheckLimits so every
     * pre-allocation gate shares one policy (dims / pixels / working set). */
    if (total == 0u || total > (uint64_t)SIZE_MAX)
    {
        return false;
    }

    if (Png_CheckLimits(metadata->header.width, metadata->header.height,
                        total) != TERMAGE_STATUS_OK)
    {
        return false;
    }

    *outSize = (size_t)total;

    return true;
}

static bool Png_CopyIdat(const uint8_t *data, size_t size,
                         const PngMetadata *metadata, uint8_t *idat)
{
    size_t position = 8u;
    size_t outputPosition = 0;

    while (position < size)
    {
        uint32_t chunkSize32;
        size_t chunkSize;
        const uint8_t *type;
        const uint8_t *chunkData;

        if (size - position < 12u)
        {
            return false;
        }

        chunkSize32 = Png_ReadU32(data + position);
        chunkSize = (size_t)chunkSize32;

        if (!Png_ChunkSizeFits(chunkSize32) ||
            chunkSize > size - position - 12u)
        {
            return false;
        }

        type = data + position + 4u;
        chunkData = data + position + 8u;

        if (Png_IsChunkType(type, "IDAT"))
        {
            if (chunkSize > metadata->idatSize - outputPosition)
            {
                return false;
            }

            memcpy(idat + outputPosition, chunkData, chunkSize);
            outputPosition += chunkSize;
        }

        position += 12u + chunkSize;
    }

    return outputPosition == metadata->idatSize;
}

static termage_status Png_Inflate(const uint8_t *idat, size_t idatSize,
                                  size_t inflatedSize, uint8_t **outScanlines)
{
    tinfl_decompressor decompressor;
    tinfl_status inflateStatus;
    size_t inputSize;
    size_t outputSize;
    uint8_t *scanlines;
    const uint32_t flags = TINFL_FLAG_PARSE_ZLIB_HEADER |
                           TINFL_FLAG_COMPUTE_ADLER32 |
                           TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF;

    if (idatSize == 0u)
    {
        return TERMAGE_STATUS_DECODE;
    }

    /* Caller must have already enforced TERMAGE_MAX_PNG_UNCOMPRESSED_BYTES. */
    scanlines = Png_Malloc(inflatedSize);

    if (scanlines == NULL)
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    inputSize = idatSize;
    outputSize = inflatedSize;
    tinfl_init(&decompressor);
    inflateStatus = tinfl_decompress(&decompressor, idat, &inputSize, scanlines,
                                     scanlines, &outputSize, flags);

    if (inflateStatus != TINFL_STATUS_DONE || inputSize != idatSize ||
        outputSize != inflatedSize)
    {
        Png_Free(scanlines);
        return TERMAGE_STATUS_DECODE;
    }

    *outScanlines = scanlines;

    return TERMAGE_STATUS_OK;
}

static uint8_t Png_Paeth(uint8_t left, uint8_t above, uint8_t upperLeft)
{
    int prediction;
    int leftDistance;
    int aboveDistance;
    int upperLeftDistance;

    prediction = (int)left + (int)above - (int)upperLeft;
    leftDistance = prediction - (int)left;
    aboveDistance = prediction - (int)above;
    upperLeftDistance = prediction - (int)upperLeft;

    if (leftDistance < 0)
    {
        leftDistance = -leftDistance;
    }

    if (aboveDistance < 0)
    {
        aboveDistance = -aboveDistance;
    }

    if (upperLeftDistance < 0)
    {
        upperLeftDistance = -upperLeftDistance;
    }

    if (leftDistance <= aboveDistance && leftDistance <= upperLeftDistance)
    {
        return left;
    }

    if (aboveDistance <= upperLeftDistance)
    {
        return above;
    }

    return upperLeft;
}

static bool Png_UnfilterRow(uint8_t *row, const uint8_t *previous,
                            size_t rowBytes, size_t filterBytes)
{
    uint8_t filter;
    size_t index;

    filter = row[0];

    if (filter > 4u)
    {
        return false;
    }

    for (index = 0; index < rowBytes; ++index)
    {
        uint8_t left = index >= filterBytes ? row[index + 1u - filterBytes] : 0u;
        uint8_t above = previous == NULL ? 0u : previous[index + 1u];
        uint8_t upperLeft =
            previous == NULL || index < filterBytes ? 0u : previous[index + 1u - filterBytes];
        uint8_t value = row[index + 1u];

        switch (filter)
        {
        case 0:
            break;
        case 1:
            value = (uint8_t)(value + left);
            break;
        case 2:
            value = (uint8_t)(value + above);
            break;
        case 3:
            value = (uint8_t)(value + (uint8_t)(((uint32_t)left + above) / 2u));
            break;
        case 4:
            value = (uint8_t)(value + Png_Paeth(left, above, upperLeft));
            break;
        default:
            return false;
        }

        row[index + 1u] = value;
    }

    return true;
}

static uint16_t Png_ReadSample(const uint8_t *data, uint8_t bitDepth)
{
    if (bitDepth == 16u)
    {
        return Png_ReadU16(data);
    }

    return data[0];
}

static void Png_WritePixel(uint8_t *pixels, uint32_t width, uint32_t x,
                           uint32_t y, uint8_t red, uint8_t green,
                           uint8_t blue, uint8_t alpha)
{
    size_t offset = ((size_t)y * (size_t)width + (size_t)x) * 4u;

    pixels[offset] = red;
    pixels[offset + 1u] = green;
    pixels[offset + 2u] = blue;
    pixels[offset + 3u] = alpha;
}

static bool Png_NormalizeRow(const PngMetadata *metadata, const uint8_t *row,
                             uint32_t rowWidth, uint32_t destinationX,
                             uint32_t destinationY, uint32_t stepX,
                             uint8_t *pixels)
{
    const PngHeader *header = &metadata->header;
    const uint8_t *samples = row + 1u;
    uint32_t x;

    for (x = 0; x < rowWidth; ++x)
    {
        uint8_t red;
        uint8_t green;
        uint8_t blue;
        uint8_t alpha;
        uint32_t outputX = destinationX + x * stepX;

        switch (header->colorType)
        {
        case 0:
        {
            size_t sampleOffset = header->bitDepth == 16u ? (size_t)x * 2u : (size_t)x;
            uint16_t sample = Png_ReadSample(samples + sampleOffset, header->bitDepth);

            if (header->bitDepth == 16u)
            {
                red = samples[sampleOffset];
            }
            else
            {
                red = (uint8_t)sample;
            }

            green = red;
            blue = red;
            alpha = metadata->transparencySeen &&
                            sample == metadata->transparentGray
                        ? 0u
                        : 255u;
            break;
        }
        case 2:
        {
            size_t bytesPerSample = header->bitDepth == 16u ? 2u : 1u;
            size_t sampleOffset = (size_t)x * 3u * bytesPerSample;
            uint16_t sampleRed =
                Png_ReadSample(samples + sampleOffset, header->bitDepth);
            uint16_t sampleGreen = Png_ReadSample(
                samples + sampleOffset + bytesPerSample, header->bitDepth);
            uint16_t sampleBlue = Png_ReadSample(
                samples + sampleOffset + 2u * bytesPerSample, header->bitDepth);

            red = header->bitDepth == 16u ? samples[sampleOffset] : (uint8_t)sampleRed;
            green = header->bitDepth == 16u
                        ? samples[sampleOffset + bytesPerSample]
                        : (uint8_t)sampleGreen;
            blue = header->bitDepth == 16u
                       ? samples[sampleOffset + 2u * bytesPerSample]
                       : (uint8_t)sampleBlue;
            alpha = metadata->transparencySeen &&
                            sampleRed == metadata->transparentRed &&
                            sampleGreen == metadata->transparentGreen &&
                            sampleBlue == metadata->transparentBlue
                        ? 0u
                        : 255u;
            break;
        }
        case 3:
        {
            uint32_t bitOffset = x * (uint32_t)header->bitDepth;
            uint32_t shift = 8u - (uint32_t)header->bitDepth - bitOffset % 8u;
            uint32_t paletteIndex = (samples[bitOffset / 8u] >> shift) &
                                    ((1u << header->bitDepth) - 1u);

            if (paletteIndex >= metadata->paletteEntries)
            {
                return false;
            }

            red = metadata->palette[paletteIndex * 3u];
            green = metadata->palette[paletteIndex * 3u + 1u];
            blue = metadata->palette[paletteIndex * 3u + 2u];
            alpha = metadata->transparencySeen &&
                            paletteIndex < metadata->paletteAlphaEntries
                        ? metadata->paletteAlpha[paletteIndex]
                        : 255u;
            break;
        }
        case 4:
        {
            size_t bytesPerSample = header->bitDepth == 16u ? 2u : 1u;
            size_t sampleOffset = (size_t)x * 2u * bytesPerSample;
            uint8_t sample = header->bitDepth == 16u
                                 ? samples[sampleOffset]
                                 : samples[sampleOffset];
            uint8_t sampleAlpha = header->bitDepth == 16u
                                      ? samples[sampleOffset + bytesPerSample]
                                      : samples[sampleOffset + 1u];

            red = sample;
            green = sample;
            blue = sample;
            alpha = sampleAlpha;
            break;
        }
        case 6:
        {
            size_t bytesPerSample = header->bitDepth == 16u ? 2u : 1u;
            size_t sampleOffset = (size_t)x * 4u * bytesPerSample;

            red = samples[sampleOffset];
            green = samples[sampleOffset + bytesPerSample];
            blue = samples[sampleOffset + 2u * bytesPerSample];
            alpha = samples[sampleOffset + 3u * bytesPerSample];
            break;
        }
        default:
            return false;
        }

        Png_WritePixel(pixels, header->width, outputX, destinationY, red, green,
                       blue, alpha);
    }

    return true;
}

static bool Png_DecodePass(const PngMetadata *metadata, uint8_t *scanlines,
                           size_t scanlineSize, size_t *scanlineOffset,
                           uint32_t passWidth, uint32_t passHeight,
                           uint32_t destinationX, uint32_t destinationY,
                           uint32_t stepX, uint32_t stepY, uint8_t *pixels)
{
    size_t rowBytes;
    size_t filterBytes;
    const uint8_t *previous;
    uint32_t row;

    if (!Png_CalculateRowBytes(passWidth, metadata->header.bitsPerPixel, &rowBytes))
    {
        return false;
    }

    filterBytes = ((size_t)metadata->header.bitsPerPixel + 7u) / 8u;
    previous = NULL;

    for (row = 0; row < passHeight; ++row)
    {
        uint8_t *current;
        uint32_t outputY = destinationY + row * stepY;

        if (rowBytes > SIZE_MAX - 1u || *scanlineOffset > scanlineSize ||
            rowBytes + 1u > scanlineSize - *scanlineOffset)
        {
            return false;
        }

        current = scanlines + *scanlineOffset;

        if (!Png_UnfilterRow(current, previous, rowBytes, filterBytes))
        {
            return false;
        }

        if (!Png_NormalizeRow(metadata, current, passWidth, destinationX, outputY,
                              stepX, pixels))
        {
            return false;
        }

        previous = current;
        *scanlineOffset += rowBytes + 1u;
    }

    return true;
}

static bool Png_DecodeScanlines(const PngMetadata *metadata, uint8_t *scanlines,
                                size_t scanlineSize, uint8_t *pixels)
{
    static const uint32_t k_startX[7] = {0, 4, 0, 2, 0, 1, 0};
    static const uint32_t k_startY[7] = {0, 0, 4, 0, 2, 0, 1};
    static const uint32_t k_stepX[7] = {8, 8, 4, 4, 2, 2, 1};
    static const uint32_t k_stepY[7] = {8, 8, 8, 4, 4, 2, 2};
    size_t scanlineOffset = 0;

    if (metadata->header.interlace == 0u)
    {
        if (!Png_DecodePass(metadata, scanlines, scanlineSize, &scanlineOffset,
                            metadata->header.width, metadata->header.height, 0, 0, 1,
                            1, pixels))
        {
            return false;
        }
    }
    else
    {
        uint32_t pass;

        for (pass = 0; pass < 7u; ++pass)
        {
            uint32_t passWidth;
            uint32_t passHeight;

            if (metadata->header.width <= k_startX[pass] ||
                metadata->header.height <= k_startY[pass])
            {
                continue;
            }

            passWidth = (metadata->header.width - k_startX[pass] + k_stepX[pass] - 1u) /
                        k_stepX[pass];
            passHeight = (metadata->header.height - k_startY[pass] + k_stepY[pass] - 1u) /
                         k_stepY[pass];

            if (!Png_DecodePass(metadata, scanlines, scanlineSize, &scanlineOffset,
                                passWidth, passHeight, k_startX[pass], k_startY[pass],
                                k_stepX[pass], k_stepY[pass], pixels))
            {
                return false;
            }
        }
    }

    return scanlineOffset == scanlineSize;
}

termage_status Png_Decode(Context *context, const uint8_t *data, size_t size,
                          Image **out)
{
    static const uint8_t k_signature[] = {0x89u, 'P', 'N', 'G', 0x0Du, 0x0Au,
                                          0x1Au, 0x0Au};
    PngMetadata metadata;
    uint8_t *idat;
    uint8_t *scanlines;
    uint8_t *pixels;
    Image *image;
    uint64_t pixelCount;
    size_t inflatedSize;
    size_t outputSize;
    termage_status status;

    (void)context;

    if (out == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (data == NULL || size > (size_t)TERMAGE_MAX_FILE_BYTES ||
        size < sizeof k_signature ||
        memcmp(data, k_signature, sizeof k_signature) != 0)
    {
        return TERMAGE_STATUS_DECODE;
    }

    if (!Png_ValidateChunks(data, size, &metadata) ||
        !Png_CalculateInflatedSize(&metadata, &inflatedSize))
    {
        return TERMAGE_STATUS_DECODE;
    }

    if (metadata.idatSize == 0u)
    {
        return TERMAGE_STATUS_DECODE;
    }

    /* Re-check dims/pixels and enforce the uncompressed working-set cap
     * before IDAT copy, inflate buffer, or RGBA buffer allocation. */
    status = Png_CheckLimits(metadata.header.width, metadata.header.height,
                             (uint64_t)inflatedSize);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    /* IDAT and the inflate destination coexist during decompression. Enforce
     * the aggregate temporary peak, not merely each allocation independently. */
    if (metadata.idatSize > TERMAGE_MAX_PNG_UNCOMPRESSED_BYTES)
    {
        return TERMAGE_STATUS_DECODE;
    }

    if ((uint64_t)metadata.idatSize + (uint64_t)inflatedSize >
        (uint64_t)TERMAGE_MAX_PNG_UNCOMPRESSED_BYTES)
    {
        return TERMAGE_STATUS_DECODE;
    }

    idat = Png_Malloc(metadata.idatSize);

    if (idat == NULL)
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    if (!Png_CopyIdat(data, size, &metadata, idat))
    {
        Png_Free(idat);
        return TERMAGE_STATUS_DECODE;
    }

    scanlines = NULL;
    status = Png_Inflate(idat, metadata.idatSize, inflatedSize, &scanlines);
    Png_Free(idat);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    pixelCount = (uint64_t)metadata.header.width *
                 (uint64_t)metadata.header.height;
    outputSize = (size_t)pixelCount * 4u;

    /* RGBA output is also subject to the uncompressed ceiling. It coexists
     * with scanlines, so enforce the aggregate live working-set peak before
     * allocating it.
     * Final pixels use libc malloc: ownership transfers to Image, which
     * always frees with free(). Temporary IDAT/scanline buffers use the
     * instrumentation seam. */
    status = Png_CheckLimits(metadata.header.width, metadata.header.height,
                             (uint64_t)outputSize);

    if (status != TERMAGE_STATUS_OK)
    {
        Png_Free(scanlines);
        return status;
    }

    if ((uint64_t)inflatedSize + (uint64_t)outputSize >
        (uint64_t)TERMAGE_MAX_PNG_UNCOMPRESSED_BYTES)
    {
        Png_Free(scanlines);
        return TERMAGE_STATUS_DECODE;
    }

    pixels = malloc(outputSize);

    if (pixels == NULL)
    {
        Png_Free(scanlines);
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    if (!Png_DecodeScanlines(&metadata, scanlines, inflatedSize, pixels))
    {
        Png_Free(scanlines);
        free(pixels);
        return TERMAGE_STATUS_DECODE;
    }

    Png_Free(scanlines);
    image = NULL;
    status = Image_CreateOwned(&image, pixels, metadata.header.width,
                               metadata.header.height, metadata.header.width * 4u,
                               false);

    if (status != TERMAGE_STATUS_OK)
    {
        free(pixels);
        return status;
    }

    *out = image;

    return TERMAGE_STATUS_OK;
}
