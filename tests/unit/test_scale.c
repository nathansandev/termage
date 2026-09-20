#include "geometry.h"

#include <stdio.h>
#include <string.h>

#define CHECK(cond)                                                            \
    do                                                                         \
    {                                                                          \
        if (!(cond))                                                           \
        {                                                                      \
            fprintf(stderr, "FAIL: %s:%d: %s\n", __FILE__, __LINE__, #cond);   \
            return 1;                                                          \
        }                                                                      \
    } while (0)

static int TestDownscale4x4To2x2(void)
{
    /* 4x4 solid 2x2 blocks:
     *  [10,20,30,255] [10,20,30,255] | [40,50,60,255] [40,50,60,255]
     *  [10,20,30,255] [10,20,30,255] | [40,50,60,255] [40,50,60,255]
     *  ------------------------------+------------------------------
     *  [70,80,90,255] [70,80,90,255] | [1,2,3,255]    [1,2,3,255]
     *  [70,80,90,255] [70,80,90,255] | [1,2,3,255]    [1,2,3,255]
     * Box average of each 2x2 is the solid color itself. */
    uint8_t src[4 * 4 * 4];
    Image *image = NULL;
    Image *scaled = NULL;
    uint32_t y;
    uint32_t x;
    termage_status status;

    for (y = 0U; y < 4U; ++y)
    {
        for (x = 0U; x < 4U; ++x)
        {
            uint8_t *px = src + (y * 4U + x) * 4U;
            uint32_t block = (y / 2U) * 2U + (x / 2U);

            if (block == 0U)
            {
                px[0] = 10;
                px[1] = 20;
                px[2] = 30;
                px[3] = 255;
            }
            else if (block == 1U)
            {
                px[0] = 40;
                px[1] = 50;
                px[2] = 60;
                px[3] = 255;
            }
            else if (block == 2U)
            {
                px[0] = 70;
                px[1] = 80;
                px[2] = 90;
                px[3] = 255;
            }
            else
            {
                px[0] = 1;
                px[1] = 2;
                px[2] = 3;
                px[3] = 255;
            }
        }
    }

    status = Image_CreateRgba(&image, src, 4, 4, 16);
    CHECK(status == TERMAGE_STATUS_OK);

    status = Scale_BoxTo(image, 2, 2, &scaled);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(scaled != NULL);
    CHECK(scaled->width == 2);
    CHECK(scaled->height == 2);
    CHECK(scaled->stride == 8);

    CHECK(scaled->pixels[0] == 10 && scaled->pixels[1] == 20 &&
          scaled->pixels[2] == 30 && scaled->pixels[3] == 255);
    CHECK(scaled->pixels[4] == 40 && scaled->pixels[5] == 50 &&
          scaled->pixels[6] == 60 && scaled->pixels[7] == 255);
    CHECK(scaled->pixels[8] == 70 && scaled->pixels[9] == 80 &&
          scaled->pixels[10] == 90 && scaled->pixels[11] == 255);
    CHECK(scaled->pixels[12] == 1 && scaled->pixels[13] == 2 &&
          scaled->pixels[14] == 3 && scaled->pixels[15] == 255);

    Image_Destroy(scaled);
    Image_Destroy(image);
    return 0;
}

static int TestUpscaleNearest(void)
{
    /* 2x2 → 3x3 nearest: srcX = x * 2 / 3 → 0,0,1 */
    uint8_t src[2 * 2 * 4] = {
        1, 0, 0, 255, 2, 0, 0, 255, 3, 0, 0, 255, 4, 0, 0, 255,
    };
    Image *image = NULL;
    Image *scaled = NULL;
    termage_status status;
    const uint8_t *p;

    status = Image_CreateRgba(&image, src, 2, 2, 8);
    CHECK(status == TERMAGE_STATUS_OK);

    status = Scale_BoxTo(image, 3, 3, &scaled);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(scaled->width == 3);
    CHECK(scaled->height == 3);

    p = scaled->pixels;
    /* row 0: src row 0 → 1,1,2 */
    CHECK(p[0] == 1 && p[4] == 1 && p[8] == 2);
    /* row 1: src row 0 → 1,1,2 */
    CHECK(p[12] == 1 && p[16] == 1 && p[20] == 2);
    /* row 2: src row 1 → 3,3,4 */
    CHECK(p[24] == 3 && p[28] == 3 && p[32] == 4);

    Image_Destroy(scaled);
    Image_Destroy(image);
    return 0;
}

static int TestStride(void)
{
    /* width=2, stride=12 (> 8): two pixels + 4 pad bytes per row */
    uint8_t src[12 * 2];
    Image *image = NULL;
    Image *scaled = NULL;
    termage_status status;

    memset(src, 0xEE, sizeof src);
    /* row 0 */
    src[0] = 10;
    src[1] = 20;
    src[2] = 30;
    src[3] = 255;
    src[4] = 40;
    src[5] = 50;
    src[6] = 60;
    src[7] = 255;
    /* row 1 */
    src[12] = 70;
    src[13] = 80;
    src[14] = 90;
    src[15] = 255;
    src[16] = 1;
    src[17] = 2;
    src[18] = 3;
    src[19] = 255;

    status = Image_CreateRgba(&image, src, 2, 2, 12);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(image->stride == 12);

    status = Scale_BoxTo(image, 1, 1, &scaled);
    CHECK(status == TERMAGE_STATUS_OK);
    /* Average of all four pixels */
    CHECK(scaled->width == 1);
    CHECK(scaled->height == 1);
    /* (10+40+70+1)/4 = 30.25 → 30; (20+50+80+2)/4 = 38; (30+60+90+3)/4 = 45.75 → 46 */
    CHECK(scaled->pixels[0] == 30);
    CHECK(scaled->pixels[1] == 38);
    CHECK(scaled->pixels[2] == 46);
    CHECK(scaled->pixels[3] == 255);

    Image_Destroy(scaled);
    Image_Destroy(image);
    return 0;
}

static int TestComposite(void)
{
    uint8_t src[4] = {255, 0, 0, 128}; /* 50% red over black */
    Image *image = NULL;
    termage_status status;

    status = Image_CreateRgba(&image, src, 1, 1, 4);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(image->isOpaque == false);

    Composite_OverBg(image, 0xFF000000u); /* opaque black */
    CHECK(image->isOpaque == true);
    CHECK(image->pixels[3] == 255);
    /* (255*128 + 0*127 + 127)/255 = (32640 + 127)/255 = 32767/255 = 128 */
    CHECK(image->pixels[0] == 128);
    CHECK(image->pixels[1] == 0);
    CHECK(image->pixels[2] == 0);

    /* Opaque no-op */
    image->pixels[0] = 10;
    Composite_OverBg(image, 0xFFFFFFFFU);
    CHECK(image->pixels[0] == 10);

    Image_Destroy(image);
    return 0;
}

/* 7x5 → 3x2 with varied pixels. Box rects (hand-derived):
 *   x: [0,2), [2,4), [4,7)   y: [0,2), [2,5)
 * Pattern: R=10+x+y*7, G=20+x*2+y, B=30+x+y*3, A=255.
 * Expected via (sum + count/2) / count per channel. */
static int TestDownscale7x5To3x2(void)
{
    uint8_t src[7 * 5 * 4];
    Image *image = NULL;
    Image *scaled = NULL;
    uint32_t y;
    uint32_t x;
    termage_status status;
    const uint8_t *p;

    for (y = 0U; y < 5U; ++y)
    {
        for (x = 0U; x < 7U; ++x)
        {
            uint8_t *px = src + (y * 7U + x) * 4U;

            px[0] = (uint8_t)(10U + x + y * 7U);
            px[1] = (uint8_t)(20U + x * 2U + y);
            px[2] = (uint8_t)(30U + x + y * 3U);
            px[3] = 255;
        }
    }

    status = Image_CreateRgba(&image, src, 7, 5, 28);
    CHECK(status == TERMAGE_STATUS_OK);

    status = Scale_BoxTo(image, 3, 2, &scaled);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(scaled->width == 3);
    CHECK(scaled->height == 2);
    CHECK(scaled->stride == 12);

    p = scaled->pixels;
    /* (0,0) count=4: R14 G22 B32 A255 */
    CHECK(p[0] == 14 && p[1] == 22 && p[2] == 32 && p[3] == 255);
    /* (1,0) count=4: R16 G26 B34 A255 */
    CHECK(p[4] == 16 && p[5] == 26 && p[6] == 34 && p[7] == 255);
    /* (2,0) count=6: R19 G31 B37 A255 */
    CHECK(p[8] == 19 && p[9] == 31 && p[10] == 37 && p[11] == 255);
    /* (0,1) count=6: R32 G24 B40 A255 */
    CHECK(p[12] == 32 && p[13] == 24 && p[14] == 40 && p[15] == 255);
    /* (1,1) count=6: R34 G28 B42 A255 */
    CHECK(p[16] == 34 && p[17] == 28 && p[18] == 42 && p[19] == 255);
    /* (2,1) count=9: R36 G33 B44 A255 */
    CHECK(p[20] == 36 && p[21] == 33 && p[22] == 44 && p[23] == 255);

    Image_Destroy(scaled);
    Image_Destroy(image);
    return 0;
}

/* 9x7 → 4x3: source rect widths 2 or 3 (not multiples of 4 or 8) exercise
 * SIMD tail handling. Box rects:
 *   x: [0,2), [2,4), [4,6), [6,9)   y: [0,2), [2,4), [4,7)
 * Pattern: R=10+x+y*9, G=50+x*3+y*2, B=100+x+y, A=255. */
static int TestDownscale9x7To4x3(void)
{
    uint8_t src[9 * 7 * 4];
    Image *image = NULL;
    Image *scaled = NULL;
    uint32_t y;
    uint32_t x;
    termage_status status;
    const uint8_t *p;

    for (y = 0U; y < 7U; ++y)
    {
        for (x = 0U; x < 9U; ++x)
        {
            uint8_t *px = src + (y * 9U + x) * 4U;

            px[0] = (uint8_t)(10U + x + y * 9U);
            px[1] = (uint8_t)(50U + x * 3U + y * 2U);
            px[2] = (uint8_t)(100U + x + y);
            px[3] = 255;
        }
    }

    status = Image_CreateRgba(&image, src, 9, 7, 36);
    CHECK(status == TERMAGE_STATUS_OK);

    status = Scale_BoxTo(image, 4, 3, &scaled);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(scaled->width == 4);
    CHECK(scaled->height == 3);
    CHECK(scaled->stride == 16);

    p = scaled->pixels;
    /* row 0 */
    CHECK(p[0] == 15 && p[1] == 53 && p[2] == 101 && p[3] == 255);
    CHECK(p[4] == 17 && p[5] == 59 && p[6] == 103 && p[7] == 255);
    CHECK(p[8] == 19 && p[9] == 65 && p[10] == 105 && p[11] == 255);
    CHECK(p[12] == 22 && p[13] == 72 && p[14] == 108 && p[15] == 255);
    /* row 1 */
    CHECK(p[16] == 33 && p[17] == 57 && p[18] == 103 && p[19] == 255);
    CHECK(p[20] == 35 && p[21] == 63 && p[22] == 105 && p[23] == 255);
    CHECK(p[24] == 37 && p[25] == 69 && p[26] == 107 && p[27] == 255);
    CHECK(p[28] == 40 && p[29] == 76 && p[30] == 110 && p[31] == 255);
    /* row 2 */
    CHECK(p[32] == 56 && p[33] == 62 && p[34] == 106 && p[35] == 255);
    CHECK(p[36] == 58 && p[37] == 68 && p[38] == 108 && p[39] == 255);
    CHECK(p[40] == 60 && p[41] == 74 && p[42] == 110 && p[43] == 255);
    CHECK(p[44] == 62 && p[45] == 81 && p[46] == 112 && p[47] == 255);

    Image_Destroy(scaled);
    Image_Destroy(image);
    return 0;
}

/* 16x16 → 1x1: the single box rect is 16x16, so the horizontal accumulation
 * runs the full SIMD vector loops (AVX2: 2×8 pixels, NEON: 4×4 pixels) with
 * no tail. Pattern: R=x, G=y, B=0, A=255.
 *   sumR = 16 * (0+..+15) = 1920 → (1920+128)/256 = 8
 *   sumG = 1920 → 8
 *   sumB = 0 → 0
 *   sumA = 255*256 = 65280 → (65280+128)/256 = 255 */
static int TestDownscale16x16To1x1(void)
{
    uint8_t src[16 * 16 * 4];
    Image *image = NULL;
    Image *scaled = NULL;
    uint32_t y;
    uint32_t x;
    termage_status status;

    for (y = 0U; y < 16U; ++y)
    {
        for (x = 0U; x < 16U; ++x)
        {
            uint8_t *px = src + (y * 16U + x) * 4U;

            px[0] = (uint8_t)x;
            px[1] = (uint8_t)y;
            px[2] = 0;
            px[3] = 255;
        }
    }

    status = Image_CreateRgba(&image, src, 16, 16, 64);
    CHECK(status == TERMAGE_STATUS_OK);

    status = Scale_BoxTo(image, 1, 1, &scaled);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(scaled->width == 1);
    CHECK(scaled->height == 1);
    CHECK(scaled->stride == 4);

    CHECK(scaled->pixels[0] == 8);
    CHECK(scaled->pixels[1] == 8);
    CHECK(scaled->pixels[2] == 0);
    CHECK(scaled->pixels[3] == 255);

    Image_Destroy(scaled);
    Image_Destroy(image);
    return 0;
}

int main(void)
{
    if (TestDownscale4x4To2x2() != 0)
    {
        return 1;
    }

    if (TestUpscaleNearest() != 0)
    {
        return 1;
    }

    if (TestStride() != 0)
    {
        return 1;
    }

    if (TestComposite() != 0)
    {
        return 1;
    }

    if (TestDownscale7x5To3x2() != 0)
    {
        return 1;
    }

    if (TestDownscale9x7To4x3() != 0)
    {
        return 1;
    }

    if (TestDownscale16x16To1x1() != 0)
    {
        return 1;
    }

    return 0;
}
