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

    return 0;
}
