#include "codec/codec.h"
#include "codec/jpeg_backend.h"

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

typedef enum TestPixelKind
{
    TestPixelKind_LossyGradient,
    TestPixelKind_Grayscale
} TestPixelKind;

static const uint8_t k_onePixel[] = {17, 34, 50, 255};

static const char *const k_fixturePrefixes[] = {
    "tests/fixtures/jpeg/",
    "../tests/fixtures/jpeg/",
    "../../tests/fixtures/jpeg/",
};

static const char *const k_fixtureNames[] = {
    "baseline_gradient.jpg",
    "progressive.jpg",
    "grayscale_4x4.jpg",
    "one_by_one.jpg",
    "truncated.jpg",
    "corrupt.jpg",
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

static uint8_t Test_SourcePixel(TestPixelKind kind, uint32_t x, uint32_t y,
                                size_t channel)
{
    if (kind == TestPixelKind_LossyGradient)
    {
        switch (channel)
        {
        case 0u:
            return (uint8_t)(x * 30u);
        case 1u:
            return (uint8_t)(y * 40u);
        case 2u:
            return 128u;
        default:
            return 255u;
        }
    }

    switch (channel)
    {
    case 0u:
    case 1u:
    case 2u:
        return (uint8_t)(x * 64u + y * 16u);
    default:
        return 255u;
    }
}

static bool Test_MatchesLossy(const Image *image, uint32_t width,
                              uint32_t height, TestPixelKind kind)
{
    int tolerance = strcmp(Jpeg_Backend_Name(), "system") == 0 ? 8 : 3;
    size_t pixelCount = (size_t)width * (size_t)height;
    size_t pixelIndex;

    for (pixelIndex = 0; pixelIndex < pixelCount; ++pixelIndex)
    {
        uint32_t x = (uint32_t)(pixelIndex % (size_t)width);
        uint32_t y = (uint32_t)(pixelIndex / (size_t)width);
        size_t channel;

        for (channel = 0; channel < 4u; ++channel)
        {
            int actual = image->pixels[pixelIndex * 4u + channel];
            int expected = Test_SourcePixel(kind, x, y, channel);
            int difference = actual - expected;

            if (difference < 0)
            {
                difference = -difference;
            }

            if (difference > tolerance)
            {
                fprintf(stderr,
                        "FAIL: lossy pixel %zu channel %zu: got %d expected %d\n",
                        pixelIndex, channel, actual, expected);
                return false;
            }
        }
    }

    return true;
}

static int Test_CheckFixture(const char *name, uint32_t width, uint32_t height,
                             const uint8_t *expected, size_t expectedSize,
                             TestPixelKind kind, bool lossy)
{
    uint8_t *data = NULL;
    size_t size = 0;
    Image *image = NULL;
    termage_status status;
    int result = 1;

    status = Test_ReadFixture(name, &data, &size);
    TEST_CHECK(status == TERMAGE_STATUS_OK);

    status = Jpeg_Decode(NULL, data, size, &image);
    TEST_CHECK(status == TERMAGE_STATUS_OK);
    TEST_CHECK(image != NULL);
    TEST_CHECK(image->width == width);
    TEST_CHECK(image->height == height);
    TEST_CHECK(image->stride == width * 4u);

    if (lossy)
    {
        TEST_CHECK(Test_MatchesLossy(image, width, height, kind));
    }
    else
    {
        TEST_CHECK(expected != NULL);
        TEST_CHECK(memcmp(image->pixels, expected, expectedSize) == 0);
    }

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
    status = Jpeg_Decode(NULL, data, size, &image);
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
    termage_status status = Jpeg_Decode(NULL, data, size, &image);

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
    /* SOI + SOF0 claiming 20000x20000 (0x4E20), above STBI_MAX_DIMENSIONS
     * (16384); must be rejected before any scan data is read. */
    static const uint8_t k_oversized[] = {
        0xFF, 0xD8, 0xFF, 0xC0, 0x00, 0x11, 0x08, 0x4E, 0x20, 0x4E, 0x20,
        0x03, 0x01, 0x11, 0x00, 0x02, 0x11, 0x01, 0x03, 0x11, 0x01,
    };

    return Test_ExpectStatus(k_oversized, sizeof k_oversized,
                             TERMAGE_STATUS_DECODE);
}

static int Test_OversizedPixels(void)
{
    /* SOI + SOF0 claiming 16384x16384 (0x4000): within STBI_MAX_DIMENSIONS
     * so the header parses, but 268 MP exceeds TERMAGE_MAX_IMAGE_PIXELS
     * (64 MP); must be rejected by the pre-decode pixel budget check. */
    static const uint8_t k_oversized[] = {
        0xFF, 0xD8, 0xFF, 0xC0, 0x00, 0x11, 0x08, 0x40, 0x00, 0x40, 0x00,
        0x03, 0x01, 0x11, 0x00, 0x02, 0x11, 0x01, 0x03, 0x11, 0x01,
    };

    return Test_ExpectStatus(k_oversized, sizeof k_oversized,
                             TERMAGE_STATUS_DECODE);
}

int main(void)
{
    int fixturesAvailable = Test_FixturesAvailable();

    if (fixturesAvailable == 0)
    {
        puts("SKIP: JPEG fixtures are unavailable");
        return 0;
    }

    if (fixturesAvailable < 0 ||
        Test_CheckFixture("baseline_gradient.jpg", 8, 6, NULL, 0u,
                          TestPixelKind_LossyGradient, true) != 0 ||
        Test_CheckFixture("progressive.jpg", 8, 6, NULL, 0u,
                          TestPixelKind_LossyGradient, true) != 0 ||
        Test_CheckFixture("grayscale_4x4.jpg", 4, 4, NULL, 0u,
                          TestPixelKind_Grayscale, true) != 0 ||
        Test_CheckFixture("one_by_one.jpg", 1, 1, k_onePixel,
                          sizeof k_onePixel, TestPixelKind_LossyGradient,
                          false) != 0 ||
        Test_CheckMalformedFixture("truncated.jpg") != 0 ||
        Test_CheckMalformedFixture("corrupt.jpg") != 0 ||
        Test_ExpectStatus(NULL, 0u, TERMAGE_STATUS_DECODE) != 0 ||
        Test_ExpectStatus(NULL, 1u, TERMAGE_STATUS_INVALID_ARGUMENT) != 0 ||
        Test_OversizedHeader() != 0 ||
        Test_OversizedPixels() != 0)
    {
        return 1;
    }

    return 0;
}
