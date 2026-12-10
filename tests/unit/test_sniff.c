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

typedef termage_status (*Test_LoaderFn)(termage_context *context,
                                        const void *data, size_t size,
                                        termage_image **image);

/* Valid 2x2 QOI image (no golden/qoi fixtures exist). */
static const uint8_t k_qoi2x2[] = {
    'q', 'o', 'i', 'f', 0, 0, 0, 2, 0, 0, 0, 2, 4, 0,
    0xFF, 255, 0, 0, 255,
    0xFE, 0, 255, 0,
    0xFE, 0, 0, 255,
    0xC0,
    0, 0, 0, 0, 0, 0, 0, 1,
};

static const char *const k_fixturePrefixes[] = {
    "tests/fixtures/",
    "../tests/fixtures/",
    "../../tests/fixtures/",
};

static const char *const k_fixtureNames[] = {
    "png/rgba_gradient.png",
    "png/rgb_gradient.png",
    "jpeg/baseline_gradient.jpg",
    "jpeg/one_by_one.jpg",
    "webp/lossy_gradient.webp",
    "webp/one_pixel_lossless.webp",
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

static int Test_LoadOk(Test_LoaderFn loader, const uint8_t *data, size_t size,
                       uint32_t width, uint32_t height)
{
    termage_image *image = NULL;
    termage_status status;
    int result = 1;

    status = loader(NULL, data, size, &image);
    TEST_CHECK(status == TERMAGE_STATUS_OK);
    TEST_CHECK(image != NULL);
    TEST_CHECK(((Image *)image)->width == width);
    TEST_CHECK(((Image *)image)->height == height);
    TEST_CHECK(((Image *)image)->stride == width * 4u);

    result = 0;

cleanup:
    termage_image_destroy(image);
    return result;
}

static int Test_ExpectStatus(Test_LoaderFn loader, const uint8_t *data,
                             size_t size, termage_status expected)
{
    termage_image *image = (termage_image *)(uintptr_t)1u;
    termage_status status = loader(NULL, data, size, &image);

    if (status != expected || image != (termage_image *)(uintptr_t)1u)
    {
        if (image != (termage_image *)(uintptr_t)1u)
        {
            termage_image_destroy(image);
        }

        fprintf(stderr, "FAIL: expected status %d, got %d\n", expected, status);
        return 1;
    }

    return 0;
}

static int Test_LoadFixture(Test_LoaderFn loader, const char *name,
                            uint32_t width, uint32_t height)
{
    uint8_t *data = NULL;
    size_t size = 0;
    termage_status status;
    int result = 1;

    status = Test_ReadFixture(name, &data, &size);
    TEST_CHECK(status == TERMAGE_STATUS_OK);
    TEST_CHECK(Test_LoadOk(loader, data, size, width, height) == 0);

    result = 0;

cleanup:
    free(data);
    return result;
}

static int Test_LoadFileFixture(const char *name, uint32_t width,
                                uint32_t height)
{
    char path[256];
    termage_image *image = NULL;
    size_t prefixIndex;
    int result = 1;

    for (prefixIndex = 0;
         prefixIndex < sizeof k_fixturePrefixes / sizeof k_fixturePrefixes[0];
         ++prefixIndex)
    {
        termage_status status;
        int length = snprintf(path, sizeof path, "%s%s",
                              k_fixturePrefixes[prefixIndex], name);

        if (length < 0 || (size_t)length >= sizeof path)
        {
            return 1;
        }

        status = termage_image_load_file(NULL, path, &image);

        if (status == TERMAGE_STATUS_OK)
        {
            TEST_CHECK(image != NULL);
            TEST_CHECK(((Image *)image)->width == width);
            TEST_CHECK(((Image *)image)->height == height);
            TEST_CHECK(((Image *)image)->stride == width * 4u);
            result = 0;
            termage_image_destroy(image);
            image = NULL;
            return result;
        }

        if (status != TERMAGE_STATUS_IO)
        {
            fprintf(stderr, "FAIL: load_file %s returned %d\n", name, status);
            return 1;
        }
    }

    fprintf(stderr, "FAIL: could not open fixture %s\n", name);
    return 1;

cleanup:
    termage_image_destroy(image);
    return result;
}

int main(void)
{
    static const uint8_t k_gif89a[] = {
        'G', 'I', 'F', '8', '9', 'a', 1, 0, 1, 0, 0, 0, 0,
    };
    static const uint8_t k_gif87a[] = {
        'G', 'I', 'F', '8', '7', 'a', 1, 0, 1, 0, 0, 0, 0,
    };
    static const uint8_t k_garbage[] = {0xDE, 0xAD, 0xBE, 0xEF, 0x00, 0x01};
    static const uint8_t k_webpMinimal[] = {
        'R', 'I', 'F', 'F', 4, 0, 0, 0, 'W', 'E', 'B', 'P'};
    static const uint8_t k_webpTrailing[] = {
        'R', 'I', 'F', 'F', 4, 0, 0, 0, 'W', 'E', 'B', 'P', 0x00};
    static const uint8_t k_webpZeroSize[] = {
        'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'E', 'B', 'P'};
    static const uint8_t k_webpShortSize[] = {
        'R', 'I', 'F', 'F', 5, 0, 0, 0, 'W', 'E', 'B', 'P'};
    static const uint8_t k_webpTruncated[] = {
        'R', 'I', 'F', 'F', 0xFF, 0xFF, 0xFF, 0x7F, 'W', 'E', 'B', 'P'};
    static const uint8_t k_riffNonWebp[] = {
        'R', 'I', 'F', 'F', 4, 0, 0, 0, 'A', 'V', 'I', ' '};
    static const uint8_t k_oneByte[] = {0x89};
    static const uint8_t k_fakePng[] = {
        0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x01, 0x02,
    };
    int fixturesAvailable = Test_FixturesAvailable();

    if (Codec_Sniff(k_webpMinimal, sizeof k_webpMinimal) != ImageFormat_Webp ||
        Codec_Sniff(k_webpTrailing, sizeof k_webpTrailing) != ImageFormat_Webp ||
        Codec_Sniff(k_webpZeroSize, sizeof k_webpZeroSize) !=
            ImageFormat_Unknown ||
        Codec_Sniff(k_webpShortSize, sizeof k_webpShortSize) !=
            ImageFormat_Unknown ||
        Codec_Sniff(k_webpTruncated, sizeof k_webpTruncated) !=
            ImageFormat_Unknown ||
        Codec_Sniff(k_riffNonWebp, sizeof k_riffNonWebp) !=
            ImageFormat_Unknown || Codec_Sniff(NULL, 0u) != ImageFormat_Unknown ||
        Codec_Sniff(k_oneByte, sizeof k_oneByte) != ImageFormat_Unknown)
    {
        fprintf(stderr, "FAIL: RIFF sniff sanity\n");
        return 1;
    }

    /* QOI sniffing + routing (crafted buffer; no golden/qoi fixtures) */
    if (Test_LoadOk(termage_image_load, k_qoi2x2, sizeof k_qoi2x2, 2, 2) != 0)
    {
        return 1;
    }

    /* GIF magic is sniffed and routed to Gif_Decode; truncated headers
     * must report DECODE (not UNSUPPORTED). */
    if (Test_ExpectStatus(termage_image_load, k_gif89a, sizeof k_gif89a,
                          TERMAGE_STATUS_DECODE) != 0 ||
        Test_ExpectStatus(termage_image_load, k_gif87a, sizeof k_gif87a,
                          TERMAGE_STATUS_DECODE) != 0)
    {
        return 1;
    }

    /* Empty and garbage buffers: an unknown image is a decode failure, not an
     * unavailable optional codec. */
    if (Test_ExpectStatus(termage_image_load, NULL, 0u,
                           TERMAGE_STATUS_DECODE) != 0 ||
        Test_ExpectStatus(termage_image_load, k_garbage, sizeof k_garbage,
                           TERMAGE_STATUS_DECODE) != 0 ||
        Test_ExpectStatus(termage_image_load, k_webpMinimal,
                          sizeof k_webpMinimal, TERMAGE_STATUS_DECODE) != 0 ||
        Test_ExpectStatus(termage_image_load, k_webpZeroSize,
                          sizeof k_webpZeroSize, TERMAGE_STATUS_DECODE) != 0 ||
        Test_ExpectStatus(termage_image_load, k_webpTruncated,
                          sizeof k_webpTruncated, TERMAGE_STATUS_DECODE) != 0)
    {
        return 1;
    }

    /* PNG magic sniffs OK, then the decoder rejects the payload -> DECODE. */
    if (Test_ExpectStatus(termage_image_load, k_fakePng, sizeof k_fakePng,
                          TERMAGE_STATUS_DECODE) != 0)
    {
        return 1;
    }

    /* Explicit loaders do not sniff: garbage -> DECODE. */
    if (Test_ExpectStatus(termage_image_load_jpeg, k_garbage,
                          sizeof k_garbage, TERMAGE_STATUS_DECODE) != 0 ||
        Test_ExpectStatus(termage_image_load_webp, k_garbage,
                          sizeof k_garbage, TERMAGE_STATUS_DECODE) != 0)
    {
        return 1;
    }

    /* NULL out-param is rejected before sniffing, like the decoders. */
    if (termage_image_load(NULL, k_qoi2x2, sizeof k_qoi2x2, NULL) !=
        TERMAGE_STATUS_INVALID_ARGUMENT)
    {
        return 1;
    }

    if (fixturesAvailable == 0)
    {
        puts("SKIP: golden fixtures are unavailable");
        return 0;
    }

    if (fixturesAvailable < 0 ||
        Test_LoadFixture(termage_image_load, "png/rgba_gradient.png", 4, 4) !=
            0 ||
        Test_LoadFixture(termage_image_load, "png/rgb_gradient.png", 8, 6) !=
            0 ||
        Test_LoadFixture(termage_image_load, "jpeg/baseline_gradient.jpg", 8,
                         6) != 0 ||
        Test_LoadFixture(termage_image_load, "jpeg/one_by_one.jpg", 1, 1) !=
            0 ||
        Test_LoadFixture(termage_image_load, "webp/lossy_gradient.webp", 8,
                         6) != 0 ||
        Test_LoadFixture(termage_image_load, "webp/one_pixel_lossless.webp", 1,
                         1) != 0 ||
        Test_LoadFixture(termage_image_load_jpeg, "jpeg/baseline_gradient.jpg",
                         8, 6) != 0 ||
        Test_LoadFixture(termage_image_load_webp, "webp/lossy_gradient.webp",
                         8, 6) != 0 ||
        Test_LoadFileFixture("png/rgba_gradient.png", 4, 4) != 0 ||
        Test_LoadFileFixture("jpeg/baseline_gradient.jpg", 8, 6) != 0 ||
        Test_LoadFileFixture("webp/lossy_gradient.webp", 8, 6) != 0)
    {
        return 1;
    }

    return 0;
}
