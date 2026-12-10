#define _POSIX_C_SOURCE 200809L

#include "codec/codec.h"
#include "codec/exif.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TEST_CHECK(condition)                                                     \
    do                                                                            \
    {                                                                             \
        if (!(condition))                                                         \
        {                                                                         \
            fprintf(stderr, "FAIL: %s:%d: %s\n", __FILE__, __LINE__,            \
                    #condition);                                                 \
            return 1;                                                             \
        }                                                                         \
    } while (0)

static const char *const k_fixturePrefixes[] = {
    "tests/fixtures/jpeg/",
    "../tests/fixtures/jpeg/",
    "../../tests/fixtures/jpeg/",
    "../../../tests/fixtures/jpeg/",
};

/* Build a header-only JPEG with a single IFD0 Orientation SHORT. The SOS
 * marker ends header scanning; no entropy payload is required for the EXIF
 * parser. littleEndian selects II vs MM TIFF byte order. */
static size_t Test_BuildJpegExif(uint8_t *out, size_t capacity, int orientation,
                                 int littleEndian)
{
    static const uint8_t k_prefixLe[] = {
        0xFF, 0xD8, 0xFF, 0xE1, 0x00, 0x22, 'E',  'x',  'i',  'f',  0x00, 0x00,
        'I',  'I',  0x2A, 0x00, 0x08, 0x00, 0x00, 0x00, 0x01, 0x00, 0x12, 0x01,
        0x03, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0xFF, 0xDA, 0x00, 0x02,
    };
    static const uint8_t k_prefixBe[] = {
        0xFF, 0xD8, 0xFF, 0xE1, 0x00, 0x22, 'E',  'x',  'i',  'f',  0x00, 0x00,
        'M',  'M',  0x00, 0x2A, 0x00, 0x00, 0x00, 0x08, 0x00, 0x01, 0x01, 0x12,
        0x00, 0x03, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0xFF, 0xDA, 0x00, 0x02,
    };
    const uint8_t *prefix = littleEndian != 0 ? k_prefixLe : k_prefixBe;
    size_t size = sizeof k_prefixLe;

    if (capacity < size || orientation < 0 || orientation > 0xFFFF)
    {
        return 0u;
    }

    memcpy(out, prefix, size);

    if (littleEndian != 0)
    {
        out[30] = (uint8_t)(orientation & 0xFF);
        out[31] = (uint8_t)((orientation >> 8) & 0xFF);
        out[32] = 0u;
        out[33] = 0u;
    }
    else
    {
        out[30] = (uint8_t)((orientation >> 8) & 0xFF);
        out[31] = (uint8_t)(orientation & 0xFF);
        out[32] = 0u;
        out[33] = 0u;
    }

    return size;
}

static termage_status Test_ReadFixture(const char *name, uint8_t **data,
                                       size_t *size)
{
    char path[256];
    size_t prefixIndex;

    for (prefixIndex = 0u;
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

static int Test_Parser(void)
{
    uint8_t buffer[64];
    size_t size;
    int orientation;

    /* All eight valid orientation tags, little- and big-endian. */
    for (orientation = 1; orientation <= 8; ++orientation)
    {
        size = Test_BuildJpegExif(buffer, sizeof buffer, orientation, 1);
        TEST_CHECK(size != 0u);
        TEST_CHECK(Exif_ReadJpegOrientation(buffer, size) == orientation);

        size = Test_BuildJpegExif(buffer, sizeof buffer, orientation, 0);
        TEST_CHECK(size != 0u);
        TEST_CHECK(Exif_ReadJpegOrientation(buffer, size) == orientation);
    }

    /* Invalid orientation values and foreign/truncated APP1 are no-ops. */
    size = Test_BuildJpegExif(buffer, sizeof buffer, 0, 1);
    TEST_CHECK(Exif_ReadJpegOrientation(buffer, size) == 1);
    size = Test_BuildJpegExif(buffer, sizeof buffer, 9, 1);
    TEST_CHECK(Exif_ReadJpegOrientation(buffer, size) == 1);

    {
        static const uint8_t k_notExif[] = {
            0xFF, 0xD8, 0xFF, 0xE1, 0x00, 0x08, 'n',  'o',  't',
            'E',  'x',  'i',  'f',  0xFF, 0xDA, 0x00, 0x02};
        static const uint8_t k_truncated[] = {
            0xFF, 0xD8, 0xFF, 0xE1, 0x00, 0x22, 'E', 'x', 'i', 'f', 0x00};
        static const uint8_t k_noApp1[] = {0xFF, 0xD8, 0xFF, 0xDA, 0x00, 0x02};

        TEST_CHECK(Exif_ReadJpegOrientation(k_notExif, sizeof k_notExif) == 1);
        TEST_CHECK(Exif_ReadJpegOrientation(k_truncated, sizeof k_truncated) ==
                   1);
        TEST_CHECK(Exif_ReadJpegOrientation(k_noApp1, sizeof k_noApp1) == 1);
        TEST_CHECK(Exif_ReadJpegOrientation(NULL, 0u) == 1);
        TEST_CHECK(Exif_ReadJpegOrientation(buffer, 1u) == 1);
    }

    return 0;
}

static int Test_Transform(void)
{
    /* Destination R channel for a 2x3 source whose R values are 1..6 in
     * row-major order. Matches the EXIF orientation 1–8 geometry. */
    static const uint8_t k_expected[8][6] = {
        {1, 2, 3, 4, 5, 6}, /* 1: identity (no copy) */
        {2, 1, 4, 3, 6, 5}, /* 2: mirror horizontal */
        {6, 5, 4, 3, 2, 1}, /* 3: rotate 180 */
        {5, 6, 3, 4, 1, 2}, /* 4: mirror vertical */
        {1, 3, 5, 2, 4, 6}, /* 5: transpose */
        {5, 3, 1, 6, 4, 2}, /* 6: rotate 90 CW */
        {6, 4, 2, 5, 3, 1}, /* 7: transverse */
        {2, 4, 6, 1, 3, 5}, /* 8: rotate 90 CCW */
    };
    uint8_t source[2u * 3u * 4u];
    uint8_t *oriented;
    uint32_t width;
    uint32_t height;
    uint32_t orientation;

    for (orientation = 1u; orientation <= 8u; ++orientation)
    {
        uint32_t x;
        uint32_t y;

        for (y = 0u; y < 3u; ++y)
        {
            for (x = 0u; x < 2u; ++x)
            {
                size_t offset = ((size_t)y * 2u + x) * 4u;
                uint8_t value = (uint8_t)(y * 2u + x + 1u);

                source[offset] = value;
                source[offset + 1u] = 0u;
                source[offset + 2u] = 0u;
                source[offset + 3u] = 255u;
            }
        }

        oriented = NULL;
        width = 0u;
        height = 0u;
        TEST_CHECK(Exif_TransformRgba(source, 2u, 3u, (int)orientation,
                                      &oriented, &width, &height) ==
                   TERMAGE_STATUS_OK);

        if (orientation == 1u)
        {
            TEST_CHECK(oriented == NULL);
            TEST_CHECK(width == 2u && height == 3u);
            continue;
        }

        TEST_CHECK(oriented != NULL);
        TEST_CHECK(width == (orientation >= 5u ? 3u : 2u));
        TEST_CHECK(height == (orientation >= 5u ? 2u : 3u));

        for (y = 0u; y < height; ++y)
        {
            for (x = 0u; x < width; ++x)
            {
                size_t offset = ((size_t)y * width + x) * 4u;
                uint8_t expected =
                    k_expected[orientation - 1u][(size_t)y * width + x];

                TEST_CHECK(oriented[offset] == expected);
                TEST_CHECK(oriented[offset + 3u] == 255u);
            }
        }

        free(oriented);
    }

    /* Out-of-range orientation is a no-op transform. */
    oriented = NULL;
    width = 99u;
    height = 99u;
    TEST_CHECK(Exif_TransformRgba(source, 2u, 3u, 0, &oriented, &width,
                                  &height) == TERMAGE_STATUS_OK);
    TEST_CHECK(oriented == NULL);
    TEST_CHECK(width == 2u && height == 3u);

    return 0;
}

static void Test_RestoreExifEnv(char *saved)
{
    if (saved != NULL)
    {
        setenv("TERMAGE_EXIF", saved, 1);
        free(saved);
    }
    else
    {
        unsetenv("TERMAGE_EXIF");
    }
}

static int Test_EnvKnob(void)
{
    const char *previous = getenv("TERMAGE_EXIF");
    char *saved = NULL;

    if (previous != NULL)
    {
        saved = strdup(previous);

        if (saved == NULL)
        {
            return 1;
        }
    }

    unsetenv("TERMAGE_EXIF");
    if (!Exif_IsEnabled())
    {
        fprintf(stderr, "FAIL: %s:%d: default TERMAGE_EXIF enabled\n", __FILE__,
                __LINE__);
        Test_RestoreExifEnv(saved);
        return 1;
    }

    setenv("TERMAGE_EXIF", "on", 1);
    if (!Exif_IsEnabled())
    {
        fprintf(stderr, "FAIL: %s:%d: TERMAGE_EXIF=on\n", __FILE__, __LINE__);
        Test_RestoreExifEnv(saved);
        return 1;
    }

    setenv("TERMAGE_EXIF", "OFF", 1);
    if (Exif_IsEnabled())
    {
        fprintf(stderr, "FAIL: %s:%d: TERMAGE_EXIF=OFF\n", __FILE__, __LINE__);
        Test_RestoreExifEnv(saved);
        return 1;
    }

    setenv("TERMAGE_EXIF", "off", 1);
    if (Exif_IsEnabled())
    {
        fprintf(stderr, "FAIL: %s:%d: TERMAGE_EXIF=off\n", __FILE__, __LINE__);
        Test_RestoreExifEnv(saved);
        return 1;
    }

    setenv("TERMAGE_EXIF", "Off", 1);
    if (Exif_IsEnabled())
    {
        fprintf(stderr, "FAIL: %s:%d: TERMAGE_EXIF=Off\n", __FILE__, __LINE__);
        Test_RestoreExifEnv(saved);
        return 1;
    }

    /* Invalid values keep the default (enabled). */
    setenv("TERMAGE_EXIF", "maybe", 1);
    if (!Exif_IsEnabled())
    {
        fprintf(stderr, "FAIL: %s:%d: invalid TERMAGE_EXIF stays on\n",
                __FILE__, __LINE__);
        Test_RestoreExifEnv(saved);
        return 1;
    }

    setenv("TERMAGE_EXIF", "", 1);
    if (!Exif_IsEnabled())
    {
        fprintf(stderr, "FAIL: %s:%d: empty TERMAGE_EXIF stays on\n", __FILE__,
                __LINE__);
        Test_RestoreExifEnv(saved);
        return 1;
    }

    Test_RestoreExifEnv(saved);
    return 0;
}

static int Test_DecodeOrientation(void)
{
    uint8_t *jpeg = NULL;
    uint8_t *withExif = NULL;
    size_t jpegSize = 0u;
    Image *image = NULL;
    termage_status status;
    uint8_t app1[64];
    size_t app1Size;
    const char *previous = getenv("TERMAGE_EXIF");
    char *saved = NULL;
    int result = 1;
    int envTouched = 0;

    if (previous != NULL)
    {
        saved = strdup(previous);

        if (saved == NULL)
        {
            return 1;
        }
    }

    status = Test_ReadFixture("baseline_gradient.jpg", &jpeg, &jpegSize);

    if (status == TERMAGE_STATUS_IO)
    {
        /* Fixtures unavailable (unusual out-of-tree layout): skip the
         * end-to-end path; pure synthetic coverage above still ran. */
        free(saved);
        return 0;
    }

    if (status != TERMAGE_STATUS_OK || jpegSize < 2u || jpeg[0] != 0xFFu ||
        jpeg[1] != 0xD8u)
    {
        fprintf(stderr, "FAIL: baseline_gradient.jpg unreadable or not JPEG\n");
        free(jpeg);
        free(saved);
        return 1;
    }

    /* baseline_gradient.jpg is 8x6. Orientation 6 rotates to 6x8. */
    app1Size = Test_BuildJpegExif(app1, sizeof app1, 6, 1);

    if (app1Size < 4u)
    {
        fprintf(stderr, "FAIL: could not build synthetic EXIF APP1\n");
        free(jpeg);
        free(saved);
        return 1;
    }

    /* APP1 segment after SOI is 36 bytes (FF E1 + length + body). */
    withExif = (uint8_t *)malloc(jpegSize + 36u);

    if (withExif == NULL)
    {
        free(jpeg);
        free(saved);
        return 1;
    }

    memcpy(withExif, jpeg, 2u);
    memcpy(withExif + 2u, app1 + 2u, 36u);
    memcpy(withExif + 38u, jpeg + 2u, jpegSize - 2u);

    unsetenv("TERMAGE_EXIF");
    envTouched = 1;
    status = Jpeg_Decode(NULL, withExif, jpegSize + 36u, &image);

    if (status != TERMAGE_STATUS_OK || image == NULL)
    {
        fprintf(stderr, "FAIL: oriented JPEG decode failed: %s\n",
                termage_status_string(status));
        goto cleanup;
    }

    if (image->width != 6u || image->height != 8u)
    {
        fprintf(stderr,
                "FAIL: expected oriented 6x8, got %ux%u (TERMAGE_EXIF default "
                "on)\n",
                image->width, image->height);
        goto cleanup;
    }

    Image_Destroy(image);
    image = NULL;

    setenv("TERMAGE_EXIF", "off", 1);
    status = Jpeg_Decode(NULL, withExif, jpegSize + 36u, &image);

    if (status != TERMAGE_STATUS_OK || image == NULL)
    {
        fprintf(stderr, "FAIL: EXIF-off JPEG decode failed: %s\n",
                termage_status_string(status));
        goto cleanup;
    }

    if (image->width != 8u || image->height != 6u)
    {
        fprintf(stderr,
                "FAIL: expected stored 8x6 with TERMAGE_EXIF=off, got %ux%u\n",
                image->width, image->height);
        goto cleanup;
    }

    result = 0;

cleanup:
    Image_Destroy(image);
    free(withExif);
    free(jpeg);

    if (envTouched != 0)
    {
        if (saved != NULL)
        {
            setenv("TERMAGE_EXIF", saved, 1);
        }
        else
        {
            unsetenv("TERMAGE_EXIF");
        }
    }

    free(saved);
    return result;
}

int main(void)
{
    if (Test_Parser() != 0 || Test_Transform() != 0 || Test_EnvKnob() != 0 ||
        Test_DecodeOrientation() != 0)
    {
        return 1;
    }

    return 0;
}
