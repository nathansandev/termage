#include "core.h"
#include "geometry.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(cond)                                                            \
    do                                                                         \
    {                                                                          \
        if (!(cond))                                                           \
        {                                                                      \
            fprintf(stderr, "FAIL: %s:%d: %s\n", __FILE__, __LINE__, #cond);   \
            return 1;                                                          \
        }                                                                      \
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

static int CaptureContains(const Capture *capture, const void *needle,
                           size_t needleSize)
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

static int FindSixelBody(const Capture *capture, size_t *startOut,
                         size_t *endOut)
{
    size_t i;
    size_t start = (size_t)-1;
    size_t end = (size_t)-1;

    for (i = 0; i + 2 < capture->count; ++i)
    {
        if (capture->data[i] == 0x1b && capture->data[i + 1] == 'P' &&
            capture->data[i + 2] == 'q')
        {
            start = i;
            break;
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
     * stretch fills 16x16 — use preserve_aspect=0 with natural size by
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
    CHECK(capture.data[sixelStart + 2] == 'q');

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
    CHECK(CaptureContainsCString(&capture, "\x1bPq"));
    CHECK(CaptureContainsCString(&capture, "\" 1 ; 1 ; 4 ; 7"));
    CHECK(CaptureContainsCString(&capture, "\x1b\\"));

    /* Height 7 → two bands: exactly one between-band '-', never trailing
     * immediately before ST (ESC \). */
    {
        size_t sixelStart = 0;
        size_t sixelEnd = 0;
        size_t i;
        size_t dashCount = 0;

        CHECK(FindSixelBody(&capture, &sixelStart, &sixelEnd));
        CHECK(capture.data[sixelEnd - 2] == 0x1b);
        CHECK(capture.data[sixelEnd - 1] == '\\');
        CHECK(capture.data[sixelEnd - 3] != (uint8_t)'-');

        for (i = sixelStart; i + 2 < sixelEnd; ++i)
        {
            if (capture.data[i] == (uint8_t)'-')
            {
                dashCount += 1;
            }
        }

        CHECK(dashCount == 1);
    }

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
    CHECK(CaptureContainsCString(&capture, "\x1bPq"));
    CHECK(CaptureContainsCString(&capture, "\" 1 ; 1 ; 1 ; 1"));
    CHECK(CaptureContainsCString(&capture, "\x1b\\"));

    /* Single-band 1x1: no band LF before ST. */
    {
        size_t sixelStart = 0;
        size_t sixelEnd = 0;

        CHECK(FindSixelBody(&capture, &sixelStart, &sixelEnd));
        CHECK(capture.data[sixelEnd - 2] == 0x1b);
        CHECK(capture.data[sixelEnd - 1] == '\\');
        CHECK(capture.data[sixelEnd - 3] != (uint8_t)'-');
        (void)sixelStart;
    }

    termage_image_destroy(image);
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

int main(void)
{
    if (TestDrawTwoColor() != 0)
    {
        return 1;
    }

    if (TestPartialBandAnd1x1() != 0)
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

    (void)CaptureStartsWith;
    return 0;
}
