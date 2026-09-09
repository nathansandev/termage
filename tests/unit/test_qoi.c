#include "codec/codec.h"

#include <stdio.h>

#define CHECK(condition)                                                        \
    do                                                                          \
    {                                                                           \
        if (!(condition))                                                       \
        {                                                                       \
            fprintf(stderr, "FAIL: %s:%d: %s\n", __FILE__, __LINE__, #condition); \
            return 1;                                                           \
        }                                                                       \
    } while (0)

static const uint8_t kQoi2x2[] = {
    'q', 'o', 'i', 'f', 0, 0, 0, 2, 0, 0, 0, 2, 4, 0,
    0xFF, 255, 0, 0, 255,
    0xFE, 0, 255, 0,
    0xFE, 0, 0, 255,
    0xC0,
    0, 0, 0, 0, 0, 0, 0, 1,
};

static const uint8_t kQoi4x1[] = {
    'q', 'o', 'i', 'f', 0, 0, 0, 4, 0, 0, 0, 1, 4, 0,
    0xFF, 10, 20, 30, 255,
    0x77,
    0xA5, 0x88,
    0x09,
    0, 0, 0, 0, 0, 0, 0, 1,
};

static const uint8_t kExpected2x2[] = {
    255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 0, 0, 255, 255,
};

static const uint8_t kExpected4x1[] = {
    10, 20, 30, 255, 11, 19, 31, 255, 16, 24, 36, 255, 10, 20, 30, 255,
};

static int CheckQoi(const uint8_t *data, size_t size, uint32_t width,
                    uint32_t height, const uint8_t *expected,
                    size_t expectedSize)
{
    Image *image = NULL;

    CHECK(Qoi_Decode(NULL, data, size, &image) == TERMAGE_STATUS_OK);
    CHECK(image != NULL);
    CHECK(image->width == width);
    CHECK(image->height == height);
    CHECK(image->stride == width * 4u);
    CHECK(memcmp(image->pixels, expected, expectedSize) == 0);
    Image_Destroy(image);

    return 0;
}

static int ExpectQoiDecodeError(const uint8_t *data, size_t size)
{
    Image *image = (Image *)(uintptr_t)1u;

    CHECK(Qoi_Decode(NULL, data, size, &image) == TERMAGE_STATUS_DECODE);
    CHECK(image == (Image *)(uintptr_t)1u);

    return 0;
}

int main(void)
{
    uint8_t badMagic[sizeof kQoi2x2];
    uint8_t zeroWidth[sizeof kQoi2x2];

    CHECK(CheckQoi(kQoi2x2, sizeof kQoi2x2, 2, 2, kExpected2x2,
                   sizeof kExpected2x2) == 0);
    CHECK(CheckQoi(kQoi4x1, sizeof kQoi4x1, 4, 1, kExpected4x1,
                   sizeof kExpected4x1) == 0);

    memcpy(badMagic, kQoi2x2, sizeof badMagic);
    badMagic[0] = 'x';
    CHECK(ExpectQoiDecodeError(badMagic, sizeof badMagic) == 0);

    memcpy(zeroWidth, kQoi2x2, sizeof zeroWidth);
    zeroWidth[7] = 0;
    CHECK(ExpectQoiDecodeError(zeroWidth, sizeof zeroWidth) == 0);
    CHECK(ExpectQoiDecodeError(kQoi2x2, sizeof kQoi2x2 - 1u) == 0);

    return 0;
}
