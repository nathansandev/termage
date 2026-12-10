#include "codec/codec.h"
#include "codec/webp_backend.h"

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
    TestPixelKind_LossyAlpha
} TestPixelKind;

static const uint8_t k_losslessExact[] = {
    3,   11,  19,  255, 34,  18,  32,  255, 65,  25,  45,  255, 96,  32,  58,  255,
    127, 39,  71,  255, 158, 46,  84,  255, 189, 53,  97,  255, 220, 60,  110, 255,
    20,  40,  24,  255, 51,  47,  37,  255, 82,  54,  50,  255, 113, 61,  63,  255,
    144, 68,  76,  255, 175, 75,  89,  255, 206, 82,  102, 255, 237, 89,  115, 255,
    37,  69,  29,  255, 68,  76,  42,  255, 99,  83,  55,  255, 130, 90,  68,  255,
    161, 97,  81,  255, 192, 104, 94,  255, 223, 111, 107, 255, 254, 118, 120, 255,
    54,  98,  34,  255, 85,  105, 47,  255, 116, 112, 60,  255, 147, 119, 73, 255,
    178, 126, 86,  255, 209, 133, 99,  255, 240, 140, 112, 255, 15,  147, 125, 255,
    71,  127, 39,  255, 102, 134, 52,  255, 133, 141, 65,  255, 164, 148, 78, 255,
    195, 155, 91,  255, 226, 162, 104, 255, 1,   169, 117, 255, 32,  176, 130, 255,
    88,  156, 44,  255, 119, 163, 57,  255, 150, 170, 70,  255, 181, 177, 83, 255,
    212, 184, 96,  255, 243, 191, 109, 255, 18,  198, 122, 255, 49,  205, 135, 255,
};

static const uint8_t k_onePixel[] = {12, 34, 56, 255};

static const char *const k_fixturePrefixes[] = {
    "tests/fixtures/webp/",
    "../tests/fixtures/webp/",
    "../../tests/fixtures/webp/",
};

static const char *const k_fixtureNames[] = {
    "lossy_gradient.webp",
    "lossless_exact.webp",
    "lossy_alpha.webp",
    "one_pixel_lossless.webp",
    "truncated.webp",
    "corrupt.webp",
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
            return (uint8_t)(64u + x * 4u + y * 2u);
        case 1u:
            return (uint8_t)(96u + x * 3u + y * 4u);
        case 2u:
            return (uint8_t)(128u + x * 2u + y * 3u);
        default:
            return 255u;
        }
    }

    switch (channel)
    {
    case 0u:
        return (uint8_t)(80u + x * 4u + y * 3u);
    case 1u:
        return (uint8_t)(100u + x * 3u + y * 4u);
    case 2u:
        return (uint8_t)(120u + x * 2u + y * 3u);
    default:
        return (uint8_t)(192u + x * 8u + y * 4u);
    }
}

static bool Test_MatchesLossy(const Image *image, uint32_t width,
                              uint32_t height, TestPixelKind kind)
{
    int tolerance = strcmp(Webp_Backend_Name(), "system") == 0 ? 8 : 3;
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

    status = Webp_Decode(NULL, data, size, &image);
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
    status = Webp_Decode(NULL, data, size, &image);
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
    termage_status status = Webp_Decode(NULL, data, size, &image);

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
    static const uint8_t k_oversized[] = {
        'R', 'I', 'F', 'F', 22, 0, 0, 0, 'W', 'E', 'B', 'P',
        'V', 'P', '8', 'X', 10, 0, 0, 0, 2, 0, 0, 0,
        0x1F, 0x4E, 0, 0x1F, 0x4E, 0,
    };

    return Test_ExpectStatus(k_oversized, sizeof k_oversized,
                             TERMAGE_STATUS_DECODE);
}

int main(void)
{
    int fixturesAvailable = Test_FixturesAvailable();

    if (fixturesAvailable == 0)
    {
        puts("SKIP: WebP fixtures are unavailable");
        return 0;
    }

    if (fixturesAvailable < 0 ||
        Test_CheckFixture("lossy_gradient.webp", 8, 6, NULL, 0u,
                          TestPixelKind_LossyGradient, true) != 0 ||
        Test_CheckFixture("lossless_exact.webp", 8, 6, k_losslessExact,
                          sizeof k_losslessExact, TestPixelKind_LossyGradient,
                          false) != 0 ||
        Test_CheckFixture("lossy_alpha.webp", 4, 4, NULL, 0u,
                          TestPixelKind_LossyAlpha, true) != 0 ||
        Test_CheckFixture("one_pixel_lossless.webp", 1, 1, k_onePixel,
                          sizeof k_onePixel, TestPixelKind_LossyGradient, false) !=
            0 ||
        Test_CheckMalformedFixture("truncated.webp") != 0 ||
        Test_CheckMalformedFixture("corrupt.webp") != 0 ||
        Test_ExpectStatus(NULL, 0u, TERMAGE_STATUS_DECODE) != 0 ||
        Test_ExpectStatus(NULL, 1u, TERMAGE_STATUS_INVALID_ARGUMENT) != 0 ||
        Test_OversizedHeader() != 0)
    {
        return 1;
    }

    return 0;
}
