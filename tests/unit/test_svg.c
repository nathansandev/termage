#include "codec/codec.h"
#include "codec/codec_svg.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(condition)                                                        \
    do                                                                          \
    {                                                                           \
        if (!(condition))                                                       \
        {                                                                       \
            fprintf(stderr, "FAIL: %s:%d: %s\n", __FILE__, __LINE__,          \
                    #condition);                                               \
            return 1;                                                           \
        }                                                                       \
    } while (0)

static int ReadFixture(const char *name, uint8_t **data, size_t *size)
{
    static const char *const kPrefixes[] = {
        "tests/fixtures/", "../tests/fixtures/", "../../tests/fixtures/"};
    char path[256];
    size_t index;

    for (index = 0U; index < sizeof kPrefixes / sizeof kPrefixes[0]; ++index)
    {
        int length = snprintf(path, sizeof path, "%s%s", kPrefixes[index],
                              name);

        if (length < 0 || (size_t)length >= sizeof path)
        {
            return -1;
        }

        if (File_Read(path, data, size) == TERMAGE_STATUS_OK)
        {
            return 0;
        }
    }

    return -1;
}

static int TestConversion(void)
{
    uint32_t sourceWords[3] = {0xFF1E140AU, 0x80402010U, 0x000000FFU};
    uint8_t output[12] = {0};
    static const uint8_t expected[] = {
        30U, 20U, 10U, 255U,
        128U, 64U, 32U, 128U,
        0U, 0U, 0U, 0U};

    CHECK(Svg_ConvertArgb32ToRgba((const uint8_t *)sourceWords,
                                  (uint32_t)sizeof sourceWords, output, 3U,
                                  1U));
    CHECK(memcmp(output, expected, sizeof expected) == 0);
    CHECK(!Svg_ConvertArgb32ToRgba(NULL, 12U, output, 3U, 1U));
    CHECK(!Svg_ConvertArgb32ToRgba((const uint8_t *)sourceWords, 8U, output,
                                   3U, 1U));
    return 0;
}

static int TestSniff(void)
{
    static const uint8_t kXmlSvg[] =
        "\xEF\xBB\xBF \t\n<?xml version=\"1.0\"?>\n<svg width=\"1\" height=\"1\"/>";
    static const uint8_t kDoctypeSvg[] =
        "<!DOCTYPE svg [<!ENTITY marker \"a>b\">]>\n<svg/>";
    static const uint8_t kNotSvg[] = "text before <svg width=\"1\"/>";
    static const uint8_t kSvgLikeName[] = "<svgile width=\"1\" height=\"1\"/>";
    uint8_t tooLate[1024U + 8U];

    memset(tooLate, ' ', sizeof tooLate);
    memcpy(tooLate + 1024U, "<svg/>", 6U);

    CHECK(Codec_Sniff(kXmlSvg, sizeof kXmlSvg - 1U) == ImageFormat_Svg);
    CHECK(Codec_Sniff(kDoctypeSvg, sizeof kDoctypeSvg - 1U) == ImageFormat_Svg);
    CHECK(Codec_Sniff(kNotSvg, sizeof kNotSvg - 1U) == ImageFormat_Unknown);
    CHECK(Codec_Sniff(kSvgLikeName, sizeof kSvgLikeName - 1U) ==
          ImageFormat_Unknown);
    CHECK(Codec_Sniff(tooLate, sizeof tooLate) == ImageFormat_Unknown);
    return 0;
}

static int CheckSvgFailurePreservesOutput(const char *fixture)
{
    uint8_t *data = NULL;
    size_t size = 0U;
    termage_image *image = (termage_image *)(uintptr_t)1U;
    termage_status status;

    if (ReadFixture(fixture, &data, &size) != 0)
    {
        return -1;
    }

    status = termage_image_load(NULL, data, size, &image);
    free(data);

    return status == TERMAGE_STATUS_DECODE &&
                   image == (termage_image *)(uintptr_t)1U
               ? 0
               : -1;
}

static int TestRuntimePipeline(void)
{
    uint8_t *data = NULL;
    size_t size = 0U;
    termage_context *context = NULL;
    termage_image *image = (termage_image *)(uintptr_t)1U;
    termage_image *viewbox = NULL;
    termage_image *malformed = (termage_image *)(uintptr_t)1U;
    termage_status status;
    uint32_t width = 0U;
    uint32_t height = 0U;

    if (ReadFixture("svg/basic.svg", &data, &size) != 0)
    {
        fputs("SKIP: SVG fixtures are unavailable\n", stderr);
        return 0;
    }

    status = termage_image_load(NULL, data, size, &image);

    if (status == TERMAGE_STATUS_UNSUPPORTED)
    {
        fputs("SKIP: SVG runtime is disabled or unavailable\n", stderr);
        CHECK(image == (termage_image *)(uintptr_t)1U);
        free(data);
#if defined(TERMAGE_SVG_EXPECT_RUNTIME)
        return 77;
#else
        return 0;
#endif
    }

    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(image != NULL);
    CHECK(termage_image_get_size(image, &width, &height) == TERMAGE_STATUS_OK);
    CHECK(width == 2U && height == 1U);

    /* The decoded image owns its pixels after the context/runtime goes away. */
    CHECK(termage_context_create(&context, NULL) == TERMAGE_STATUS_OK);
    CHECK(termage_image_load(context, data, size, &viewbox) ==
          TERMAGE_STATUS_OK);
    termage_context_destroy(context);
    context = NULL;
    CHECK(termage_image_get_size(viewbox, &width, &height) ==
          TERMAGE_STATUS_OK);
    CHECK(width == 2U && height == 1U);

    /* Regression: librsvg's Rust-backed GObject types must survive a
     * Context-owned runtime snapshot being destroyed and loaded again. */
    CHECK(termage_context_create(&context, NULL) == TERMAGE_STATUS_OK);
    CHECK(termage_image_load(context, data, size, &malformed) ==
          TERMAGE_STATUS_OK);
    termage_context_destroy(context);
    context = NULL;
    termage_image_destroy(malformed);
    malformed = NULL;

    free(data);
    data = NULL;
    termage_image_destroy(viewbox);
    viewbox = NULL;

    /* A failed decode must not clear or replace an output owned by the caller,
     * including parser rejection and the image-limit rejection. */
    CHECK(CheckSvgFailurePreservesOutput("svg/malformed.svg") == 0);
    CHECK(CheckSvgFailurePreservesOutput("svg/oversized.svg") == 0);

    CHECK(ReadFixture("svg/viewbox.svg", &data, &size) == 0);
    CHECK(termage_image_load(NULL, data, size, &viewbox) == TERMAGE_STATUS_OK);
    CHECK(termage_image_get_size(viewbox, &width, &height) ==
          TERMAGE_STATUS_OK);
    CHECK(width == 3U && height == 2U);

    termage_image_destroy(viewbox);
    termage_image_destroy(image);
    free(data);
    return 0;
}

int main(void)
{
    if (TestConversion() != 0 || TestSniff() != 0)
    {
        return 1;
    }

    return TestRuntimePipeline();
}
