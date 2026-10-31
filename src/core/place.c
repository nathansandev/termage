#include "geometry.h"

#include <stdint.h>

/* Placement uses integer arithmetic with round-nearest on aspect-preserving
 * scales: (numer + denom/2) / denom. No floating point. */

static uint32_t Place_ClampDim(uint32_t value)
{
    if (value < 1U)
    {
        return 1U;
    }

    if (value > TERMAGE_MAX_IMAGE_DIMENSION)
    {
        return TERMAGE_MAX_IMAGE_DIMENSION;
    }

    return value;
}

static uint32_t Place_MulDivRound(uint32_t numerA, uint32_t numerB, uint32_t denom)
{
    uint64_t product;
    uint64_t quotient;
    uint64_t remainder;

    if (denom == 0U)
    {
        return 1U;
    }

    product = (uint64_t)numerA * (uint64_t)numerB;
    quotient = product / (uint64_t)denom;
    remainder = product % (uint64_t)denom;

    if (remainder >= ((uint64_t)denom + 1ULL) / 2ULL)
    {
        quotient += 1ULL;
    }

    if (quotient == 0ULL)
    {
        return 1U;
    }

    if (quotient > (uint64_t)TERMAGE_MAX_IMAGE_DIMENSION)
    {
        return TERMAGE_MAX_IMAGE_DIMENSION;
    }

    return (uint32_t)quotient;
}

static uint32_t Place_CeilDiv(uint32_t numer, uint32_t denom)
{
    if (denom == 0U)
    {
        return 1U;
    }

    return numer / denom + (numer % denom != 0U ? 1U : 0U);
}

static uint32_t Place_BoxAxis(uint32_t cells, uint32_t cellPx)
{
    uint64_t box;

    if (cells == 0U)
    {
        return 0U;
    }

    box = (uint64_t)cells * (uint64_t)cellPx;

    if (box > (uint64_t)TERMAGE_MAX_IMAGE_DIMENSION)
    {
        return TERMAGE_MAX_IMAGE_DIMENSION;
    }

    return (uint32_t)box;
}

static uint32_t Place_GridSpan(uint32_t start, uint32_t cells, uint32_t pixels, uint32_t grid)
{
    uint64_t first;
    uint64_t last;

    if (cells == 0U || pixels == 0U || grid == 0U || start > grid || cells > grid - start)
    {
        return 0U;
    }

    first = (uint64_t)start * pixels / grid;
    last = ((uint64_t)(start + cells) * pixels) / grid;
    if (last <= first || last - first > TERMAGE_MAX_IMAGE_DIMENSION)
    {
        return last <= first ? 0U : TERMAGE_MAX_IMAGE_DIMENSION;
    }

    return (uint32_t)(last - first);
}

static void Place_FitAspect(uint32_t imageW, uint32_t imageH, uint32_t boxW, uint32_t boxH,
                            uint32_t *outW, uint32_t *outH)
{
    /* Compare imageW/boxW vs imageH/boxH via cross-multiply to pick the
     * limiting axis, then round-nearest the free axis. */
    uint64_t widthLimited = (uint64_t)imageH * (uint64_t)boxW;
    uint64_t heightLimited = (uint64_t)imageW * (uint64_t)boxH;

    if (widthLimited <= heightLimited)
    {
        /* Width fills the box; height scales down (image relatively wider). */
        *outW = Place_ClampDim(boxW);
        *outH = Place_MulDivRound(imageH, boxW, imageW);
    }
    else
    {
        *outH = Place_ClampDim(boxH);
        *outW = Place_MulDivRound(imageW, boxH, imageH);
    }
}

termage_status Place_Compute(const Place_Input *input, Place_Result *out)
{
    uint32_t cellW;
    uint32_t cellH;
    uint32_t outWpx;
    uint32_t outHpx;
    uint32_t cellCols;
    uint32_t cellRows;
    uint32_t cellCol;
    uint32_t cellRow;
    uint32_t boxW;
    uint32_t boxH;
    uint32_t slack;

    if (input == NULL || out == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (input->imageW == 0U || input->imageH == 0U)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (input->imageW > TERMAGE_MAX_IMAGE_DIMENSION || input->imageH > TERMAGE_MAX_IMAGE_DIMENSION)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    cellW = input->metrics.cell_width_px;
    cellH = input->metrics.cell_height_px;

    if (cellW == 0U)
    {
        cellW = 8U;
    }

    if (cellH == 0U)
    {
        cellH = 16U;
    }

    boxW = Place_BoxAxis(input->targetCols, cellW);
    boxH = Place_BoxAxis(input->targetRows, cellH);
    if (input->windowPixelWidth > 0U && input->windowGridCols > 0U)
    {
        uint32_t exact =
            Place_GridSpan(0U, input->targetCols, input->windowPixelWidth, input->windowGridCols);
        if (exact > 0U)
        {
            boxW = exact;
        }
    }
    if (input->windowPixelHeight > 0U && input->windowGridRows > 0U)
    {
        uint32_t exact =
            Place_GridSpan(0U, input->targetRows, input->windowPixelHeight, input->windowGridRows);
        if (exact > 0U)
        {
            boxH = exact;
        }
    }

    if (input->targetCols == 0U && input->targetRows == 0U)
    {
        outWpx = input->imageW;
        outHpx = input->imageH;
    }
    else if (input->targetCols == 0U)
    {
        /* Height constrained; width from aspect or natural. */
        if (input->preserveAspect)
        {
            outHpx = Place_ClampDim(boxH);
            outWpx = Place_MulDivRound(input->imageW, boxH, input->imageH);
        }
        else
        {
            outHpx = Place_ClampDim(boxH);
            outWpx = input->imageW;
        }
    }
    else if (input->targetRows == 0U)
    {
        if (input->preserveAspect)
        {
            outWpx = Place_ClampDim(boxW);
            outHpx = Place_MulDivRound(input->imageH, boxW, input->imageW);
        }
        else
        {
            outWpx = Place_ClampDim(boxW);
            outHpx = input->imageH;
        }
    }
    else if (input->preserveAspect)
    {
        Place_FitAspect(input->imageW, input->imageH, boxW, boxH, &outWpx, &outHpx);
    }
    else
    {
        outWpx = Place_ClampDim(boxW);
        outHpx = Place_ClampDim(boxH);
    }

    outWpx = Place_ClampDim(outWpx);
    outHpx = Place_ClampDim(outHpx);

    if ((uint64_t)outWpx * (uint64_t)outHpx > (uint64_t)TERMAGE_MAX_IMAGE_PIXELS)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    cellCols = Place_CeilDiv(outWpx, cellW);
    cellRows = Place_CeilDiv(outHpx, cellH);

    if (input->targetCols > 0U && input->windowPixelWidth > 0U && input->windowGridCols > 0U &&
        (outWpx == boxW ||
         (!input->preserveAspect && Place_GridSpan(0U, input->targetCols, input->windowPixelWidth,
                                                   input->windowGridCols) > 0U)))
    {
        cellCols = input->targetCols;
    }

    if (input->targetRows > 0U && input->windowPixelHeight > 0U && input->windowGridRows > 0U &&
        (outHpx == boxH ||
         (!input->preserveAspect && Place_GridSpan(0U, input->targetRows, input->windowPixelHeight,
                                                   input->windowGridRows) > 0U)))
    {
        cellRows = input->targetRows;
    }

    if (cellCols < 1U)
    {
        cellCols = 1U;
    }

    if (cellRows < 1U)
    {
        cellRows = 1U;
    }

    /* Horizontal alignment within the target cell box. */
    if (input->targetCols == 0U)
    {
        cellCol = 1U;
    }
    else
    {
        if (input->targetCols >= cellCols)
        {
            slack = input->targetCols - cellCols;
        }
        else
        {
            slack = 0U;
        }

        if (input->halign < 0)
        {
            cellCol = 1U;
        }
        else if (input->halign > 0)
        {
            cellCol = slack + 1U;
        }
        else
        {
            cellCol = (slack / 2U) + 1U;
        }
    }

    /* Vertical alignment (1-based cursor row). */
    if (input->targetRows == 0U)
    {
        cellRow = 1U;
    }
    else
    {
        if (input->targetRows >= cellRows)
        {
            slack = input->targetRows - cellRows;
        }
        else
        {
            slack = 0U;
        }

        if (input->valign < 0)
        {
            cellRow = 1U;
        }
        else if (input->valign > 0)
        {
            cellRow = slack + 1U;
        }
        else
        {
            cellRow = (slack / 2U) + 1U;
        }
    }

    if (input->targetCols != 0U && input->windowPixelWidth > 0U && input->windowGridCols > 0U &&
        (!input->preserveAspect || outWpx == boxW))
    {
        uint32_t exact =
            Place_GridSpan(cellCol - 1U, cellCols, input->windowPixelWidth, input->windowGridCols);
        if (exact > 0U)
        {
            outWpx = exact;
        }
    }

    if (input->targetRows != 0U && input->windowPixelHeight > 0U && input->windowGridRows > 0U &&
        (!input->preserveAspect || outHpx == boxH))
    {
        uint32_t exact =
            Place_GridSpan(cellRow - 1U, cellRows, input->windowPixelHeight, input->windowGridRows);
        if (exact > 0U)
        {
            outHpx = exact;
        }
    }

    if ((uint64_t)outWpx * (uint64_t)outHpx > (uint64_t)TERMAGE_MAX_IMAGE_PIXELS)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    out->outWpx = outWpx;
    out->outHpx = outHpx;
    out->cellCol = cellCol;
    out->cellRow = cellRow;
    out->cellCols = cellCols;
    out->cellRows = cellRows;

    return TERMAGE_STATUS_OK;
}
