#include "png_encode.h"

#include "miniz.h"

#include <stdlib.h>

/* Table-based CRC-32 (ISO 3309 / PNG polynomial 0xEDB88320). */
static uint32_t s_crcTable[256];
static bool s_crcTableReady = false;

static void PngEncode_InitCrcTable(void)
{
    uint32_t index;

    if (s_crcTableReady)
    {
        return;
    }

    for (index = 0; index < 256U; ++index)
    {
        uint32_t crc = index;
        uint32_t bit;

        for (bit = 0; bit < 8U; ++bit)
        {
            if ((crc & 1U) != 0U)
            {
                crc = (crc >> 1U) ^ 0xEDB88320u;
            }
            else
            {
                crc >>= 1U;
            }
        }

        s_crcTable[index] = crc;
    }

    s_crcTableReady = true;
}

static uint32_t PngEncode_CrcUpdate(uint32_t crc, const uint8_t *data,
                                    size_t size)
{
    size_t index;

    PngEncode_InitCrcTable();

    for (index = 0; index < size; ++index)
    {
        crc = s_crcTable[(crc ^ data[index]) & 0xFFU] ^ (crc >> 8U);
    }

    return crc;
}

static uint32_t PngEncode_Crc(const uint8_t *type, const uint8_t *chunkData,
                              size_t chunkSize)
{
    uint32_t crc = 0xFFFFFFFFu;

    crc = PngEncode_CrcUpdate(crc, type, 4U);

    if (chunkSize > 0U && chunkData != NULL)
    {
        crc = PngEncode_CrcUpdate(crc, chunkData, chunkSize);
    }

    return ~crc;
}

static void PngEncode_WriteU32Be(uint8_t *dst, uint32_t value)
{
    dst[0] = (uint8_t)((value >> 24U) & 0xFFU);
    dst[1] = (uint8_t)((value >> 16U) & 0xFFU);
    dst[2] = (uint8_t)((value >> 8U) & 0xFFU);
    dst[3] = (uint8_t)(value & 0xFFU);
}

static bool PngEncode_AppendChunk(Buffer *out, const char *type,
                                  const uint8_t *chunkData, size_t chunkSize)
{
    uint8_t lengthBe[4];
    uint8_t crcBe[4];
    uint32_t crc;
    const uint8_t *typeBytes = (const uint8_t *)type;

    if (chunkSize > 0xFFFFFFFFU)
    {
        return false;
    }

    PngEncode_WriteU32Be(lengthBe, (uint32_t)chunkSize);
    crc = PngEncode_Crc(typeBytes, chunkData, chunkSize);
    PngEncode_WriteU32Be(crcBe, crc);

    if (!Buffer_Append(out, lengthBe, 4U))
    {
        return false;
    }

    if (!Buffer_Append(out, typeBytes, 4U))
    {
        return false;
    }

    if (chunkSize > 0U)
    {
        if (!Buffer_Append(out, chunkData, chunkSize))
        {
            return false;
        }
    }

    if (!Buffer_Append(out, crcBe, 4U))
    {
        return false;
    }

    return true;
}

/* Sum of absolute differences for a candidate filtered scanline. */
static uint64_t PngEncode_FilterScore(const uint8_t *filtered, size_t size)
{
    uint64_t score = 0;
    size_t index;

    for (index = 0; index < size; ++index)
    {
        int8_t signedByte = (int8_t)filtered[index];
        int absValue = (int)signedByte;

        if (absValue < 0)
        {
            absValue = -absValue;
        }

        score += (uint64_t)(unsigned)absValue;
    }

    return score;
}

static void PngEncode_ApplyNone(const uint8_t *row, uint32_t rowBytes,
                                uint8_t *out)
{
    out[0] = 0; /* filter type None */
    memcpy(out + 1U, row, rowBytes);
}

static void PngEncode_ApplySub(const uint8_t *row, uint32_t rowBytes,
                               uint8_t *out)
{
    uint32_t index;

    out[0] = 1; /* filter type Sub */

    for (index = 0; index < rowBytes; ++index)
    {
        uint8_t left = 0;

        if (index >= 4U)
        {
            left = row[index - 4U];
        }

        out[1U + index] = (uint8_t)(row[index] - left);
    }
}

static void PngEncode_ApplyUp(const uint8_t *row, const uint8_t *prev,
                              uint32_t rowBytes, uint8_t *out)
{
    uint32_t index;

    out[0] = 2; /* filter type Up */

    for (index = 0; index < rowBytes; ++index)
    {
        uint8_t up = (prev != NULL) ? prev[index] : 0;

        out[1U + index] = (uint8_t)(row[index] - up);
    }
}

static bool PngEncode_FilterRows(const uint8_t *rgba, uint32_t width,
                                 uint32_t height, uint32_t stride,
                                 uint8_t *filtered)
{
    uint32_t rowBytes = width * 4U;
    uint32_t y;
    uint8_t *candNone = NULL;
    uint8_t *candSub = NULL;
    uint8_t *candUp = NULL;
    size_t candSize = (size_t)rowBytes + 1U;
    bool ok = false;

    candNone = malloc(candSize);
    candSub = malloc(candSize);
    candUp = malloc(candSize);

    if (candNone == NULL || candSub == NULL || candUp == NULL)
    {
        goto cleanup;
    }

    for (y = 0; y < height; ++y)
    {
        const uint8_t *row = rgba + (size_t)y * (size_t)stride;
        const uint8_t *prev =
            (y > 0U) ? (rgba + (size_t)(y - 1U) * (size_t)stride) : NULL;
        uint8_t *dest = filtered + (size_t)y * candSize;
        uint64_t scoreNone;
        uint64_t scoreSub;
        uint64_t scoreUp;
        uint64_t bestScore;
        const uint8_t *best;

        PngEncode_ApplyNone(row, rowBytes, candNone);
        PngEncode_ApplySub(row, rowBytes, candSub);
        PngEncode_ApplyUp(row, prev, rowBytes, candUp);

        scoreNone = PngEncode_FilterScore(candNone, candSize);
        scoreSub = PngEncode_FilterScore(candSub, candSize);
        scoreUp = PngEncode_FilterScore(candUp, candSize);

        best = candNone;
        bestScore = scoreNone;

        if (scoreSub < bestScore)
        {
            best = candSub;
            bestScore = scoreSub;
        }

        if (scoreUp < bestScore)
        {
            best = candUp;
        }

        memcpy(dest, best, candSize);
    }

    ok = true;

cleanup:
    free(candNone);
    free(candSub);
    free(candUp);
    return ok;
}

termage_status PngEncode_RgbaToPngLevel(const uint8_t *rgba, uint32_t width,
                                        uint32_t height, uint32_t stride,
                                        int compressionLevel, Buffer *out)
{
    static const uint8_t s_signature[8] = {
        0x89u, 0x50u, 0x4Eu, 0x47u, 0x0Du, 0x0Au, 0x1Au, 0x0Au
    };
    size_t savedCount;
    uint32_t rowBytes;
    size_t filteredSize;
    uint8_t *filtered = NULL;
    void *compressed = NULL;
    size_t compressedSize = 0;
    uint8_t ihdr[13];
    int flags;
    termage_status status = TERMAGE_STATUS_ENCODE;

    if (out == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (compressionLevel < 0 || compressionLevel > 9)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (rgba == NULL || width == 0U || height == 0U)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (width > TERMAGE_MAX_IMAGE_DIMENSION ||
        height > TERMAGE_MAX_IMAGE_DIMENSION ||
        (uint64_t)width * (uint64_t)height > TERMAGE_MAX_IMAGE_PIXELS)
    {
        return TERMAGE_STATUS_ENCODE;
    }

    if (width > UINT32_MAX / 4U ||
        (uint64_t)stride < (uint64_t)width * 4ULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    /* Overflow guard: filtered size = height * (width*4 + 1). */
    rowBytes = width * 4U;

    if (height > SIZE_MAX / ((size_t)rowBytes + 1U))
    {
        return TERMAGE_STATUS_ENCODE;
    }

    filteredSize = (size_t)height * ((size_t)rowBytes + 1U);

    if (filteredSize > (size_t)TERMAGE_MAX_PNG_UNCOMPRESSED_BYTES)
    {
        return TERMAGE_STATUS_ENCODE;
    }
    filtered = malloc(filteredSize);

    if (filtered == NULL)
    {
        return TERMAGE_STATUS_ENCODE;
    }

    if (!PngEncode_FilterRows(rgba, width, height, stride, filtered))
    {
        free(filtered);
        return TERMAGE_STATUS_ENCODE;
    }

    /* zlib-wrapped deflate at the caller-selected level. */
    flags = (int)tdefl_create_comp_flags_from_zip_params(
        compressionLevel, MZ_DEFAULT_WINDOW_BITS, MZ_DEFAULT_STRATEGY);
    compressed =
        tdefl_compress_mem_to_heap(filtered, filteredSize, &compressedSize, flags);
    free(filtered);
    filtered = NULL;

    if (compressed == NULL || compressedSize == 0 ||
        compressedSize > (size_t)TERMAGE_WRITER_MAX_PACKET_BYTES)
    {
        free(compressed);
        return TERMAGE_STATUS_ENCODE;
    }

    savedCount = out->count;

    if (!Buffer_Append(out, s_signature, sizeof s_signature))
    {
        goto fail_rollback;
    }

    PngEncode_WriteU32Be(ihdr + 0, width);
    PngEncode_WriteU32Be(ihdr + 4, height);
    ihdr[8] = 8;  /* bit depth */
    ihdr[9] = 6;  /* color type RGBA */
    ihdr[10] = 0; /* compression */
    ihdr[11] = 0; /* filter method */
    ihdr[12] = 0; /* interlace none */

    if (!PngEncode_AppendChunk(out, "IHDR", ihdr, sizeof ihdr))
    {
        goto fail_rollback;
    }

    if (!PngEncode_AppendChunk(out, "IDAT", (const uint8_t *)compressed,
                               compressedSize))
    {
        goto fail_rollback;
    }

    if (!PngEncode_AppendChunk(out, "IEND", NULL, 0))
    {
        goto fail_rollback;
    }

    free(compressed);
    return TERMAGE_STATUS_OK;

fail_rollback:
    free(compressed);
    out->count = savedCount;
    return status;
}

termage_status PngEncode_RgbaToPng(const uint8_t *rgba, uint32_t width,
                                    uint32_t height, uint32_t stride,
                                    Buffer *out)
{
    return PngEncode_RgbaToPngLevel(rgba, width, height, stride, 6, out);
}
