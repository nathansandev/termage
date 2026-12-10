#include "codec/codec.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Plan 020 P1-T6: decode limits + PNG bomb regression with a counting
 * allocator seam. Bombs must be rejected before large working-set allocs. */

#define CHECK(condition)                                                        \
    do                                                                          \
    {                                                                           \
        if (!(condition))                                                       \
        {                                                                       \
            fprintf(stderr, "FAIL: %s:%d: %s\n", __FILE__, __LINE__, #condition); \
            Png_SetAllocator(NULL, NULL);                                       \
            return 1;                                                           \
        }                                                                       \
    } while (0)

/* 1 MiB peak budget for rejected bombs (Plan 020 acceptance). */
#define BOMB_MAX_PEAK_BYTES (1u * 1024u * 1024u)

typedef struct CountingHeap
{
    size_t liveBytes;
    size_t peakBytes;
    size_t allocCount;
    size_t freeCount;
} CountingHeap;

static CountingHeap s_heap;

static void CountingHeap_Reset(void)
{
    memset(&s_heap, 0, sizeof s_heap);
}

static void *CountingMalloc(size_t size)
{
    size_t *header;
    size_t total;

    if (size > SIZE_MAX - sizeof(size_t))
    {
        return NULL;
    }

    total = size + sizeof(size_t);
    header = malloc(total);

    if (header == NULL)
    {
        return NULL;
    }

    header[0] = size;
    s_heap.liveBytes += size;
    s_heap.allocCount += 1u;

    if (s_heap.liveBytes > s_heap.peakBytes)
    {
        s_heap.peakBytes = s_heap.liveBytes;
    }

    return header + 1;
}

static void CountingFree(void *ptr)
{
    size_t *header;

    if (ptr == NULL)
    {
        return;
    }

    header = ((size_t *)ptr) - 1;
    s_heap.liveBytes -= header[0];
    s_heap.freeCount += 1u;
    free(header);
}

static void CountingHeap_Install(void)
{
    CountingHeap_Reset();
    Png_SetAllocator(CountingMalloc, CountingFree);
}

static void CountingHeap_Remove(void)
{
    Png_SetAllocator(NULL, NULL);
}

static uint32_t Test_CrcUpdate(uint32_t crc, const uint8_t *data, size_t size)
{
    size_t index;

    for (index = 0; index < size; ++index)
    {
        uint32_t bit;

        crc ^= data[index];

        for (bit = 0; bit < 8u; ++bit)
        {
            crc = (crc & 1u) != 0u ? (crc >> 1U) ^ 0xEDB88320u : crc >> 1U;
        }
    }

    return crc;
}

static void Test_WriteU32(uint8_t *data, uint32_t value)
{
    data[0] = (uint8_t)(value >> 24U);
    data[1] = (uint8_t)(value >> 16U);
    data[2] = (uint8_t)(value >> 8U);
    data[3] = (uint8_t)value;
}

static void Test_WriteChunk(uint8_t *out, size_t *offset, const char type[4],
                            const uint8_t *payload, uint32_t payloadLen)
{
    uint32_t crc;
    uint8_t typeBytes[4];

    memcpy(typeBytes, type, 4u);
    Test_WriteU32(out + *offset, payloadLen);
    *offset += 4u;
    memcpy(out + *offset, typeBytes, 4u);
    *offset += 4u;

    if (payloadLen > 0u && payload != NULL)
    {
        memcpy(out + *offset, payload, payloadLen);
        *offset += payloadLen;
    }

    crc = Test_CrcUpdate(0xFFFFFFFFu, typeBytes, 4u);

    if (payloadLen > 0u && payload != NULL)
    {
        crc = Test_CrcUpdate(crc, payload, payloadLen);
    }

    Test_WriteU32(out + *offset, ~crc);
    *offset += 4u;
}

/* Minimal valid-looking PNG shell: signature + IHDR + tiny IDAT + IEND.
 * IDAT need not inflate when limits reject before inflate. */
static size_t Test_BuildPngShell(uint8_t *out, size_t capacity, uint32_t width,
                                 uint32_t height, uint8_t bitDepth,
                                 uint8_t colorType)
{
    static const uint8_t kSig[] = {0x89u, 'P', 'N', 'G', 0x0Du, 0x0Au, 0x1Au,
                                   0x0Au};
    /* zlib-wrapped empty-ish deflate; content is irrelevant when limits fire
     * before inflate. One stored empty block is enough for a well-formed
     * chunk CRC. */
    static const uint8_t kIdat[] = {0x78u, 0x01u, 0x01u, 0x00u, 0x00u, 0xFFu,
                                    0xFFu, 0x00u, 0x00u, 0x00u, 0x01u};
    uint8_t ihdr[13];
    size_t offset = 0;

    if (capacity < 128u)
    {
        return 0;
    }

    memcpy(out, kSig, sizeof kSig);
    offset = sizeof kSig;

    Test_WriteU32(ihdr + 0u, width);
    Test_WriteU32(ihdr + 4u, height);
    ihdr[8] = bitDepth;
    ihdr[9] = colorType;
    ihdr[10] = 0; /* compression */
    ihdr[11] = 0; /* filter */
    ihdr[12] = 0; /* interlace none */

    Test_WriteChunk(out, &offset, "IHDR", ihdr, 13u);
    Test_WriteChunk(out, &offset, "IDAT", kIdat, (uint32_t)sizeof kIdat);
    Test_WriteChunk(out, &offset, "IEND", NULL, 0u);

    return offset;
}

static int ExpectDecodeRejected(const uint8_t *data, size_t size)
{
    Image *image = (Image *)(uintptr_t)1u;
    termage_status status;

    CountingHeap_Install();
    status = Png_Decode(NULL, data, size, &image);
    CHECK(status == TERMAGE_STATUS_DECODE);
    CHECK(image == (Image *)(uintptr_t)1u);
    /* Limits fire before IDAT/inflate/RGBA allocs — peak stays near zero. */
    CHECK(s_heap.peakBytes <= BOMB_MAX_PEAK_BYTES);
    CHECK(s_heap.peakBytes == 0u);
    CHECK(s_heap.allocCount == 0u);
    CHECK(s_heap.liveBytes == 0u);
    CountingHeap_Remove();

    return 0;
}

static int TestDimensionBomb(void)
{
    uint8_t png[256];
    size_t size;

    /* width over TERMAGE_MAX_IMAGE_DIMENSION */
    size = Test_BuildPngShell(png, sizeof png, 20000u, 1u, 8u, 2u);
    CHECK(size > 0u);
    CHECK(ExpectDecodeRejected(png, size) == 0);

    /* height over limit */
    size = Test_BuildPngShell(png, sizeof png, 1u, 20000u, 8u, 2u);
    CHECK(size > 0u);
    CHECK(ExpectDecodeRejected(png, size) == 0);

    /* zero dimension */
    size = Test_BuildPngShell(png, sizeof png, 0u, 8u, 8u, 2u);
    CHECK(size > 0u);
    CHECK(ExpectDecodeRejected(png, size) == 0);

    return 0;
}

static int TestPixelBudgetBomb(void)
{
    uint8_t png[256];
    size_t size;

    /* 16384 x 16384 = 268435456 > TERMAGE_MAX_IMAGE_PIXELS (64 MP).
     * Rejected at IHDR via Png_CheckLimits — no inflate buffer. */
    size = Test_BuildPngShell(png, sizeof png, 16384u, 16384u, 8u, 2u);
    CHECK(size > 0u);
    CHECK(ExpectDecodeRejected(png, size) == 0);

    /* 16384 x 4097 exceeds 64 MP (67108864 + 16384). */
    size = Test_BuildPngShell(png, sizeof png, 16384u, 4097u, 8u, 0u);
    CHECK(size > 0u);
    CHECK(ExpectDecodeRejected(png, size) == 0);

    return 0;
}

static int TestUncompressedBudgetBomb(void)
{
    uint8_t png[256];
    size_t size;

    /* 16384 x 4096 = exactly 64 MP (within pixel budget). 16-bit RGBA has
     * 64 bpp → inflated scanlines ≈ (16384*8 + 1) * 4096 ≈ 512 MiB, which
     * exceeds TERMAGE_MAX_PNG_UNCOMPRESSED_BYTES (256 MiB). Must reject
     * before allocating the inflate buffer. */
    size = Test_BuildPngShell(png, sizeof png, 16384u, 4096u, 16u, 6u);
    CHECK(size > 0u);
    CHECK(ExpectDecodeRejected(png, size) == 0);

    /* 16-bit RGB at the same dims: 48 bpp → ~384 MiB inflated, still over. */
    size = Test_BuildPngShell(png, sizeof png, 16384u, 4096u, 16u, 2u);
    CHECK(size > 0u);
    CHECK(ExpectDecodeRejected(png, size) == 0);

    return 0;
}

static termage_status Png_ReadFixture(const char *name, uint8_t **data,
                                      size_t *size)
{
    static const char *kPrefixes[] = {
        "tests/fixtures/png/",
        "../tests/fixtures/png/",
        "../../tests/fixtures/png/",
    };
    char path[256];
    size_t index;
    termage_status status;

    for (index = 0; index < sizeof kPrefixes / sizeof kPrefixes[0]; ++index)
    {
        int length = snprintf(path, sizeof path, "%s%s", kPrefixes[index], name);

        if (length < 0 || (size_t)length >= sizeof path)
        {
            return TERMAGE_STATUS_IO;
        }

        status = File_Read(path, data, size);

        if (status == TERMAGE_STATUS_OK)
        {
            return status;
        }

        if (status != TERMAGE_STATUS_IO)
        {
            return status;
        }
    }

    return TERMAGE_STATUS_IO;
}

static int TestValidFixtureStillDecodes(void)
{
    uint8_t *data = NULL;
    size_t size = 0;
    Image *image = NULL;
    termage_status status;

    status = Png_ReadFixture("gray.png", &data, &size);
    CHECK(status == TERMAGE_STATUS_OK);

    CountingHeap_Install();
    status = Png_Decode(NULL, data, size, &image);
    free(data);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(image != NULL);
    CHECK(image->width == 3u);
    CHECK(image->height == 2u);
    /* Temporary IDAT/scanline buffers released; only Image remains. */
    CHECK(s_heap.liveBytes == 0u);
    Image_Destroy(image);
    CountingHeap_Remove();

    return 0;
}

/* Public ABI path must apply the same pre-allocation limits. */
static int TestPublicApiRejectsBombs(void)
{
    uint8_t png[256];
    size_t size;
    termage_config config;
    termage_context *context = NULL;
    termage_image *image = (termage_image *)(uintptr_t)1u;
    termage_status status;

    memset(&config, 0, sizeof config);
    config.write_fd = -1;

    CHECK(termage_context_create(&context, &config) == TERMAGE_STATUS_OK);

    size = Test_BuildPngShell(png, sizeof png, 20000u, 1u, 8u, 2u);
    CHECK(size > 0u);
    CountingHeap_Install();
    status = termage_image_load_png(context, png, size, &image);
    CHECK(status == TERMAGE_STATUS_DECODE);
    CHECK(image == (termage_image *)(uintptr_t)1u);
    CHECK(s_heap.peakBytes == 0u);
    CHECK(s_heap.allocCount == 0u);
    CountingHeap_Remove();

    size = Test_BuildPngShell(png, sizeof png, 16384u, 4096u, 16u, 6u);
    CHECK(size > 0u);
    CountingHeap_Install();
    status = termage_image_load_png(context, png, size, &image);
    CHECK(status == TERMAGE_STATUS_DECODE);
    CHECK(image == (termage_image *)(uintptr_t)1u);
    CHECK(s_heap.peakBytes == 0u);
    CHECK(s_heap.allocCount == 0u);
    CountingHeap_Remove();

    termage_context_destroy(context);
    return 0;
}

static int TestPublicConstants(void)
{
    CHECK(TERMAGE_MAX_IMAGE_DIMENSION == 16384);
    CHECK(TERMAGE_MAX_IMAGE_PIXELS == 67108864U);
    CHECK(TERMAGE_MAX_PNG_UNCOMPRESSED_BYTES == 256u * 1024u * 1024u);
    CHECK(TERMAGE_MAX_PNG_UNCOMPRESSED_BYTES ==
          (size_t)TERMAGE_MAX_IMAGE_PIXELS * 4u);

    return 0;
}

int main(void)
{
    CHECK(TestPublicConstants() == 0);
    CHECK(TestDimensionBomb() == 0);
    CHECK(TestPixelBudgetBomb() == 0);
    CHECK(TestUncompressedBudgetBomb() == 0);
    CHECK(TestValidFixtureStillDecodes() == 0);
    CHECK(TestPublicApiRejectsBombs() == 0);

    CountingHeap_Remove();
    return 0;
}
