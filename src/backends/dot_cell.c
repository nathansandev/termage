#include "core.h"

#include "cell_common.h"
#include "geometry.h"

static uint32_t DotCell_Depth(const Context *context)
{
    return context->colorDepthHint == 16 || context->colorDepthHint == 256
               ? (uint32_t)context->colorDepthHint
               : 24U;
}

static uint8_t DotCell_Luminance(const uint8_t *pixel, bool weighted)
{
    if (weighted)
    {
        return (uint8_t)((299U * pixel[0] + 587U * pixel[1] + 114U * pixel[2] + 500U) / 1000U);
    }
    return (uint8_t)(((uint32_t)pixel[0] + pixel[1] + pixel[2] + 1U) / 3U);
}

static void DotCell_ColorSpec(uint32_t depth, uint8_t r, uint8_t g, uint8_t b, CellColorSpec *spec)
{
    memset(spec, 0, sizeof *spec);
    spec->mode = (uint16_t)depth;
    spec->r = r;
    spec->g = g;
    spec->b = b;
    if (depth == 256U)
    {
        CellCommon_Quantize256(r, g, b, &spec->idx, NULL);
    }
    else if (depth == 16U)
    {
        Color_ToSpec16(r, g, b, spec);
    }
}

static bool DotCell_ColorEqual(const CellColorSpec *left, const CellColorSpec *right)
{
    if (left->mode != right->mode)
    {
        return false;
    }
    return left->mode == 24U ? left->r == right->r && left->g == right->g && left->b == right->b
                             : left->idx == right->idx;
}

static bool DotCell_AppendCodepoint(Buffer *buffer, uint32_t codepoint)
{
    uint8_t bytes[3] = {(uint8_t)(0xE0U | (codepoint >> 12U)),
                        (uint8_t)(0x80U | ((codepoint >> 6U) & 0x3FU)),
                        (uint8_t)(0x80U | (codepoint & 0x3FU))};
    return Buffer_Append(buffer, bytes, sizeof bytes);
}

static void DotCell_EncodeCell(const Image *sample, uint32_t x0, uint32_t y0, uint32_t grid,
                               bool low, uint8_t background[3], uint8_t foreground[3],
                               uint32_t *codepoint)
{
    static const uint8_t dotBits[4][2] = {{0U, 3U}, {1U, 4U}, {2U, 5U}, {6U, 7U}};
    uint64_t channelSums[3] = {0U, 0U, 0U};
    uint64_t litSums[3] = {0U, 0U, 0U};
    uint32_t totalCount = grid * grid;
    uint32_t mask = 0U;
    uint32_t litCount = 0U;

    for (uint32_t y = 0U; y < grid; ++y)
    {
        for (uint32_t x = 0U; x < grid; ++x)
        {
            const uint8_t *pixel =
                sample->pixels + (size_t)(y0 + y) * sample->stride + (size_t)(x0 + x) * 4U;
            for (uint32_t channel = 0U; channel < 3U; ++channel)
                channelSums[channel] += pixel[channel];
        }
    }
    for (uint32_t dotY = 0U; dotY < 4U; ++dotY)
    {
        for (uint32_t dotX = 0U; dotX < 2U; ++dotX)
        {
            uint32_t xStart = dotX * grid / 2U;
            uint32_t xEnd = (dotX + 1U) * grid / 2U;
            uint32_t yStart = dotY * grid / 4U;
            uint32_t yEnd = (dotY + 1U) * grid / 4U;
            uint64_t dotSums[3] = {0U, 0U, 0U};
            uint64_t dotLuminance = 0U;
            uint32_t dotCount = 0U;
            if (yEnd == yStart)
            {
                yStart = (dotY * grid + 2U) / 4U;
                if (yStart >= grid)
                    yStart = grid - 1U;
                yEnd = yStart + 1U;
            }
            for (uint32_t y = yStart; y < yEnd; ++y)
            {
                for (uint32_t x = xStart; x < xEnd; ++x)
                {
                    const uint8_t *pixel =
                        sample->pixels + (size_t)(y0 + y) * sample->stride + (size_t)(x0 + x) * 4U;
                    for (uint32_t channel = 0U; channel < 3U; ++channel)
                        dotSums[channel] += pixel[channel];
                    dotLuminance += DotCell_Luminance(pixel, !low);
                    dotCount += 1U;
                }
            }
            uint32_t bit = dotBits[dotY][dotX];
            if (dotCount != 0U && (dotLuminance + dotCount / 2U) / dotCount > 127U)
            {
                mask |= 1U << bit;
                for (uint32_t channel = 0U; channel < 3U; ++channel)
                    litSums[channel] += dotSums[channel];
                litCount += dotCount;
            }
        }
    }
    for (uint32_t channel = 0U; channel < 3U; ++channel)
    {
        background[channel] = (uint8_t)((channelSums[channel] + totalCount / 2U) / totalCount);
        foreground[channel] = litCount == 0U
                                  ? background[channel]
                                  : (uint8_t)((litSums[channel] + litCount / 2U) / litCount);
    }
    *codepoint = 0x2800U + mask;
}

static termage_status DotCell_Draw(Context *context, const Image *image,
                                   const termage_placement *placement)
{
    Place_Input input;
    Place_Result result;
    Image scaled;
    Buffer frame = {0};
    Buffer sampleBuffer = {0};
    uint32_t grid;
    uint32_t sampleWidth;
    uint32_t sampleHeight;
    size_t bytes;
    termage_status status;

    if (context == NULL || image == NULL || placement == NULL)
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    grid = context->cellResolution == TERMAGE_CELL_RESOLUTION_LOW      ? 2U
           : context->cellResolution == TERMAGE_CELL_RESOLUTION_MEDIUM ? 4U
                                                                       : 8U;
    memset(&input, 0, sizeof input);
    input.imageW = image->width;
    input.imageH = image->height;
    input.targetCols = placement->cols;
    input.targetRows = placement->rows;
    input.preserveAspect = placement->preserve_aspect != 0;
    input.halign = placement->halign;
    input.valign = placement->valign;
    input.metrics = context->metrics;
    if (!context->metricsExact || input.metrics.cell_width_px == 0U
        || input.metrics.cell_height_px == 0U)
    {
        input.metrics.cell_width_px = 8U;
        input.metrics.cell_height_px = 16U;
    }
    status = Place_Compute(&input, &result);
    if (status != TERMAGE_STATUS_OK)
        return status;
    if (result.cellCols > UINT32_MAX / grid || result.cellRows > UINT32_MAX / grid)
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    sampleWidth = result.cellCols * grid;
    sampleHeight = result.cellRows * grid;
    if (sampleWidth == 0U || sampleHeight == 0U || sampleWidth > TERMAGE_MAX_IMAGE_DIMENSION
        || sampleHeight > TERMAGE_MAX_IMAGE_DIMENSION
        || !Termage_SizeMul(sampleWidth, sampleHeight, &bytes)
        || !Termage_SizeMul(bytes, 4U, &bytes) || bytes > TERMAGE_MAX_PNG_UNCOMPRESSED_BYTES)
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    if (!Buffer_InitLimited(&sampleBuffer, bytes, TERMAGE_MAX_PNG_UNCOMPRESSED_BYTES)
        || !Buffer_InitLimited(&frame, 4096U, TERMAGE_WRITER_MAX_PACKET_BYTES))
    {
        Buffer_Destroy(&sampleBuffer);
        Buffer_Destroy(&frame);
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }
    status = Scale_BoxToBuffer(image, sampleWidth, sampleHeight, sampleBuffer.data,
                               sampleBuffer.capacity);
    if (status != TERMAGE_STATUS_OK)
        goto done;
    memset(&scaled, 0, sizeof scaled);
    scaled.pixels = sampleBuffer.data;
    scaled.width = sampleWidth;
    scaled.height = sampleHeight;
    scaled.stride = sampleWidth * 4U;
    Composite_OverBg(&scaled, context->backgroundRgba);
    if (context->cellDither == TERMAGE_CELL_DITHER_FS)
        CellCommon_Dither(&scaled, (int)DotCell_Depth(context));
    for (uint32_t row = 0U; row < result.cellRows; ++row)
    {
        bool haveSgr = false;
        CellColorSpec previousFg = {0};
        CellColorSpec previousBg = {0};
        for (uint32_t col = 0U; col < result.cellCols; ++col)
        {
            uint8_t background[3];
            uint8_t foreground[3];
            CellColorSpec fg;
            CellColorSpec bg;
            uint32_t codepoint;
            DotCell_EncodeCell(&scaled, col * grid, row * grid, grid,
                               context->cellResolution == TERMAGE_CELL_RESOLUTION_LOW, background,
                               foreground, &codepoint);
            DotCell_ColorSpec(DotCell_Depth(context), foreground[0], foreground[1], foreground[2],
                              &fg);
            DotCell_ColorSpec(DotCell_Depth(context), background[0], background[1], background[2],
                              &bg);
            if (!haveSgr || !DotCell_ColorEqual(&fg, &previousFg)
                || !DotCell_ColorEqual(&bg, &previousBg))
            {
                status = CellCommon_AppendSgr(&frame, &fg, &bg);
                if (status != TERMAGE_STATUS_OK)
                    goto done;
                previousFg = fg;
                previousBg = bg;
                haveSgr = true;
            }
            if (!DotCell_AppendCodepoint(&frame, codepoint))
            {
                status = TERMAGE_STATUS_OUT_OF_MEMORY;
                goto done;
            }
        }
        if (row + 1U < result.cellRows)
        {
            status = CellCommon_AppendNextRow(&frame, result.cellCols);
            if (status != TERMAGE_STATUS_OK)
                goto done;
        }
    }
    if (!Buffer_AppendCString(&frame, "\x1b[0m\n"))
    {
        status = TERMAGE_STATUS_OUT_OF_MEMORY;
        goto done;
    }
    status = Context_Emit(context, frame.data, frame.count);

done:
    Buffer_Destroy(&sampleBuffer);
    Buffer_Destroy(&frame);
    return status;
}

static termage_status DotCell_ClearScreen(Context *context)
{
    return context == NULL ? TERMAGE_STATUS_INVALID_ARGUMENT
                           : Context_Emit(context, "\x1b[2J\x1b[H", 7U);
}

static termage_status DotCell_ClearRegion(Context *context, uint32_t col, uint32_t row,
                                          uint32_t cols, uint32_t rows)
{
    if (context == NULL)
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    for (uint32_t index = 0U; index < rows; ++index)
    {
        char sequence[64];
        int length;
        if (cols == 0U)
            return TERMAGE_STATUS_OK;
        length = snprintf(sequence, sizeof sequence, "\x1b[%u;%uH\x1b[%uX", row + index, col, cols);
        if (length < 0 || (size_t)length >= sizeof sequence)
            return TERMAGE_STATUS_ENCODE;
        termage_status status = Context_Emit(context, sequence, (size_t)length);
        if (status != TERMAGE_STATUS_OK)
            return status;
    }
    return TERMAGE_STATUS_OK;
}

static termage_status DotCell_DeleteAll(Context *context)
{
    (void)context;
    return TERMAGE_STATUS_OK;
}

static const BackendVTable s_dotCellVTable = {TERMAGE_PROTOCOL_DOT_CELL,
                                              DotCell_Draw,
                                              DotCell_ClearScreen,
                                              DotCell_ClearRegion,
                                              DotCell_DeleteAll,
                                              {false, false, false, false, false, false, false,
                                               true, false, false, false, false, false, true},
                                              NULL,
                                              NULL};

const BackendVTable *DotCell_GetVTable(void)
{
    return &s_dotCellVTable;
}
