#include "backends/blockfit.h"
#include "core.h"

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
    uint8_t data[4096];
    size_t count;
} Capture;

static int GoldenEquals(const char *name, const uint8_t *actual, size_t actualSize)
{
    char path[256];
    FILE *file;
    long size;
    uint8_t bytes[4096];

    if (snprintf(path, sizeof path, "tests/fixtures/blockfit/%s", name) < 0)
        return 0;
    file = fopen(path, "rb");
    if (file == NULL)
        return 0;
    if (fseek(file, 0, SEEK_END) != 0 || (size = ftell(file)) < 0 || fseek(file, 0, SEEK_SET) != 0
        || (size_t)size > sizeof bytes || fread(bytes, 1U, (size_t)size, file) != (size_t)size)
    {
        fclose(file);
        return 0;
    }
    fclose(file);
    return (size_t)size == actualSize && memcmp(bytes, actual, actualSize) == 0;
}

static int CaptureWrite(void *userData, const void *data, size_t size)
{
    Capture *capture = userData;
    if (size > sizeof capture->data - capture->count)
        return 1;
    memcpy(capture->data + capture->count, data, size);
    capture->count += size;
    return 0;
}

static uint32_t Popcount(uint64_t mask)
{
    uint32_t count = 0U;
    while (mask != 0U)
    {
        count += (uint32_t)(mask & 1U);
        mask >>= 1U;
    }
    return count;
}

static int TestCandidates(void)
{
    static const uint8_t documentedCoverage[28] = {0U,  64U, 32U, 32U, 32U, 32U, 16U, 16U, 16U, 16U,
                                                   32U, 32U, 8U,  16U, 24U, 32U, 40U, 48U, 56U, 8U,
                                                   16U, 24U, 40U, 48U, 56U, 16U, 32U, 48U};
    const BlockfitGlyph *minimal;
    const BlockfitGlyph *standard;
    const BlockfitGlyph *full;
    size_t minimalCount = Blockfit_GetCandidates(TERMAGE_BLOCKFIT_GLYPHS_MINIMAL, &minimal);
    size_t standardCount = Blockfit_GetCandidates(TERMAGE_BLOCKFIT_GLYPHS_STANDARD, &standard);
    size_t fullCount = Blockfit_GetCandidates(TERMAGE_BLOCKFIT_GLYPHS_FULL, &full);
    size_t index;

    CHECK(minimalCount == 12U);
    CHECK(standardCount == 25U);
    CHECK(fullCount == 28U);
    CHECK(Backend_Get(TERMAGE_PROTOCOL_BLOCKFIT) == Blockfit_GetVTable());
    for (index = 0U; index < fullCount; ++index)
    {
        CHECK(full[index].coverage == documentedCoverage[index]);
        CHECK(full[index].coverage == Popcount(full[index].mask));
    }
    for (index = 0U; index < minimalCount; ++index)
    {
        CHECK(minimal[index].coverage == Popcount(minimal[index].mask));
        CHECK(minimal[index].codepoint == standard[index].codepoint);
    }
    for (index = 0U; index < standardCount; ++index)
    {
        CHECK(standard[index].coverage == Popcount(standard[index].mask));
        CHECK(standard[index].codepoint == full[index].codepoint);
    }
    return 0;
}

static int TestExactTruecolorAndGolden(void)
{
    static const char expected[] = "\x1b[38;2;0;0;0;48;2;255;0;0m \x1b[0m\n";
    uint8_t pixels[8U * 8U * 4U];
    termage_config config;
    termage_context *publicContext = NULL;
    termage_image *publicImage = NULL;
    termage_placement placement;
    Capture capture = {{0U}, 0U};
    Context *context;
    const BackendVTable *backend = Blockfit_GetVTable();
    size_t index;

    for (index = 0U; index < 64U; ++index)
    {
        pixels[index * 4U] = 255U;
        pixels[index * 4U + 1U] = 0U;
        pixels[index * 4U + 2U] = 0U;
        pixels[index * 4U + 3U] = 255U;
    }
    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.write_fn = CaptureWrite;
    config.write_user_data = &capture;
    config.protocol_override = TERMAGE_PROTOCOL_BLOCKFIT;
    config.color_depth_hint = 24;
    CHECK(termage_context_create(&publicContext, &config) == TERMAGE_STATUS_OK);
    context = (Context *)publicContext;
    context->metrics.cell_width_px = 1U;
    context->metrics.cell_height_px = 1U;
    context->metrics.grid_cols = 80U;
    context->metrics.grid_rows = 24U;
    context->metricsExact = true;
    CHECK(termage_image_create_rgba(publicContext, pixels, 8U, 8U, 32U, &publicImage)
          == TERMAGE_STATUS_OK);
    memset(&placement, 0, sizeof placement);
    placement.cols = 1U;
    placement.rows = 1U;
    placement.halign = -1;
    placement.valign = -1;
    CHECK(termage_draw(publicContext, publicImage, &placement) == TERMAGE_STATUS_OK);
    CHECK(termage_flush(publicContext) == TERMAGE_STATUS_OK);
    CHECK(capture.count == sizeof expected - 1U);
    CHECK(memcmp(capture.data, expected, sizeof expected - 1U) == 0);
    CHECK(GoldenEquals("truecolor_uniform_tie_1x1.bin", capture.data, capture.count));
    CHECK(backend->capabilities.cellText);
    termage_image_destroy(publicImage);
    termage_context_destroy(publicContext);
    return 0;
}

static int TestGlyphClassFixture(void)
{
    static const uint32_t codepoints[6] = {0x258CU, 0x2580U, 0x2598U, 0x259AU, 0x2581U, 0x2591U};
    static const char expected[] =
        "\x1b[38;2;255;0;0;48;2;0;0;0m"
        "\xE2\x96\x8C\xE2\x96\x80\xE2\x96\x98\xE2\x96\x9A\xE2\x96\x81\xE2\x96\x91"
        "\x1b[0m\n";
    const BlockfitGlyph *candidates;
    size_t candidateCount = Blockfit_GetCandidates(TERMAGE_BLOCKFIT_GLYPHS_FULL, &candidates);
    uint8_t pixels[48U * 8U * 4U];
    termage_config config;
    termage_context *publicContext = NULL;
    termage_image *publicImage = NULL;
    termage_placement placement;
    Capture capture = {{0U}, 0U};
    Context *context;
    size_t classIndex;

    memset(pixels, 0, sizeof pixels);
    for (classIndex = 0U; classIndex < 6U; ++classIndex)
    {
        size_t candidateIndex;
        const BlockfitGlyph *glyph = NULL;
        for (candidateIndex = 0U; candidateIndex < candidateCount; ++candidateIndex)
        {
            if (candidates[candidateIndex].codepoint == codepoints[classIndex])
            {
                glyph = &candidates[candidateIndex];
                break;
            }
        }
        CHECK(glyph != NULL);
        for (uint32_t y = 0U; y < 8U; ++y)
        {
            for (uint32_t x = 0U; x < 8U; ++x)
            {
                size_t pixelIndex = ((size_t)y * 48U + classIndex * 8U + x) * 4U;
                bool foreground = (glyph->mask & (UINT64_C(1) << (y * 8U + x))) != 0U;
                pixels[pixelIndex] = foreground ? 255U : 0U;
                pixels[pixelIndex + 3U] = 255U;
            }
        }
    }
    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.write_fn = CaptureWrite;
    config.write_user_data = &capture;
    config.protocol_override = TERMAGE_PROTOCOL_BLOCKFIT;
    config.color_depth_hint = 24;
    config.blockfit_glyphs = TERMAGE_BLOCKFIT_GLYPHS_FULL;
    CHECK(termage_context_create(&publicContext, &config) == TERMAGE_STATUS_OK);
    context = (Context *)publicContext;
    context->metrics.cell_width_px = 1U;
    context->metrics.cell_height_px = 1U;
    context->metricsExact = true;
    CHECK(termage_image_create_rgba(publicContext, pixels, 48U, 8U, 192U, &publicImage)
          == TERMAGE_STATUS_OK);
    memset(&placement, 0, sizeof placement);
    placement.cols = 6U;
    placement.rows = 1U;
    placement.halign = -1;
    placement.valign = -1;
    CHECK(termage_draw(publicContext, publicImage, &placement) == TERMAGE_STATUS_OK);
    CHECK(termage_flush(publicContext) == TERMAGE_STATUS_OK);
    CHECK(capture.count == sizeof expected - 1U);
    CHECK(memcmp(capture.data, expected, sizeof expected - 1U) == 0);
    CHECK(GoldenEquals("truecolor_classes_6x1.bin", capture.data, capture.count));
    termage_image_destroy(publicImage);
    termage_context_destroy(publicContext);
    return 0;
}

static int TestGridTwoMatchesHalfblockAndLimits(void)
{
    static const char expected[] = "\x1b[38;2;255;0;0;48;2;0;0;255m\xE2\x96\x80\x1b[0m\n";
    uint8_t pixels[16U] = {255U, 0U, 0U,   255U, 255U, 0U, 0U,   255U,
                           0U,   0U, 255U, 255U, 0U,   0U, 255U, 255U};
    termage_config config;
    termage_context *publicContext = NULL;
    termage_image *publicImage = NULL;
    termage_placement placement;
    Capture capture = {{0U}, 0U};
    Context *context;

    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.write_fn = CaptureWrite;
    config.write_user_data = &capture;
    config.protocol_override = TERMAGE_PROTOCOL_BLOCKFIT;
    config.color_depth_hint = 24;
    config.blockfit_grid = 2U;
    config.blockfit_glyphs = TERMAGE_BLOCKFIT_GLYPHS_MINIMAL;
    CHECK(termage_context_create(&publicContext, &config) == TERMAGE_STATUS_OK);
    context = (Context *)publicContext;
    context->metrics.cell_width_px = 1U;
    context->metrics.cell_height_px = 2U;
    context->metrics.grid_cols = 80U;
    context->metrics.grid_rows = 24U;
    context->metricsExact = true;
    CHECK(termage_image_create_rgba(publicContext, pixels, 2U, 2U, 8U, &publicImage)
          == TERMAGE_STATUS_OK);
    memset(&placement, 0, sizeof placement);
    placement.cols = 1U;
    placement.rows = 1U;
    placement.halign = -1;
    placement.valign = -1;
    CHECK(termage_draw(publicContext, publicImage, &placement) == TERMAGE_STATUS_OK);
    CHECK(termage_flush(publicContext) == TERMAGE_STATUS_OK);
    CHECK(capture.count == sizeof expected - 1U);
    CHECK(memcmp(capture.data, expected, sizeof expected - 1U) == 0);
    placement.cols = TERMAGE_MAX_IMAGE_DIMENSION + 1U;
    CHECK(termage_draw(publicContext, publicImage, &placement) == TERMAGE_STATUS_INVALID_ARGUMENT);
    termage_image_destroy(publicImage);
    termage_context_destroy(publicContext);
    return 0;
}

static int TestSessionStableFrame(void)
{
    uint8_t pixels[4U] = {20U, 30U, 40U, 255U};
    termage_config config;
    termage_context *publicContext = NULL;
    termage_animation *animation = NULL;
    termage_placement placement;
    Capture capture = {{0U}, 0U};
    Context *context;
    uint64_t nextDue = 0U;

    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.write_fn = CaptureWrite;
    config.write_user_data = &capture;
    config.protocol_override = TERMAGE_PROTOCOL_BLOCKFIT;
    config.color_depth_hint = 24;
    CHECK(termage_context_create(&publicContext, &config) == TERMAGE_STATUS_OK);
    context = (Context *)publicContext;
    context->metrics.cell_width_px = 1U;
    context->metrics.cell_height_px = 2U;
    context->metricsExact = true;
    CHECK(termage_animation_create(publicContext, &animation) == TERMAGE_STATUS_OK);
    CHECK(termage_animation_feed_frame(animation, pixels, 1U, 1U, 4U, 10U) == TERMAGE_STATUS_OK);
    CHECK(termage_animation_feed_frame(animation, pixels, 1U, 1U, 4U, 10U) == TERMAGE_STATUS_OK);
    memset(&placement, 0, sizeof placement);
    placement.cols = 1U;
    placement.rows = 1U;
    placement.halign = -1;
    placement.valign = -1;
    CHECK(termage_animation_play(animation, &placement, 0U, &nextDue) == TERMAGE_STATUS_OK);
    CHECK(context->blockfitPreviousValid);
    CHECK(capture.count > 0U);
    capture.count = 0U;
    CHECK(termage_animation_tick(animation, nextDue, &nextDue) == TERMAGE_STATUS_OK);
    CHECK(context->blockfitFrame.count == 0U);
    CHECK(capture.count == 0U);
    CHECK(termage_animation_stop(animation) == TERMAGE_STATUS_OK);
    termage_animation_destroy(animation);
    termage_context_destroy(publicContext);
    return 0;
}

static int TestOneShotPreservesPreparedSession(void)
{
    uint8_t firstFrame[4U] = {20U, 30U, 40U, 255U};
    uint8_t secondFrame[4U] = {40U, 30U, 20U, 255U};
    termage_config config;
    termage_context *publicContext = NULL;
    termage_animation *animation = NULL;
    termage_image *publicImage = NULL;
    termage_placement placement;
    Capture capture = {{0U}, 0U};
    Context *context;
    uint64_t nextDue = 0U;

    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.write_fn = CaptureWrite;
    config.write_user_data = &capture;
    config.protocol_override = TERMAGE_PROTOCOL_BLOCKFIT;
    config.color_depth_hint = 24;
    CHECK(termage_context_create(&publicContext, &config) == TERMAGE_STATUS_OK);
    context = (Context *)publicContext;
    context->metrics.cell_width_px = 1U;
    context->metrics.cell_height_px = 2U;
    context->metricsExact = true;
    CHECK(termage_animation_create(publicContext, &animation) == TERMAGE_STATUS_OK);
    CHECK(termage_animation_feed_frame(animation, firstFrame, 1U, 1U, 4U, 10U)
          == TERMAGE_STATUS_OK);
    CHECK(termage_animation_feed_frame(animation, secondFrame, 1U, 1U, 4U, 10U)
          == TERMAGE_STATUS_OK);
    CHECK(termage_image_create_rgba(publicContext, firstFrame, 1U, 1U, 4U, &publicImage)
          == TERMAGE_STATUS_OK);
    memset(&placement, 0, sizeof placement);
    placement.cols = 1U;
    placement.rows = 1U;
    placement.halign = -1;
    placement.valign = -1;
    CHECK(termage_animation_play(animation, &placement, 0U, &nextDue) == TERMAGE_STATUS_OK);
    CHECK(context->blockfitSessionPrepared);
    CHECK(termage_draw(publicContext, publicImage, &placement) == TERMAGE_STATUS_OK);
    CHECK(context->blockfitSessionPrepared);
    CHECK(termage_animation_tick(animation, nextDue, &nextDue) == TERMAGE_STATUS_OK);
    CHECK(context->blockfitSessionPrepared);
    CHECK(termage_animation_stop(animation) == TERMAGE_STATUS_OK);
    termage_image_destroy(publicImage);
    termage_animation_destroy(animation);
    termage_context_destroy(publicContext);
    return 0;
}

int main(void)
{
    CHECK(TestCandidates() == 0);
    CHECK(TestExactTruecolorAndGolden() == 0);
    CHECK(TestGlyphClassFixture() == 0);
    CHECK(TestGridTwoMatchesHalfblockAndLimits() == 0);
    CHECK(TestSessionStableFrame() == 0);
    CHECK(TestOneShotPreservesPreparedSession() == 0);
    return 0;
}
