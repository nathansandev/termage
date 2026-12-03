#include "blockfit.h"

#include "cell_common.h"
#include "geometry.h"

#include <stdio.h>
#include <stdlib.h>

enum
{
    GlyphSpace,
    GlyphFull,
    GlyphUpper,
    GlyphLower,
    GlyphLeft,
    GlyphRight,
    GlyphUpperLeft,
    GlyphUpperRight,
    GlyphLowerLeft,
    GlyphLowerRight,
    GlyphDiagonalA,
    GlyphDiagonalB,
    GlyphLower1,
    GlyphLower2,
    GlyphLower3,
    GlyphLower4,
    GlyphLower5,
    GlyphLower6,
    GlyphLower7,
    GlyphLeft1,
    GlyphLeft2,
    GlyphLeft3,
    GlyphLeft5,
    GlyphLeft6,
    GlyphLeft7,
    GlyphShadeLight,
    GlyphShadeMedium,
    GlyphShadeDark
};

static const uint8_t s_minimal[] = {GlyphSpace,      GlyphFull,       GlyphUpper,
                                    GlyphLower,      GlyphLeft,       GlyphRight,
                                    GlyphUpperLeft,  GlyphUpperRight, GlyphLowerLeft,
                                    GlyphLowerRight, GlyphDiagonalA,  GlyphDiagonalB};
static const uint8_t s_standard[] = {
    GlyphSpace,     GlyphFull,      GlyphUpper,      GlyphLower,     GlyphLeft,
    GlyphRight,     GlyphUpperLeft, GlyphUpperRight, GlyphLowerLeft, GlyphLowerRight,
    GlyphDiagonalA, GlyphDiagonalB, GlyphLower1,     GlyphLower2,    GlyphLower3,
    GlyphLower4,    GlyphLower5,    GlyphLower6,     GlyphLower7,    GlyphLeft1,
    GlyphLeft2,     GlyphLeft3,     GlyphLeft5,      GlyphLeft6,     GlyphLeft7};
static const uint8_t s_full[] = {GlyphSpace,     GlyphFull,       GlyphUpper,       GlyphLower,
                                 GlyphLeft,      GlyphRight,      GlyphUpperLeft,   GlyphUpperRight,
                                 GlyphLowerLeft, GlyphLowerRight, GlyphDiagonalA,   GlyphDiagonalB,
                                 GlyphLower1,    GlyphLower2,     GlyphLower3,      GlyphLower4,
                                 GlyphLower5,    GlyphLower6,     GlyphLower7,      GlyphLeft1,
                                 GlyphLeft2,     GlyphLeft3,      GlyphLeft5,       GlyphLeft6,
                                 GlyphLeft7,     GlyphShadeLight, GlyphShadeMedium, GlyphShadeDark};

static uint64_t Blockfit_RectMask(uint32_t x0, uint32_t y0, uint32_t width, uint32_t height)
{
    uint64_t mask = 0U;
    uint32_t y;

    for (y = y0; y < y0 + height; ++y)
    {
        uint32_t x;
        for (x = x0; x < x0 + width; ++x)
        {
            mask |= UINT64_C(1) << (y * 8U + x);
        }
    }
    return mask;
}

static BlockfitGlyph Blockfit_Glyph(uint8_t id)
{
    BlockfitGlyph glyph = {0U, 0U, 0U};
    uint32_t width;
    uint32_t index;

    switch (id)
    {
    case GlyphFull:
        glyph.codepoint = 0x2588U;
        glyph.mask = UINT64_MAX;
        break;
    case GlyphUpper:
        glyph.codepoint = 0x2580U;
        glyph.mask = Blockfit_RectMask(0, 0, 8, 4);
        break;
    case GlyphLower:
        glyph.codepoint = 0x2584U;
        glyph.mask = Blockfit_RectMask(0, 4, 8, 4);
        break;
    case GlyphLeft:
        glyph.codepoint = 0x258CU;
        glyph.mask = Blockfit_RectMask(0, 0, 4, 8);
        break;
    case GlyphRight:
        glyph.codepoint = 0x2590U;
        glyph.mask = Blockfit_RectMask(4, 0, 4, 8);
        break;
    case GlyphUpperLeft:
        glyph.codepoint = 0x2598U;
        glyph.mask = Blockfit_RectMask(0, 0, 4, 4);
        break;
    case GlyphUpperRight:
        glyph.codepoint = 0x259DU;
        glyph.mask = Blockfit_RectMask(4, 0, 4, 4);
        break;
    case GlyphLowerLeft:
        glyph.codepoint = 0x2596U;
        glyph.mask = Blockfit_RectMask(0, 4, 4, 4);
        break;
    case GlyphLowerRight:
        glyph.codepoint = 0x2597U;
        glyph.mask = Blockfit_RectMask(4, 4, 4, 4);
        break;
    case GlyphDiagonalA:
    case GlyphDiagonalB:
        glyph.codepoint = id == GlyphDiagonalA ? 0x259AU : 0x259EU;
        glyph.mask = id == GlyphDiagonalA
                         ? Blockfit_RectMask(0U, 0U, 4U, 4U) | Blockfit_RectMask(4U, 4U, 4U, 4U)
                         : Blockfit_RectMask(4U, 0U, 4U, 4U) | Blockfit_RectMask(0U, 4U, 4U, 4U);
        break;
    case GlyphLower1:
    case GlyphLower2:
    case GlyphLower3:
    case GlyphLower4:
    case GlyphLower5:
    case GlyphLower6:
    case GlyphLower7:
        width = (uint32_t)(id - GlyphLower1) + 1U;
        if (id >= GlyphLower5)
            width = (uint32_t)(id - GlyphLower5) + 5U;
        glyph.codepoint = 0x2580U + width;
        glyph.mask = Blockfit_RectMask(0U, 8U - width, 8U, width);
        break;
    case GlyphLeft1:
    case GlyphLeft2:
    case GlyphLeft3:
    case GlyphLeft5:
    case GlyphLeft6:
    case GlyphLeft7:
        width = (uint32_t)(id - GlyphLeft1) + 1U;
        if (id >= GlyphLeft5)
            width = (uint32_t)(id - GlyphLeft5) + 5U;
        glyph.codepoint = 0x2588U + (8U - width);
        glyph.mask = Blockfit_RectMask(0U, 0U, width, 8U);
        break;
    case GlyphShadeLight:
    case GlyphShadeMedium:
    case GlyphShadeDark:
        glyph.codepoint = 0x2591U + (uint32_t)(id - GlyphShadeLight);
        for (index = 0U; index < 64U; ++index)
        {
            if ((index % 4U) < (uint32_t)(id - GlyphShadeLight + 1U))
                glyph.mask |= UINT64_C(1) << index;
        }
        break;
    case GlyphSpace:
    default:
        glyph.codepoint = 0x20U;
        break;
    }

    {
        uint64_t bits = glyph.mask;
        while (bits != 0U)
        {
            glyph.coverage = (uint8_t)(glyph.coverage + (uint8_t)(bits & 1U));
            bits >>= 1U;
        }
    }
    return glyph;
}

size_t Blockfit_GetCandidates(termage_blockfit_glyphs set, const BlockfitGlyph **out)
{
    static _Thread_local BlockfitGlyph glyphs[3][28];
    const uint8_t *ids;
    size_t setIndex;
    size_t count;
    size_t index;

    if (out == NULL)
        return 0U;
    if (set == TERMAGE_BLOCKFIT_GLYPHS_MINIMAL)
    {
        count = sizeof s_minimal;
        ids = s_minimal;
        setIndex = 0U;
    }
    else if (set == TERMAGE_BLOCKFIT_GLYPHS_STANDARD)
    {
        count = sizeof s_standard;
        ids = s_standard;
        setIndex = 1U;
    }
    else
    {
        count = sizeof s_full;
        ids = s_full;
        setIndex = 2U;
    }
    for (index = 0U; index < count; ++index)
        glyphs[setIndex][index] = Blockfit_Glyph(ids[index]);
    *out = glyphs[setIndex];
    return count;
}

static bool Blockfit_AppendUtf8(Buffer *buffer, uint32_t codepoint)
{
    uint8_t bytes[3] = {(uint8_t)(0xE0U | (codepoint >> 12U)),
                        (uint8_t)(0x80U | ((codepoint >> 6U) & 0x3FU)),
                        (uint8_t)(0x80U | (codepoint & 0x3FU))};
    if (codepoint < 0x80U)
        return Buffer_AppendByte(buffer, (uint8_t)codepoint);
    return Buffer_Append(buffer, bytes, sizeof bytes);
}

static bool Blockfit_ColorEqual(const CellColorSpec *left, const CellColorSpec *right)
{
    if (left->mode != right->mode)
        return false;
    if (left->mode == 24U)
        return left->r == right->r && left->g == right->g && left->b == right->b;
    return left->idx == right->idx;
}

static uint32_t Blockfit_Pack(const uint8_t rgb[3], uint8_t glyph)
{
    return ((uint32_t)glyph << 24U) | ((uint32_t)rgb[0] << 16U) | ((uint32_t)rgb[1] << 8U) | rgb[2];
}

static void Blockfit_FitCell(const Image *sample, uint32_t x0, uint32_t y0, uint32_t grid,
                             termage_blockfit_glyphs set, termage_cell *out)
{
    const BlockfitGlyph *candidates;
    size_t candidateCount = Blockfit_GetCandidates(set, &candidates);
    uint64_t bestError = UINT64_MAX;
    size_t candidateIndex;
    uint8_t bestFg[3] = {0U, 0U, 0U};
    uint8_t bestBg[3] = {0U, 0U, 0U};
    uint8_t bestGlyph = 0U;

    for (candidateIndex = 0U; candidateIndex < candidateCount; ++candidateIndex)
    {
        uint64_t sums[2][3] = {{0U, 0U, 0U}, {0U, 0U, 0U}};
        uint32_t counts[2] = {0U, 0U};
        uint8_t colors[2][3];
        uint64_t error = 0U;
        uint32_t y;
        for (y = 0U; y < grid; ++y)
        {
            uint32_t x;
            for (x = 0U; x < grid; ++x)
            {
                uint32_t mx = ((2U * x + 1U) * 4U) / grid;
                uint32_t my = ((2U * y + 1U) * 4U) / grid;
                uint32_t bit = my * 8U + mx;
                unsigned setIndex = (candidates[candidateIndex].mask & (UINT64_C(1) << bit)) != 0U;
                const uint8_t *pixel =
                    sample->pixels + (size_t)(y0 + y) * sample->stride + (size_t)(x0 + x) * 4U;
                uint32_t channel;
                for (channel = 0U; channel < 3U; ++channel)
                    sums[setIndex][channel] += pixel[channel];
                counts[setIndex]++;
            }
        }
        for (unsigned group = 0U; group < 2U; ++group)
        {
            uint32_t channel;
            for (channel = 0U; channel < 3U; ++channel)
                colors[group][channel] =
                    counts[group] == 0U
                        ? 0U
                        : (uint8_t)((sums[group][channel] + counts[group] / 2U) / counts[group]);
        }
        for (y = 0U; y < grid; ++y)
        {
            uint32_t x;
            for (x = 0U; x < grid; ++x)
            {
                uint32_t mx = ((2U * x + 1U) * 4U) / grid;
                uint32_t my = ((2U * y + 1U) * 4U) / grid;
                uint32_t bit = my * 8U + mx;
                unsigned group = (candidates[candidateIndex].mask & (UINT64_C(1) << bit)) != 0U;
                const uint8_t *pixel =
                    sample->pixels + (size_t)(y0 + y) * sample->stride + (size_t)(x0 + x) * 4U;
                static const uint32_t weights[3] = {299U, 587U, 114U};
                uint32_t channel;
                for (channel = 0U; channel < 3U; ++channel)
                {
                    int32_t delta = (int32_t)pixel[channel] - colors[group][channel];
                    error += (uint64_t)weights[channel] * (uint32_t)(delta * delta);
                }
            }
        }
        if (error < bestError)
        {
            bestError = error;
            memcpy(bestFg, colors[1], 3U);
            memcpy(bestBg, colors[0], 3U);
            bestGlyph = (uint8_t)candidateIndex;
        }
    }
    out->fg = Blockfit_Pack(bestFg, bestGlyph);
    out->bg = ((uint32_t)bestBg[0] << 16U) | ((uint32_t)bestBg[1] << 8U) | bestBg[2];
}

static int Blockfit_Depth(const Context *context)
{
    return context->colorDepthHint == 16 || context->colorDepthHint == 256 ? context->colorDepthHint
                                                                           : 24;
}

static termage_status Blockfit_Encode(Context *context, const Image *image, uint32_t cols,
                                      uint32_t rows, uint32_t originCol, uint32_t originRow,
                                      bool session)
{
    Image scaled;
    termage_status status;
    uint32_t grid = context->blockfitGrid;
    uint32_t width;
    uint32_t height;
    size_t cellCount;
    termage_cell *current = session ? context->blockfitCurrentCells : NULL;
    size_t index;
    bool haveSgr = false;
    CellColorSpec lastFg = {0};
    CellColorSpec lastBg = {0};

    if (cols > UINT32_MAX / grid || rows > UINT32_MAX / grid)
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    if (!Termage_SizeMul(cols, rows, &cellCount) || cellCount > TERMAGE_MAX_IMAGE_PIXELS)
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    width = cols * grid;
    height = rows * grid;
    if (!session)
    {
        current = calloc(cellCount, sizeof *current);
        if (current == NULL)
            return TERMAGE_STATUS_OUT_OF_MEMORY;
    }
    status = Scale_BoxToBuffer(image, width, height, context->blockfitScaled.data,
                               context->blockfitScaled.capacity);
    if (status != TERMAGE_STATUS_OK)
        goto done;
    memset(&scaled, 0, sizeof scaled);
    scaled.pixels = context->blockfitScaled.data;
    scaled.width = width;
    scaled.height = height;
    scaled.stride = width * 4U;
    Composite_OverBg(&scaled, context->backgroundRgba);
    if (context->cellDither == TERMAGE_CELL_DITHER_FS)
        CellCommon_Dither(&scaled, Blockfit_Depth(context));

    for (uint32_t row = 0U; row < rows; ++row)
    {
        for (uint32_t col = 0U; col < cols; ++col)
            Blockfit_FitCell(&scaled, col * grid, row * grid, grid, context->blockfitGlyphs,
                             &current[(size_t)row * cols + col]);
    }
    Buffer_Clear(&context->blockfitFrame);
    for (index = 0U; index < cellCount; ++index)
    {
        const termage_cell *cell = &current[index];
        uint8_t glyphIndex = (uint8_t)(cell->fg >> 24U);
        uint32_t fgRgb = cell->fg & 0xFFFFFFU;
        CellColorSpec fg = {(uint16_t)Blockfit_Depth(context), (uint8_t)(fgRgb >> 16U),
                            (uint8_t)(fgRgb >> 8U), (uint8_t)fgRgb, 0U};
        CellColorSpec bg = {(uint16_t)Blockfit_Depth(context), (uint8_t)(cell->bg >> 16U),
                            (uint8_t)(cell->bg >> 8U), (uint8_t)cell->bg, 0U};
        const BlockfitGlyph *candidates;
        (void)Blockfit_GetCandidates(context->blockfitGlyphs, &candidates);
        if (session && context->blockfitPreviousValid
            && CellCommon_CellEqual(cell, &context->blockfitPreviousCells[index]))
            continue;
        if (session)
        {
            char move[48];
            int length =
                snprintf(move, sizeof move, "\x1b[%u;%uH", originRow + (uint32_t)(index / cols),
                         originCol + (uint32_t)(index % cols));
            if (length < 0 || (size_t)length >= sizeof move
                || !Buffer_Append(&context->blockfitFrame, move, (size_t)length))
            {
                status = TERMAGE_STATUS_OUT_OF_MEMORY;
                goto done;
            }
            haveSgr = false;
        }
        if (Blockfit_Depth(context) == 256)
        {
            CellCommon_Quantize256(fg.r, fg.g, fg.b, &fg.idx, NULL);
            CellCommon_Quantize256(bg.r, bg.g, bg.b, &bg.idx, NULL);
        }
        else if (Blockfit_Depth(context) == 16)
        {
            Color_ToSpec16(fg.r, fg.g, fg.b, &fg);
            Color_ToSpec16(bg.r, bg.g, bg.b, &bg);
        }
        if (!haveSgr || !Blockfit_ColorEqual(&fg, &lastFg) || !Blockfit_ColorEqual(&bg, &lastBg))
        {
            status = CellCommon_AppendSgr(&context->blockfitFrame, &fg, &bg);
            if (status != TERMAGE_STATUS_OK)
                goto done;
            lastFg = fg;
            lastBg = bg;
            haveSgr = true;
        }
        if (!Blockfit_AppendUtf8(&context->blockfitFrame, candidates[glyphIndex].codepoint))
        {
            status = TERMAGE_STATUS_OUT_OF_MEMORY;
            goto done;
        }
        if (!session && index + 1U < cellCount && (index + 1U) % cols == 0U)
        {
            if (!Buffer_AppendCString(&context->blockfitFrame, "\x1b[0m\r\n"))
            {
                status = TERMAGE_STATUS_OUT_OF_MEMORY;
                goto done;
            }
            haveSgr = false;
        }
    }
    if (!session)
    {
        if (!Buffer_AppendCString(&context->blockfitFrame, "\x1b[0m\n"))
        {
            status = TERMAGE_STATUS_OUT_OF_MEMORY;
            goto done;
        }
    }
    else if (context->blockfitFrame.count != 0U
             && !Buffer_AppendCString(&context->blockfitFrame, "\x1b[0m"))
    {
        status = TERMAGE_STATUS_OUT_OF_MEMORY;
        goto done;
    }
    status = context->blockfitFrame.count == 0U
                 ? TERMAGE_STATUS_OK
                 : Context_Emit(context, context->blockfitFrame.data, context->blockfitFrame.count);
    if (status == TERMAGE_STATUS_OK && session)
    {
        memcpy(context->blockfitPreviousCells, current, cellCount * sizeof *current);
        context->blockfitPreviousValid = true;
    }
done:
    if (!session)
        free(current);
    return status;
}

static void Blockfit_StopSession(Context *context)
{
    if (context == NULL)
        return;
    free(context->blockfitCurrentCells);
    free(context->blockfitPreviousCells);
    context->blockfitCurrentCells = NULL;
    context->blockfitPreviousCells = NULL;
    context->blockfitCellCount = 0U;
    context->blockfitSessionPrepared = false;
    context->blockfitPreviousValid = false;
    Buffer_Destroy(&context->blockfitScaled);
    Buffer_Destroy(&context->blockfitFrame);
}

static termage_status Blockfit_PrepareSession(Context *context)
{
    uint64_t count;
    size_t sampleBytes;
    if (context == NULL)
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    Blockfit_StopSession(context);
    if (!context->rendererTargetValid)
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    count = (uint64_t)context->rendererTargetCellCols * context->rendererTargetCellRows;
    if (context->rendererTargetCellCols > UINT32_MAX / context->blockfitGrid
        || context->rendererTargetCellRows > UINT32_MAX / context->blockfitGrid)
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    context->blockfitSampleWidth = context->rendererTargetCellCols * context->blockfitGrid;
    context->blockfitSampleHeight = context->rendererTargetCellRows * context->blockfitGrid;
    if (count == 0U || count > SIZE_MAX / sizeof(termage_cell)
        || context->blockfitSampleWidth > TERMAGE_MAX_IMAGE_DIMENSION
        || context->blockfitSampleHeight > TERMAGE_MAX_IMAGE_DIMENSION)
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    sampleBytes = (size_t)context->blockfitSampleWidth * context->blockfitSampleHeight * 4U;
    if (sampleBytes > TERMAGE_MAX_PNG_UNCOMPRESSED_BYTES)
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    context->blockfitCurrentCells = calloc((size_t)count, sizeof(termage_cell));
    context->blockfitPreviousCells = calloc((size_t)count, sizeof(termage_cell));
    if (context->blockfitCurrentCells == NULL || context->blockfitPreviousCells == NULL
        || !Buffer_InitLimited(&context->blockfitScaled, sampleBytes,
                               TERMAGE_MAX_PNG_UNCOMPRESSED_BYTES)
        || !Buffer_InitLimited(&context->blockfitFrame, 4096U, TERMAGE_WRITER_MAX_PACKET_BYTES))
    {
        Blockfit_StopSession(context);
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }
    context->blockfitCellCount = (size_t)count;
    context->blockfitSessionPrepared = true;
    return TERMAGE_STATUS_OK;
}

static termage_status Blockfit_Draw(Context *context, const Image *image,
                                    const termage_placement *placement)
{
    Place_Input input;
    Place_Result result;
    termage_status status;
    uint32_t cellW;
    uint32_t cellH;
    uint32_t sampleW;
    uint32_t sampleH;
    size_t bytes;
    bool session;
    bool preserveSessionBuffers;
    Buffer savedScaled = {0};
    Buffer savedFrame = {0};

    if (context == NULL || image == NULL || placement == NULL)
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    session = context->rendererSubmitting && context->blockfitSessionPrepared;
    cellW = context->metrics.cell_width_px;
    cellH = context->metrics.cell_height_px;
    if (!context->metricsExact || cellW == 0U || cellH == 0U)
    {
        cellW = 8U;
        cellH = 16U;
    }
    if (session)
        return Blockfit_Encode(context, image, context->rendererTargetCellCols,
                               context->rendererTargetCellRows, context->rendererTargetCellCol,
                               context->rendererTargetCellRow, true);
    memset(&input, 0, sizeof input);
    input.imageW = image->width;
    input.imageH = image->height;
    input.targetCols = placement->cols;
    input.targetRows = placement->rows;
    input.preserveAspect = placement->preserve_aspect != 0;
    input.halign = placement->halign;
    input.valign = placement->valign;
    input.metrics = context->metrics;
    input.metrics.cell_width_px = cellW;
    input.metrics.cell_height_px = cellH;
    input.metrics.grid_cols = context->metrics.grid_cols;
    input.metrics.grid_rows = context->metrics.grid_rows;
    status = Place_Compute(&input, &result);
    if (status != TERMAGE_STATUS_OK)
        return status;
    if (result.cellCols > UINT32_MAX / context->blockfitGrid
        || result.cellRows > UINT32_MAX / context->blockfitGrid)
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    sampleW = result.cellCols * context->blockfitGrid;
    sampleH = result.cellRows * context->blockfitGrid;
    if (sampleW > TERMAGE_MAX_IMAGE_DIMENSION || sampleH > TERMAGE_MAX_IMAGE_DIMENSION
        || (uint64_t)sampleW * sampleH * 4U > TERMAGE_MAX_PNG_UNCOMPRESSED_BYTES)
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    if (!Termage_SizeMul(sampleW, sampleH, &bytes) || !Termage_SizeMul(bytes, 4U, &bytes))
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    preserveSessionBuffers = context->blockfitSessionPrepared;
    if (preserveSessionBuffers)
    {
        if (!Buffer_InitLimited(&savedScaled, bytes, TERMAGE_MAX_PNG_UNCOMPRESSED_BYTES)
            || !Buffer_InitLimited(&savedFrame, 4096U, TERMAGE_WRITER_MAX_PACKET_BYTES))
        {
            Buffer_Destroy(&savedScaled);
            Buffer_Destroy(&savedFrame);
            return TERMAGE_STATUS_OUT_OF_MEMORY;
        }
        {
            Buffer sessionScaled = context->blockfitScaled;
            Buffer sessionFrame = context->blockfitFrame;
            context->blockfitScaled = savedScaled;
            context->blockfitFrame = savedFrame;
            savedScaled = sessionScaled;
            savedFrame = sessionFrame;
        }
    }
    else
    {
        Buffer_Destroy(&context->blockfitScaled);
        Buffer_Destroy(&context->blockfitFrame);
        if (!Buffer_InitLimited(&context->blockfitScaled, bytes,
                                TERMAGE_MAX_PNG_UNCOMPRESSED_BYTES)
            || !Buffer_InitLimited(&context->blockfitFrame, 4096U,
                                   TERMAGE_WRITER_MAX_PACKET_BYTES))
        {
            Buffer_Destroy(&context->blockfitScaled);
            Buffer_Destroy(&context->blockfitFrame);
            return TERMAGE_STATUS_OUT_OF_MEMORY;
        }
    }
    status = Blockfit_Encode(context, image, result.cellCols, result.cellRows, 1U, 1U, false);
    if (status == TERMAGE_STATUS_OK && preserveSessionBuffers)
        status = Context_Flush(context);
    if (preserveSessionBuffers)
    {
        Buffer_Destroy(&context->blockfitScaled);
        Buffer_Destroy(&context->blockfitFrame);
        context->blockfitScaled = savedScaled;
        context->blockfitFrame = savedFrame;
    }
    else
    {
        Buffer_Destroy(&context->blockfitScaled);
        Buffer_Destroy(&context->blockfitFrame);
    }
    return status;
}

static termage_status Blockfit_ClearScreen(Context *context)
{
    return context == NULL ? TERMAGE_STATUS_INVALID_ARGUMENT
                           : Context_Emit(context, "\x1b[2J\x1b[H", 7U);
}

static termage_status Blockfit_ClearRegion(Context *context, uint32_t col, uint32_t row,
                                           uint32_t cols, uint32_t rows)
{
    if (context == NULL)
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    if (cols == 0U || rows == 0U)
        return TERMAGE_STATUS_OK;
    for (uint32_t index = 0U; index < rows; ++index)
    {
        char sequence[64];
        int length =
            snprintf(sequence, sizeof sequence, "\x1b[%u;%uH\x1b[%uX", row + index, col, cols);
        if (length < 0 || (size_t)length >= sizeof sequence)
            return TERMAGE_STATUS_ENCODE;
        termage_status status = Context_Emit(context, sequence, (size_t)length);
        if (status != TERMAGE_STATUS_OK)
            return status;
    }
    return TERMAGE_STATUS_OK;
}

static termage_status Blockfit_DeleteAll(Context *context)
{
    (void)context;
    return TERMAGE_STATUS_OK;
}

static const BackendVTable s_blockfitVTable = {TERMAGE_PROTOCOL_BLOCKFIT,
                                               Blockfit_Draw,
                                               Blockfit_ClearScreen,
                                               Blockfit_ClearRegion,
                                               Blockfit_DeleteAll,
                                               {false, false, false, false, false, false, false,
                                                true, false, false, false, false, false, true},
                                               Blockfit_PrepareSession,
                                               Blockfit_StopSession};

const BackendVTable *Blockfit_GetVTable(void)
{
    return &s_blockfitVTable;
}
