#include "cell_common.h"

#include <stdio.h>

static const uint8_t s_cellPalette16[16][3] = {
    {0, 0, 0},     {128, 0, 0},     {0, 128, 0},     {128, 128, 0},  {0, 0, 128}, {128, 0, 128},
    {0, 128, 128}, {192, 192, 192}, {128, 128, 128}, {255, 0, 0},    {0, 255, 0}, {255, 255, 0},
    {0, 0, 255},   {255, 0, 255},   {0, 255, 255},   {255, 255, 255}};

static void CellCommon_PaletteColor(uint32_t index, uint8_t *rgb)
{
    if (index < 16U)
    {
        rgb[0] = s_cellPalette16[index][0];
        rgb[1] = s_cellPalette16[index][1];
        rgb[2] = s_cellPalette16[index][2];
    }
    else if (index < 232U)
    {
        uint32_t cube = index - 16U;
        static const uint8_t levels[6] = {0, 95, 135, 175, 215, 255};
        rgb[0] = levels[cube / 36U];
        rgb[1] = levels[(cube / 6U) % 6U];
        rgb[2] = levels[cube % 6U];
    }
    else
    {
        uint8_t gray = (uint8_t)(8U + (index - 232U) * 10U);
        rgb[0] = gray;
        rgb[1] = gray;
        rgb[2] = gray;
    }
}

void CellCommon_Quantize256(uint8_t r, uint8_t g, uint8_t b, uint8_t *index, uint8_t *outRgb)
{
    uint32_t paletteIndex;
    uint32_t bestIndex = 0U;
    uint32_t bestDistance = UINT32_MAX;

    for (paletteIndex = 0U; paletteIndex < 256U; ++paletteIndex)
    {
        uint8_t color[3];
        int32_t dr;
        int32_t dg;
        int32_t db;
        uint32_t distance;

        CellCommon_PaletteColor(paletteIndex, color);
        dr = (int32_t)r - color[0];
        dg = (int32_t)g - color[1];
        db = (int32_t)b - color[2];
        distance =
            299U * (uint32_t)(dr * dr) + 587U * (uint32_t)(dg * dg) + 114U * (uint32_t)(db * db);
        if (distance < bestDistance)
        {
            bestDistance = distance;
            bestIndex = paletteIndex;
        }
    }

    if (index != NULL)
    {
        *index = (uint8_t)bestIndex;
    }
    if (outRgb != NULL)
    {
        CellCommon_PaletteColor(bestIndex, outRgb);
    }
}

void CellCommon_AverageSpan(const Image *sample, uint32_t x0, uint32_t x1, uint32_t y,
                            uint8_t *outRgb)
{
    uint64_t sums[3] = {0U, 0U, 0U};
    uint64_t count = 0U;
    uint32_t x;
    const uint8_t *row;

    if (sample == NULL || sample->pixels == NULL || sample->width == 0U || sample->height == 0U
        || outRgb == NULL)
    {
        return;
    }
    if (y >= sample->height)
    {
        y = sample->height - 1U;
    }
    if (x1 > sample->width)
    {
        x1 = sample->width;
    }
    if (x0 >= x1)
    {
        x0 = x0 >= sample->width ? sample->width - 1U : x0;
        x1 = x0 + 1U;
    }

    row = sample->pixels + (size_t)y * sample->stride;
    for (x = x0; x < x1; ++x)
    {
        const uint8_t *pixel = row + (size_t)x * 4U;
        sums[0] += pixel[0];
        sums[1] += pixel[1];
        sums[2] += pixel[2];
        count += 1U;
    }
    outRgb[0] = (uint8_t)((sums[0] + count / 2U) / count);
    outRgb[1] = (uint8_t)((sums[1] + count / 2U) / count);
    outRgb[2] = (uint8_t)((sums[2] + count / 2U) / count);
}

static int32_t CellCommon_Clamp(int32_t value)
{
    if (value < 0)
    {
        return 0;
    }
    if (value > 255)
    {
        return 255;
    }
    return value;
}

void CellCommon_Dither(Image *image, int depth)
{
    uint32_t y;

    if (image == NULL || image->pixels == NULL || (depth != 16 && depth != 256))
    {
        return;
    }
    for (y = 0U; y < image->height; ++y)
    {
        uint32_t x;
        for (x = 0U; x < image->width; ++x)
        {
            uint8_t *pixel = image->pixels + (size_t)y * image->stride + (size_t)x * 4U;
            uint8_t original[3] = {pixel[0], pixel[1], pixel[2]};
            uint8_t mapped[3];
            uint8_t paletteIndex;
            int32_t error[3];
            uint32_t channel;

            if (depth == 256)
            {
                CellCommon_Quantize256(original[0], original[1], original[2], &paletteIndex,
                                       mapped);
            }
            else
            {
                CellColorSpec spec;
                Color_ToSpec16(original[0], original[1], original[2], &spec);
                paletteIndex = spec.idx;
                CellCommon_PaletteColor((uint32_t)paletteIndex, mapped);
            }
            for (channel = 0U; channel < 3U; ++channel)
            {
                error[channel] = (int32_t)original[channel] - mapped[channel];
                pixel[channel] = mapped[channel];
            }

            if (y + 1U < image->height || x + 1U < image->width)
            {
                uint8_t *right = x + 1U < image->width ? pixel + 4U : NULL;
                uint8_t *downLeft =
                    y + 1U < image->height && x > 0U
                        ? image->pixels + (size_t)(y + 1U) * image->stride + (size_t)(x - 1U) * 4U
                        : NULL;
                uint8_t *down =
                    y + 1U < image->height
                        ? image->pixels + (size_t)(y + 1U) * image->stride + (size_t)x * 4U
                        : NULL;
                uint8_t *downRight =
                    y + 1U < image->height && x + 1U < image->width
                        ? image->pixels + (size_t)(y + 1U) * image->stride + (size_t)(x + 1U) * 4U
                        : NULL;
                for (channel = 0U; channel < 3U; ++channel)
                {
                    if (right != NULL)
                    {
                        right[channel] = (uint8_t)CellCommon_Clamp((int32_t)right[channel]
                                                                   + error[channel] * 7 / 16);
                    }
                    if (downLeft != NULL)
                    {
                        downLeft[channel] = (uint8_t)CellCommon_Clamp((int32_t)downLeft[channel]
                                                                      + error[channel] * 3 / 16);
                    }
                    if (down != NULL)
                    {
                        down[channel] = (uint8_t)CellCommon_Clamp((int32_t)down[channel]
                                                                  + error[channel] * 5 / 16);
                    }
                    if (downRight != NULL)
                    {
                        downRight[channel] = (uint8_t)CellCommon_Clamp((int32_t)downRight[channel]
                                                                       + error[channel] / 16);
                    }
                }
            }
        }
    }
}

bool CellCommon_CellEqual(const termage_cell *left, const termage_cell *right)
{
    return left != NULL && right != NULL && left->fg == right->fg && left->bg == right->bg;
}

size_t CellCommon_CountChanges(const termage_cell *current, const termage_cell *previous,
                               size_t count)
{
    size_t index;
    size_t changed = 0U;

    if (current == NULL || previous == NULL)
    {
        return count;
    }
    for (index = 0U; index < count; ++index)
    {
        if (!CellCommon_CellEqual(&current[index], &previous[index]))
        {
            changed += 1U;
        }
    }
    return changed;
}

bool CellCommon_IsDense(size_t changed, size_t count)
{
    return count != 0U && (uint64_t)changed * 100ULL >= (uint64_t)count * 45ULL;
}

termage_status CellCommon_AppendSgr(Buffer *buffer, const CellColorSpec *fg,
                                    const CellColorSpec *bg)
{
    char sequence[96];
    int length;

    if (buffer == NULL || fg == NULL || bg == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }
    if (fg->mode == 16U)
    {
        unsigned fgCode = fg->idx < 8U ? 30U + (unsigned)fg->idx : 90U + (unsigned)(fg->idx - 8U);
        unsigned bgCode = bg->idx < 8U ? 40U + (unsigned)bg->idx : 100U + (unsigned)(bg->idx - 8U);
        length = snprintf(sequence, sizeof sequence, "\x1b[%u;%um", fgCode, bgCode);
    }
    else if (fg->mode == 256U)
    {
        length = snprintf(sequence, sizeof sequence, "\x1b[38;5;%u;48;5;%um", (unsigned)fg->idx,
                          (unsigned)bg->idx);
    }
    else
    {
        length = snprintf(sequence, sizeof sequence, "\x1b[38;2;%u;%u;%u;48;2;%u;%u;%um",
                          (unsigned)fg->r, (unsigned)fg->g, (unsigned)fg->b, (unsigned)bg->r,
                          (unsigned)bg->g, (unsigned)bg->b);
    }
    if (length < 0 || (size_t)length >= sizeof sequence)
    {
        return TERMAGE_STATUS_ENCODE;
    }
    return Buffer_Append(buffer, sequence, (size_t)length) ? TERMAGE_STATUS_OK
                                                           : TERMAGE_STATUS_OUT_OF_MEMORY;
}

static termage_status CellCommon_AppendRelative(Buffer *buffer, char command, uint32_t amount)
{
    if (amount == 0U)
    {
        return TERMAGE_STATUS_OK;
    }
    if (!Buffer_AppendCString(buffer, "\x1b[") || !Buffer_AppendU32(buffer, amount)
        || !Buffer_AppendByte(buffer, (uint8_t)command))
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }
    return TERMAGE_STATUS_OK;
}

termage_status CellCommon_AppendMove(Buffer *buffer, uint32_t row, uint32_t col)
{
    termage_status status;

    if (buffer == NULL || row == 0U || col == 0U)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }
    if (!Buffer_AppendCString(buffer, "\x1b"
                                      "8"))
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }
    status = CellCommon_AppendRelative(buffer, 'B', row - 1U);
    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }
    return CellCommon_AppendRelative(buffer, 'C', col - 1U);
}

termage_status CellCommon_AppendNextRow(Buffer *buffer, uint32_t cols)
{
    termage_status status;

    if (buffer == NULL || cols == 0U)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }
    if (!Buffer_AppendCString(buffer, "\x1b[0m"))
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }
    status = CellCommon_AppendRelative(buffer, 'D', cols);
    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }
    return Buffer_AppendCString(buffer, "\x1b" "D") ? TERMAGE_STATUS_OK
                                                       : TERMAGE_STATUS_OUT_OF_MEMORY;
}
