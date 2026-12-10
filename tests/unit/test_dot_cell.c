#include "core.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(condition)                                                                           \
    do                                                                                             \
    {                                                                                              \
        if (!(condition))                                                                          \
        {                                                                                          \
            fprintf(stderr, "FAIL: %s:%d: %s\n", __FILE__, __LINE__, #condition);                  \
            return 1;                                                                              \
        }                                                                                          \
    } while (0)

typedef struct Capture
{
    uint8_t *data;
    size_t size;
    size_t capacity;
} Capture;

static int CaptureWrite(void *userData, const void *data, size_t size)
{
    Capture *capture = userData;
    if (capture->size + size > capture->capacity)
    {
        size_t capacity = capture->capacity == 0U ? 128U : capture->capacity;
        uint8_t *grown;
        while (capacity < capture->size + size)
            capacity *= 2U;
        grown = realloc(capture->data, capacity);
        if (grown == NULL)
            return 1;
        capture->data = grown;
        capture->capacity = capacity;
    }
    memcpy(capture->data + capture->size, data, size);
    capture->size += size;
    return 0;
}

static void FillSolid(uint8_t pixels[8U * 8U * 4U], uint8_t value)
{
    for (size_t index = 0U; index < 8U * 8U; ++index)
    {
        pixels[index * 4U] = value;
        pixels[index * 4U + 1U] = value;
        pixels[index * 4U + 2U] = value;
        pixels[index * 4U + 3U] = 255U;
    }
}

static int DrawPixels(const uint8_t pixels[8U * 8U * 4U], int depth,
                      termage_cell_resolution resolution, termage_cell_dither dither,
                      Capture *capture)
{
    termage_config config;
    termage_context *context = NULL;
    termage_image *image = NULL;
    termage_placement placement;
    Context *internal;

    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.write_fn = CaptureWrite;
    config.write_user_data = capture;
    config.protocol_override = TERMAGE_PROTOCOL_DOT_CELL;
    config.color_depth_hint = depth;
    config.cell_resolution = resolution;
    config.cell_dither = dither;
    config.background_rgba = 0xFF000000U;
    CHECK(termage_context_create(&context, &config) == TERMAGE_STATUS_OK);
    internal = (Context *)context;
    internal->metrics.cell_width_px = 1U;
    internal->metrics.cell_height_px = 2U;
    internal->metrics.grid_cols = 80U;
    internal->metrics.grid_rows = 24U;
    internal->metricsExact = true;
    CHECK(termage_image_create_rgba(context, pixels, 8U, 8U, 32U, &image) == TERMAGE_STATUS_OK);
    memset(&placement, 0, sizeof placement);
    placement.cols = 1U;
    placement.rows = 1U;
    placement.halign = -1;
    placement.valign = -1;
    CHECK(termage_draw(context, image, &placement) == TERMAGE_STATUS_OK);
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);
    termage_image_destroy(image);
    termage_context_destroy(context);
    return 0;
}

static int CheckGolden(const Capture *capture, const char *name)
{
    static const char *prefixes[] = {"tests/fixtures/dot_cell/", "../tests/fixtures/dot_cell/",
                                     "../../tests/fixtures/dot_cell/"};
    char path[256];
    FILE *file = NULL;
    uint8_t expected[512];
    size_t size;
    for (size_t index = 0U; index < sizeof prefixes / sizeof prefixes[0]; ++index)
    {
        snprintf(path, sizeof path, "%s%s", prefixes[index], name);
        file = fopen(path, "rb");
        if (file != NULL)
            break;
    }
    CHECK(file != NULL);
    size = fread(expected, 1U, sizeof expected, file);
    CHECK(!ferror(file));
    CHECK(feof(file));
    fclose(file);
    CHECK(capture->size == size);
    CHECK(memcmp(capture->data, expected, size) == 0);
    return 0;
}

static int TestDarkAndBright(void)
{
    uint8_t pixels[8U * 8U * 4U];
    Capture capture = {0};
    FillSolid(pixels, 0U);
    CHECK(
        DrawPixels(pixels, 24, TERMAGE_CELL_RESOLUTION_HIGH, TERMAGE_CELL_DITHER_INHERIT, &capture)
        == 0);
    CHECK(CheckGolden(&capture, "dark_1x1.bin") == 0);
    free(capture.data);
    memset(&capture, 0, sizeof capture);
    FillSolid(pixels, 255U);
    CHECK(
        DrawPixels(pixels, 24, TERMAGE_CELL_RESOLUTION_HIGH, TERMAGE_CELL_DITHER_INHERIT, &capture)
        == 0);
    CHECK(CheckGolden(&capture, "bright_1x1.bin") == 0);
    free(capture.data);
    return 0;
}

static int TestThresholdBitmapAndLitAverage(void)
{
    uint8_t pixels[8U * 8U * 4U];
    Capture capture = {0};
    FillSolid(pixels, 0U);
    for (uint32_t y = 0U; y < 2U; ++y)
        for (uint32_t x = 0U; x < 4U; ++x)
        {
            size_t offset = ((size_t)y * 8U + x) * 4U;
            pixels[offset] = pixels[offset + 1U] = pixels[offset + 2U] = 255U;
        }
    for (uint32_t y = 6U; y < 8U; ++y)
        for (uint32_t x = 0U; x < 4U; ++x)
        {
            size_t offset = ((size_t)y * 8U + x) * 4U;
            pixels[offset] = pixels[offset + 1U] = 255U;
        }
    CHECK(
        DrawPixels(pixels, 24, TERMAGE_CELL_RESOLUTION_HIGH, TERMAGE_CELL_DITHER_INHERIT, &capture)
        == 0);
    CHECK(CheckGolden(&capture, "threshold_1x1.bin") == 0);
    free(capture.data);

    memset(&capture, 0, sizeof capture);
    FillSolid(pixels, 0U);
    for (uint32_t y = 0U; y < 2U; ++y)
    {
        for (uint32_t x = 0U; x < 4U; ++x)
        {
            size_t left = ((size_t)y * 8U + x) * 4U;
            size_t right = ((size_t)y * 8U + x + 4U) * 4U;
            pixels[left] = pixels[left + 1U] = pixels[left + 2U] = 127U;
            pixels[right] = pixels[right + 1U] = pixels[right + 2U] = 128U;
        }
    }
    CHECK(
        DrawPixels(pixels, 24, TERMAGE_CELL_RESOLUTION_HIGH, TERMAGE_CELL_DITHER_INHERIT, &capture)
        == 0);
    CHECK(CheckGolden(&capture, "threshold_boundary_1x1.bin") == 0);
    free(capture.data);
    return 0;
}

static int TestPresetAndExtraDither(void)
{
    uint8_t pixels[8U * 8U * 4U];
    Capture low = {0};
    Capture extra = {0};
    FillSolid(pixels, 0U);
    for (uint32_t y = 0U; y < 2U; ++y)
    {
        for (uint32_t x = 0U; x < 8U; ++x)
        {
            size_t offset = ((size_t)y * 8U + x) * 4U;
            pixels[offset] = pixels[offset + 1U] = pixels[offset + 2U] = 255U;
        }
    }
    CHECK(DrawPixels(pixels, 16, TERMAGE_CELL_RESOLUTION_LOW, TERMAGE_CELL_DITHER_INHERIT, &low)
          == 0);
    CHECK(DrawPixels(pixels, 16, TERMAGE_CELL_RESOLUTION_EXTRA, TERMAGE_CELL_DITHER_INHERIT, &extra)
          == 0);
    CHECK(CheckGolden(&low, "low_1x1.bin") == 0);
    CHECK(CheckGolden(&extra, "extra_1x1.bin") == 0);
    CHECK(low.size != extra.size || memcmp(low.data, extra.data, low.size) != 0);
    free(low.data);
    free(extra.data);
    memset(&low, 0, sizeof low);
    memset(&extra, 0, sizeof extra);
    FillSolid(pixels, 0U);
    for (size_t index = 0U; index < 8U * 8U; ++index)
    {
        pixels[index * 4U] = (uint8_t)(72U + index * 2U);
        pixels[index * 4U + 1U] = (uint8_t)(90U + index);
        pixels[index * 4U + 2U] = (uint8_t)(150U - index);
    }
    CHECK(DrawPixels(pixels, 16, TERMAGE_CELL_RESOLUTION_EXTRA, TERMAGE_CELL_DITHER_INHERIT, &low)
          == 0);
    CHECK(DrawPixels(pixels, 16, TERMAGE_CELL_RESOLUTION_EXTRA, TERMAGE_CELL_DITHER_OFF, &extra)
          == 0);
    CHECK(low.size != extra.size || memcmp(low.data, extra.data, low.size) != 0);
    free(low.data);
    free(extra.data);
    return 0;
}

int main(void)
{
    if (TestDarkAndBright() != 0 || TestThresholdBitmapAndLitAverage() != 0
        || TestPresetAndExtraDither() != 0)
        return 1;
    return 0;
}
