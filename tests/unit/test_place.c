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

static uint32_t XorShift32(uint32_t *state)
{
    uint32_t x = *state;

    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

static int TestHandCases(void)
{
    Place_Input in;
    Place_Result out;
    termage_status status;

    memset(&in, 0, sizeof in);
    in.imageW = 1920;
    in.imageH = 1080;
    in.targetCols = 80;
    in.targetRows = 24;
    in.preserveAspect = true;
    in.halign = 0;
    in.valign = 0;
    in.metrics.cell_width_px = 8;
    in.metrics.cell_height_px = 16;

    status = Place_Compute(&in, &out);
    CHECK(status == TERMAGE_STATUS_OK);
    /* box = 640x384; fit 1920x1080 → 640x360 */
    CHECK(out.outWpx == 640);
    CHECK(out.outHpx == 360);
    CHECK(out.cellCols == 80);
    CHECK(out.cellRows == 23); /* ceil(360/16) = 23 */
    CHECK(out.cellCol == 1);
    CHECK(out.cellRow == 1); /* slack 1, center → 1 + 0 */

    in.preserveAspect = false;
    status = Place_Compute(&in, &out);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(out.outWpx == 640);
    CHECK(out.outHpx == 384);
    CHECK(out.cellCols == 80);
    CHECK(out.cellRows == 24);

    /* 1x1000 sliver */
    in.imageW = 1;
    in.imageH = 1000;
    in.targetCols = 40;
    in.targetRows = 20;
    in.preserveAspect = true;
    status = Place_Compute(&in, &out);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(out.outWpx >= 1);
    CHECK(out.outHpx >= 1);
    CHECK(out.cellCols >= 1);
    CHECK(out.cellRows >= 1);
    CHECK(out.cellCols * 8U >= out.outWpx);
    CHECK(out.cellRows * 16U >= out.outHpx);

    /* 1000x1 sliver */
    in.imageW = 1000;
    in.imageH = 1;
    status = Place_Compute(&in, &out);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(out.outWpx >= 1);
    CHECK(out.outHpx >= 1);

    /* Natural size (both targets 0) */
    in.imageW = 100;
    in.imageH = 50;
    in.targetCols = 0;
    in.targetRows = 0;
    in.preserveAspect = true;
    status = Place_Compute(&in, &out);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(out.outWpx == 100);
    CHECK(out.outHpx == 50);
    CHECK(out.cellCols == 13); /* ceil(100/8) */
    CHECK(out.cellRows == 4);  /* ceil(50/16) */
    CHECK(out.cellCol == 1);
    CHECK(out.cellRow == 1);

    /* targetCols only, preserve aspect */
    in.targetCols = 10;
    in.targetRows = 0;
    status = Place_Compute(&in, &out);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(out.outWpx == 80);
    CHECK(out.outHpx == 40); /* 50 * 80 / 100 */

    /* NULL / zero image rejected; out untouched on failure */
    memset(&out, 0xA5, sizeof out);
    CHECK(Place_Compute(NULL, &out) == TERMAGE_STATUS_INVALID_ARGUMENT);
    CHECK(out.outWpx == 0xA5A5A5A5u);
    in.imageW = 0;
    in.imageH = 10;
    in.targetCols = 10;
    CHECK(Place_Compute(&in, &out) == TERMAGE_STATUS_INVALID_ARGUMENT);
    CHECK(out.outWpx == 0xA5A5A5A5u);

    /* Default cell metrics when zero */
    in.imageW = 16;
    in.imageH = 16;
    in.targetCols = 2;
    in.targetRows = 1;
    in.preserveAspect = false;
    in.metrics.cell_width_px = 0;
    in.metrics.cell_height_px = 0;
    status = Place_Compute(&in, &out);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(out.outWpx == 16); /* 2 * 8 */
    CHECK(out.outHpx == 16); /* 1 * 16 */

    /* placement cannot create a raster beyond the whole-image budget */
    in.imageW = 1U;
    in.imageH = 1U;
    in.targetCols = TERMAGE_MAX_IMAGE_DIMENSION;
    in.targetRows = TERMAGE_MAX_IMAGE_DIMENSION;
    in.metrics.cell_width_px = 1U;
    in.metrics.cell_height_px = 1U;
    in.preserveAspect = false;
    CHECK(Place_Compute(&in, &out) == TERMAGE_STATUS_INVALID_ARGUMENT);

    return 0;
}

static int TestPropertyLoop(void)
{
    uint32_t state = 0xC0FFEEu;
    uint32_t i;

    for (i = 0U; i < 10000U; ++i)
    {
        Place_Input in;
        Place_Result out;
        termage_status status;

        memset(&in, 0, sizeof in);
        in.imageW = 1U + (XorShift32(&state) % 4000U);
        in.imageH = 1U + (XorShift32(&state) % 4000U);
        in.targetCols = XorShift32(&state) % 200U;
        in.targetRows = XorShift32(&state) % 100U;
        in.preserveAspect = (XorShift32(&state) & 1U) != 0U;
        in.halign = (int32_t)(XorShift32(&state) % 3U) - 1;
        in.valign = (int32_t)(XorShift32(&state) % 3U) - 1;
        in.metrics.cell_width_px = 1U + (XorShift32(&state) % 32U);
        in.metrics.cell_height_px = 1U + (XorShift32(&state) % 64U);

        status = Place_Compute(&in, &out);
        CHECK(status == TERMAGE_STATUS_OK);
        CHECK(out.outWpx >= 1U);
        CHECK(out.outHpx >= 1U);
        CHECK(out.cellCols >= 1U);
        CHECK(out.cellRows >= 1U);
        CHECK(out.cellCols * in.metrics.cell_width_px >= out.outWpx);
        CHECK(out.cellRows * in.metrics.cell_height_px >= out.outHpx);
        CHECK(out.cellCol >= 1U);
        CHECK(out.cellRow >= 1U);

        if (in.preserveAspect && in.imageW > 0U && in.imageH > 0U && out.outWpx > 0U &&
            out.outHpx > 0U)
        {
            /* aspect error < 2%: |outW/outH - imageW/imageH| / (imageW/imageH) */
            double imgAspect = (double)in.imageW / (double)in.imageH;
            double outAspect = (double)out.outWpx / (double)out.outHpx;
            double err = outAspect - imgAspect;

            if (err < 0.0)
            {
                err = -err;
            }

            err = err / imgAspect;

            /* Integer round-nearest is exact within 0.5px; relative aspect
             * error exceeds 2% only when an output axis is very small. Require
             * both axes >= 32px (and away from the max clamp) for the bound. */
            if (out.outWpx >= 32U && out.outHpx >= 32U &&
                out.outWpx < TERMAGE_MAX_IMAGE_DIMENSION &&
                out.outHpx < TERMAGE_MAX_IMAGE_DIMENSION && in.imageW >= 32U && in.imageH >= 32U)
            {
                CHECK(err < 0.02);
            }
        }
    }

    return 0;
}

static int TestFractionalWindowSpans(void)
{
    Place_Input in;
    Place_Result out;

    memset(&in, 0, sizeof in);
    in.imageW = 100U;
    in.imageH = 100U;
    in.targetCols = 10U;
    in.targetRows = 10U;
    in.metrics.cell_width_px = 10U;
    in.metrics.cell_height_px = 10U;
    in.windowPixelWidth = 101U;
    in.windowPixelHeight = 101U;
    in.windowGridCols = 10U;
    in.windowGridRows = 10U;

    CHECK(Place_Compute(&in, &out) == TERMAGE_STATUS_OK);
    CHECK(out.outWpx == 101U);
    CHECK(out.outHpx == 101U);
    CHECK(out.cellCol == 1U);
    CHECK(out.cellRow == 1U);
    CHECK(out.cellCols == 10U);
    CHECK(out.cellRows == 10U);

    in.imageW = 1U;
    in.imageH = 10U;
    in.preserveAspect = true;
    in.halign = 1;
    CHECK(Place_Compute(&in, &out) == TERMAGE_STATUS_OK);
    CHECK(out.cellCol == 10U);
    CHECK(out.cellCols == 1U);
    CHECK(out.outWpx == 10U);

    in.imageW = 12U;
    in.imageH = 101U;
    CHECK(Place_Compute(&in, &out) == TERMAGE_STATUS_OK);
    CHECK(out.cellCol == 9U);
    CHECK(out.cellCols == 2U);
    CHECK(out.outWpx == 12U);

    in.imageW = 100U;
    in.imageH = 100U;
    in.preserveAspect = false;
    in.windowPixelWidth = 0U;
    in.windowPixelHeight = 0U;
    in.windowGridCols = 0U;
    in.windowGridRows = 0U;
    CHECK(Place_Compute(&in, &out) == TERMAGE_STATUS_OK);
    CHECK(out.outWpx == 100U);
    CHECK(out.outHpx == 100U);
    return 0;
}

int main(void)
{
    if (TestHandCases() != 0)
    {
        return 1;
    }

    if (TestPropertyLoop() != 0)
    {
        return 1;
    }

    if (TestFractionalWindowSpans() != 0)
    {
        return 1;
    }

    return 0;
}
