#include "core.h"
#include "backends/cell_common.h"

#include <stdio.h>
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

static int TestDefaults(void)
{
    termage_config config;
    Context context;

    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    CHECK(Context_Init(&context, &config) == TERMAGE_STATUS_OK);
    CHECK(context.cellResolution == TERMAGE_CELL_RESOLUTION_HIGH);
    CHECK(context.blockfitGrid == 8U);
    CHECK(context.blockfitGlyphs == TERMAGE_BLOCKFIT_GLYPHS_STANDARD);
    CHECK(context.cellDither == TERMAGE_CELL_DITHER_OFF);
    Context_Deinit(&context);
    return 0;
}

static int TestPresetAndGranularValues(void)
{
    termage_config config;
    Context context;

    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.cell_resolution = TERMAGE_CELL_RESOLUTION_LOW;
    config.blockfit_grid = 8U;
    config.cell_dither = TERMAGE_CELL_DITHER_FS;
    CHECK(Context_Init(&context, &config) == TERMAGE_STATUS_OK);
    CHECK(context.cellResolution == TERMAGE_CELL_RESOLUTION_LOW);
    CHECK(context.blockfitGrid == 8U);
    CHECK(context.blockfitGlyphs == TERMAGE_BLOCKFIT_GLYPHS_MINIMAL);
    CHECK(context.cellDither == TERMAGE_CELL_DITHER_FS);
    CHECK(context.cellResolutionExplicit);
    CHECK(context.blockfitGridExplicit);
    CHECK(context.cellDitherExplicit);
    CHECK(!context.blockfitGlyphsExplicit);
    Context_Deinit(&context);
    return 0;
}

static int TestInvalidValuesUseDefaults(void)
{
    termage_config config;
    Context context;

    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.cell_resolution = (termage_cell_resolution)99;
    config.cell_dither = (termage_cell_dither)99;
    config.blockfit_grid = 3U;
    config.blockfit_glyphs = (termage_blockfit_glyphs)99;
    CHECK(Context_Init(&context, &config) == TERMAGE_STATUS_OK);
    CHECK(context.cellResolution == TERMAGE_CELL_RESOLUTION_HIGH);
    CHECK(context.blockfitGrid == 8U);
    CHECK(context.blockfitGlyphs == TERMAGE_BLOCKFIT_GLYPHS_STANDARD);
    CHECK(context.cellDither == TERMAGE_CELL_DITHER_OFF);
    Context_Deinit(&context);
    return 0;
}

static int TestNextRowKeepsStartingColumn(void)
{
    static const uint8_t expected[] = "\x1b[0m\x1b[3D\x1b" "D";
    Buffer buffer = {0};

    CHECK(Buffer_Init(&buffer, 0U));
    CHECK(CellCommon_AppendNextRow(&buffer, 3U) == TERMAGE_STATUS_OK);
    CHECK(buffer.count == sizeof expected - 1U);
    CHECK(memcmp(buffer.data, expected, sizeof expected - 1U) == 0);
    CHECK(CellCommon_AppendNextRow(&buffer, 0U) == TERMAGE_STATUS_INVALID_ARGUMENT);
    Buffer_Destroy(&buffer);
    return 0;
}

int main(void)
{
    CHECK(TestDefaults() == 0);
    CHECK(TestPresetAndGranularValues() == 0);
    CHECK(TestInvalidValuesUseDefaults() == 0);
    CHECK(TestNextRowKeepsStartingColumn() == 0);
    return 0;
}
