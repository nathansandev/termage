#include "core.h"
#include "geometry.h"
#include "codec/codec.h"
#include "base64.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(cond)                                                                                \
    do                                                                                             \
    {                                                                                              \
        if (!(cond))                                                                               \
        {                                                                                          \
            fprintf(stderr, "FAIL: %s:%d: %s\n", __FILE__, __LINE__, #cond);                       \
            return 1;                                                                              \
        }                                                                                          \
    } while (0)

typedef struct Capture
{
    uint8_t *data;
    size_t capacity;
    size_t count;
    int calls;
} Capture;

static int CaptureWrite(void *userData, const void *data, size_t size)
{
    Capture *capture = userData;
    uint8_t *grown;

    if (size > 0 && data == NULL)
    {
        return 1;
    }

    if (capture->count + size > capture->capacity)
    {
        size_t need = capture->count + size;
        size_t cap = capture->capacity == 0 ? 256 : capture->capacity;

        while (cap < need)
        {
            cap *= 2;
        }

        grown = realloc(capture->data, cap);

        if (grown == NULL)
        {
            return 1;
        }

        capture->data = grown;
        capture->capacity = cap;
    }

    if (size > 0)
    {
        memcpy(capture->data + capture->count, data, size);
        capture->count += size;
    }

    capture->calls += 1;
    return 0;
}

static int CaptureContains(const Capture *capture, const void *needle, size_t needleSize)
{
    size_t i;

    if (needleSize == 0 || needleSize > capture->count)
    {
        return 0;
    }

    for (i = 0; i + needleSize <= capture->count; ++i)
    {
        if (memcmp(capture->data + i, needle, needleSize) == 0)
        {
            return 1;
        }
    }

    return 0;
}

static int CaptureContainsCString(const Capture *capture, const char *text)
{
    return CaptureContains(capture, text, strlen(text));
}

static size_t CaptureCountCString(const Capture *capture, const char *text)
{
    size_t textSize = strlen(text);
    size_t count = 0U;
    size_t offset = 0U;

    while (textSize > 0U && offset + textSize <= capture->count)
    {
        if (memcmp(capture->data + offset, text, textSize) == 0)
        {
            count += 1U;
            offset += textSize;
        }
        else
        {
            offset += 1U;
        }
    }

    return count;
}

static void CaptureClear(Capture *capture)
{
    capture->count = 0;
    capture->calls = 0;
}

static void CaptureFree(Capture *capture)
{
    free(capture->data);
    capture->data = NULL;
    capture->capacity = 0;
    capture->count = 0;
    capture->calls = 0;
}

/* Tiny RFC 4648 decoder for extracting the OSC payload. */
static int B64Decode(const uint8_t *in, size_t inSize, uint8_t **outData, size_t *outSize)
{
    static const int8_t s_dec[256] = {
        -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
        -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, 62,
        -1, -1, -1, 63, 52, 53, 54, 55, 56, 57, 58, 59, 60, 61, -1, -1, -1, -1, -1, -1, -1, 0,
        1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22,
        23, 24, 25, -1, -1, -1, -1, -1, -1, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38,
        39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, -1, -1, -1, -1, -1, -1, -1, -1, -1,
        -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
        -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
        -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
        -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
        -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
        -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1};
    size_t i;
    size_t o = 0;
    uint8_t *buf;
    int pad = 0;

    *outData = NULL;
    *outSize = 0;

    if (inSize == 0 || (inSize % 4U) != 0U)
    {
        return -1;
    }

    buf = malloc((inSize / 4U) * 3U);

    if (buf == NULL)
    {
        return -1;
    }

    for (i = 0; i < inSize; i += 4U)
    {
        int a = s_dec[in[i]];
        int b = s_dec[in[i + 1U]];
        int c;
        int d;
        uint32_t triple;

        if (in[i + 2U] == (uint8_t)'=')
        {
            c = 0;
            pad = 2;
        }
        else
        {
            c = s_dec[in[i + 2U]];
        }

        if (in[i + 3U] == (uint8_t)'=')
        {
            d = 0;
            pad = (pad == 0) ? 1 : pad;
        }
        else
        {
            d = s_dec[in[i + 3U]];
        }

        if (a < 0 || b < 0 || c < 0 || d < 0)
        {
            free(buf);
            return -1;
        }

        triple = ((uint32_t)a << 18U) | ((uint32_t)b << 12U) | ((uint32_t)c << 6U) | (uint32_t)d;
        buf[o++] = (uint8_t)((triple >> 16U) & 0xFFU);

        if (pad < 2)
        {
            buf[o++] = (uint8_t)((triple >> 8U) & 0xFFU);
        }

        if (pad < 1)
        {
            buf[o++] = (uint8_t)(triple & 0xFFU);
        }
    }

    *outData = buf;
    *outSize = o;
    return 0;
}

static int ReadGolden(const char *name, uint8_t **data, size_t *size)
{
    static const char *const k_prefixes[] = {"tests/fixtures/", "../tests/fixtures/",
                                             "../../tests/fixtures/"};
    char path[256];
    size_t index;

    for (index = 0U; index < sizeof k_prefixes / sizeof k_prefixes[0]; ++index)
    {
        int length = snprintf(path, sizeof path, "%s%s", k_prefixes[index], name);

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

static int FindPayload(const Capture *capture, const uint8_t **b64Start, size_t *b64Len)
{
    /* Locate ":BASE64\x1b\\" inside the OSC. */
    size_t i;
    const uint8_t *data = capture->data;
    size_t count = capture->count;

    for (i = 0; i + 1U < count; ++i)
    {
        if (data[i] == (uint8_t)':')
        {
            size_t start = i + 1U;
            size_t end;

            /* Find ST terminator ESC \ */
            for (end = start; end + 1U < count; ++end)
            {
                if (data[end] == 0x1Bu && data[end + 1U] == (uint8_t)'\\')
                {
                    *b64Start = data + start;
                    *b64Len = end - start;
                    return 0;
                }
            }
        }
    }

    return -1;
}

static int ParseDeclaredSize(const Capture *capture, uint32_t *sizeOut)
{
    static const char k_prefix[] = "size=";
    size_t prefixLength = sizeof k_prefix - 1U;
    size_t index;

    if (sizeOut == NULL)
    {
        return -1;
    }

    for (index = 0U; index + prefixLength < capture->count; ++index)
    {
        if (memcmp(capture->data + index, k_prefix, prefixLength) == 0)
        {
            size_t cursor = index + prefixLength;
            uint32_t value = 0U;
            int haveDigit = 0;

            while (cursor < capture->count && capture->data[cursor] >= '0' &&
                   capture->data[cursor] <= '9')
            {
                uint32_t digit = (uint32_t)(capture->data[cursor] - (uint8_t)'0');

                if (value > (UINT32_MAX - digit) / 10U)
                {
                    return -1;
                }

                value = value * 10U + digit;
                haveDigit = 1;
                cursor += 1U;
            }

            if (haveDigit)
            {
                *sizeOut = value;
                return 0;
            }
        }
    }

    return -1;
}

static int TestDrawEmitsAndRoundTrips(void)
{
    termage_config config;
    termage_context *context = NULL;
    termage_image *image = NULL;
    termage_placement placement;
    Capture capture;
    const BackendVTable *vtable;
    Context *ctx;
    Image *img;
    termage_status status;
    /* 2x2 solid colors. */
    uint8_t pixels[2 * 2 * 4] = {
        255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 0, 255,
    };
    const uint8_t *b64 = NULL;
    size_t b64Len = 0;
    uint8_t *pngBytes = NULL;
    size_t pngSize = 0;
    Image *decoded = NULL;
    Image *expected = NULL;
    uint32_t y;
    uint32_t declaredSize = 0U;

    memset(&capture, 0, sizeof capture);
    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.write_fn = CaptureWrite;
    config.write_user_data = &capture;
    config.protocol_override = (int)TERMAGE_PROTOCOL_ITERM2;
    config.background_rgba = 0xFF000000u;

    CHECK(termage_context_create(&context, &config) == TERMAGE_STATUS_OK);

    status = termage_image_create_rgba(context, pixels, 2, 2, 8, &image);
    CHECK(status == TERMAGE_STATUS_OK);

    memset(&placement, 0, sizeof placement);
    placement.cols = 4;
    placement.rows = 2;
    placement.preserve_aspect = 0; /* fill exactly, outWpx/outHpx from cells */
    placement.halign = -1;
    placement.valign = -1;

    vtable = Iterm2_GetVTable();
    CHECK(vtable != NULL);
    CHECK(vtable->protocol == TERMAGE_PROTOCOL_ITERM2);
    CHECK(vtable->Draw != NULL);

    ctx = (Context *)context;
    img = (Image *)image;
    status = vtable->Draw(ctx, img, &placement);
    CHECK(status == TERMAGE_STATUS_OK);

    status = termage_flush(context);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(capture.count > 0);

    CHECK(CaptureContainsCString(&capture, "\x1b]1337;File="));
    CHECK(CaptureContainsCString(&capture, "inline=1"));
    CHECK(CaptureContainsCString(&capture, "width=4;height=2;"));
    CHECK(CaptureContainsCString(&capture, "name=termage"));
    CHECK(CaptureContainsCString(&capture, "preserveAspectRatio=0"));

    /* Must end the OSC with ST (ESC \), not BEL. No trailing CUP. */
    CHECK(capture.count >= 2);
    CHECK(capture.data[capture.count - 2U] == 0x1Bu);
    CHECK(capture.data[capture.count - 1U] == (uint8_t)'\\');
    CHECK(!CaptureContainsCString(&capture, "\x1b["));

    CHECK(FindPayload(&capture, &b64, &b64Len) == 0);
    CHECK(ParseDeclaredSize(&capture, &declaredSize) == 0);
    CHECK(b64Len >= 4);
    /* Base64 alphabet starts with plausible chars (PNG encodes to many). */
    CHECK((b64[0] >= 'A' && b64[0] <= 'Z') || (b64[0] >= 'a' && b64[0] <= 'z') ||
          (b64[0] >= '0' && b64[0] <= '9') || b64[0] == '+' || b64[0] == '/');

    CHECK(B64Decode(b64, b64Len, &pngBytes, &pngSize) == 0);
    CHECK(declaredSize == pngSize);
    CHECK(pngSize > 8);
    CHECK(pngBytes[0] == 0x89u && pngBytes[1] == 0x50u);

    status = Png_Decode(NULL, pngBytes, pngSize, &decoded);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(decoded != NULL);

    /* Expected scaled image: default cell 8x16, 4*8 x 2*16 = 32x32. */
    status = Scale_BoxTo(img, 32, 32, &expected);
    CHECK(status == TERMAGE_STATUS_OK);
    Composite_OverBg(expected, 0xFF000000u);

    CHECK(decoded->width == expected->width);
    CHECK(decoded->height == expected->height);

    for (y = 0; y < expected->height; ++y)
    {
        const uint8_t *a = expected->pixels + (size_t)y * (size_t)expected->stride;
        const uint8_t *b = decoded->pixels + (size_t)y * (size_t)decoded->stride;

        CHECK(memcmp(a, b, (size_t)expected->width * 4U) == 0);
    }

    CaptureClear(&capture);
    Buffer_Clear(&ctx->emitBuffer);
    placement.cols = 10U;
    placement.rows = 10U;
    ctx->windowPixelWidth = 101U;
    ctx->windowPixelHeight = 101U;
    ctx->windowGridCols = 10U;
    ctx->windowGridRows = 10U;
    CHECK(vtable->Draw(ctx, img, &placement) == TERMAGE_STATUS_OK);
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);
    CHECK(CaptureContainsCString(&capture, "width=10;height=10;"));

    Image_Destroy(expected);
    Image_Destroy(decoded);
    free(pngBytes);

    /* ST terminator present somewhere (ESC \). */
    CHECK(CaptureContains(&capture, "\x1b\\", 2));
    CHECK(!CaptureContainsCString(&capture, "part="));

    CaptureClear(&capture);
    termage_image_destroy(image);
    termage_context_destroy(context);
    CaptureFree(&capture);
    return 0;
}

static int TestDrawNullImage(void)
{
    termage_config config;
    termage_context *context = NULL;
    Capture capture;
    const BackendVTable *vtable;
    Context *ctx;
    termage_placement placement;
    termage_status status;

    memset(&capture, 0, sizeof capture);
    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.write_fn = CaptureWrite;
    config.write_user_data = &capture;
    config.protocol_override = (int)TERMAGE_PROTOCOL_ITERM2;

    CHECK(termage_context_create(&context, &config) == TERMAGE_STATUS_OK);

    memset(&placement, 0, sizeof placement);
    placement.cols = 4;
    placement.rows = 2;
    placement.preserve_aspect = 1;

    vtable = Iterm2_GetVTable();
    ctx = (Context *)context;
    status = vtable->Draw(ctx, NULL, &placement);
    CHECK(status == TERMAGE_STATUS_INVALID_ARGUMENT);
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);
    CHECK(capture.count == 0);

    termage_context_destroy(context);
    CaptureFree(&capture);
    return 0;
}

static int TestOriginalBytePassthrough(void)
{
    static const struct
    {
        const char *path;
        ImageFormat format;
        int passthrough;
    } k_cases[] = {{"png/rgb_gradient.png", ImageFormat_Png, 1},
                   {"jpeg/one_by_one.jpg", ImageFormat_Jpeg, 1},
                   {"gif/basic.gif", ImageFormat_Gif, 0},
                   {"webp/one_pixel_lossless.webp", ImageFormat_Webp, 0}};
    termage_config config;
    termage_context *context = NULL;
    termage_placement placement;
    Capture capture;
    size_t index;

    memset(&capture, 0, sizeof capture);
    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.write_fn = CaptureWrite;
    config.write_user_data = &capture;
    config.protocol_override = (int)TERMAGE_PROTOCOL_ITERM2;

    CHECK(termage_context_create(&context, &config) == TERMAGE_STATUS_OK);

    memset(&placement, 0, sizeof placement);
    placement.cols = 0U;
    placement.rows = 0U;
    placement.preserve_aspect = 1;
    placement.halign = -1;
    placement.valign = -1;

    for (index = 0U; index < sizeof k_cases / sizeof k_cases[0]; ++index)
    {
        uint8_t *source = NULL;
        size_t sourceSize = 0U;
        termage_image *image = NULL;
        const uint8_t *b64 = NULL;
        size_t b64Size = 0U;
        uint8_t *encoded = NULL;
        size_t encodedSize = 0U;
        Image *internal;

        CHECK(ReadGolden(k_cases[index].path, &source, &sourceSize) == 0);
        CHECK(termage_image_load(context, source, sourceSize, &image) == TERMAGE_STATUS_OK);
        internal = (Image *)image;
        CHECK(internal->sourceFormat == k_cases[index].format);
        CHECK(internal->sourceBytes != source);
        CHECK(internal->sourceSize == sourceSize);
        CHECK(internal->sourcePath == NULL);

        CaptureClear(&capture);
        CHECK(termage_draw(context, image, &placement) == TERMAGE_STATUS_OK);
        CHECK(termage_flush(context) == TERMAGE_STATUS_OK);
        CHECK(FindPayload(&capture, &b64, &b64Size) == 0);
        CHECK(B64Decode(b64, b64Size, &encoded, &encodedSize) == 0);
        if (k_cases[index].passthrough != 0)
        {
            CHECK(encodedSize == sourceSize);
            CHECK(memcmp(encoded, source, sourceSize) == 0);
        }
        else
        {
            CHECK(encodedSize >= 8U);
            CHECK(encoded[0] == 0x89U && encoded[1] == 0x50U && encoded[2] == 0x4EU &&
                  encoded[3] == 0x47U);
        }

        free(encoded);
        termage_image_destroy(image);
        free(source);
    }

    termage_context_destroy(context);
    CaptureFree(&capture);
    return 0;
}

static int TestSvgIsNotPassthrough(void)
{
    static const uint8_t k_svg[] =
        "\xEF\xBB\xBF<?xml version=\"1.0\"?>"
        "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"2\" height=\"1\">"
        "<rect width=\"2\" height=\"1\" fill=\"#ff0000\"/></svg>";
    termage_config config;
    termage_context *context = NULL;
    termage_image *image = NULL;
    termage_placement placement;
    Capture capture;
    const uint8_t *b64 = NULL;
    size_t b64Size = 0U;
    uint8_t *encoded = NULL;
    size_t encodedSize = 0U;
    termage_status status;

    memset(&capture, 0, sizeof capture);
    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.write_fn = CaptureWrite;
    config.write_user_data = &capture;
    config.protocol_override = (int)TERMAGE_PROTOCOL_ITERM2;

    CHECK(termage_context_create(&context, &config) == TERMAGE_STATUS_OK);

    status = termage_image_load(context, k_svg, sizeof k_svg - 1U, &image);

    if (status == TERMAGE_STATUS_UNSUPPORTED)
    {
        fputs("SKIP: SVG runtime is disabled or unavailable\n", stderr);
        termage_context_destroy(context);
        CaptureFree(&capture);
#if defined(TERMAGE_SVG_EXPECT_RUNTIME)
        return 77;
#else
        return 0;
#endif
    }

    CHECK(status == TERMAGE_STATUS_OK);
    memset(&placement, 0, sizeof placement);
    placement.cols = 2U;
    placement.rows = 1U;
    placement.preserve_aspect = 1;
    placement.halign = -1;
    placement.valign = -1;

    CHECK(termage_draw(context, image, &placement) == TERMAGE_STATUS_OK);
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);
    CHECK(FindPayload(&capture, &b64, &b64Size) == 0);
    CHECK(B64Decode(b64, b64Size, &encoded, &encodedSize) == 0);
    CHECK(encodedSize >= 8U);
    CHECK(encoded[0] == 0x89U && encoded[1] == 0x50U && encoded[2] == 0x4EU && encoded[3] == 0x47U);
    CHECK(memcmp(encoded, k_svg, sizeof k_svg - 1U) != 0);

    free(encoded);
    termage_image_destroy(image);
    termage_context_destroy(context);
    CaptureFree(&capture);
    return 0;
}

static int TestTransformedAndUnsupportedFallback(void)
{
    uint8_t *source = NULL;
    size_t sourceSize = 0U;
    uint8_t *encoded = NULL;
    size_t encodedSize = 0U;
    const uint8_t *b64 = NULL;
    size_t b64Size = 0U;
    termage_config config;
    termage_context *context = NULL;
    termage_image *image = NULL;
    termage_placement placement;
    Capture capture;
    Context *ctx;
    const BackendVTable *vtable;

    memset(&capture, 0, sizeof capture);
    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.write_fn = CaptureWrite;
    config.write_user_data = &capture;
    config.protocol_override = (int)TERMAGE_PROTOCOL_ITERM2;
    CHECK(termage_context_create(&context, &config) == TERMAGE_STATUS_OK);
    CHECK(ReadGolden("png/rgb_gradient.png", &source, &sourceSize) == 0);
    CHECK(termage_image_load(context, source, sourceSize, &image) == TERMAGE_STATUS_OK);

    memset(&placement, 0, sizeof placement);
    placement.cols = 7U;
    placement.rows = 5U;
    placement.preserve_aspect = 0;
    placement.halign = -1;
    placement.valign = -1;
    CHECK(termage_draw(context, image, &placement) == TERMAGE_STATUS_OK);
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);
    CHECK(FindPayload(&capture, &b64, &b64Size) == 0);
    CHECK(B64Decode(b64, b64Size, &encoded, &encodedSize) == 0);
    CHECK(encodedSize >= 8U);
    CHECK(encoded[0] == 0x89U && encoded[1] == 0x50U && encoded[2] == 0x4EU && encoded[3] == 0x47U);
    free(encoded);
    encoded = NULL;
    CaptureClear(&capture);

    ctx = (Context *)context;
    vtable = Iterm2_GetVTable();
    ctx->capabilities.iterm2Inline = false;
    memset(&placement, 0, sizeof placement);
    placement.preserve_aspect = 1;
    placement.halign = -1;
    placement.valign = -1;
    CHECK(vtable->Draw(ctx, (const Image *)image, &placement) == TERMAGE_STATUS_OK);
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);
    CHECK(FindPayload(&capture, &b64, &b64Size) == 0);
    CHECK(B64Decode(b64, b64Size, &encoded, &encodedSize) == 0);
    CHECK(encodedSize >= 8U);
    CHECK(encoded[0] == 0x89U && encoded[1] == 0x50U && encoded[2] == 0x4EU && encoded[3] == 0x47U);

    free(encoded);
    free(source);
    termage_image_destroy(image);
    termage_context_destroy(context);
    CaptureFree(&capture);
    return 0;
}

static int TestOversizedRetainedSourceFallback(void)
{
    const size_t oversizedSize = (size_t)TERMAGE_WRITER_MAX_PACKET_BYTES;
    uint8_t *source = NULL;
    uint8_t *oversized = NULL;
    size_t sourceSize = 0U;
    const uint8_t *b64 = NULL;
    size_t b64Size = 0U;
    uint8_t *encoded = NULL;
    size_t encodedSize = 0U;
    termage_config config;
    termage_context *context = NULL;
    termage_image *image = NULL;
    termage_placement placement;
    Capture capture;
    Image *internal;

    memset(&capture, 0, sizeof capture);
    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.write_fn = CaptureWrite;
    config.write_user_data = &capture;
    config.protocol_override = (int)TERMAGE_PROTOCOL_ITERM2;
    config.background_rgba = 0xFF000000u;
    CHECK(termage_context_create(&context, &config) == TERMAGE_STATUS_OK);
    CHECK(ReadGolden("png/rgb_gradient.png", &source, &sourceSize) == 0);
    CHECK(termage_image_load(context, source, sourceSize, &image) == TERMAGE_STATUS_OK);
    internal = (Image *)image;
    oversized = malloc(oversizedSize);
    CHECK(oversized != NULL);
    memset(oversized, 0xA5, oversizedSize);
    free(internal->sourceBytes);
    internal->sourceBytes = oversized;
    internal->sourceSize = oversizedSize;
    internal->sourceFormat = ImageFormat_Png;
    oversized = NULL;

    memset(&placement, 0, sizeof placement);
    placement.preserve_aspect = 1;
    placement.halign = -1;
    placement.valign = -1;
    CHECK(termage_draw(context, image, &placement) == TERMAGE_STATUS_OK);
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);
    CHECK(CaptureCountCString(&capture, "\x1b]1337;File=") == 1U);
    CHECK(FindPayload(&capture, &b64, &b64Size) == 0);
    CHECK(B64Decode(b64, b64Size, &encoded, &encodedSize) == 0);
    CHECK(encodedSize >= 8U);
    CHECK(encoded[0] == 0x89U && encoded[1] == 0x50U && encoded[2] == 0x4EU && encoded[3] == 0x47U);
    CHECK(capture.count >= 2U);
    CHECK(capture.data[capture.count - 2U] == 0x1BU);
    CHECK(capture.data[capture.count - 1U] == (uint8_t)'\\');
    CHECK(!CaptureContainsCString(&capture, "part="));

    free(encoded);
    free(source);
    termage_image_destroy(image);
    termage_context_destroy(context);
    CaptureFree(&capture);
    free(oversized);
    return 0;
}

static int TestPreparedSessionReuse(void)
{
    static const uint8_t pixels[2U * 2U * 4U] = {255U, 0U, 0U,   255U, 0U,   255U, 0U, 255U,
                                                 0U,   0U, 255U, 255U, 255U, 255U, 0U, 255U};
    termage_config config;
    termage_context *publicContext = NULL;
    termage_animation *publicAnimation = NULL;
    termage_placement placement;
    Capture capture;
    Context *context;
    uint8_t *pngAddress;
    uint8_t *base64Address;
    uint64_t nextDue = 0U;

    memset(&capture, 0, sizeof capture);
    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.write_fn = CaptureWrite;
    config.write_user_data = &capture;
    config.protocol_override = (int)TERMAGE_PROTOCOL_ITERM2;
    config.background_rgba = 0xFF000000u;
    CHECK(termage_context_create(&publicContext, &config) == TERMAGE_STATUS_OK);
    context = (Context *)publicContext;
    context->metricsExact = true;
    context->metrics.cell_width_px = 8U;
    context->metrics.cell_height_px = 16U;
    context->metrics.grid_cols = 80U;
    context->metrics.grid_rows = 24U;
    context->windowPixelWidth = 101U;
    context->windowPixelHeight = 101U;
    context->windowGridCols = 10U;
    context->windowGridRows = 10U;
    context->iterm2PngCompressionLevel = 1;
    CHECK(termage_animation_create(publicContext, &publicAnimation) == TERMAGE_STATUS_OK);
    CHECK(termage_animation_feed_frame(publicAnimation, pixels, 2U, 2U, 8U, 10U) ==
          TERMAGE_STATUS_OK);
    CHECK(termage_animation_feed_frame(publicAnimation, pixels, 2U, 2U, 8U, 10U) ==
          TERMAGE_STATUS_OK);
    memset(&placement, 0, sizeof placement);
    placement.cols = 10U;
    placement.rows = 10U;
    placement.preserve_aspect = 0;
    placement.halign = -1;
    placement.valign = -1;
    CHECK(termage_animation_play(publicAnimation, &placement, 0U, &nextDue) == TERMAGE_STATUS_OK);
    pngAddress = context->iterm2Png.data;
    base64Address = context->iterm2Base64.data;
    CHECK(context->iterm2PngCompressionLevel == 1);
    CHECK(context->iterm2FrameCount == 1U);
    CHECK(termage_animation_tick(publicAnimation, nextDue, &nextDue) == TERMAGE_STATUS_OK);
    CHECK(context->iterm2FrameCount == 2U);
    CHECK(context->iterm2Png.data == pngAddress);
    CHECK(context->iterm2Base64.data == base64Address);
    CHECK(CaptureContainsCString(&capture, "width=10;height=10;"));
    CHECK(CaptureContainsCString(&capture, "preserveAspectRatio=0"));
    CHECK(CaptureCountCString(&capture, "\x1b]1337;File=") == 2U);

    CHECK(termage_animation_stop(publicAnimation) == TERMAGE_STATUS_OK);
    termage_animation_destroy(publicAnimation);
    termage_context_destroy(publicContext);
    CaptureFree(&capture);
    return 0;
}

static uint32_t Iterm2_TestDelayForFps(uint32_t fps)
{
    return (1000U + fps / 2U) / fps;
}

static int TestPreparedSessionSchedulingRates(void)
{
    static const uint32_t kRates[] = {15U, 24U, 30U, 60U};
    static const uint8_t kFrame0[2U * 2U * 4U] = {255U, 0U, 0U, 255U, 255U, 0U, 0U, 255U,
                                                  255U, 0U, 0U, 255U, 255U, 0U, 0U, 255U};
    static const uint8_t kFrame1[2U * 2U * 4U] = {0U, 0U, 255U, 255U, 0U, 0U, 255U, 255U,
                                                  0U, 0U, 255U, 255U, 0U, 0U, 255U, 255U};
    size_t rateIndex;

    for (rateIndex = 0U; rateIndex < sizeof kRates / sizeof kRates[0]; ++rateIndex)
    {
        termage_config config;
        termage_context *publicContext = NULL;
        termage_animation *publicAnimation = NULL;
        termage_placement placement;
        Capture capture;
        Context *context;
        Animation *animation;
        uint64_t nextDue = 0U;
        uint32_t delay = Iterm2_TestDelayForFps(kRates[rateIndex]);
        uint32_t tickIndex;

        memset(&capture, 0, sizeof capture);
        memset(&config, 0, sizeof config);
        config.write_fd = -1;
        config.write_fn = CaptureWrite;
        config.write_user_data = &capture;
        config.protocol_override = (int)TERMAGE_PROTOCOL_ITERM2;
        config.background_rgba = 0xFF000000u;
        CHECK(termage_context_create(&publicContext, &config) == TERMAGE_STATUS_OK);
        context = (Context *)publicContext;
        context->metricsExact = true;
        context->metrics.cell_width_px = 8U;
        context->metrics.cell_height_px = 16U;
        context->metrics.grid_cols = 80U;
        context->metrics.grid_rows = 24U;
        context->iterm2PngCompressionLevel = 1;
        CHECK(termage_animation_create(publicContext, &publicAnimation) == TERMAGE_STATUS_OK);
        animation = (Animation *)publicAnimation;
        CHECK(termage_animation_feed_frame(publicAnimation, kFrame0, 2U, 2U, 8U, delay) ==
              TERMAGE_STATUS_OK);
        CHECK(termage_animation_feed_frame(publicAnimation, kFrame1, 2U, 2U, 8U, delay) ==
              TERMAGE_STATUS_OK);
        memset(&placement, 0, sizeof placement);
        placement.cols = 2U;
        placement.rows = 2U;
        placement.preserve_aspect = 0;
        placement.halign = -1;
        placement.valign = -1;
        CHECK(termage_animation_play(publicAnimation, &placement, 0U, &nextDue) ==
              TERMAGE_STATUS_OK);
        CHECK(nextDue == (uint64_t)delay);
        CHECK(animation->redrawCount == 1U);
        CHECK(context->emitBuffer.count == 0U);
        CHECK(context->writerPendingPacketBytes == 0U);
        CHECK(context->writerWrappedPending.count == 0U);

        for (tickIndex = 0U; tickIndex < 8U; ++tickIndex)
        {
            uint64_t due = nextDue;

            CHECK(termage_animation_tick(publicAnimation, due, &nextDue) == TERMAGE_STATUS_OK);
            CHECK(animation->redrawCount == tickIndex + 2U);
            CHECK(nextDue == due + (uint64_t)delay);
            CHECK(context->emitBuffer.count == 0U);
            CHECK(context->writerPendingPacketBytes == 0U);
            CHECK(context->writerWrappedPending.count == 0U);
        }

        CHECK(termage_animation_stop(publicAnimation) == TERMAGE_STATUS_OK);
        termage_animation_destroy(publicAnimation);
        termage_context_destroy(publicContext);
        CaptureFree(&capture);
    }

    return 0;
}

static int TestAnimatedGifPassthroughGate(void)
{
    uint8_t *source = NULL;
    size_t sourceSize = 0U;
    const uint8_t *b64 = NULL;
    size_t b64Size = 0U;
    uint8_t *encoded = NULL;
    size_t encodedSize = 0U;
    termage_config config;
    termage_context *publicContext = NULL;
    termage_animation *publicAnimation = NULL;
    termage_animation *oversizedAnimation = NULL;
    Context *context;
    Capture capture;
    uint64_t nextDue = 0U;
    uint8_t *oversizedSource = NULL;

    memset(&capture, 0, sizeof capture);
    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.write_fn = CaptureWrite;
    config.write_user_data = &capture;
    config.protocol_override = (int)TERMAGE_PROTOCOL_ITERM2;
    CHECK(termage_context_create(&publicContext, &config) == TERMAGE_STATUS_OK);
    context = (Context *)publicContext;
    context->iterm2GifPassthrough = true;
    CHECK(ReadGolden("gif/animated.gif", &source, &sourceSize) == 0);
    CHECK(termage_animation_load_gif(publicContext, source, sourceSize, &publicAnimation) ==
          TERMAGE_STATUS_OK);
    CHECK(((Animation *)publicAnimation)->sourceBytes != source);
    CHECK(((Animation *)publicAnimation)->sourceSize == sourceSize);
    CHECK(termage_animation_play(publicAnimation, NULL, 0U, &nextDue) == TERMAGE_STATUS_OK);
    CHECK(FindPayload(&capture, &b64, &b64Size) == 0);
    CHECK(B64Decode(b64, b64Size, &encoded, &encodedSize) == 0);
    CHECK(encodedSize == sourceSize);
    CHECK(memcmp(encoded, source, sourceSize) == 0);
    free(encoded);
    encoded = NULL;
    CHECK(CaptureCountCString(&capture, "\x1b]1337;File=") == 1U);

    CHECK(termage_animation_tick(publicAnimation, nextDue, &nextDue) == TERMAGE_STATUS_OK);
    CHECK(CaptureCountCString(&capture, "\x1b]1337;File=") == 1U);

    CHECK(termage_animation_stop(publicAnimation) == TERMAGE_STATUS_OK);
    termage_animation_destroy(publicAnimation);

    CaptureClear(&capture);
    CHECK(termage_animation_load_gif(publicContext, source, sourceSize, &oversizedAnimation) ==
          TERMAGE_STATUS_OK);
    oversizedSource = malloc((size_t)TERMAGE_WRITER_MAX_PACKET_BYTES);
    CHECK(oversizedSource != NULL);
    memset(oversizedSource, 0xA5, (size_t)TERMAGE_WRITER_MAX_PACKET_BYTES);
    free(((Animation *)oversizedAnimation)->sourceBytes);
    ((Animation *)oversizedAnimation)->sourceBytes = oversizedSource;
    ((Animation *)oversizedAnimation)->sourceSize = (size_t)TERMAGE_WRITER_MAX_PACKET_BYTES;
    oversizedSource = NULL;
    CHECK(termage_animation_play(oversizedAnimation, NULL, 0U, &nextDue) == TERMAGE_STATUS_OK);
    CHECK(CaptureCountCString(&capture, "\x1b]1337;File=") == 1U);
    CHECK(FindPayload(&capture, &b64, &b64Size) == 0);
    CHECK(B64Decode(b64, b64Size, &encoded, &encodedSize) == 0);
    CHECK(encodedSize >= 8U);
    CHECK(encoded[0] == 0x89U && encoded[1] == 0x50U && encoded[2] == 0x4EU && encoded[3] == 0x47U);
    free(encoded);
    encoded = NULL;
    CHECK(termage_animation_stop(oversizedAnimation) == TERMAGE_STATUS_OK);
    termage_animation_destroy(oversizedAnimation);

    termage_context_destroy(publicContext);
    free(source);
    free(oversizedSource);
    CaptureFree(&capture);
    return 0;
}

static int TestClearRegion(void)
{
    termage_config config;
    termage_context *context = NULL;
    Capture capture;
    const BackendVTable *vtable;
    Context *ctx;
    termage_status status;

    memset(&capture, 0, sizeof capture);
    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.write_fn = CaptureWrite;
    config.write_user_data = &capture;
    config.protocol_override = (int)TERMAGE_PROTOCOL_ITERM2;

    CHECK(termage_context_create(&context, &config) == TERMAGE_STATUS_OK);

    vtable = Iterm2_GetVTable();
    ctx = (Context *)context;
    status = vtable->ClearRegion(ctx, 5, 3, 10, 2);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);

    CHECK(CaptureContainsCString(&capture, "\x1b[3;5H"));
    CHECK(CaptureContainsCString(&capture, "\x1b[10X"));
    CHECK(CaptureContainsCString(&capture, "\x1b[4;5H"));

    CaptureClear(&capture);
    status = vtable->ClearScreen(ctx);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);
    CHECK(CaptureContainsCString(&capture, "\x1b[2J"));
    CHECK(CaptureContainsCString(&capture, "\x1b[H"));

    status = vtable->DeleteAll(ctx);
    CHECK(status == TERMAGE_STATUS_OK);

    termage_context_destroy(context);
    CaptureFree(&capture);
    return 0;
}

int main(void)
{
    if (TestDrawEmitsAndRoundTrips() != 0)
    {
        return 1;
    }

    if (TestDrawNullImage() != 0)
    {
        return 1;
    }

    if (TestOriginalBytePassthrough() != 0)
    {
        return 1;
    }

    if (TestSvgIsNotPassthrough() != 0)
    {
        return 1;
    }

    if (TestTransformedAndUnsupportedFallback() != 0)
    {
        return 1;
    }

    if (TestOversizedRetainedSourceFallback() != 0)
    {
        return 1;
    }

    if (TestPreparedSessionReuse() != 0)
    {
        return 1;
    }

    if (TestPreparedSessionSchedulingRates() != 0)
    {
        return 1;
    }

    if (TestAnimatedGifPassthroughGate() != 0)
    {
        return 1;
    }

    if (TestClearRegion() != 0)
    {
        return 1;
    }

    return 0;
}
