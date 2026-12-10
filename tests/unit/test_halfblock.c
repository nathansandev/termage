#include "core.h"
#include "geometry.h"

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

static size_t CaptureCountByte(const Capture *capture, uint8_t byte)
{
    size_t count = 0;
    size_t index;

    for (index = 0; index < capture->count; ++index)
    {
        if (capture->data[index] == byte)
        {
            count += 1U;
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

static int CaptureEquals(const Capture *capture, const void *expected, size_t expectedSize)
{
    if (capture->count != expectedSize)
    {
        fprintf(stderr, "FAIL: capture size %zu != expected %zu\n", capture->count, expectedSize);
        return 0;
    }

    if (expectedSize > 0 && memcmp(capture->data, expected, expectedSize) != 0)
    {
        size_t i;

        fprintf(stderr, "FAIL: capture bytes differ\n");

        for (i = 0; i < expectedSize && i < 128u; ++i)
        {
            if (capture->data[i] != ((const uint8_t *)expected)[i])
            {
                fprintf(stderr, "  first diff at %zu: got 0x%02x want 0x%02x\n", i,
                        capture->data[i], ((const uint8_t *)expected)[i]);
                break;
            }
        }

        return 0;
    }

    return 1;
}

/* UTF-8 for U+2580 UPPER HALF BLOCK. */
static const uint8_t kHalfUtf8[3] = {0xE2u, 0x96u, 0x80u};

/* Exact goldens for a 2x2 image with cell metrics 1x2, placement 2x1,
 * preserve_aspect=0 (identity sample). Pixels:
 *   (0,0)=red  (1,0)=lime
 *   (0,1)=blue (1,1)=white
 * One cell row: fg/bg pairs (red,blue) and (lime,white). */
static const char kGoldenTruecolor[] = "\x1b[38;2;255;0;0;48;2;0;0;255m\xE2\x96\x80"
                                       "\x1b[38;2;0;255;0;48;2;255;255;255m\xE2\x96\x80"
                                       "\x1b[0m\n";

static const char kGolden256[] = "\x1b[38;5;9;48;5;12m\xE2\x96\x80"
                                 "\x1b[38;5;10;48;5;15m\xE2\x96\x80"
                                 "\x1b[0m\n";

static const char kGolden16[] = "\x1b[91;104m\xE2\x96\x80"
                                "\x1b[92;107m\xE2\x96\x80"
                                "\x1b[0m\n";

/* Identical adjacent cells collapse to one SGR pair (run-length). */
static const char kGoldenCollapseTruecolor[] =
    "\x1b[38;2;255;0;0;48;2;0;0;255m\xE2\x96\x80\xE2\x96\x80"
    "\x1b[0m\n";

static void FillQuadPixels(uint8_t pixels[2 * 2 * 4])
{
    /* red */
    pixels[0] = 255;
    pixels[1] = 0;
    pixels[2] = 0;
    pixels[3] = 255;
    /* lime */
    pixels[4] = 0;
    pixels[5] = 255;
    pixels[6] = 0;
    pixels[7] = 255;
    /* blue */
    pixels[8] = 0;
    pixels[9] = 0;
    pixels[10] = 255;
    pixels[11] = 255;
    /* white */
    pixels[12] = 255;
    pixels[13] = 255;
    pixels[14] = 255;
    pixels[15] = 255;
}

static void FillUniformColumnPixels(uint8_t pixels[2 * 2 * 4])
{
    /* Both columns: red over blue, adjacent cells share one SGR. */
    pixels[0] = 255;
    pixels[1] = 0;
    pixels[2] = 0;
    pixels[3] = 255;
    pixels[4] = 255;
    pixels[5] = 0;
    pixels[6] = 0;
    pixels[7] = 255;
    pixels[8] = 0;
    pixels[9] = 0;
    pixels[10] = 255;
    pixels[11] = 255;
    pixels[12] = 0;
    pixels[13] = 0;
    pixels[14] = 255;
    pixels[15] = 255;
}

static void ApplyCellMetrics(Context *ctx)
{
    /* 1 px wide, 2 px tall → one source pixel per half-block half. */
    ctx->metrics.cell_width_px = 1U;
    ctx->metrics.cell_height_px = 2U;
    ctx->metrics.grid_cols = 80U;
    ctx->metrics.grid_rows = 24U;
    ctx->metricsExact = true;
}

static int DrawQuadAtDepth(int depth, const char *expected, size_t expectedLen)
{
    termage_config config;
    termage_context *context = NULL;
    termage_image *image = NULL;
    termage_placement placement;
    Capture capture;
    Context *ctx;
    uint8_t pixels[2 * 2 * 4];
    termage_status status;

    memset(&capture, 0, sizeof capture);
    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.write_fn = CaptureWrite;
    config.write_user_data = &capture;
    config.protocol_override = (int)TERMAGE_PROTOCOL_HALFBLOCK;
    config.color_depth_hint = depth;
    config.background_rgba = 0xFF000000u;

    CHECK(termage_context_create(&context, &config) == TERMAGE_STATUS_OK);
    ctx = (Context *)context;
    ApplyCellMetrics(ctx);

    FillQuadPixels(pixels);
    status = termage_image_create_rgba(context, pixels, 2, 2, 8, &image);
    CHECK(status == TERMAGE_STATUS_OK);

    memset(&placement, 0, sizeof placement);
    placement.cols = 2;
    placement.rows = 1;
    placement.preserve_aspect = 0;
    placement.halign = -1;
    placement.valign = -1;

    /* Public end-to-end path (not a direct vtable call). */
    status = termage_draw(context, image, &placement);
    CHECK(status == TERMAGE_STATUS_OK);
    status = termage_flush(context);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(CaptureEquals(&capture, expected, expectedLen));

    termage_image_destroy(image);
    termage_context_destroy(context);
    CaptureFree(&capture);
    return 0;
}

static int TestExactTruecolor(void)
{
    return DrawQuadAtDepth(24, kGoldenTruecolor, sizeof kGoldenTruecolor - 1u);
}

static int TestExact256(void)
{
    return DrawQuadAtDepth(256, kGolden256, sizeof kGolden256 - 1u);
}

static int TestExact16(void)
{
    return DrawQuadAtDepth(16, kGolden16, sizeof kGolden16 - 1u);
}

static int DrawQuadCapture(int depth, termage_cell_dither dither, Capture *capture)
{
    termage_config config;
    termage_context *context = NULL;
    termage_image *image = NULL;
    termage_placement placement;
    uint8_t pixels[2 * 2 * 4];
    size_t pixelIndex;

    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.write_fn = CaptureWrite;
    config.write_user_data = capture;
    config.protocol_override = (int)TERMAGE_PROTOCOL_HALFBLOCK;
    config.color_depth_hint = depth;
    config.cell_dither = dither;
    config.background_rgba = 0xFF000000u;
    CHECK(termage_context_create(&context, &config) == TERMAGE_STATUS_OK);
    ApplyCellMetrics((Context *)context);
    FillQuadPixels(pixels);
    for (pixelIndex = 0U; pixelIndex < 4U; ++pixelIndex)
    {
        uint8_t value = (uint8_t)(64U + pixelIndex * 48U);
        pixels[pixelIndex * 4U] = value;
        pixels[pixelIndex * 4U + 1U] = (uint8_t)(value / 2U);
        pixels[pixelIndex * 4U + 2U] = (uint8_t)(255U - value);
    }
    CHECK(termage_image_create_rgba(context, pixels, 2U, 2U, 8U, &image) == TERMAGE_STATUS_OK);
    memset(&placement, 0, sizeof placement);
    placement.cols = 2U;
    placement.rows = 1U;
    placement.preserve_aspect = 0;
    placement.halign = -1;
    placement.valign = -1;
    CHECK(termage_draw(context, image, &placement) == TERMAGE_STATUS_OK);
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);
    termage_image_destroy(image);
    termage_context_destroy(context);
    return 0;
}

static int TestDitherDeterminismAndDepthGate(void)
{
    Capture first;
    Capture second;
    Capture ditherOff;
    Capture truecolorOff;
    Capture truecolorOn;

    memset(&first, 0, sizeof first);
    memset(&second, 0, sizeof second);
    memset(&ditherOff, 0, sizeof ditherOff);
    memset(&truecolorOff, 0, sizeof truecolorOff);
    memset(&truecolorOn, 0, sizeof truecolorOn);
    CHECK(DrawQuadCapture(16, TERMAGE_CELL_DITHER_FS, &first) == 0);
    CHECK(DrawQuadCapture(16, TERMAGE_CELL_DITHER_FS, &second) == 0);
    CHECK(first.count == second.count);
    CHECK(memcmp(first.data, second.data, first.count) == 0);
    CHECK(DrawQuadCapture(16, TERMAGE_CELL_DITHER_OFF, &ditherOff) == 0);
    CHECK(first.count != ditherOff.count || memcmp(first.data, ditherOff.data, first.count) != 0);
    CHECK(DrawQuadCapture(24, TERMAGE_CELL_DITHER_OFF, &truecolorOff) == 0);
    CHECK(DrawQuadCapture(24, TERMAGE_CELL_DITHER_FS, &truecolorOn) == 0);
    CHECK(truecolorOff.count == truecolorOn.count);
    CHECK(memcmp(truecolorOff.data, truecolorOn.data, truecolorOff.count) == 0);
    CaptureFree(&first);
    CaptureFree(&second);
    CaptureFree(&ditherOff);
    CaptureFree(&truecolorOff);
    CaptureFree(&truecolorOn);
    return 0;
}

static int TestDitherPinned16(void)
{
    static const char expected[] = "\x1b[30;100m\xE2\x96\x80\x1b[90;40m\xE2\x96\x80\x1b[0m\n";
    uint8_t pixels[2U * 2U * 4U];
    termage_config config;
    termage_context *context = NULL;
    termage_image *image = NULL;
    termage_placement placement;
    Capture capture;
    size_t index;

    memset(&capture, 0, sizeof capture);
    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.write_fn = CaptureWrite;
    config.write_user_data = &capture;
    config.protocol_override = (int)TERMAGE_PROTOCOL_HALFBLOCK;
    config.color_depth_hint = 16;
    config.cell_dither = TERMAGE_CELL_DITHER_FS;
    CHECK(termage_context_create(&context, &config) == TERMAGE_STATUS_OK);
    ApplyCellMetrics((Context *)context);
    for (index = 0U; index < 4U; ++index)
    {
        pixels[index * 4U] = 64U;
        pixels[index * 4U + 1U] = 64U;
        pixels[index * 4U + 2U] = 64U;
        pixels[index * 4U + 3U] = 255U;
    }
    CHECK(termage_image_create_rgba(context, pixels, 2U, 2U, 8U, &image) == TERMAGE_STATUS_OK);
    memset(&placement, 0, sizeof placement);
    placement.cols = 2U;
    placement.rows = 1U;
    placement.preserve_aspect = 0;
    placement.halign = -1;
    placement.valign = -1;
    CHECK(termage_draw(context, image, &placement) == TERMAGE_STATUS_OK);
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);
    CHECK(CaptureEquals(&capture, expected, sizeof expected - 1U));
    termage_image_destroy(image);
    termage_context_destroy(context);
    CaptureFree(&capture);
    return 0;
}

static int TestSgrCollapseTruecolor(void)
{
    termage_config config;
    termage_context *context = NULL;
    termage_image *image = NULL;
    termage_placement placement;
    Capture capture;
    Context *ctx;
    uint8_t pixels[2 * 2 * 4];
    termage_status status;

    memset(&capture, 0, sizeof capture);
    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.write_fn = CaptureWrite;
    config.write_user_data = &capture;
    config.protocol_override = (int)TERMAGE_PROTOCOL_HALFBLOCK;
    config.color_depth_hint = 24;
    config.background_rgba = 0xFF000000u;

    CHECK(termage_context_create(&context, &config) == TERMAGE_STATUS_OK);
    ctx = (Context *)context;
    ApplyCellMetrics(ctx);

    FillUniformColumnPixels(pixels);
    status = termage_image_create_rgba(context, pixels, 2, 2, 8, &image);
    CHECK(status == TERMAGE_STATUS_OK);

    memset(&placement, 0, sizeof placement);
    placement.cols = 2;
    placement.rows = 1;
    placement.preserve_aspect = 0;
    placement.halign = -1;
    placement.valign = -1;

    status = termage_draw(context, image, &placement);
    CHECK(status == TERMAGE_STATUS_OK);
    status = termage_flush(context);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(CaptureEquals(&capture, kGoldenCollapseTruecolor, sizeof kGoldenCollapseTruecolor - 1u));

    termage_image_destroy(image);
    termage_context_destroy(context);
    CaptureFree(&capture);
    return 0;
}

static int TestTransparentComposite(void)
{
    static const char kExpected[] = "\x1b[38;2;128;0;127;48;2;0;0;255m\xE2\x96\x80"
                                    "\x1b[0m\n";
    uint8_t pixels[2U * 4U] = {255U, 0U, 0U, 128U, 0U, 0U, 0U, 0U};
    termage_config config;
    termage_context *context = NULL;
    termage_image *image = NULL;
    termage_placement placement;
    Capture capture;
    Context *ctx;

    memset(&capture, 0, sizeof capture);
    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.write_fn = CaptureWrite;
    config.write_user_data = &capture;
    config.protocol_override = (int)TERMAGE_PROTOCOL_HALFBLOCK;
    config.color_depth_hint = 24;
    config.background_rgba = 0xFF0000FFu;

    CHECK(termage_context_create(&context, &config) == TERMAGE_STATUS_OK);
    ctx = (Context *)context;
    ApplyCellMetrics(ctx);
    CHECK(termage_image_create_rgba(context, pixels, 1U, 2U, 4U, &image) == TERMAGE_STATUS_OK);

    memset(&placement, 0, sizeof placement);
    placement.cols = 1U;
    placement.rows = 1U;
    placement.preserve_aspect = 0;
    placement.halign = -1;
    placement.valign = -1;
    CHECK(termage_draw(context, image, &placement) == TERMAGE_STATUS_OK);
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);
    CHECK(CaptureEquals(&capture, kExpected, sizeof kExpected - 1U));

    termage_image_destroy(image);
    termage_context_destroy(context);
    CaptureFree(&capture);
    return 0;
}

static int TestPreparedSessionDiffing(void)
{
    uint8_t frame0[2U * 2U * 4U];
    uint8_t frame1[2U * 2U * 4U];
    uint8_t frame2[2U * 2U * 4U];
    termage_config config;
    termage_context *publicContext = NULL;
    termage_animation *publicAnimation = NULL;
    termage_placement placement;
    Capture capture;
    Context *context;
    uint64_t nextDue = 0U;

    memset(frame0, 0, sizeof frame0);
    memset(frame1, 0, sizeof frame1);
    memset(frame2, 0, sizeof frame2);

    frame0[0] = 255U;
    frame0[3] = 255U;
    frame0[4] = 255U;
    frame0[7] = 255U;
    frame0[8 + 2U] = 255U;
    frame0[8 + 3U] = 255U;
    frame0[12U + 2U] = 255U;
    frame0[12U + 3U] = 255U;
    memcpy(frame1, frame0, sizeof frame0);
    memcpy(frame2, frame0, sizeof frame0);
    frame2[4U] = 0U;
    frame2[5U] = 255U;
    frame2[6U] = 0U;
    frame2[7U] = 255U;

    memset(&capture, 0, sizeof capture);
    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.write_fn = CaptureWrite;
    config.write_user_data = &capture;
    config.protocol_override = (int)TERMAGE_PROTOCOL_HALFBLOCK;
    config.color_depth_hint = 256;
    config.background_rgba = 0xFF000000u;

    CHECK(termage_context_create(&publicContext, &config) == TERMAGE_STATUS_OK);
    context = (Context *)publicContext;
    ApplyCellMetrics(context);
    CHECK(termage_animation_create(publicContext, &publicAnimation) == TERMAGE_STATUS_OK);
    CHECK(termage_animation_feed_frame(publicAnimation, frame0, 2U, 2U, 8U, 10U)
          == TERMAGE_STATUS_OK);
    CHECK(termage_animation_feed_frame(publicAnimation, frame1, 2U, 2U, 8U, 10U)
          == TERMAGE_STATUS_OK);
    CHECK(termage_animation_feed_frame(publicAnimation, frame2, 2U, 2U, 8U, 10U)
          == TERMAGE_STATUS_OK);

    memset(&placement, 0, sizeof placement);
    placement.cols = 2U;
    placement.rows = 2U;
    placement.preserve_aspect = 0;
    placement.halign = -1;
    placement.valign = -1;

    CHECK(termage_animation_play(publicAnimation, &placement, 0U, &nextDue) == TERMAGE_STATUS_OK);
    CHECK(context->halfblock256LookupReady);
    CHECK(context->halfblockDenseFrames == 1U);
    CHECK(context->halfblockPreviousValid);
    CHECK(context->halfblockLastOutputBytes > 0U);

    CHECK(termage_animation_tick(publicAnimation, nextDue, &nextDue) == TERMAGE_STATUS_OK);
    CHECK(context->halfblockStableFrames == 1U);
    CHECK(context->halfblockLastOutputBytes == 0U);

    CHECK(termage_animation_tick(publicAnimation, nextDue, &nextDue) == TERMAGE_STATUS_OK);
    CHECK(context->halfblockSparseFrames == 1U);
    CHECK(context->halfblockChangedCells == 1U);
    CHECK(context->halfblockLastOutputBytes > 0U);
    CHECK(!CaptureContainsCString(&capture, "\x1b[1;1H"));

    CHECK(termage_animation_stop(publicAnimation) == TERMAGE_STATUS_OK);
    termage_animation_destroy(publicAnimation);
    termage_context_destroy(publicContext);
    CaptureFree(&capture);
    return 0;
}

static int TestPreparedSessionSgrRestore(void)
{
    static const char kRedSgr[] = "\x1b[38;2;255;0;0;48;2;0;0;0m";
    uint8_t frame0[3U * 4U * 4U];
    uint8_t frame1[3U * 4U * 4U];
    termage_config config;
    termage_context *publicContext = NULL;
    termage_animation *publicAnimation = NULL;
    termage_placement placement;
    Capture capture;
    Context *context;
    uint64_t nextDue = 0U;
    size_t index;

    memset(frame0, 0, sizeof frame0);
    for (index = 3U; index < sizeof frame0; index += 4U)
    {
        frame0[index] = 255U;
    }
    memcpy(frame1, frame0, sizeof frame0);
    frame1[0U] = 255U;
    frame1[(2U * 3U + 2U) * 4U] = 255U;

    memset(&capture, 0, sizeof capture);
    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.write_fn = CaptureWrite;
    config.write_user_data = &capture;
    config.protocol_override = (int)TERMAGE_PROTOCOL_HALFBLOCK;
    config.color_depth_hint = 24;
    config.background_rgba = 0xFF000000u;

    CHECK(termage_context_create(&publicContext, &config) == TERMAGE_STATUS_OK);
    context = (Context *)publicContext;
    ApplyCellMetrics(context);
    CHECK(termage_animation_create(publicContext, &publicAnimation) == TERMAGE_STATUS_OK);
    CHECK(termage_animation_feed_frame(publicAnimation, frame0, 3U, 4U, 12U, 10U)
          == TERMAGE_STATUS_OK);
    CHECK(termage_animation_feed_frame(publicAnimation, frame1, 3U, 4U, 12U, 10U)
          == TERMAGE_STATUS_OK);

    memset(&placement, 0, sizeof placement);
    placement.cols = 3U;
    placement.rows = 2U;
    placement.preserve_aspect = 0;
    placement.halign = -1;
    placement.valign = -1;

    CHECK(termage_animation_play(publicAnimation, &placement, 0U, &nextDue) == TERMAGE_STATUS_OK);
    CaptureClear(&capture);
    CHECK(termage_animation_tick(publicAnimation, nextDue, &nextDue) == TERMAGE_STATUS_OK);
    CHECK(context->halfblockChangedCells == 2U);
    CHECK(context->halfblockSparseFrames == 1U);
    CHECK(CaptureCountCString(&capture, kRedSgr) == 2U);

    CHECK(termage_animation_stop(publicAnimation) == TERMAGE_STATUS_OK);
    termage_animation_destroy(publicAnimation);
    termage_context_destroy(publicContext);
    CaptureFree(&capture);
    return 0;
}

static uint32_t Halfblock_TestDelayForFps(uint32_t fps)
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
        uint32_t delay = Halfblock_TestDelayForFps(kRates[rateIndex]);
        uint32_t tickIndex;

        memset(&capture, 0, sizeof capture);
        memset(&config, 0, sizeof config);
        config.write_fd = -1;
        config.write_fn = CaptureWrite;
        config.write_user_data = &capture;
        config.protocol_override = (int)TERMAGE_PROTOCOL_HALFBLOCK;
        config.color_depth_hint = 24;
        config.background_rgba = 0xFF000000u;
        CHECK(termage_context_create(&publicContext, &config) == TERMAGE_STATUS_OK);
        context = (Context *)publicContext;
        ApplyCellMetrics(context);
        CHECK(termage_animation_create(publicContext, &publicAnimation) == TERMAGE_STATUS_OK);
        animation = (Animation *)publicAnimation;
        CHECK(termage_animation_feed_frame(publicAnimation, kFrame0, 2U, 2U, 8U, delay)
              == TERMAGE_STATUS_OK);
        CHECK(termage_animation_feed_frame(publicAnimation, kFrame1, 2U, 2U, 8U, delay)
              == TERMAGE_STATUS_OK);
        memset(&placement, 0, sizeof placement);
        placement.cols = 2U;
        placement.rows = 1U;
        placement.preserve_aspect = 0;
        placement.halign = -1;
        placement.valign = -1;
        CHECK(termage_animation_play(publicAnimation, &placement, 0U, &nextDue)
              == TERMAGE_STATUS_OK);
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

static int LoadGoldenFile(const char *name, uint8_t **outData, size_t *outSize)
{
    static const char *kPrefixes[] = {
        "tests/fixtures/halfblock/",
        "../tests/fixtures/halfblock/",
        "../../tests/fixtures/halfblock/",
    };
    char path[256];
    size_t index;
    FILE *file;
    long fileSize;
    uint8_t *data;

    *outData = NULL;
    *outSize = 0;

    for (index = 0; index < sizeof kPrefixes / sizeof kPrefixes[0]; ++index)
    {
        int length = snprintf(path, sizeof path, "%s%s", kPrefixes[index], name);

        if (length < 0 || (size_t)length >= sizeof path)
        {
            continue;
        }

        file = fopen(path, "rb");

        if (file == NULL)
        {
            continue;
        }

        if (fseek(file, 0, SEEK_END) != 0)
        {
            fclose(file);
            return 1;
        }

        fileSize = ftell(file);

        if (fileSize < 0)
        {
            fclose(file);
            return 1;
        }

        if (fseek(file, 0, SEEK_SET) != 0)
        {
            fclose(file);
            return 1;
        }

        data = malloc((size_t)fileSize + 1u);

        if (data == NULL)
        {
            fclose(file);
            return 1;
        }

        if (fileSize > 0 && fread(data, 1u, (size_t)fileSize, file) != (size_t)fileSize)
        {
            free(data);
            fclose(file);
            return 1;
        }

        fclose(file);
        data[fileSize] = 0;
        *outData = data;
        *outSize = (size_t)fileSize;
        return 0;
    }

    return 1;
}

static int TestGoldenFilesMatch(void)
{
    uint8_t *data = NULL;
    size_t size = 0;

    CHECK(LoadGoldenFile("truecolor_2x1.bin", &data, &size) == 0);
    CHECK(size == sizeof kGoldenTruecolor - 1u);
    CHECK(memcmp(data, kGoldenTruecolor, size) == 0);
    free(data);

    CHECK(LoadGoldenFile("xterm256_2x1.bin", &data, &size) == 0);
    CHECK(size == sizeof kGolden256 - 1u);
    CHECK(memcmp(data, kGolden256, size) == 0);
    free(data);

    CHECK(LoadGoldenFile("xterm16_2x1.bin", &data, &size) == 0);
    CHECK(size == sizeof kGolden16 - 1u);
    CHECK(memcmp(data, kGolden16, size) == 0);
    free(data);

    CHECK(LoadGoldenFile("truecolor_collapse_2x1.bin", &data, &size) == 0);
    CHECK(size == sizeof kGoldenCollapseTruecolor - 1u);
    CHECK(memcmp(data, kGoldenCollapseTruecolor, size) == 0);
    free(data);

    return 0;
}

static termage_status ReadPngFixture(const char *name, uint8_t **data, size_t *size)
{
    static const char *kPrefixes[] = {
        "tests/fixtures/png/",       "../tests/fixtures/png/",       "../../tests/fixtures/png/",
        "tests/fixtures/halfblock/", "../tests/fixtures/halfblock/", "../../tests/fixtures/halfblock/",
    };
    char path[256];
    size_t index;
    FILE *file;
    long fileSize;
    uint8_t *buf;

    for (index = 0; index < sizeof kPrefixes / sizeof kPrefixes[0]; ++index)
    {
        int length = snprintf(path, sizeof path, "%s%s", kPrefixes[index], name);

        if (length < 0 || (size_t)length >= sizeof path)
        {
            continue;
        }

        file = fopen(path, "rb");

        if (file == NULL)
        {
            continue;
        }

        if (fseek(file, 0, SEEK_END) != 0)
        {
            fclose(file);
            return TERMAGE_STATUS_IO;
        }

        fileSize = ftell(file);

        if (fileSize < 0)
        {
            fclose(file);
            return TERMAGE_STATUS_IO;
        }

        if (fseek(file, 0, SEEK_SET) != 0)
        {
            fclose(file);
            return TERMAGE_STATUS_IO;
        }

        buf = malloc((size_t)fileSize);

        if (buf == NULL)
        {
            fclose(file);
            return TERMAGE_STATUS_OUT_OF_MEMORY;
        }

        if (fileSize > 0 && fread(buf, 1u, (size_t)fileSize, file) != (size_t)fileSize)
        {
            free(buf);
            fclose(file);
            return TERMAGE_STATUS_IO;
        }

        fclose(file);
        *data = buf;
        *size = (size_t)fileSize;
        return TERMAGE_STATUS_OK;
    }

    return TERMAGE_STATUS_IO;
}

/* Full vertical slice: load PNG fixture → termage_draw → exact stream. */
static int DrawPngQuadAtDepth(int depth, const char *expected, size_t expectedLen)
{
    termage_config config;
    termage_context *context = NULL;
    termage_image *image = NULL;
    termage_placement placement;
    Capture capture;
    Context *ctx;
    uint8_t *png = NULL;
    size_t pngSize = 0;
    termage_status status;

    memset(&capture, 0, sizeof capture);
    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.write_fn = CaptureWrite;
    config.write_user_data = &capture;
    config.protocol_override = (int)TERMAGE_PROTOCOL_HALFBLOCK;
    config.color_depth_hint = depth;
    config.background_rgba = 0xFF000000u;

    CHECK(termage_context_create(&context, &config) == TERMAGE_STATUS_OK);
    ctx = (Context *)context;
    ApplyCellMetrics(ctx);

    status = ReadPngFixture("halfblock_quad.png", &png, &pngSize);
    CHECK(status == TERMAGE_STATUS_OK);
    status = termage_image_load_png(context, png, pngSize, &image);
    free(png);
    CHECK(status == TERMAGE_STATUS_OK);

    memset(&placement, 0, sizeof placement);
    placement.cols = 2;
    placement.rows = 1;
    placement.preserve_aspect = 0;
    placement.halign = -1;
    placement.valign = -1;

    status = termage_draw(context, image, &placement);
    CHECK(status == TERMAGE_STATUS_OK);
    status = termage_flush(context);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(CaptureEquals(&capture, expected, expectedLen));

    termage_image_destroy(image);
    termage_context_destroy(context);
    CaptureFree(&capture);
    return 0;
}

static int TestEndToEndPngTruecolor(void)
{
    return DrawPngQuadAtDepth(24, kGoldenTruecolor, sizeof kGoldenTruecolor - 1u);
}

static int TestEndToEndPng256(void)
{
    return DrawPngQuadAtDepth(256, kGolden256, sizeof kGolden256 - 1u);
}

static int TestEndToEndPng16(void)
{
    return DrawPngQuadAtDepth(16, kGolden16, sizeof kGolden16 - 1u);
}

static int TestDrawEmitsSmoke(void)
{
    termage_config config;
    termage_context *context = NULL;
    termage_image *image = NULL;
    termage_placement placement;
    Capture capture;
    uint8_t pixels[4 * 2 * 4];
    uint32_t i;
    termage_status status;

    memset(&capture, 0, sizeof capture);
    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.write_fn = CaptureWrite;
    config.write_user_data = &capture;
    config.protocol_override = (int)TERMAGE_PROTOCOL_HALFBLOCK;
    config.color_depth_hint = 24;
    config.background_rgba = 0xFF000000u;

    CHECK(termage_context_create(&context, &config) == TERMAGE_STATUS_OK);

    for (i = 0U; i < 4U; ++i)
    {
        pixels[i * 4U + 0U] = 255;
        pixels[i * 4U + 1U] = 0;
        pixels[i * 4U + 2U] = 0;
        pixels[i * 4U + 3U] = 255;
        pixels[16U + i * 4U + 0U] = 0;
        pixels[16U + i * 4U + 1U] = 255;
        pixels[16U + i * 4U + 2U] = 0;
        pixels[16U + i * 4U + 3U] = 255;
    }

    status = termage_image_create_rgba(context, pixels, 4, 2, 16, &image);
    CHECK(status == TERMAGE_STATUS_OK);

    memset(&placement, 0, sizeof placement);
    placement.cols = 4;
    placement.rows = 2;
    placement.preserve_aspect = 0;
    placement.halign = -1;
    placement.valign = -1;

    status = termage_draw(context, image, &placement);
    CHECK(status == TERMAGE_STATUS_OK);
    status = termage_flush(context);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(capture.count > 0);

    CHECK(!CaptureContainsCString(&capture, "\x1b[1;1H"));
    CHECK(CaptureContainsCString(&capture, "38;2;255;0;0"));
    CHECK(CaptureContains(&capture, kHalfUtf8, sizeof kHalfUtf8));
    CHECK(CaptureCountByte(&capture, (uint8_t)'\n') == 1U);
    CHECK(CaptureContainsCString(&capture, "\x1b[0m\x1b[4D\x1b"
                                           "D"));
    CHECK(CaptureContainsCString(&capture, "\x1b[0m\n"));
    CHECK(!CaptureContainsCString(&capture, "\x1b[2;1H"));
    CHECK(!CaptureContainsCString(&capture, "\x1b"
                                            "7"));
    CHECK(!CaptureContainsCString(&capture, "\x1b"
                                            "8"));

    termage_image_destroy(image);
    termage_context_destroy(context);
    CaptureFree(&capture);
    return 0;
}

static int TestTallDrawUsesIndexForFinalRow(void)
{
    static const uint8_t pixels[2U * 4U * 4U] = {
        255U, 0U,   0U, 255U, 255U, 0U,   0U, 255U, 0U,   0U,   255U, 255U, 0U,   0U,   255U, 255U,
        0U,   255U, 0U, 255U, 0U,   255U, 0U, 255U, 255U, 255U, 255U, 255U, 255U, 255U, 255U, 255U};
    termage_config config;
    termage_context *context = NULL;
    termage_image *image = NULL;
    termage_placement placement;
    Capture capture;

    memset(&capture, 0, sizeof capture);
    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.write_fn = CaptureWrite;
    config.write_user_data = &capture;
    config.protocol_override = (int)TERMAGE_PROTOCOL_HALFBLOCK;
    config.color_depth_hint = 24;
    config.background_rgba = 0xFF000000u;
    CHECK(termage_context_create(&context, &config) == TERMAGE_STATUS_OK);
    ApplyCellMetrics((Context *)context);
    CHECK(termage_image_create_rgba(context, pixels, 2U, 4U, 8U, &image) == TERMAGE_STATUS_OK);

    memset(&placement, 0, sizeof placement);
    placement.cols = 2U;
    placement.rows = 2U;
    placement.preserve_aspect = 0;
    placement.halign = -1;
    placement.valign = -1;
    CHECK(termage_draw(context, image, &placement) == TERMAGE_STATUS_OK);
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);
    CHECK(CaptureContainsCString(&capture, "\x1b[0m\x1b[2D\x1b"
                                           "D"));
    CHECK(CaptureCountCString(&capture, "\xE2\x96\x80") == 4U);
    CHECK(CaptureCountByte(&capture, (uint8_t)'\n') == 1U);
    CHECK(!CaptureContainsCString(&capture, "\x1b[2D\x1b[1B"));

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
    termage_status status;

    memset(&capture, 0, sizeof capture);
    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.write_fn = CaptureWrite;
    config.write_user_data = &capture;
    config.protocol_override = (int)TERMAGE_PROTOCOL_HALFBLOCK;

    CHECK(termage_context_create(&context, &config) == TERMAGE_STATUS_OK);

    status = termage_draw(context, NULL, NULL);
    CHECK(status == TERMAGE_STATUS_INVALID_ARGUMENT);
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
    config.protocol_override = (int)TERMAGE_PROTOCOL_HALFBLOCK;

    CHECK(termage_context_create(&context, &config) == TERMAGE_STATUS_OK);

    vtable = Halfblock_GetVTable();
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
    if (TestExactTruecolor() != 0)
    {
        return 1;
    }

    if (TestExact256() != 0)
    {
        return 1;
    }

    if (TestExact16() != 0)
    {
        return 1;
    }

    if (TestDitherDeterminismAndDepthGate() != 0)
    {
        return 1;
    }

    if (TestDitherPinned16() != 0)
    {
        return 1;
    }

    if (TestSgrCollapseTruecolor() != 0)
    {
        return 1;
    }

    if (TestTransparentComposite() != 0)
    {
        return 1;
    }

    if (TestPreparedSessionDiffing() != 0)
    {
        return 1;
    }

    if (TestPreparedSessionSgrRestore() != 0)
    {
        return 1;
    }

    if (TestPreparedSessionSchedulingRates() != 0)
    {
        return 1;
    }

    if (TestGoldenFilesMatch() != 0)
    {
        return 1;
    }

    if (TestEndToEndPngTruecolor() != 0)
    {
        return 1;
    }

    if (TestEndToEndPng256() != 0)
    {
        return 1;
    }

    if (TestEndToEndPng16() != 0)
    {
        return 1;
    }

    if (TestDrawEmitsSmoke() != 0)
    {
        return 1;
    }

    if (TestTallDrawUsesIndexForFinalRow() != 0)
    {
        return 1;
    }

    if (TestDrawNullImage() != 0)
    {
        return 1;
    }

    if (TestClearRegion() != 0)
    {
        return 1;
    }

    return 0;
}
