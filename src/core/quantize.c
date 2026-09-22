#include "quantize.h"

#include <stdlib.h>
#include <string.h>

/* Median-cut quantizer.
 * - 5-bit/channel histogram (32768 bins) with original 8-bit RGB sums.
 * - Exact-color fast path when unique 8-bit colors ≤ 256 (lossless).
 * - Median-cut split on largest-range channel; ties → lowest channel, then
 *   lowest bin index among candidate boxes.
 * - Palette: weighted average, round-nearest; sorted by population desc
 *   (stable).
 * - Remap: weighted luma distance 30R+59G+11B; optional Floyd–Steinberg
 *   serpentine dither with width-sized error rows (no per-pixel alloc). */

enum
{
    k_histBins = 32768,
    k_maxPalette = 256,
    k_maxUniqueTrack = 257
};

typedef struct HistBin
{
    uint32_t count;
    uint64_t sumR;
    uint64_t sumG;
    uint64_t sumB;
} HistBin;

typedef struct CutBox
{
    uint16_t rMin;
    uint16_t rMax;
    uint16_t gMin;
    uint16_t gMax;
    uint16_t bMin;
    uint16_t bMax;
    uint32_t population;
    uint32_t firstBin; /* lowest occupied bin index (tie-break) */
} CutBox;

typedef struct UniqueColor
{
    uint8_t r;
    uint8_t g;
    uint8_t b;
    uint32_t count;
} UniqueColor;

static uint16_t Quantize_BinIndex(uint8_t r, uint8_t g, uint8_t b)
{
    return (uint16_t)(((uint16_t)(r >> 3) << 10) | ((uint16_t)(g >> 3) << 5) |
                      (uint16_t)(b >> 3));
}

static uint32_t Quantize_LumaDist(uint8_t r0, uint8_t g0, uint8_t b0,
                                  uint8_t r1, uint8_t g1, uint8_t b1)
{
    uint32_t dr = (r0 > r1) ? (uint32_t)(r0 - r1) : (uint32_t)(r1 - r0);
    uint32_t dg = (g0 > g1) ? (uint32_t)(g0 - g1) : (uint32_t)(g1 - g0);
    uint32_t db = (b0 > b1) ? (uint32_t)(b0 - b1) : (uint32_t)(b1 - b0);

    return 30U * dr + 59U * dg + 11U * db;
}

static uint8_t Quantize_ClampU8(int32_t value)
{
    if (value < 0)
    {
        return 0;
    }

    if (value > 255)
    {
        return 255;
    }

    return (uint8_t)value;
}

static uint8_t Quantize_RoundAvg(uint64_t sum, uint32_t count)
{
    if (count == 0U)
    {
        return 0;
    }

    return (uint8_t)((sum + ((uint64_t)count / 2ULL)) / (uint64_t)count);
}

static int Quantize_NearestIndex(const uint8_t palette[][3], int paletteCount,
                                 uint8_t r, uint8_t g, uint8_t b)
{
    int best = 0;
    uint32_t bestDist = UINT32_MAX;
    int i;

    for (i = 0; i < paletteCount; ++i)
    {
        uint32_t dist = Quantize_LumaDist(r, g, b, palette[i][0], palette[i][1],
                                          palette[i][2]);

        if (dist < bestDist)
        {
            bestDist = dist;
            best = i;
        }
    }

    return best;
}

static void Quantize_SortPaletteByPop(uint8_t palette[][3], uint32_t *pops,
                                      int count)
{
    /* Stable insertion sort by population descending. */
    int i;

    for (i = 1; i < count; ++i)
    {
        uint8_t pr = palette[i][0];
        uint8_t pg = palette[i][1];
        uint8_t pb = palette[i][2];
        uint32_t pp = pops[i];
        int j = i;

        while (j > 0 && pops[j - 1] < pp)
        {
            palette[j][0] = palette[j - 1][0];
            palette[j][1] = palette[j - 1][1];
            palette[j][2] = palette[j - 1][2];
            pops[j] = pops[j - 1];
            j -= 1;
        }

        palette[j][0] = pr;
        palette[j][1] = pg;
        palette[j][2] = pb;
        pops[j] = pp;
    }
}

static bool Quantize_TryExact(const uint8_t *pixels, uint32_t width,
                              uint32_t height, uint32_t stride,
                              int paletteLimit, QuantizeResult *out)
{
    UniqueColor uniques[k_maxUniqueTrack];
    int uniqueCount = 0;
    uint32_t y;
    uint32_t pops[k_maxPalette];
    int i;

    for (y = 0U; y < height; ++y)
    {
        const uint8_t *row = pixels + (size_t)y * (size_t)stride;
        uint32_t x;

        for (x = 0U; x < width; ++x)
        {
            const uint8_t *px = row + (size_t)x * 4U;
            uint8_t r = px[0];
            uint8_t g = px[1];
            uint8_t b = px[2];
            int found = -1;

            for (i = 0; i < uniqueCount; ++i)
            {
                if (uniques[i].r == r && uniques[i].g == g &&
                    uniques[i].b == b)
                {
                    found = i;
                    break;
                }
            }

            if (found >= 0)
            {
                uniques[found].count += 1U;
            }
            else if (uniqueCount < k_maxUniqueTrack)
            {
                uniques[uniqueCount].r = r;
                uniques[uniqueCount].g = g;
                uniques[uniqueCount].b = b;
                uniques[uniqueCount].count = 1U;
                uniqueCount += 1;
            }
            else
            {
                return false;
            }
        }
    }

    if (uniqueCount > paletteLimit)
    {
        return false;
    }

    out->paletteCount = uniqueCount;

    for (i = 0; i < uniqueCount; ++i)
    {
        out->palette[i][0] = uniques[i].r;
        out->palette[i][1] = uniques[i].g;
        out->palette[i][2] = uniques[i].b;
        pops[i] = uniques[i].count;
    }

    Quantize_SortPaletteByPop(out->palette, pops, uniqueCount);
    return true;
}

static void Quantize_BuildHistogram(const uint8_t *pixels, uint32_t width,
                                    uint32_t height, uint32_t stride,
                                    HistBin *hist)
{
    uint32_t y;

    memset(hist, 0, (size_t)k_histBins * sizeof(HistBin));

    for (y = 0U; y < height; ++y)
    {
        const uint8_t *row = pixels + (size_t)y * (size_t)stride;
        uint32_t x;

        for (x = 0U; x < width; ++x)
        {
            const uint8_t *px = row + (size_t)x * 4U;
            uint16_t idx = Quantize_BinIndex(px[0], px[1], px[2]);

            hist[idx].count += 1U;
            hist[idx].sumR += px[0];
            hist[idx].sumG += px[1];
            hist[idx].sumB += px[2];
        }
    }
}

static bool Quantize_BinInBox(uint16_t bin, const CutBox *box)
{
    uint16_t r = (uint16_t)((bin >> 10) & 31U);
    uint16_t g = (uint16_t)((bin >> 5) & 31U);
    uint16_t b = (uint16_t)(bin & 31U);

    return r >= box->rMin && r <= box->rMax && g >= box->gMin &&
           g <= box->gMax && b >= box->bMin && b <= box->bMax;
}

static void Quantize_InitBoxFromHist(const HistBin *hist, CutBox *box)
{
    int bin;
    bool any = false;

    box->rMin = 31;
    box->rMax = 0;
    box->gMin = 31;
    box->gMax = 0;
    box->bMin = 31;
    box->bMax = 0;
    box->population = 0;
    box->firstBin = UINT32_MAX;

    for (bin = 0; bin < k_histBins; ++bin)
    {
        uint16_t r;
        uint16_t g;
        uint16_t b;

        if (hist[bin].count == 0U)
        {
            continue;
        }

        r = (uint16_t)((bin >> 10) & 31);
        g = (uint16_t)((bin >> 5) & 31);
        b = (uint16_t)(bin & 31);

        if (!any)
        {
            box->rMin = r;
            box->rMax = r;
            box->gMin = g;
            box->gMax = g;
            box->bMin = b;
            box->bMax = b;
            box->firstBin = (uint32_t)bin;
            any = true;
        }
        else
        {
            if (r < box->rMin)
            {
                box->rMin = r;
            }

            if (r > box->rMax)
            {
                box->rMax = r;
            }

            if (g < box->gMin)
            {
                box->gMin = g;
            }

            if (g > box->gMax)
            {
                box->gMax = g;
            }

            if (b < box->bMin)
            {
                box->bMin = b;
            }

            if (b > box->bMax)
            {
                box->bMax = b;
            }

            if ((uint32_t)bin < box->firstBin)
            {
                box->firstBin = (uint32_t)bin;
            }
        }

        box->population += hist[bin].count;
    }
}

static void Quantize_RefitBox(const HistBin *hist, CutBox *box)
{
    int bin;
    bool any = false;
    uint16_t rMin = 31;
    uint16_t rMax = 0;
    uint16_t gMin = 31;
    uint16_t gMax = 0;
    uint16_t bMin = 31;
    uint16_t bMax = 0;
    uint32_t pop = 0;
    uint32_t firstBin = UINT32_MAX;

    for (bin = 0; bin < k_histBins; ++bin)
    {
        uint16_t r;
        uint16_t g;
        uint16_t b;

        if (hist[bin].count == 0U)
        {
            continue;
        }

        if (!Quantize_BinInBox((uint16_t)bin, box))
        {
            continue;
        }

        r = (uint16_t)((bin >> 10) & 31);
        g = (uint16_t)((bin >> 5) & 31);
        b = (uint16_t)(bin & 31);

        if (!any)
        {
            rMin = rMax = r;
            gMin = gMax = g;
            bMin = bMax = b;
            firstBin = (uint32_t)bin;
            any = true;
        }
        else
        {
            if (r < rMin)
            {
                rMin = r;
            }

            if (r > rMax)
            {
                rMax = r;
            }

            if (g < gMin)
            {
                gMin = g;
            }

            if (g > gMax)
            {
                gMax = g;
            }

            if (b < bMin)
            {
                bMin = b;
            }

            if (b > bMax)
            {
                bMax = b;
            }

            if ((uint32_t)bin < firstBin)
            {
                firstBin = (uint32_t)bin;
            }
        }

        pop += hist[bin].count;
    }

    box->rMin = rMin;
    box->rMax = rMax;
    box->gMin = gMin;
    box->gMax = gMax;
    box->bMin = bMin;
    box->bMax = bMax;
    box->population = pop;
    box->firstBin = any ? firstBin : 0U;
}

static void Quantize_BoxRange(const CutBox *box, int *channel, uint16_t *range)
{
    uint16_t rRange = (uint16_t)(box->rMax - box->rMin);
    uint16_t gRange = (uint16_t)(box->gMax - box->gMin);
    uint16_t bRange = (uint16_t)(box->bMax - box->bMin);

    /* Largest range; tie → lowest channel (R=0, G=1, B=2). */
    *channel = 0;
    *range = rRange;

    if (gRange > *range)
    {
        *channel = 1;
        *range = gRange;
    }

    if (bRange > *range)
    {
        *channel = 2;
        *range = bRange;
    }
}

static bool Quantize_SplitBox(const HistBin *hist, CutBox *box, CutBox *left,
                              CutBox *right)
{
    int channel;
    uint16_t range;
    uint32_t counts[32];
    uint32_t total = 0;
    uint32_t half;
    uint32_t cum = 0;
    int v;
    int splitAt = -1;
    uint16_t chMin;
    uint16_t chMax;

    Quantize_BoxRange(box, &channel, &range);

    if (range == 0U || box->population < 2U)
    {
        return false;
    }

    memset(counts, 0, sizeof counts);

    {
        int bin;

        for (bin = 0; bin < k_histBins; ++bin)
        {
            uint16_t r;
            uint16_t g;
            uint16_t b;
            uint16_t ch;

            if (hist[bin].count == 0U)
            {
                continue;
            }

            if (!Quantize_BinInBox((uint16_t)bin, box))
            {
                continue;
            }

            r = (uint16_t)((bin >> 10) & 31);
            g = (uint16_t)((bin >> 5) & 31);
            b = (uint16_t)(bin & 31);

            if (channel == 0)
            {
                ch = r;
            }
            else if (channel == 1)
            {
                ch = g;
            }
            else
            {
                ch = b;
            }

            counts[ch] += hist[bin].count;
            total += hist[bin].count;
        }
    }

    if (total < 2U)
    {
        return false;
    }

    half = total / 2U;

    if (channel == 0)
    {
        chMin = box->rMin;
        chMax = box->rMax;
    }
    else if (channel == 1)
    {
        chMin = box->gMin;
        chMax = box->gMax;
    }
    else
    {
        chMin = box->bMin;
        chMax = box->bMax;
    }

    /* Median: smallest channel value where cumulative population >= half,
     * but leave at least one level on each side when possible. */
    for (v = (int)chMin; v <= (int)chMax; ++v)
    {
        cum += counts[v];

        if (cum >= half && v < (int)chMax)
        {
            splitAt = v;
            break;
        }

        if (v == (int)chMax - 1 && cum > 0U)
        {
            /* Force a split before the last occupied level if needed. */
            splitAt = v;
            break;
        }
    }

    if (splitAt < 0)
    {
        /* Degenerate: try first level that leaves something on the right. */
        for (v = (int)chMin; v < (int)chMax; ++v)
        {
            if (counts[v] > 0U)
            {
                splitAt = v;
                break;
            }
        }
    }

    if (splitAt < 0 || splitAt >= (int)chMax)
    {
        return false;
    }

    *left = *box;
    *right = *box;

    if (channel == 0)
    {
        left->rMax = (uint16_t)splitAt;
        right->rMin = (uint16_t)(splitAt + 1);
    }
    else if (channel == 1)
    {
        left->gMax = (uint16_t)splitAt;
        right->gMin = (uint16_t)(splitAt + 1);
    }
    else
    {
        left->bMax = (uint16_t)splitAt;
        right->bMin = (uint16_t)(splitAt + 1);
    }

    Quantize_RefitBox(hist, left);
    Quantize_RefitBox(hist, right);

    if (left->population == 0U || right->population == 0U)
    {
        return false;
    }

    return true;
}

static int Quantize_PickSplitBox(const CutBox *boxes, int boxCount)
{
    int best = -1;
    uint16_t bestRange = 0;
    int bestChannel = 3;
    uint32_t bestFirstBin = UINT32_MAX;
    int i;

    for (i = 0; i < boxCount; ++i)
    {
        int channel;
        uint16_t range;

        Quantize_BoxRange(&boxes[i], &channel, &range);

        if (range == 0U || boxes[i].population < 2U)
        {
            continue;
        }

        if (best < 0 || range > bestRange ||
            (range == bestRange && channel < bestChannel) ||
            (range == bestRange && channel == bestChannel &&
             boxes[i].firstBin < bestFirstBin))
        {
            best = i;
            bestRange = range;
            bestChannel = channel;
            bestFirstBin = boxes[i].firstBin;
        }
    }

    return best;
}

static void Quantize_BoxToColor(const HistBin *hist, const CutBox *box,
                                uint8_t outRgb[3], uint32_t *outPop)
{
    uint64_t sumR = 0;
    uint64_t sumG = 0;
    uint64_t sumB = 0;
    uint32_t pop = 0;
    int bin;

    for (bin = 0; bin < k_histBins; ++bin)
    {
        if (hist[bin].count == 0U)
        {
            continue;
        }

        if (!Quantize_BinInBox((uint16_t)bin, box))
        {
            continue;
        }

        sumR += hist[bin].sumR;
        sumG += hist[bin].sumG;
        sumB += hist[bin].sumB;
        pop += hist[bin].count;
    }

    outRgb[0] = Quantize_RoundAvg(sumR, pop);
    outRgb[1] = Quantize_RoundAvg(sumG, pop);
    outRgb[2] = Quantize_RoundAvg(sumB, pop);
    *outPop = pop;
}

static termage_status Quantize_MedianCut(const HistBin *hist,
                                         int paletteLimit,
                                         QuantizeResult *out)
{
    CutBox boxes[k_maxPalette];
    int boxCount = 1;
    uint32_t pops[k_maxPalette];
    int i;

    Quantize_InitBoxFromHist(hist, &boxes[0]);

    if (boxes[0].population == 0U)
    {
        out->paletteCount = 1;
        out->palette[0][0] = 0;
        out->palette[0][1] = 0;
        out->palette[0][2] = 0;
        return TERMAGE_STATUS_OK;
    }

    while (boxCount < paletteLimit)
    {
        int idx;
        CutBox left;
        CutBox right;

        idx = Quantize_PickSplitBox(boxes, boxCount);

        if (idx < 0)
        {
            break;
        }

        if (!Quantize_SplitBox(hist, &boxes[idx], &left, &right))
        {
            break;
        }

        boxes[idx] = left;
        boxes[boxCount] = right;
        boxCount += 1;
    }

    out->paletteCount = boxCount;

    for (i = 0; i < boxCount; ++i)
    {
        Quantize_BoxToColor(hist, &boxes[i], out->palette[i], &pops[i]);
    }

    Quantize_SortPaletteByPop(out->palette, pops, boxCount);
    return TERMAGE_STATUS_OK;
}

static void Quantize_RemapPlain(const uint8_t *pixels, uint32_t width,
                                uint32_t height, uint32_t stride,
                                const QuantizeResult *result)
{
    uint32_t y;

    for (y = 0U; y < height; ++y)
    {
        const uint8_t *row = pixels + (size_t)y * (size_t)stride;
        uint8_t *outRow = result->indices + (size_t)y * (size_t)width;
        uint32_t x;

        for (x = 0U; x < width; ++x)
        {
            const uint8_t *px = row + (size_t)x * 4U;

            outRow[x] = (uint8_t)Quantize_NearestIndex(
                result->palette, result->paletteCount, px[0], px[1], px[2]);
        }
    }
}

static void Quantize_DistributeError(int32_t *errRow, uint32_t width,
                                     uint32_t x, int32_t er, int32_t eg,
                                     int32_t eb, int32_t factor, int direction)
{
    int64_t nx = (int64_t)x + (int64_t)direction;

    if (nx < 0 || nx >= (int64_t)width)
    {
        return;
    }

    {
        size_t base = (size_t)nx * 3U;

        errRow[base + 0U] += (er * factor) / 16;
        errRow[base + 1U] += (eg * factor) / 16;
        errRow[base + 2U] += (eb * factor) / 16;
    }
}

static termage_status Quantize_RemapDither(const uint8_t *pixels, uint32_t width,
                                           uint32_t height, uint32_t stride,
                                           const QuantizeResult *result,
                                           int32_t *workspaceErrors)
{
    int32_t *errors = NULL;
    int32_t *cur;
    int32_t *next;
    bool ownsErrors = false;
    uint32_t y;

    if (workspaceErrors != NULL)
    {
        errors = workspaceErrors;
    }
    else
    {
        size_t errCount;

        if (!Termage_SizeMul((size_t)width, 6U, &errCount) ||
            !Termage_SizeMul(errCount, sizeof(int32_t), &errCount))
        {
            return TERMAGE_STATUS_OUT_OF_MEMORY;
        }

        errCount /= sizeof(int32_t);

        errors = calloc(errCount, sizeof(int32_t));
        ownsErrors = true;
    }

    if (errors == NULL)
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    {
        size_t errorBytes;

        if (!Termage_SizeMul((size_t)width, 6U, &errorBytes) ||
            !Termage_SizeMul(errorBytes, sizeof(int32_t), &errorBytes))
        {
            if (ownsErrors)
            {
                free(errors);
            }
            return TERMAGE_STATUS_OUT_OF_MEMORY;
        }

        memset(errors, 0, errorBytes);
    }
    cur = errors;
    next = errors + (size_t)width * 3U;

    for (y = 0U; y < height; ++y)
    {
        const uint8_t *row = pixels + (size_t)y * (size_t)stride;
        uint8_t *outRow = result->indices + (size_t)y * (size_t)width;
        int leftToRight = (y % 2U) == 0U;
        uint32_t n;

        memset(next, 0, (size_t)width * 3U * sizeof(int32_t));

        for (n = 0U; n < width; ++n)
        {
            uint32_t x = leftToRight ? n : (width - 1U - n);
            const uint8_t *px = row + (size_t)x * 4U;
            size_t ebase = (size_t)x * 3U;
            int32_t r = (int32_t)px[0] + cur[ebase + 0U];
            int32_t g = (int32_t)px[1] + cur[ebase + 1U];
            int32_t b = (int32_t)px[2] + cur[ebase + 2U];
            uint8_t cr = Quantize_ClampU8(r);
            uint8_t cg = Quantize_ClampU8(g);
            uint8_t cb = Quantize_ClampU8(b);
            int idx = Quantize_NearestIndex(result->palette, result->paletteCount,
                                            cr, cg, cb);
            int32_t er;
            int32_t eg;
            int32_t eb;
            int dir = leftToRight ? 1 : -1;

            outRow[x] = (uint8_t)idx;

            er = (int32_t)cr - (int32_t)result->palette[idx][0];
            eg = (int32_t)cg - (int32_t)result->palette[idx][1];
            eb = (int32_t)cb - (int32_t)result->palette[idx][2];

            /* Serpentine FS: forward 7, next-row 3/5/1 mirrored. */
            Quantize_DistributeError(cur, width, x, er, eg, eb, 7, dir);
            Quantize_DistributeError(next, width, x, er, eg, eb, 3, -dir);
            Quantize_DistributeError(next, width, x, er, eg, eb, 5, 0);
            Quantize_DistributeError(next, width, x, er, eg, eb, 1, dir);
        }

        {
            int32_t *tmp = cur;

            cur = next;
            next = tmp;
        }
    }

    if (ownsErrors)
    {
        free(errors);
    }
    return TERMAGE_STATUS_OK;
}

static termage_status QuantizeWorkspace_EnsureHistogram(
    QuantizeWorkspace *workspace)
{
    size_t bytes = (size_t)k_histBins * sizeof(HistBin);
    HistBin *hist;

    if (workspace == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (workspace->histogram != NULL && workspace->histogramBytes >= bytes)
    {
        return TERMAGE_STATUS_OK;
    }

    hist = malloc(bytes);

    if (hist == NULL)
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    free(workspace->histogram);
    workspace->histogram = hist;
    workspace->histogramBytes = bytes;
    return TERMAGE_STATUS_OK;
}

static termage_status QuantizeWorkspace_EnsureErrors(
    QuantizeWorkspace *workspace, uint32_t width)
{
    size_t count;
    int32_t *errors;

    if (workspace == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (!Termage_SizeMul((size_t)width, 6U, &count) ||
        !Termage_SizeMul(count, sizeof(int32_t), &count))
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    count /= sizeof(int32_t);

    if (workspace->errors != NULL && workspace->errorCount >= count)
    {
        return TERMAGE_STATUS_OK;
    }

    if (!Termage_SizeMul(count, sizeof(int32_t), &count))
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    count /= sizeof(int32_t);
    errors = realloc(workspace->errors, count * sizeof(int32_t));

    if (errors == NULL)
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    workspace->errors = errors;
    workspace->errorCount = count;
    return TERMAGE_STATUS_OK;
}

void QuantizeWorkspace_Destroy(QuantizeWorkspace *workspace)
{
    if (workspace == NULL)
    {
        return;
    }

    free(workspace->histogram);
    free(workspace->errors);
    memset(workspace, 0, sizeof *workspace);
}

termage_status Quantize_RgbaWithWorkspace(const uint8_t *pixels,
                                          uint32_t width, uint32_t height,
                                          uint32_t stride, bool dither,
                                          int paletteLimit,
                                          QuantizeWorkspace *workspace,
                                          QuantizeResult *out)
{
    QuantizeResult local;
    HistBin *hist;
    termage_status status;
    uint8_t *indices;

    if (pixels == NULL || out == NULL || out->indices == NULL || width == 0U ||
        height == 0U || width > TERMAGE_MAX_IMAGE_DIMENSION ||
        height > TERMAGE_MAX_IMAGE_DIMENSION ||
        (uint64_t)width * (uint64_t)height > TERMAGE_MAX_IMAGE_PIXELS ||
        width > UINT32_MAX / 4U ||
        (uint64_t)stride < (uint64_t)width * 4ULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (paletteLimit < 1)
    {
        paletteLimit = 1;
    }
    else if (paletteLimit > k_maxPalette)
    {
        paletteLimit = k_maxPalette;
    }

    indices = out->indices;
    memset(&local, 0, sizeof local);
    local.indices = indices;

    if (Quantize_TryExact(pixels, width, height, stride, paletteLimit, &local))
    {
        /* Exact palette ready. */
    }
    else
    {
        if (workspace == NULL)
        {
            return TERMAGE_STATUS_INVALID_ARGUMENT;
        }

        status = QuantizeWorkspace_EnsureHistogram(workspace);

        if (status != TERMAGE_STATUS_OK)
        {
            return status;
        }

        hist = (HistBin *)workspace->histogram;
        Quantize_BuildHistogram(pixels, width, height, stride, hist);
        status = Quantize_MedianCut(hist, paletteLimit, &local);

        if (status != TERMAGE_STATUS_OK)
        {
            return status;
        }
    }

    if (dither)
    {
        int32_t *errors = NULL;

        if (workspace != NULL)
        {
            status = QuantizeWorkspace_EnsureErrors(workspace, width);

            if (status != TERMAGE_STATUS_OK)
            {
                return status;
            }

            errors = workspace->errors;
        }

        status = Quantize_RemapDither(pixels, width, height, stride, &local,
                                      errors);
    }
    else
    {
        Quantize_RemapPlain(pixels, width, height, stride, &local);
        status = TERMAGE_STATUS_OK;
    }

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    /* Commit: copy palette metadata; indices already filled in place. */
    memcpy(out->palette, local.palette, sizeof local.palette);
    out->paletteCount = local.paletteCount;
    /* out->indices already set by caller; leave pointer unchanged. */

    return TERMAGE_STATUS_OK;
}

termage_status Quantize_Rgba(const uint8_t *pixels, uint32_t width,
                             uint32_t height, uint32_t stride, bool dither,
                             QuantizeResult *out)
{
    QuantizeWorkspace workspace;
    termage_status status;

    memset(&workspace, 0, sizeof workspace);
    status = Quantize_RgbaWithWorkspace(pixels, width, height, stride, dither,
                                        k_maxPalette, &workspace, out);
    QuantizeWorkspace_Destroy(&workspace);
    return status;
}
