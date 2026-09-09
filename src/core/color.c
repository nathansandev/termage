#include "core.h"

#include <stdint.h>

/* Color depth helpers for halfblock (and other text backends).
 * ColorSpec is the portable description consumed when emitting SGR. */

typedef struct ColorSpec
{
    uint16_t mode; /* 24, 256, or 16 — uint16 so 256 fits */
    uint8_t r;
    uint8_t g;
    uint8_t b;
    uint8_t idx; /* 256/16 palette index */
} ColorSpec;

void Color_ToSpec24(uint8_t r, uint8_t g, uint8_t b, ColorSpec *spec);
void Color_ToSpec256(uint8_t r, uint8_t g, uint8_t b, ColorSpec *spec);
void Color_ToSpec16(uint8_t r, uint8_t g, uint8_t b, ColorSpec *spec);

/* VGA / xterm base 16 (indices 0..15). */
static const uint8_t s_palette16[16][3] = {
    {0x00, 0x00, 0x00}, /* 0  black */
    {0x80, 0x00, 0x00}, /* 1  maroon */
    {0x00, 0x80, 0x00}, /* 2  green */
    {0x80, 0x80, 0x00}, /* 3  olive */
    {0x00, 0x00, 0x80}, /* 4  navy */
    {0x80, 0x00, 0x80}, /* 5  purple */
    {0x00, 0x80, 0x80}, /* 6  teal */
    {0xC0, 0xC0, 0xC0}, /* 7  silver */
    {0x80, 0x80, 0x80}, /* 8  gray */
    {0xFF, 0x00, 0x00}, /* 9  red */
    {0x00, 0xFF, 0x00}, /* 10 lime */
    {0xFF, 0xFF, 0x00}, /* 11 yellow */
    {0x00, 0x00, 0xFF}, /* 12 blue */
    {0xFF, 0x00, 0xFF}, /* 13 fuchsia */
    {0x00, 0xFF, 0xFF}, /* 14 aqua */
    {0xFF, 0xFF, 0xFF}, /* 15 white */
};

/* xterm 6x6x6 cube channel levels: index 0..5 → level. */
static uint8_t Color_CubeLevel(uint8_t index)
{
    if (index == 0U)
    {
        return 0U;
    }

    return (uint8_t)(55U + (uint32_t)index * 40U);
}

static uint8_t Color_NearestCubeIndex(uint8_t value)
{
    static const uint8_t levels[6] = {0, 95, 135, 175, 215, 255};
    uint8_t best = 0;
    uint32_t bestDist = 255U * 255U;
    uint8_t i;

    for (i = 0U; i < 6U; ++i)
    {
        int32_t delta = (int32_t)value - (int32_t)levels[i];
        uint32_t dist = (uint32_t)(delta * delta);

        if (dist < bestDist)
        {
            bestDist = dist;
            best = i;
        }
    }

    return best;
}

static uint32_t Color_Dist2(uint8_t r0, uint8_t g0, uint8_t b0, uint8_t r1,
                            uint8_t g1, uint8_t b1)
{
    int32_t dr = (int32_t)r0 - (int32_t)r1;
    int32_t dg = (int32_t)g0 - (int32_t)g1;
    int32_t db = (int32_t)b0 - (int32_t)b1;

    return (uint32_t)(dr * dr) + (uint32_t)(dg * dg) + (uint32_t)(db * db);
}

/* Weighted luma distance in channel-diff space: 0.3R + 0.59G + 0.11B.
 * Uses 30/59/11 fixed-point over absolute channel deltas. */
static uint32_t Color_LumaDist(uint8_t r0, uint8_t g0, uint8_t b0, uint8_t r1,
                               uint8_t g1, uint8_t b1)
{
    uint32_t dr = (r0 > r1) ? (uint32_t)(r0 - r1) : (uint32_t)(r1 - r0);
    uint32_t dg = (g0 > g1) ? (uint32_t)(g0 - g1) : (uint32_t)(g1 - g0);
    uint32_t db = (b0 > b1) ? (uint32_t)(b0 - b1) : (uint32_t)(b1 - b0);

    return 30U * dr + 59U * dg + 11U * db;
}

void Color_ToSpec24(uint8_t r, uint8_t g, uint8_t b, ColorSpec *spec)
{
    if (spec == NULL)
    {
        return;
    }

    spec->mode = 24;
    spec->r = r;
    spec->g = g;
    spec->b = b;
    spec->idx = 0;
}

void Color_ToSpec256(uint8_t r, uint8_t g, uint8_t b, ColorSpec *spec)
{
    uint32_t bestDist;
    uint8_t bestIdx;
    uint8_t i;
    uint8_t cr;
    uint8_t cg;
    uint8_t cb;
    uint8_t cubeIdx;
    uint8_t grayIdx;
    uint8_t grayLevel;
    uint32_t dist;

    if (spec == NULL)
    {
        return;
    }

    spec->mode = 256;
    spec->r = r;
    spec->g = g;
    spec->b = b;

    /* Exact match against the 16 base colors first. */
    for (i = 0U; i < 16U; ++i)
    {
        if (s_palette16[i][0] == r && s_palette16[i][1] == g &&
            s_palette16[i][2] == b)
        {
            spec->idx = i;
            return;
        }
    }

    bestDist = UINT32_MAX;
    bestIdx = 0;

    /* 6x6x6 cube (indices 16..231). Exact cube corners map exactly via the
     * nearest-level path when the input is already a cube level. */
    cr = Color_NearestCubeIndex(r);
    cg = Color_NearestCubeIndex(g);
    cb = Color_NearestCubeIndex(b);
    cubeIdx = (uint8_t)(16U + 36U * (uint32_t)cr + 6U * (uint32_t)cg +
                        (uint32_t)cb);
    dist = Color_Dist2(r, g, b, Color_CubeLevel(cr), Color_CubeLevel(cg),
                       Color_CubeLevel(cb));
    bestDist = dist;
    bestIdx = cubeIdx;

    /* Also score every cube cell for true nearest (handles off-grid RGB). */
    for (cr = 0U; cr < 6U; ++cr)
    {
        for (cg = 0U; cg < 6U; ++cg)
        {
            for (cb = 0U; cb < 6U; ++cb)
            {
                uint8_t idx =
                    (uint8_t)(16U + 36U * (uint32_t)cr + 6U * (uint32_t)cg +
                              (uint32_t)cb);
                uint32_t d =
                    Color_Dist2(r, g, b, Color_CubeLevel(cr), Color_CubeLevel(cg),
                                Color_CubeLevel(cb));

                if (d < bestDist)
                {
                    bestDist = d;
                    bestIdx = idx;
                }
            }
        }
    }

    /* 24 gray ramp: levels 8, 18, ..., 238 → indices 232..255. */
    for (i = 0U; i < 24U; ++i)
    {
        grayLevel = (uint8_t)(8U + (uint32_t)i * 10U);
        grayIdx = (uint8_t)(232U + (uint32_t)i);
        dist = Color_Dist2(r, g, b, grayLevel, grayLevel, grayLevel);

        if (dist < bestDist)
        {
            bestDist = dist;
            bestIdx = grayIdx;
        }
    }

    /* Base 16 also compete for nearest (non-exact inputs). */
    for (i = 0U; i < 16U; ++i)
    {
        dist = Color_Dist2(r, g, b, s_palette16[i][0], s_palette16[i][1],
                           s_palette16[i][2]);

        if (dist < bestDist)
        {
            bestDist = dist;
            bestIdx = i;
        }
    }

    (void)bestDist;
    spec->idx = bestIdx;
}

void Color_ToSpec16(uint8_t r, uint8_t g, uint8_t b, ColorSpec *spec)
{
    uint8_t bestIdx = 0;
    uint32_t bestDist = UINT32_MAX;
    uint8_t i;

    if (spec == NULL)
    {
        return;
    }

    spec->mode = 16;
    spec->r = r;
    spec->g = g;
    spec->b = b;

    for (i = 0U; i < 16U; ++i)
    {
        uint32_t dist = Color_LumaDist(r, g, b, s_palette16[i][0],
                                       s_palette16[i][1], s_palette16[i][2]);

        if (dist < bestDist)
        {
            bestDist = dist;
            bestIdx = i;
        }
    }

    spec->idx = bestIdx;
}
