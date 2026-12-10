#include "codec/codec.h"

#include <stdio.h>
#include <stdlib.h>

#define CHECK(condition)                                                        \
    do                                                                          \
    {                                                                           \
        if (!(condition))                                                       \
        {                                                                       \
            fprintf(stderr, "FAIL: %s:%d: %s\n", __FILE__, __LINE__, #condition); \
            return 1;                                                           \
        }                                                                       \
    } while (0)

static const uint8_t kRgbaGradient[] = {
    0,   0,   0,   0,   50,  0,   32,  64,  100, 0,   64,  128, 150, 0,   96,  192,
    10,  50,  32,  16,  60,  50,  64,  80,  110, 50,  96,  144, 160, 50,  128, 208,
    20,  100, 64,  32,  70,  100, 96,  96,  120, 100, 128, 160, 170, 100, 160, 224,
    30,  150, 96,  48, 80,   150, 128, 112, 130, 150, 160, 176, 180, 150, 192, 240,
};

static const uint8_t kRgbGradient[] = {
    10,  20,  30,  255, 30,  35,  40,  255, 50,  50,  50,  255, 70,  65,  60,  255,
    90,  80,  70,  255, 110, 95,  80,  255, 130, 110, 90,  255, 150, 125, 100, 255,
    15,  27,  39,  255, 35,  42,  49,  255, 55,  57,  59,  255, 75,  72,  69,  255,
    95,  87,  79,  255, 115, 102, 89,  255, 135, 117, 99,  255, 155, 132, 109, 255,
    20,  34,  48,  255, 40,  49,  58,  255, 60,  64,  68,  255, 80,  79,  78,  255,
    100, 94,  88,  255, 120, 109, 98,  255, 140, 124, 108, 255, 160, 139, 118, 255,
    25,  41,  57,  255, 45,  56,  67,  255, 65,  71,  77,  255, 85,  86,  87,  255,
    105, 101, 97,  255, 125, 116, 107, 255, 145, 131, 117, 255, 165, 146, 127, 255,
    30,  48,  66,  255, 50,  63,  76,  255, 70,  78,  86,  255, 90,  93,  96,  255,
    110, 108, 106, 255, 130, 123, 116, 255, 150, 138, 126, 255, 170, 153, 136, 255,
    35,  55,  75,  255, 55,  70,  85,  255, 75,  85,  95,  255, 95,  100, 105, 255,
    115, 115, 115, 255, 135, 130, 125, 255, 155, 145, 135, 255, 175, 160, 145, 255,
};

static const uint8_t kGray[] = {
    0, 0, 0, 255, 127, 127, 127, 255, 255, 255, 255, 255, 64, 64, 64, 255,
    192, 192, 192, 255, 32, 32, 32, 255,
};

static const uint8_t kPaletteOne[] = {
    255, 0, 0, 255, 0, 0, 255, 255, 255, 0, 0, 255, 0, 0, 255, 255,
    0, 0, 255, 255, 255, 0, 0, 255, 0, 0, 255, 255, 255, 0, 0, 255,
    255, 0, 0, 255, 0, 0, 255, 255, 255, 0, 0, 255, 0, 0, 255, 255,
    0, 0, 255, 255, 255, 0, 0, 255, 0, 0, 255, 255, 255, 0, 0, 255,
};

static const uint8_t kPaletteFour[] = {
    255, 0, 0, 0, 0, 255, 0, 85, 0, 0, 255, 170, 255, 255, 0, 255,
    255, 255, 0, 255, 0, 0, 255, 170, 0, 255, 0, 85, 255, 0, 0, 0,
};

static const uint8_t kGray16[] = {
    0, 0, 0, 255, 18, 18, 18, 255, 171, 171, 171, 255, 255, 255, 255, 255,
};

static const uint8_t kAdam7Rgba[] = {
    0, 0, 0, 255, 20, 10, 5, 235, 40, 20, 10, 215, 60, 30, 15, 195,
    80, 40, 20, 175, 3, 30, 7, 245, 23, 40, 12, 225, 43, 50, 17, 205,
    63, 60, 22, 185, 83, 70, 27, 165, 6, 60, 14, 235, 26, 70, 19, 215,
    46, 80, 24, 195, 66, 90, 29, 175, 86, 100, 34, 155, 9, 90, 21, 225,
    29, 100, 26, 205, 49, 110, 31, 185, 69, 120, 36, 165, 89, 130, 41, 145,
    12, 120, 28, 215, 32, 130, 33, 195, 52, 140, 38, 175, 72, 150, 43, 155,
    92, 160, 48, 135,
};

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

static int CheckFixture(const char *name, uint32_t width, uint32_t height,
                        const uint8_t *expected, size_t expectedSize)
{
    uint8_t *data = NULL;
    size_t size = 0;
    Image *image = NULL;
    termage_status status;

    status = Png_ReadFixture(name, &data, &size);
    CHECK(status == TERMAGE_STATUS_OK);
    status = Png_Decode(NULL, data, size, &image);
    free(data);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(image != NULL);
    CHECK(image->width == width);
    CHECK(image->height == height);
    CHECK(image->stride == width * 4u);
    CHECK(memcmp(image->pixels, expected, expectedSize) == 0);
    Image_Destroy(image);

    return 0;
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

static void Test_RepairIhdrCrc(uint8_t *data)
{
    uint32_t crc = Test_CrcUpdate(0xFFFFFFFFu, data + 12u, 17u);

    Test_WriteU32(data + 29u, ~crc);
}

static int ExpectDecodeError(const uint8_t *data, size_t size)
{
    Image *image = (Image *)(uintptr_t)1u;

    CHECK(Png_Decode(NULL, data, size, &image) == TERMAGE_STATUS_DECODE);
    CHECK(image == (Image *)(uintptr_t)1u);

    return 0;
}

static int TestMalformedPng(void)
{
    static const uint8_t kBadFilter[] = {
        0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A,
        0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44, 0x52,
        0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01,
        0x08, 0x00, 0x00, 0x00, 0x00, 0x3A, 0x7E, 0x9B, 0x55,
        0x00, 0x00, 0x00, 0x0D, 0x49, 0x44, 0x41, 0x54,
        0x78, 0x01, 0x01, 0x02, 0x00, 0xFD, 0xFF, 0x09,
        0x00, 0x00, 0x14, 0x00, 0x0A, 0xD6, 0x73, 0x5A, 0x50,
        0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE,
        0x42, 0x60, 0x82,
    };
    uint8_t *fixture = NULL;
    uint8_t *copy;
    size_t size = 0;

    CHECK(Png_ReadFixture("gray.png", &fixture, &size) == TERMAGE_STATUS_OK);
    copy = malloc(size);
    CHECK(copy != NULL);

    memcpy(copy, fixture, size);
    copy[0] = 0;
    CHECK(ExpectDecodeError(copy, size) == 0);

    memcpy(copy, fixture, size);
    CHECK(ExpectDecodeError(copy, size - 1u) == 0);

    memcpy(copy, fixture, size);
    copy[size - 1u] ^= 1u;
    CHECK(ExpectDecodeError(copy, size) == 0);

    memcpy(copy, fixture, size);
    Test_WriteU32(copy + 16u, 0u);
    Test_RepairIhdrCrc(copy);
    CHECK(ExpectDecodeError(copy, size) == 0);

    memcpy(copy, fixture, size);
    Test_WriteU32(copy + 16u, 20000u);
    Test_RepairIhdrCrc(copy);
    CHECK(ExpectDecodeError(copy, size) == 0);

    memcpy(copy, fixture, size);
    Test_WriteU32(copy + 16u, 16384u);
    Test_WriteU32(copy + 20u, 16384u);
    Test_RepairIhdrCrc(copy);
    CHECK(ExpectDecodeError(copy, size) == 0);

    CHECK(ExpectDecodeError(kBadFilter, sizeof kBadFilter) == 0);
    CHECK(ExpectDecodeError(fixture, 20u) == 0);

    free(copy);
    free(fixture);

    return 0;
}

int main(void)
{
    CHECK(CheckFixture("rgba_gradient.png", 4, 4, kRgbaGradient,
                       sizeof kRgbaGradient) == 0);
    CHECK(CheckFixture("rgb_gradient.png", 8, 6, kRgbGradient,
                       sizeof kRgbGradient) == 0);
    CHECK(CheckFixture("gray.png", 3, 2, kGray, sizeof kGray) == 0);
    CHECK(CheckFixture("palette1.png", 4, 4, kPaletteOne,
                       sizeof kPaletteOne) == 0);
    CHECK(CheckFixture("palette4_trns.png", 4, 2, kPaletteFour,
                       sizeof kPaletteFour) == 0);
    CHECK(CheckFixture("gray16.png", 2, 2, kGray16, sizeof kGray16) == 0);
    CHECK(CheckFixture("adam7_rgba.png", 5, 5, kAdam7Rgba,
                       sizeof kAdam7Rgba) == 0);
    CHECK(TestMalformedPng() == 0);

    return 0;
}
