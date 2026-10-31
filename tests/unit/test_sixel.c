#include "core.h"
#include "geometry.h"
#include "quantize.h"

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
    size_t length = strlen(text);
    size_t count = 0U;
    size_t offset = 0U;

    while (length > 0U && offset + length <= capture->count)
    {
        if (memcmp(capture->data + offset, text, length) == 0)
        {
            count += 1U;
            offset += length;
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

static int CaptureStartsWith(const Capture *capture, const char *text)
{
    size_t n = strlen(text);

    if (capture->count < n)
    {
        return 0;
    }

    return memcmp(capture->data, text, n) == 0;
}

static int FindSixelBody(const Capture *capture, size_t *startOut, size_t *endOut)
{
    size_t i;
    size_t start = (size_t)-1;
    size_t end = (size_t)-1;

    for (i = 0; i + 2 < capture->count; ++i)
    {
        if (capture->data[i] == 0x1b && capture->data[i + 1] == 'P')
        {
            size_t j = i + 2;

            while (j < capture->count &&
                   (capture->data[j] == (uint8_t)';' ||
                    (capture->data[j] >= (uint8_t)'0' && capture->data[j] <= (uint8_t)'9')))
            {
                j += 1;
            }

            if (j < capture->count && capture->data[j] == (uint8_t)'q')
            {
                start = i;
                break;
            }
        }
    }

    if (start == (size_t)-1)
    {
        return 0;
    }

    for (i = start + 3; i + 1 < capture->count; ++i)
    {
        if (capture->data[i] == 0x1b && capture->data[i + 1] == '\\')
        {
            end = i + 2;
            break;
        }
    }

    if (end == (size_t)-1)
    {
        return 0;
    }

    *startOut = start;
    *endOut = end;
    return 1;
}

typedef struct DecodedSixel
{
    uint32_t width;
    uint32_t height;
    uint8_t palette[256][3]; /* SIXEL palette values, in 0..100 percent. */
    uint8_t *indices;
} DecodedSixel;

static int DecodeSixelNumber(const Capture *capture, size_t end, size_t *pos, uint32_t *value)
{
    uint32_t result = 0u;
    int haveDigit = 0;

    while (*pos < end && capture->data[*pos] >= (uint8_t)'0' && capture->data[*pos] <= (uint8_t)'9')
    {
        uint32_t digit = (uint32_t)(capture->data[*pos] - (uint8_t)'0');

        if (result > (UINT32_MAX - digit) / 10u)
        {
            return 0;
        }

        result = result * 10u + digit;
        *pos += 1u;
        haveDigit = 1;
    }

    if (!haveDigit)
    {
        return 0;
    }

    *value = result;
    return 1;
}

static int DecodeSixel(const Capture *capture, DecodedSixel *decoded)
{
    size_t start;
    size_t end;
    size_t pos;
    uint32_t raster[4];
    size_t rasterCount = 0u;
    uint32_t x = 0u;
    uint32_t y = 0u;
    uint32_t currentColor = 0u;

    memset(decoded, 0, sizeof *decoded);

    if (!FindSixelBody(capture, &start, &end))
    {
        return 0;
    }

    pos = start + 2u;
    while (pos < end && capture->data[pos] != (uint8_t)'q')
    {
        pos += 1u;
    }

    if (pos >= end || capture->data[pos] != (uint8_t)'q')
    {
        return 0;
    }

    pos += 1u;

    /* The encoder's raster attributes are intentionally simple. Read the
     * four numbers after '"' without relying on a NUL-terminated capture. */
    if (pos >= end || capture->data[pos] != (uint8_t)'"')
    {
        return 0;
    }

    pos += 1u;

    while (pos < end && capture->data[pos] != (uint8_t)'#' && capture->data[pos] != (uint8_t)'\x1b')
    {
        if (capture->data[pos] >= (uint8_t)'0' && capture->data[pos] <= (uint8_t)'9')
        {
            if (rasterCount >= sizeof raster / sizeof raster[0] ||
                !DecodeSixelNumber(capture, end, &pos, &raster[rasterCount]))
            {
                return 0;
            }
            rasterCount += 1u;
        }
        else
        {
            pos += 1u;
        }
    }

    if (rasterCount != 4u || raster[2] == 0u || raster[3] == 0u)
    {
        return 0;
    }

    decoded->width = raster[2];
    decoded->height = raster[3];
    decoded->indices = calloc((size_t)decoded->width * decoded->height, 1u);

    if (decoded->indices == NULL)
    {
        return 0;
    }

    while (pos < end - 2u)
    {
        uint8_t byte = capture->data[pos];

        if (byte == (uint8_t)'#')
        {
            uint32_t color;

            pos += 1u;

            if (!DecodeSixelNumber(capture, end - 2u, &pos, &color) || color >= 256u)
            {
                free(decoded->indices);
                decoded->indices = NULL;
                return 0;
            }

            currentColor = color;

            if (pos < end - 2u && capture->data[pos] == (uint8_t)';')
            {
                uint32_t red;
                uint32_t green;
                uint32_t blue;

                if (pos + 2u >= end - 2u || capture->data[pos + 1u] != '2' ||
                    capture->data[pos + 2u] != ';')
                {
                    free(decoded->indices);
                    decoded->indices = NULL;
                    return 0;
                }

                pos += 3u;

                if (!DecodeSixelNumber(capture, end - 2u, &pos, &red) || pos >= end - 2u ||
                    capture->data[pos] != ';')
                {
                    free(decoded->indices);
                    decoded->indices = NULL;
                    return 0;
                }

                pos += 1u;
                if (!DecodeSixelNumber(capture, end - 2u, &pos, &green) || pos >= end - 2u ||
                    capture->data[pos] != ';')
                {
                    free(decoded->indices);
                    decoded->indices = NULL;
                    return 0;
                }

                pos += 1u;
                if (!DecodeSixelNumber(capture, end - 2u, &pos, &blue) || red > 100u ||
                    green > 100u || blue > 100u)
                {
                    free(decoded->indices);
                    decoded->indices = NULL;
                    return 0;
                }

                decoded->palette[color][0] = (uint8_t)red;
                decoded->palette[color][1] = (uint8_t)green;
                decoded->palette[color][2] = (uint8_t)blue;
            }
            continue;
        }

        if (byte == (uint8_t)'!')
        {
            uint32_t count;
            uint8_t code;
            uint32_t repeat;

            pos += 1u;
            if (!DecodeSixelNumber(capture, end - 2u, &pos, &count) || pos >= end - 2u)
            {
                free(decoded->indices);
                decoded->indices = NULL;
                return 0;
            }

            code = capture->data[pos++];
            if (code < 0x3Fu || code > 0x7Eu)
            {
                free(decoded->indices);
                decoded->indices = NULL;
                return 0;
            }

            for (repeat = 0u; repeat < count; ++repeat)
            {
                uint8_t mask = (uint8_t)(code - 0x3Fu);
                uint32_t bit;

                if (x < decoded->width && currentColor < 256u)
                {
                    for (bit = 0u; bit < 6u && y + bit < decoded->height; ++bit)
                    {
                        if ((mask & (uint8_t)(1u << bit)) != 0u)
                        {
                            decoded->indices[(size_t)(y + bit) * decoded->width + x] =
                                (uint8_t)currentColor;
                        }
                    }
                }
                x += 1u;
            }
            continue;
        }

        if (byte == (uint8_t)'$')
        {
            x = 0u;
            pos += 1u;
            continue;
        }

        if (byte == (uint8_t)'-')
        {
            x = 0u;
            y += 6u;
            pos += 1u;
            continue;
        }

        if (byte >= 0x3Fu && byte <= 0x7Eu)
        {
            uint8_t mask = (uint8_t)(byte - 0x3Fu);
            uint32_t bit;

            if (x < decoded->width && currentColor < 256u)
            {
                for (bit = 0u; bit < 6u && y + bit < decoded->height; ++bit)
                {
                    if ((mask & (uint8_t)(1u << bit)) != 0u)
                    {
                        decoded->indices[(size_t)(y + bit) * decoded->width + x] =
                            (uint8_t)currentColor;
                    }
                }
            }

            x += 1u;
            pos += 1u;
            continue;
        }

        free(decoded->indices);
        decoded->indices = NULL;
        return 0;
    }

    return 1;
}

/* Match Sixel_BandAlignHeight: multiple of 6 at or below height; min 6 when
 * height is 1..5 (one full band of scaled content, not background pad). */
static uint32_t BandAlignHeight(uint32_t height)
{
    if (height == 0u)
    {
        return 0u;
    }

    if (height < 6u)
    {
        return 6u;
    }

    return height - (height % 6u);
}

static uint32_t BandFillHeight(uint32_t height)
{
    uint64_t rounded = ((uint64_t)height + 5u) / 6u * 6u;

    if (rounded > TERMAGE_MAX_IMAGE_DIMENSION)
    {
        return BandAlignHeight(height);
    }

    return (uint32_t)rounded;
}

/* Match Sixel_BandAlignWidth. */
static uint32_t BandAlignWidth(uint32_t width, uint32_t height, uint32_t alignedHeight)
{
    uint64_t scaled;

    if (width == 0u || height == 0u || alignedHeight == 0u)
    {
        return 0u;
    }

    if (alignedHeight == height)
    {
        return width;
    }

    if (alignedHeight > height)
    {
        return width;
    }

    scaled = ((uint64_t)width * (uint64_t)alignedHeight + (uint64_t)height / 2u) / (uint64_t)height;

    if (scaled == 0u)
    {
        return 1u;
    }

    if (scaled > (uint64_t)width)
    {
        return width;
    }

    return (uint32_t)scaled;
}

static int CaptureHasNoTrailingBandLf(const Capture *capture)
{
    size_t sixelStart = 0;
    size_t sixelEnd = 0;

    if (!FindSixelBody(capture, &sixelStart, &sixelEnd))
    {
        return 0;
    }

    if (sixelEnd < 3u)
    {
        return 0;
    }

    /* ST is ESC \; the byte before must not be band LF '-'. */
    return capture->data[sixelEnd - 2] == 0x1b && capture->data[sixelEnd - 1] == (uint8_t)'\\' &&
           capture->data[sixelEnd - 3] != (uint8_t)'-';
}

static size_t CaptureCountBandLf(const Capture *capture)
{
    size_t sixelStart = 0;
    size_t sixelEnd = 0;
    size_t i;
    size_t dashCount = 0;

    if (!FindSixelBody(capture, &sixelStart, &sixelEnd))
    {
        return (size_t)-1;
    }

    for (i = sixelStart; i + 2u < sixelEnd; ++i)
    {
        if (capture->data[i] == (uint8_t)'-')
        {
            dashCount += 1u;
        }
    }

    return dashCount;
}

/* Verify exact stretch keeps the requested content width/height and extends
 * the last palette row to complete the final band, with no trailing '-'.
 * bgRgba defaults to opaque black when 0 (composited like the backend). */
static int VerifySixelDecode(const Capture *capture, const uint8_t *pixels, uint32_t width,
                             uint32_t contentHeight, int dither, uint32_t bgRgba)
{
    DecodedSixel decoded;
    QuantizeResult expected;
    uint8_t *expectedIndices;
    Image *source = NULL;
    Image *scaled = NULL;
    uint8_t *ownedPixels = NULL;
    uint32_t rasterHeight = BandFillHeight(contentHeight);
    uint32_t rasterWidth = width;
    size_t pixelCount;
    size_t index;
    size_t srcBytes;
    int paletteIndex;
    size_t expectedBands;
    size_t expectedDashes;
    termage_status status;

    if (bgRgba == 0u)
    {
        bgRgba = TERMAGE_DEFAULT_BG_RGBA;
    }

    CHECK(rasterWidth >= 1u);
    CHECK(rasterHeight >= 1u);
    CHECK((rasterHeight % 6u) == 0u);

    CHECK(rasterHeight >= contentHeight);
    CHECK(rasterHeight - contentHeight < 6u);

    srcBytes = (size_t)width * 4u * (size_t)contentHeight;
    ownedPixels = malloc(srcBytes);
    CHECK(ownedPixels != NULL);
    memcpy(ownedPixels, pixels, srcBytes);

    status = Image_CreateOwned(&source, ownedPixels, width, contentHeight, width * 4u, false);
    CHECK(status == TERMAGE_STATUS_OK);
    ownedPixels = NULL; /* owned by source */

    status = Scale_BoxTo(source, rasterWidth, contentHeight, &scaled);
    CHECK(status == TERMAGE_STATUS_OK);
    Composite_OverBg(scaled, bgRgba);

    pixelCount = (size_t)rasterWidth * (size_t)rasterHeight;
    expectedIndices = malloc(pixelCount);
    CHECK(expectedIndices != NULL);
    memset(&expected, 0, sizeof expected);
    expected.indices = expectedIndices;
    CHECK(Quantize_Rgba(scaled->pixels, scaled->width, scaled->height, scaled->stride, dither != 0,
                        &expected) == TERMAGE_STATUS_OK);
    for (uint32_t row = contentHeight; row < rasterHeight; ++row)
    {
        memcpy(expectedIndices + (size_t)row * rasterWidth,
               expectedIndices + (size_t)(contentHeight - 1u) * rasterWidth, rasterWidth);
    }
    CHECK(DecodeSixel(capture, &decoded));
    CHECK(decoded.width == rasterWidth);
    CHECK(decoded.height == rasterHeight);
    CHECK((decoded.height % 6u) == 0u);
    CHECK(CaptureHasNoTrailingBandLf(capture));

    expectedBands = (size_t)(rasterHeight / 6u);
    expectedDashes = expectedBands == 0u ? 0u : expectedBands - 1u;
    CHECK(CaptureCountBandLf(capture) == expectedDashes);

    for (paletteIndex = 0; paletteIndex < expected.paletteCount; ++paletteIndex)
    {
        uint8_t red = (uint8_t)(((uint32_t)expected.palette[paletteIndex][0] * 100u + 127u) / 255u);
        uint8_t green =
            (uint8_t)(((uint32_t)expected.palette[paletteIndex][1] * 100u + 127u) / 255u);
        uint8_t blue =
            (uint8_t)(((uint32_t)expected.palette[paletteIndex][2] * 100u + 127u) / 255u);

        CHECK(decoded.palette[paletteIndex][0] == red);
        CHECK(decoded.palette[paletteIndex][1] == green);
        CHECK(decoded.palette[paletteIndex][2] == blue);
    }

    for (index = 0u; index < pixelCount; ++index)
    {
        CHECK(decoded.indices[index] == expectedIndices[index]);
    }

    free(decoded.indices);
    free(expectedIndices);
    Image_Destroy(scaled);
    Image_Destroy(source);
    return 0;
}

static int TestDrawTwoColor(void)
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
    /* 12x6: top 3 rows red, bottom 3 rows blue. */
    uint8_t pixels[12 * 6 * 4];
    uint32_t y;
    uint32_t x;
    size_t sixelStart = 0;
    size_t sixelEnd = 0;
    size_t i;
    int sawSixelChar = 0;

    memset(&capture, 0, sizeof capture);
    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.write_fn = CaptureWrite;
    config.write_user_data = &capture;
    config.protocol_override = (int)TERMAGE_PROTOCOL_SIXEL;
    config.background_rgba = 0xFF000000u;
    config.sixel_dither = 0;

    CHECK(termage_context_create(&context, &config) == TERMAGE_STATUS_OK);

    for (y = 0U; y < 6U; ++y)
    {
        for (x = 0U; x < 12U; ++x)
        {
            size_t o = ((size_t)y * 12U + (size_t)x) * 4U;
            int top = y < 3U;

            pixels[o + 0U] = top ? 255 : 0;
            pixels[o + 1U] = 0;
            pixels[o + 2U] = top ? 0 : 255;
            pixels[o + 3U] = 255;
        }
    }

    status = termage_image_create_rgba(context, pixels, 12, 6, 48, &image);
    CHECK(status == TERMAGE_STATUS_OK);

    memset(&placement, 0, sizeof placement);
    /* Force pixel size 12x6: with default cell 8x16, cols=2 rows=1 and
     * stretch fills 16x16, use preserve_aspect=0 with natural size by
     * setting cols/rows so Place yields 12x6.
     * Natural: image 12x6, cell 8x16 → ceil(12/8)=2 cols, ceil(6/16)=1 row
     * → out box 16x16 with aspect → not 12x6.
     * Stretch cols=0 rows=0 uses natural pixel size as outWpx/outHpx. */
    placement.preserve_aspect = 1;
    placement.halign = -1;
    placement.valign = -1;

    vtable = Sixel_GetVTable();
    CHECK(vtable != NULL);
    CHECK(vtable->protocol == TERMAGE_PROTOCOL_SIXEL);
    CHECK(vtable->Draw != NULL);

    ctx = (Context *)context;
    /* Ensure defaults for metrics so Place is deterministic. */
    ctx->metricsExact = false;
    img = (Image *)image;

    status = vtable->Draw(ctx, img, &placement);
    CHECK(status == TERMAGE_STATUS_OK);

    status = termage_flush(context);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(capture.count > 0);

    /* Find DCS body. With natural placement out size may not be 12x6.
     * Re-draw with explicit pixel-matching placement via stretch into a
     * 12x6 box: cell 1x1 metrics. */
    CaptureClear(&capture);
    Buffer_Clear(&ctx->emitBuffer);

    ctx->metricsExact = true;
    ctx->metrics.cell_width_px = 1;
    ctx->metrics.cell_height_px = 1;
    ctx->metrics.grid_cols = 80;
    ctx->metrics.grid_rows = 24;

    placement.cols = 12;
    placement.rows = 6;
    placement.preserve_aspect = 0;
    placement.halign = -1;
    placement.valign = -1;

    status = vtable->Draw(ctx, img, &placement);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);

    CHECK(FindSixelBody(&capture, &sixelStart, &sixelEnd));
    CHECK(capture.data[sixelStart] == 0x1b);
    CHECK(capture.data[sixelStart + 1] == 'P');
    CHECK(CaptureContainsCString(&capture, "\x1bP0;1q"));

    CHECK(CaptureContainsCString(&capture, "\" 1 ; 1 ; 12 ; 6"));
    CHECK(CaptureContainsCString(&capture, "#0;2;100;0;0"));
    CHECK(CaptureContainsCString(&capture, "#1;2;0;0;100"));

    for (i = sixelStart; i < sixelEnd; ++i)
    {
        uint8_t c = capture.data[i];

        if (c >= 0x3FU && c <= 0x7EU)
        {
            sawSixelChar = 1;
            break;
        }
    }

    CHECK(sawSixelChar == 1);

    /* Ends with ST ESC \ inside the body end. */
    CHECK(capture.data[sixelEnd - 2] == 0x1b);
    CHECK(capture.data[sixelEnd - 1] == '\\');

    /* Single 6-row band: no band LF '-' (never trailing before ST). */
    CHECK(capture.data[sixelEnd - 3] != (uint8_t)'-');
    {
        size_t dashCount = 0;

        for (i = sixelStart; i + 2 < sixelEnd; ++i)
        {
            if (capture.data[i] == (uint8_t)'-')
            {
                dashCount += 1;
            }
        }

        CHECK(dashCount == 0);
    }

    CHECK(VerifySixelDecode(&capture, pixels, 12u, 6u, 0, 0u) == 0);

    CaptureClear(&capture);
    Buffer_Clear(&ctx->emitBuffer);
    ctx->metrics.cell_width_px = 10U;
    ctx->metrics.cell_height_px = 10U;
    ctx->windowPixelWidth = 101U;
    ctx->windowPixelHeight = 101U;
    ctx->windowGridCols = 10U;
    ctx->windowGridRows = 10U;
    placement.cols = 10U;
    placement.rows = 10U;
    CHECK(vtable->Draw(ctx, img, &placement) == TERMAGE_STATUS_OK);
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);
    CHECK(CaptureContainsCString(&capture, "\" 1 ; 1 ; 101 ; 102"));
    CHECK(FindSixelBody(&capture, &sixelStart, &sixelEnd));
    {
        DecodedSixel decoded;
        CHECK(DecodeSixel(&capture, &decoded));
        CHECK(decoded.width == 101U);
        CHECK(decoded.height == 102U);
        CHECK(decoded.height >= 101U);
        CHECK(decoded.height - 101U <= 5U);
        free(decoded.indices);
    }

    /* The public placement has no absolute screen origin. A 2-cell span in a
     * 101px/10-column grid can cover 21px at a nonzero phase, so SIXEL uses
     * the ceil span, then retains its six-row band completion. */
    CaptureClear(&capture);
    Buffer_Clear(&ctx->emitBuffer);
    placement.cols = 2U;
    placement.rows = 1U;
    CHECK(vtable->Draw(ctx, img, &placement) == TERMAGE_STATUS_OK);
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);
    CHECK(CaptureContainsCString(&capture, "\" 1 ; 1 ; 21 ; 12"));
    {
        DecodedSixel decoded;
        CHECK(DecodeSixel(&capture, &decoded));
        CHECK(decoded.width == 21U);
        CHECK(decoded.height == 12U);
        free(decoded.indices);
    }

    /* Draw stays at the caller's cursor. It must not home or park via an
     * absolute CUP; the caller owns any final cursor movement. */
    CHECK(!CaptureContainsCString(&capture, "\x1b[1;1H"));
    CHECK(!CaptureContainsCString(&capture, "\x1b[7;1H"));

    CaptureClear(&capture);
    termage_image_destroy(image);
    termage_context_destroy(context);
    CaptureFree(&capture);
    return 0;
}

static int TestPartialBandAnd1x1(void)
{
    termage_config config;
    termage_context *context = NULL;
    termage_image *image = NULL;
    termage_placement placement;
    Capture capture;
    const BackendVTable *vtable;
    Context *ctx;
    Image *img;
    uint8_t pixels7[4 * 7 * 4];
    uint8_t px1[4] = {255, 128, 0, 255};
    uint32_t y;
    uint32_t x;
    termage_status status;

    memset(&capture, 0, sizeof capture);
    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.write_fn = CaptureWrite;
    config.write_user_data = &capture;
    config.protocol_override = (int)TERMAGE_PROTOCOL_SIXEL;

    CHECK(termage_context_create(&context, &config) == TERMAGE_STATUS_OK);
    vtable = Sixel_GetVTable();
    ctx = (Context *)context;
    ctx->metricsExact = true;
    ctx->metrics.cell_width_px = 1;
    ctx->metrics.cell_height_px = 1;
    ctx->metrics.grid_cols = 80;
    ctx->metrics.grid_rows = 24;

    for (y = 0U; y < 7U; ++y)
    {
        for (x = 0U; x < 4U; ++x)
        {
            size_t o = ((size_t)y * 4U + (size_t)x) * 4U;

            pixels7[o + 0U] = 0;
            pixels7[o + 1U] = 255;
            pixels7[o + 2U] = 0;
            pixels7[o + 3U] = 255;
        }
    }

    status = termage_image_create_rgba(context, pixels7, 4, 7, 16, &image);
    CHECK(status == TERMAGE_STATUS_OK);

    memset(&placement, 0, sizeof placement);
    placement.cols = 4;
    placement.rows = 7;
    placement.preserve_aspect = 0;
    placement.halign = -1;
    placement.valign = -1;

    img = (Image *)image;
    status = vtable->Draw(ctx, img, &placement);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);
    CHECK(CaptureContainsCString(&capture, "\x1bP0;1q"));
    /* The seventh image row remains visible; its palette indices complete
     * the final six-row band without a background-colored strip. */
    CHECK(CaptureContainsCString(&capture, "\" 1 ; 1 ; 4 ; 12"));
    CHECK(CaptureContainsCString(&capture, "\x1b\\"));
    CHECK(CaptureHasNoTrailingBandLf(&capture));
    CHECK(CaptureCountBandLf(&capture) == 1u);
    CHECK(VerifySixelDecode(&capture, pixels7, 4u, 7u, 0, 0u) == 0);

    termage_image_destroy(image);
    image = NULL;
    CaptureClear(&capture);
    Buffer_Clear(&ctx->emitBuffer);

    status = termage_image_create_rgba(context, px1, 1, 1, 4, &image);
    CHECK(status == TERMAGE_STATUS_OK);
    placement.cols = 1;
    placement.rows = 1;
    img = (Image *)image;
    status = vtable->Draw(ctx, img, &placement);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);
    CHECK(CaptureContainsCString(&capture, "\x1bP0;1q"));
    /* Content height 1 → one full band of repeated edge pixels. */
    CHECK(CaptureContainsCString(&capture, "\" 1 ; 1 ; 1 ; 6"));
    CHECK(CaptureContainsCString(&capture, "\x1b\\"));
    CHECK(CaptureHasNoTrailingBandLf(&capture));
    CHECK(CaptureCountBandLf(&capture) == 0u);
    CHECK(VerifySixelDecode(&capture, px1, 1u, 1u, 0, 0u) == 0);

    termage_image_destroy(image);
    termage_context_destroy(context);
    CaptureFree(&capture);
    return 0;
}

static int DrawAndVerify(Context *ctx, const BackendVTable *vtable, Capture *capture,
                         const uint8_t *pixels, uint32_t width, uint32_t height, int dither)
{
    termage_image *image = NULL;
    termage_placement placement;
    termage_status status;
    char rasterAttr[64];
    uint32_t rasterHeight = BandFillHeight(height);
    uint32_t rasterWidth = width;
    int length;

    status = termage_image_create_rgba((termage_context *)ctx, pixels, width, height, width * 4u,
                                       &image);
    CHECK(status == TERMAGE_STATUS_OK);

    memset(&placement, 0, sizeof placement);
    placement.cols = width;
    placement.rows = height;
    placement.halign = -1;
    placement.valign = -1;

    status = vtable->Draw(ctx, (const Image *)image, &placement);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(termage_flush((termage_context *)ctx) == TERMAGE_STATUS_OK);

    length =
        snprintf(rasterAttr, sizeof rasterAttr, "\" 1 ; 1 ; %u ; %u", rasterWidth, rasterHeight);
    CHECK(length > 0 && (size_t)length < sizeof rasterAttr);
    CHECK(CaptureContainsCString(capture, rasterAttr));
    CHECK((rasterHeight % 6u) == 0u);
    CHECK(rasterHeight >= height);
    CHECK(rasterHeight - height < 6u);
    CHECK(VerifySixelDecode(capture, pixels, width, height, dither, 0u) == 0);

    termage_image_destroy(image);
    CaptureClear(capture);
    Buffer_Clear(&ctx->emitBuffer);
    return 0;
}

static int TestEdgeShapesAndPaletteLimit(void)
{
    termage_config config;
    termage_context *context = NULL;
    Capture capture;
    const BackendVTable *vtable;
    Context *ctx;
    uint8_t oneBySeven[7u * 4u];
    uint8_t sevenByOne[7u * 4u];
    uint8_t *twoHundredFiftySix = NULL;
    uint8_t *twoHundredFiftySeven = NULL;
    uint32_t i;

    memset(&capture, 0, sizeof capture);
    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.write_fn = CaptureWrite;
    config.write_user_data = &capture;
    config.protocol_override = (int)TERMAGE_PROTOCOL_SIXEL;
    CHECK(termage_context_create(&context, &config) == TERMAGE_STATUS_OK);

    ctx = (Context *)context;
    ctx->metricsExact = true;
    ctx->metrics.cell_width_px = 1u;
    ctx->metrics.cell_height_px = 1u;
    ctx->metrics.grid_cols = 80u;
    ctx->metrics.grid_rows = 24u;
    vtable = Sixel_GetVTable();

    for (i = 0u; i < 7u; ++i)
    {
        oneBySeven[i * 4u + 0u] = (uint8_t)(i * 31u);
        oneBySeven[i * 4u + 1u] = (uint8_t)(255u - i * 23u);
        oneBySeven[i * 4u + 2u] = (uint8_t)(i * 17u);
        oneBySeven[i * 4u + 3u] = 255u;
        sevenByOne[i * 4u + 0u] = (uint8_t)(255u - i * 29u);
        sevenByOne[i * 4u + 1u] = (uint8_t)(i * 19u);
        sevenByOne[i * 4u + 2u] = (uint8_t)(i * 37u);
        sevenByOne[i * 4u + 3u] = 255u;
    }

    CHECK(DrawAndVerify(ctx, vtable, &capture, oneBySeven, 1u, 7u, 0) == 0);
    CHECK(DrawAndVerify(ctx, vtable, &capture, sevenByOne, 7u, 1u, 0) == 0);

    twoHundredFiftySix = malloc(256u * 4u);
    twoHundredFiftySeven = malloc(257u * 4u);
    CHECK(twoHundredFiftySix != NULL && twoHundredFiftySeven != NULL);

    for (i = 0u; i < 256u; ++i)
    {
        twoHundredFiftySix[i * 4u + 0u] = (uint8_t)i;
        twoHundredFiftySix[i * 4u + 1u] = (uint8_t)i;
        twoHundredFiftySix[i * 4u + 2u] = (uint8_t)i;
        twoHundredFiftySix[i * 4u + 3u] = 255u;
        memcpy(twoHundredFiftySeven + i * 4u, twoHundredFiftySix + i * 4u, 4u);
    }

    /* The 257th color must not fall into the exact-color fast path. */
    twoHundredFiftySeven[256u * 4u + 0u] = 0u;
    twoHundredFiftySeven[256u * 4u + 1u] = 1u;
    twoHundredFiftySeven[256u * 4u + 2u] = 0u;
    twoHundredFiftySeven[256u * 4u + 3u] = 255u;

    CHECK(DrawAndVerify(ctx, vtable, &capture, twoHundredFiftySix, 256u, 1u, 0) == 0);
    CHECK(DrawAndVerify(ctx, vtable, &capture, twoHundredFiftySeven, 257u, 1u, 0) == 0);

    /* Exercise the opt-in Floyd–Steinberg path through the same decode-back
     * verifier; the height also spans a partial final SIXEL band. */
    ctx->sixelDither = 1;
    {
        uint8_t ditherPixels[9u * 7u * 4u];
        uint32_t y;
        uint32_t x;

        for (y = 0u; y < 7u; ++y)
        {
            for (x = 0u; x < 9u; ++x)
            {
                size_t offset = ((size_t)y * 9u + x) * 4u;
                ditherPixels[offset + 0u] = (uint8_t)(x * 27u + y * 3u);
                ditherPixels[offset + 1u] = (uint8_t)(y * 35u + x * 2u);
                ditherPixels[offset + 2u] = (uint8_t)(x * 11u + y * 19u);
                ditherPixels[offset + 3u] = 255u;
            }
        }

        CHECK(DrawAndVerify(ctx, vtable, &capture, ditherPixels, 9u, 7u, 1) == 0);
    }

    free(twoHundredFiftySix);
    free(twoHundredFiftySeven);
    termage_context_destroy(context);
    CaptureFree(&capture);
    return 0;
}

static int TestNullImageNoEmit(void)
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
    config.protocol_override = (int)TERMAGE_PROTOCOL_SIXEL;

    CHECK(termage_context_create(&context, &config) == TERMAGE_STATUS_OK);
    vtable = Sixel_GetVTable();
    ctx = (Context *)context;
    memset(&placement, 0, sizeof placement);
    placement.preserve_aspect = 1;

    status = vtable->Draw(ctx, NULL, &placement);
    CHECK(status == TERMAGE_STATUS_INVALID_ARGUMENT);
    CHECK(ctx->emitBuffer.count == 0);
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);
    CHECK(capture.count == 0);

    termage_context_destroy(context);
    CaptureFree(&capture);
    return 0;
}

static int TestDitherConfig(void)
{
    termage_config config;
    termage_context *context = NULL;

    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.protocol_override = (int)TERMAGE_PROTOCOL_SIXEL;
    config.sixel_dither = 1;

    CHECK(termage_context_create(&context, &config) == TERMAGE_STATUS_OK);
    CHECK(((Context *)context)->sixelDither == 1);
    termage_context_destroy(context);
    return 0;
}

/* Exact stretch keeps all content and fills the final band with edge color. */
static int TestBandAlignPartialHeights(void)
{
    termage_config config;
    termage_context *context = NULL;
    Capture capture;
    const BackendVTable *vtable;
    Context *ctx;
    const uint32_t heights[] = {1u, 5u, 6u, 7u, 319u, 320u};
    size_t hi;

    memset(&capture, 0, sizeof capture);
    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.write_fn = CaptureWrite;
    config.write_user_data = &capture;
    config.protocol_override = (int)TERMAGE_PROTOCOL_SIXEL;
    config.sixel_dither = 0;
    CHECK(termage_context_create(&context, &config) == TERMAGE_STATUS_OK);

    ctx = (Context *)context;
    ctx->metricsExact = true;
    ctx->metrics.cell_width_px = 1u;
    ctx->metrics.cell_height_px = 1u;
    ctx->metrics.grid_cols = 4096u;
    ctx->metrics.grid_rows = 4096u;
    vtable = Sixel_GetVTable();

    for (hi = 0u; hi < sizeof heights / sizeof heights[0]; ++hi)
    {
        uint32_t height = heights[hi];
        uint32_t width = 8u;
        uint32_t rasterH = BandFillHeight(height);
        uint32_t rasterW = width;
        uint8_t *pixels = NULL;
        uint32_t y;
        uint32_t x;
        char rasterAttr[64];
        int length;
        DecodedSixel decoded;
        uint32_t bottomY;
        int nonBlackBottom = 0;

        pixels = malloc((size_t)width * (size_t)height * 4u);
        CHECK(pixels != NULL);

        /* Bright non-black fill so a synthetic black pad would stand out. */
        for (y = 0u; y < height; ++y)
        {
            for (x = 0u; x < width; ++x)
            {
                size_t o = ((size_t)y * (size_t)width + (size_t)x) * 4u;

                pixels[o + 0u] = 200u;
                pixels[o + 1u] = 40u;
                pixels[o + 2u] = 90u;
                pixels[o + 3u] = 255u;
            }
        }

        CHECK(DrawAndVerify(ctx, vtable, &capture, pixels, width, height, 0) == 0);

        /* Re-draw once more to inspect decoded bottom rows directly. */
        {
            termage_image *image = NULL;
            termage_placement placement;

            CHECK(termage_image_create_rgba(context, pixels, width, height, width * 4u, &image) ==
                  TERMAGE_STATUS_OK);
            memset(&placement, 0, sizeof placement);
            placement.cols = width;
            placement.rows = height;
            placement.halign = -1;
            placement.valign = -1;
            CHECK(vtable->Draw(ctx, (const Image *)image, &placement) == TERMAGE_STATUS_OK);
            CHECK(termage_flush(context) == TERMAGE_STATUS_OK);
            termage_image_destroy(image);
        }

        length = snprintf(rasterAttr, sizeof rasterAttr, "\" 1 ; 1 ; %u ; %u", rasterW, rasterH);
        CHECK(length > 0 && (size_t)length < sizeof rasterAttr);
        CHECK(CaptureContainsCString(&capture, rasterAttr));
        CHECK((rasterH % 6u) == 0u);
        CHECK(CaptureHasNoTrailingBandLf(&capture));

        CHECK(rasterH >= height);
        CHECK(rasterH - height < 6u);

        CHECK(DecodeSixel(&capture, &decoded));
        CHECK(decoded.width == rasterW);
        CHECK(decoded.height == rasterH);

        /* All rows in the bottom band have image color, not palette-0 fill. */
        for (bottomY = rasterH - 6u; bottomY < rasterH; ++bottomY)
        {
            for (x = 0u; x < rasterW; ++x)
            {
                uint8_t idx = decoded.indices[(size_t)bottomY * (size_t)rasterW + (size_t)x];
                if (decoded.palette[idx][0] != 0u || decoded.palette[idx][1] != 0u ||
                    decoded.palette[idx][2] != 0u)
                {
                    nonBlackBottom = 1;
                }
            }
        }

        CHECK(nonBlackBottom == 1);
        free(decoded.indices);
        free(pixels);
        CaptureClear(&capture);
        Buffer_Clear(&ctx->emitBuffer);
    }

    termage_context_destroy(context);
    CaptureFree(&capture);
    return 0;
}

/* Down-align must not reject near-limit heights that pad-up would exceed. */
static int TestNearLimitBandAlign(void)
{
    termage_config config;
    termage_context *context = NULL;
    termage_image *image = NULL;
    termage_placement placement;
    Capture capture;
    const BackendVTable *vtable;
    Context *ctx;
    /* MAX is divisible issues: MAX-1 % 6 may be non-zero; pad-up would be
     * MAX-1 + (6-r) which can exceed MAX. Down-align stays <= MAX-1. */
    const uint32_t height = (uint32_t)TERMAGE_MAX_IMAGE_DIMENSION - 1u;
    const uint32_t width = 1u;
    uint8_t *pixels = NULL;
    uint32_t y;
    uint32_t rasterH;
    uint32_t rasterW;
    char rasterAttr[80];
    int length;
    size_t bytes;

    rasterH = BandAlignHeight(height);
    rasterW = BandAlignWidth(width, height, rasterH);
    CHECK(rasterH % 6u == 0u);
    CHECK(rasterH <= height);
    CHECK(rasterH <= (uint32_t)TERMAGE_MAX_IMAGE_DIMENSION);

    bytes = (size_t)width * (size_t)height * 4u;
    pixels = malloc(bytes);
    CHECK(pixels != NULL);

    for (y = 0u; y < height; ++y)
    {
        pixels[y * 4u + 0u] = 10u;
        pixels[y * 4u + 1u] = 200u;
        pixels[y * 4u + 2u] = 30u;
        pixels[y * 4u + 3u] = 255u;
    }

    memset(&capture, 0, sizeof capture);
    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.write_fn = CaptureWrite;
    config.write_user_data = &capture;
    config.protocol_override = (int)TERMAGE_PROTOCOL_SIXEL;
    CHECK(termage_context_create(&context, &config) == TERMAGE_STATUS_OK);

    ctx = (Context *)context;
    ctx->metricsExact = true;
    ctx->metrics.cell_width_px = 1u;
    ctx->metrics.cell_height_px = 1u;
    ctx->metrics.grid_cols = (uint32_t)TERMAGE_MAX_IMAGE_DIMENSION;
    ctx->metrics.grid_rows = (uint32_t)TERMAGE_MAX_IMAGE_DIMENSION;
    vtable = Sixel_GetVTable();

    CHECK(termage_image_create_rgba(context, pixels, width, height, width * 4u, &image) ==
          TERMAGE_STATUS_OK);

    memset(&placement, 0, sizeof placement);
    placement.cols = width;
    placement.rows = height;
    placement.halign = -1;
    placement.valign = -1;

    CHECK(vtable->Draw(ctx, (const Image *)image, &placement) == TERMAGE_STATUS_OK);
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);

    length = snprintf(rasterAttr, sizeof rasterAttr, "\" 1 ; 1 ; %u ; %u", rasterW, rasterH);
    CHECK(length > 0 && (size_t)length < sizeof rasterAttr);
    CHECK(CaptureContainsCString(&capture, rasterAttr));
    CHECK(CaptureHasNoTrailingBandLf(&capture));
    CHECK((rasterH % 6u) == 0u);

    termage_image_destroy(image);
    termage_context_destroy(context);
    CaptureFree(&capture);
    free(pixels);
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
    config.protocol_override = (int)TERMAGE_PROTOCOL_SIXEL;

    CHECK(termage_context_create(&context, &config) == TERMAGE_STATUS_OK);
    vtable = Sixel_GetVTable();
    ctx = (Context *)context;

    status = vtable->ClearRegion(ctx, 5, 3, 10, 2);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);
    CHECK(CaptureContainsCString(&capture, "\x1b[3;5H"));
    CHECK(CaptureContainsCString(&capture, "\x1b[10X"));
    CHECK(CaptureContainsCString(&capture, "\x1b[4;5H"));

    CaptureClear(&capture);
    Buffer_Clear(&ctx->emitBuffer);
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

static int TestRendererCompensationOnlyOnce(void)
{
    termage_config config;
    termage_context *context = NULL;
    termage_image *image = NULL;
    termage_placement placement;
    Capture capture;
    Context *ctx;
    const BackendVTable *vtable;
    uint8_t pixels[4U * 6U * 4U];
    size_t index;

    memset(&capture, 0, sizeof capture);
    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.write_fn = CaptureWrite;
    config.write_user_data = &capture;
    config.protocol_override = (int)TERMAGE_PROTOCOL_SIXEL;
    CHECK(termage_context_create(&context, &config) == TERMAGE_STATUS_OK);
    ctx = (Context *)context;
    ctx->metricsExact = true;
    ctx->metrics.cell_width_px = 1U;
    ctx->metrics.cell_height_px = 1U;
    ctx->metrics.grid_cols = 80U;
    ctx->metrics.grid_rows = 24U;
    ctx->sixelCursorValid = true;
    ctx->sixelCursorRow = 24U;
    ctx->sixelCursorCol = 1U;
    ctx->sixelGridRows = 24U;
    ctx->sixelCompensationApplied = false;
    vtable = Sixel_GetVTable();

    for (index = 0U; index < sizeof pixels; index += 4U)
    {
        pixels[index + 0U] = 255U;
        pixels[index + 1U] = 64U;
        pixels[index + 2U] = 32U;
        pixels[index + 3U] = 255U;
    }

    CHECK(termage_image_create_rgba(context, pixels, 4U, 6U, 16U, &image) == TERMAGE_STATUS_OK);
    memset(&placement, 0, sizeof placement);
    placement.cols = 4U;
    placement.rows = 6U;
    placement.preserve_aspect = 0;
    placement.halign = -1;
    placement.valign = -1;

    ctx->rendererSubmitting = true;
    CHECK(vtable->Draw(ctx, (const Image *)image, &placement) == TERMAGE_STATUS_OK);
    ctx->rendererSubmitting = false;
    ctx->rendererSubmitting = true;
    CHECK(vtable->Draw(ctx, (const Image *)image, &placement) == TERMAGE_STATUS_OK);
    ctx->rendererSubmitting = false;
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);
    CHECK(ctx->sixelCompensationApplied);
    CHECK(CaptureCountCString(&capture, "\x1b[5E") == 1U);
    CHECK(CaptureCountCString(&capture, "\x1b[5A") == 1U);

    termage_image_destroy(image);
    termage_context_destroy(context);
    CaptureFree(&capture);
    return 0;
}

static int TestTransparentBackgroundComposite(void)
{
    termage_config config;
    termage_context *context = NULL;
    termage_image *image = NULL;
    termage_placement placement;
    Capture capture;
    Context *ctx;
    const BackendVTable *vtable;
    uint8_t pixels[6U * 4U];
    size_t index;

    for (index = 0U; index < sizeof pixels; index += 4U)
    {
        pixels[index + 0U] = 255U;
        pixels[index + 1U] = 0U;
        pixels[index + 2U] = 0U;
        pixels[index + 3U] = 0U;
    }

    memset(&capture, 0, sizeof capture);
    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.write_fn = CaptureWrite;
    config.write_user_data = &capture;
    config.protocol_override = (int)TERMAGE_PROTOCOL_SIXEL;
    config.background_rgba = 0xFF00FF00u;
    config.sixel_dither = 0;
    CHECK(termage_context_create(&context, &config) == TERMAGE_STATUS_OK);
    ctx = (Context *)context;
    ctx->metricsExact = true;
    ctx->metrics.cell_width_px = 1U;
    ctx->metrics.cell_height_px = 1U;
    ctx->metrics.grid_cols = 80U;
    ctx->metrics.grid_rows = 24U;
    vtable = Sixel_GetVTable();
    CHECK(termage_image_create_rgba(context, pixels, 1U, 6U, 4U, &image) == TERMAGE_STATUS_OK);
    memset(&placement, 0, sizeof placement);
    placement.cols = 1U;
    placement.rows = 6U;
    placement.preserve_aspect = 0;
    placement.halign = -1;
    placement.valign = -1;
    CHECK(vtable->Draw(ctx, (const Image *)image, &placement) == TERMAGE_STATUS_OK);
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);
    CHECK(CaptureContainsCString(&capture, "#0;2;0;100;0"));
    CHECK(VerifySixelDecode(&capture, pixels, 1U, 6U, 0, 0xFF00FF00u) == 0);

    termage_image_destroy(image);
    termage_context_destroy(context);
    CaptureFree(&capture);
    return 0;
}

static int TestPreparedSessionStableFrames(void)
{
    uint8_t pixels[4U * 6U * 4U];
    termage_config config;
    termage_context *publicContext = NULL;
    termage_animation *publicAnimation = NULL;
    termage_placement placement;
    Capture capture;
    Context *context;
    uint64_t nextDue = 0U;
    uint8_t *payloadAddress;
    uint8_t *scaledAddress;
    size_t index;

    for (index = 0U; index < sizeof pixels; index += 4U)
    {
        pixels[index + 0U] = (uint8_t)(index / 4U * 3U);
        pixels[index + 1U] = 80U;
        pixels[index + 2U] = 220U;
        pixels[index + 3U] = 255U;
    }

    memset(&capture, 0, sizeof capture);
    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.write_fn = CaptureWrite;
    config.write_user_data = &capture;
    config.protocol_override = (int)TERMAGE_PROTOCOL_SIXEL;
    config.background_rgba = 0xFF000000u;
    config.sixel_dither = 0;
    CHECK(termage_context_create(&publicContext, &config) == TERMAGE_STATUS_OK);
    context = (Context *)publicContext;
    context->metricsExact = true;
    context->metrics.cell_width_px = 1U;
    context->metrics.cell_height_px = 1U;
    context->metrics.grid_cols = 80U;
    context->metrics.grid_rows = 24U;
    context->windowPixelWidth = 101U;
    context->windowPixelHeight = 101U;
    context->windowGridCols = 10U;
    context->windowGridRows = 10U;
    context->sixelPolicy = SixelPolicy_Balanced;
    CHECK(termage_animation_create(publicContext, &publicAnimation) == TERMAGE_STATUS_OK);
    CHECK(termage_animation_feed_frame(publicAnimation, pixels, 4U, 6U, 16U, 10U) ==
          TERMAGE_STATUS_OK);
    CHECK(termage_animation_feed_frame(publicAnimation, pixels, 4U, 6U, 16U, 10U) ==
          TERMAGE_STATUS_OK);
    memset(&placement, 0, sizeof placement);
    placement.cols = 10U;
    placement.rows = 10U;
    placement.preserve_aspect = 0;
    placement.halign = -1;
    placement.valign = -1;
    CHECK(termage_animation_play(publicAnimation, &placement, 0U, &nextDue) == TERMAGE_STATUS_OK);
    payloadAddress = context->sixelPayload.data;
    scaledAddress = context->sixelScaled.data;
    CHECK(context->sixelFrameCount == 1U);
    CHECK(context->rendererTargetPixelWidth == 101U);
    CHECK(context->rendererTargetPixelHeight == 101U);
    CHECK(context->sixelTargetWidth == 101U);
    CHECK(context->sixelTargetHeight == 102U);
    CHECK(context->sixelContentHeight == 101U);
    CHECK(context->sixelLastOutputBytes > 0U);
    CHECK(termage_animation_tick(publicAnimation, nextDue, &nextDue) == TERMAGE_STATUS_OK);
    CHECK(context->sixelFrameCount == 2U);
    CHECK(context->sixelPayload.data == payloadAddress);
    CHECK(context->sixelScaled.data == scaledAddress);
    CHECK(CaptureCountCString(&capture, "\x1bP0;1q") == 2U);
    CHECK(CaptureHasNoTrailingBandLf(&capture));
    CHECK(context->sixelLastPaletteCount <= 128);

    CHECK(termage_animation_stop(publicAnimation) == TERMAGE_STATUS_OK);
    termage_animation_destroy(publicAnimation);
    termage_context_destroy(publicContext);
    CaptureFree(&capture);
    return 0;
}

static int TestPreparedSessionNearLimitBandFallback(void)
{
    termage_config config;
    termage_context *publicContext = NULL;
    Context *context;
    uint32_t requestedHeight = (uint32_t)TERMAGE_MAX_IMAGE_DIMENSION - 1U;
    uint32_t alignedHeight = requestedHeight - requestedHeight % 6U;

    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    CHECK(termage_context_create(&publicContext, &config) == TERMAGE_STATUS_OK);
    context = (Context *)publicContext;
    context->rendererTargetValid = true;
    context->rendererTargetExactStretch = true;
    context->rendererTargetPixelWidth = 1U;
    context->rendererTargetPixelHeight = requestedHeight;

    CHECK(Sixel_PrepareSession(context) == TERMAGE_STATUS_OK);
    CHECK(context->sixelTargetHeight == alignedHeight);
    CHECK(context->sixelContentHeight == alignedHeight);
    Sixel_StopSession(context);
    termage_context_destroy(publicContext);
    return 0;
}

static uint32_t Sixel_TestDelayForFps(uint32_t fps)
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
        uint32_t delay = Sixel_TestDelayForFps(kRates[rateIndex]);
        uint32_t tickIndex;

        memset(&capture, 0, sizeof capture);
        memset(&config, 0, sizeof config);
        config.write_fd = -1;
        config.write_fn = CaptureWrite;
        config.write_user_data = &capture;
        config.protocol_override = (int)TERMAGE_PROTOCOL_SIXEL;
        config.background_rgba = 0xFF000000u;
        config.sixel_dither = 0;
        CHECK(termage_context_create(&publicContext, &config) == TERMAGE_STATUS_OK);
        context = (Context *)publicContext;
        context->metricsExact = true;
        context->metrics.cell_width_px = 1U;
        context->metrics.cell_height_px = 1U;
        context->metrics.grid_cols = 80U;
        context->metrics.grid_rows = 24U;
        context->sixelPolicy = SixelPolicy_Fast;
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

int main(void)
{
    if (TestDitherConfig() != 0)
    {
        return 1;
    }

    if (TestDrawTwoColor() != 0)
    {
        return 1;
    }

    if (TestPartialBandAnd1x1() != 0)
    {
        return 1;
    }

    if (TestEdgeShapesAndPaletteLimit() != 0)
    {
        return 1;
    }

    if (TestBandAlignPartialHeights() != 0)
    {
        return 1;
    }

    if (TestNearLimitBandAlign() != 0)
    {
        return 1;
    }

    if (TestNullImageNoEmit() != 0)
    {
        return 1;
    }

    if (TestClearRegion() != 0)
    {
        return 1;
    }

    if (TestRendererCompensationOnlyOnce() != 0)
    {
        return 1;
    }

    if (TestTransparentBackgroundComposite() != 0)
    {
        return 1;
    }

    if (TestPreparedSessionStableFrames() != 0)
    {
        return 1;
    }

    if (TestPreparedSessionNearLimitBandFallback() != 0)
    {
        return 1;
    }

    if (TestPreparedSessionSchedulingRates() != 0)
    {
        return 1;
    }

    (void)CaptureStartsWith;
    return 0;
}
