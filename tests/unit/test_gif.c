#include "codec/codec.h"

#include <stdio.h>
#include <stdlib.h>

#define TEST_CHECK(condition)                                                     \
    do                                                                            \
    {                                                                             \
        if (!(condition))                                                         \
        {                                                                         \
            fprintf(stderr, "FAIL: %s:%d: %s\n", __FILE__, __LINE__,            \
                    #condition);                                                 \
            result = 1;                                                           \
            goto cleanup;                                                         \
        }                                                                         \
    } while (0)

/* 8x8 checker: red (255,0,0,255) / blue (0,0,255,255). */
static const uint8_t k_basicRgba[] = {
    255, 0, 0, 255, 0, 0, 255, 255, 255, 0, 0, 255, 0, 0, 255, 255,
    255, 0, 0, 255, 0, 0, 255, 255, 255, 0, 0, 255, 0, 0, 255, 255,
    0, 0, 255, 255, 255, 0, 0, 255, 0, 0, 255, 255, 255, 0, 0, 255,
    0, 0, 255, 255, 255, 0, 0, 255, 0, 0, 255, 255, 255, 0, 0, 255,
    255, 0, 0, 255, 0, 0, 255, 255, 255, 0, 0, 255, 0, 0, 255, 255,
    255, 0, 0, 255, 0, 0, 255, 255, 255, 0, 0, 255, 0, 0, 255, 255,
    0, 0, 255, 255, 255, 0, 0, 255, 0, 0, 255, 255, 255, 0, 0, 255,
    0, 0, 255, 255, 255, 0, 0, 255, 0, 0, 255, 255, 255, 0, 0, 255,
    255, 0, 0, 255, 0, 0, 255, 255, 255, 0, 0, 255, 0, 0, 255, 255,
    255, 0, 0, 255, 0, 0, 255, 255, 255, 0, 0, 255, 0, 0, 255, 255,
    0, 0, 255, 255, 255, 0, 0, 255, 0, 0, 255, 255, 255, 0, 0, 255,
    0, 0, 255, 255, 255, 0, 0, 255, 0, 0, 255, 255, 255, 0, 0, 255,
    255, 0, 0, 255, 0, 0, 255, 255, 255, 0, 0, 255, 0, 0, 255, 255,
    255, 0, 0, 255, 0, 0, 255, 255, 255, 0, 0, 255, 0, 0, 255, 255,
    0, 0, 255, 255, 255, 0, 0, 255, 0, 0, 255, 255, 255, 0, 0, 255,
    0, 0, 255, 255, 255, 0, 0, 255, 0, 0, 255, 255, 255, 0, 0, 255,
};

/* 8x8 interlace source: index i at (x,y) -> RGB (i*3, i*5, i*7) & 255. */
static const uint8_t k_interlaceRgba[] = {
    0, 0, 0, 255, 3, 5, 7, 255, 6, 10, 14, 255, 9, 15, 21, 255,
    12, 20, 28, 255, 15, 25, 35, 255, 18, 30, 42, 255, 21, 35, 49, 255,
    24, 40, 56, 255, 27, 45, 63, 255, 30, 50, 70, 255, 33, 55, 77, 255,
    36, 60, 84, 255, 39, 65, 91, 255, 42, 70, 98, 255, 45, 75, 105, 255,
    48, 80, 112, 255, 51, 85, 119, 255, 54, 90, 126, 255, 57, 95, 133, 255,
    60, 100, 140, 255, 63, 105, 147, 255, 66, 110, 154, 255, 69, 115, 161, 255,
    72, 120, 168, 255, 75, 125, 175, 255, 78, 130, 182, 255, 81, 135, 189, 255,
    84, 140, 196, 255, 87, 145, 203, 255, 90, 150, 210, 255, 93, 155, 217, 255,
    96, 160, 224, 255, 99, 165, 231, 255, 102, 170, 238, 255, 105, 175, 245, 255,
    108, 180, 252, 255, 111, 185, 3, 255, 114, 190, 10, 255, 117, 195, 17, 255,
    120, 200, 24, 255, 123, 205, 31, 255, 126, 210, 38, 255, 129, 215, 45, 255,
    132, 220, 52, 255, 135, 225, 59, 255, 138, 230, 66, 255, 141, 235, 73, 255,
    144, 240, 80, 255, 147, 245, 87, 255, 150, 250, 94, 255, 153, 255, 101, 255,
    156, 4, 108, 255, 159, 9, 115, 255, 162, 14, 122, 255, 165, 19, 129, 255,
    168, 24, 136, 255, 171, 29, 143, 255, 174, 34, 150, 255, 177, 39, 157, 255,
    180, 44, 164, 255, 183, 49, 171, 255, 186, 54, 178, 255, 189, 59, 185, 255,
};

/* 4x4 checker: opaque green / fully transparent. */
static const uint8_t k_transparentRgba[] = {
    0, 200, 0, 255, 0, 0, 0, 0, 0, 200, 0, 255, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 200, 0, 255, 0, 0, 0, 0, 0, 200, 0, 255,
    0, 200, 0, 255, 0, 0, 0, 0, 0, 200, 0, 255, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 200, 0, 255, 0, 0, 0, 0, 0, 200, 0, 255,
};

static const char *const k_fixturePrefixes[] = {
    "tests/fixtures/gif/",
    "../tests/fixtures/gif/",
    "../../tests/fixtures/gif/",
};

static const char *const k_fixtureNames[] = {
    "basic.gif",
    "gif87a.gif",
    "interlace.gif",
    "transparent.gif",
    "truncated.gif",
    "corrupt.gif",
};

static termage_status Test_ReadFixture(const char *name, uint8_t **data,
                                       size_t *size)
{
    char path[256];
    size_t prefixIndex;

    for (prefixIndex = 0;
         prefixIndex < sizeof k_fixturePrefixes / sizeof k_fixturePrefixes[0];
         ++prefixIndex)
    {
        int length = snprintf(path, sizeof path, "%s%s",
                              k_fixturePrefixes[prefixIndex], name);
        termage_status status;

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

static int Test_FixturesAvailable(void)
{
    size_t fixtureIndex;

    for (fixtureIndex = 0;
         fixtureIndex < sizeof k_fixtureNames / sizeof k_fixtureNames[0];
         ++fixtureIndex)
    {
        uint8_t *data = NULL;
        size_t size = 0;
        termage_status status =
            Test_ReadFixture(k_fixtureNames[fixtureIndex], &data, &size);

        free(data);

        if (status == TERMAGE_STATUS_IO)
        {
            return 0;
        }

        if (status != TERMAGE_STATUS_OK)
        {
            fprintf(stderr, "FAIL: could not read fixture %s\n",
                    k_fixtureNames[fixtureIndex]);
            return -1;
        }
    }

    return 1;
}

static int Test_CheckFixture(const char *name, uint32_t width, uint32_t height,
                             const uint8_t *expected, size_t expectedSize)
{
    uint8_t *data = NULL;
    size_t size = 0;
    Image *image = NULL;
    termage_status status;
    int result = 1;

    status = Test_ReadFixture(name, &data, &size);
    TEST_CHECK(status == TERMAGE_STATUS_OK);

    status = Gif_Decode(NULL, data, size, &image);
    TEST_CHECK(status == TERMAGE_STATUS_OK);
    TEST_CHECK(image != NULL);
    TEST_CHECK(image->width == width);
    TEST_CHECK(image->height == height);
    TEST_CHECK(image->stride == width * 4u);
    TEST_CHECK(expected != NULL);
    TEST_CHECK(expectedSize == (size_t)width * (size_t)height * 4u);
    TEST_CHECK(memcmp(image->pixels, expected, expectedSize) == 0);

    result = 0;

cleanup:
    Image_Destroy(image);
    free(data);
    return result;
}

static int Test_CheckMalformedFixture(const char *name)
{
    uint8_t *data = NULL;
    size_t size = 0;
    Image *image = (Image *)(uintptr_t)1u;
    termage_status status;
    int result = 1;

    status = Test_ReadFixture(name, &data, &size);
    TEST_CHECK(status == TERMAGE_STATUS_OK);
    status = Gif_Decode(NULL, data, size, &image);

    if (status != TERMAGE_STATUS_DECODE)
    {
        fprintf(stderr, "FAIL: malformed fixture %s returned %d\n", name,
                status);
        result = 1;
        goto cleanup;
    }

    TEST_CHECK(image == (Image *)(uintptr_t)1u);

    result = 0;

cleanup:
    if (image != (Image *)(uintptr_t)1u)
    {
        Image_Destroy(image);
    }

    free(data);
    return result;
}

static int Test_ExpectStatus(const uint8_t *data, size_t size,
                             termage_status expected)
{
    Image *image = (Image *)(uintptr_t)1u;
    termage_status status = Gif_Decode(NULL, data, size, &image);

    if (status != expected || image != (Image *)(uintptr_t)1u)
    {
        if (image != (Image *)(uintptr_t)1u)
        {
            Image_Destroy(image);
        }

        fprintf(stderr, "FAIL: expected status %d, got %d\n", expected, status);
        return 1;
    }

    return 0;
}

static int Test_OversizedHeader(void)
{
    /* GIF89a, width=20000, height=20000 — over TERMAGE_MAX_IMAGE_DIMENSION. */
    static const uint8_t k_oversized[] = {
        'G', 'I', 'F', '8', '9', 'a',
        0x20, 0x4E, /* width 20000 */
        0x20, 0x4E, /* height 20000 */
        0x00,       /* no GCT */
        0x00,       /* background */
        0x00,       /* aspect */
    };

    return Test_ExpectStatus(k_oversized, sizeof k_oversized,
                             TERMAGE_STATUS_DECODE);
}

static int Test_LoadGifApi(void)
{
    uint8_t *data = NULL;
    size_t size = 0;
    termage_image *image = NULL;
    termage_status status;
    uint32_t width = 0;
    uint32_t height = 0;
    int result = 1;

    status = Test_ReadFixture("basic.gif", &data, &size);
    TEST_CHECK(status == TERMAGE_STATUS_OK);

    status = termage_image_load_gif(NULL, data, size, &image);
    TEST_CHECK(status == TERMAGE_STATUS_OK);
    TEST_CHECK(image != NULL);
    TEST_CHECK(termage_image_get_size(image, &width, &height) ==
               TERMAGE_STATUS_OK);
    TEST_CHECK(width == 8u);
    TEST_CHECK(height == 8u);

    /* Sniffing loader must route GIF the same way. */
    termage_image_destroy(image);
    image = NULL;
    status = termage_image_load(NULL, data, size, &image);
    TEST_CHECK(status == TERMAGE_STATUS_OK);
    TEST_CHECK(image != NULL);

    result = 0;

cleanup:
    termage_image_destroy(image);
    free(data);
    return result;
}

int main(void)
{
    int fixturesAvailable = Test_FixturesAvailable();

    if (fixturesAvailable == 0)
    {
        puts("SKIP: GIF fixtures are unavailable");
        return 0;
    }

    if (fixturesAvailable < 0 ||
        Test_CheckFixture("basic.gif", 8, 8, k_basicRgba, sizeof k_basicRgba) !=
            0 ||
        Test_CheckFixture("gif87a.gif", 8, 8, k_basicRgba, sizeof k_basicRgba) !=
            0 ||
        Test_CheckFixture("interlace.gif", 8, 8, k_interlaceRgba,
                          sizeof k_interlaceRgba) != 0 ||
        Test_CheckFixture("transparent.gif", 4, 4, k_transparentRgba,
                          sizeof k_transparentRgba) != 0 ||
        Test_CheckMalformedFixture("truncated.gif") != 0 ||
        Test_CheckMalformedFixture("corrupt.gif") != 0 ||
        Test_ExpectStatus(NULL, 0u, TERMAGE_STATUS_DECODE) != 0 ||
        Test_ExpectStatus(NULL, 1u, TERMAGE_STATUS_INVALID_ARGUMENT) != 0 ||
        Test_OversizedHeader() != 0 || Test_LoadGifApi() != 0)
    {
        return 1;
    }

    return 0;
}
