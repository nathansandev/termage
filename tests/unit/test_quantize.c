#include "core.h"
#include "quantize.h"

#include <stdio.h>
#include <stdlib.h>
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

static void FillSolid(uint8_t *pixels, uint32_t width, uint32_t height,
                      uint32_t stride, uint8_t r, uint8_t g, uint8_t b)
{
    uint32_t y;

    for (y = 0U; y < height; ++y)
    {
        uint32_t x;
        uint8_t *row = pixels + (size_t)y * (size_t)stride;

        for (x = 0U; x < width; ++x)
        {
            row[x * 4U + 0U] = r;
            row[x * 4U + 1U] = g;
            row[x * 4U + 2U] = b;
            row[x * 4U + 3U] = 255;
        }
    }
}

static int TestThreeColorLossless(void)
{
    /* 3x1 image: red, green, blue. */
    uint8_t pixels[3 * 4] = {
        255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255,
    };
    uint8_t indices[3];
    uint8_t indices2[3];
    QuantizeResult q;
    int i;

    memset(&q, 0, sizeof q);
    q.indices = indices;

    CHECK(Quantize_Rgba(pixels, 3, 1, 12, false, &q) == TERMAGE_STATUS_OK);
    CHECK(q.paletteCount == 3);

    for (i = 0; i < 3; ++i)
    {
        uint8_t idx = indices[i];
        CHECK(idx < 3);
        CHECK(q.palette[idx][0] == pixels[i * 4 + 0]);
        CHECK(q.palette[idx][1] == pixels[i * 4 + 1]);
        CHECK(q.palette[idx][2] == pixels[i * 4 + 2]);
    }

    /* Determinism: second run byte-identical. */
    memset(&q, 0, sizeof q);
    q.indices = indices2;
    CHECK(Quantize_Rgba(pixels, 3, 1, 12, false, &q) == TERMAGE_STATUS_OK);
    CHECK(memcmp(indices, indices2, sizeof indices) == 0);

    return 0;
}

static int TestManyColorsBounded(void)
{
    /* 300 distinct colors in a 300x1 strip. */
    uint8_t *pixels = NULL;
    uint8_t *indices = NULL;
    QuantizeResult q;
    uint32_t i;

    pixels = malloc(300U * 4U);
    indices = malloc(300U);
    CHECK(pixels != NULL && indices != NULL);

    for (i = 0U; i < 300U; ++i)
    {
        pixels[i * 4U + 0U] = (uint8_t)(i % 256U);
        pixels[i * 4U + 1U] = (uint8_t)((i * 3U) % 256U);
        pixels[i * 4U + 2U] = (uint8_t)((i * 7U) % 256U);
        pixels[i * 4U + 3U] = 255;
    }

    memset(&q, 0, sizeof q);
    q.indices = indices;
    CHECK(Quantize_Rgba(pixels, 300, 1, 1200, false, &q) == TERMAGE_STATUS_OK);
    CHECK(q.paletteCount >= 1);
    CHECK(q.paletteCount <= 256);

    free(pixels);
    free(indices);
    return 0;
}

static int TestDeterminism(void)
{
    uint8_t pixels[16 * 16 * 4];
    uint8_t indicesA[16 * 16];
    uint8_t indicesB[16 * 16];
    QuantizeResult qA;
    QuantizeResult qB;
    uint32_t y;
    uint32_t x;

    for (y = 0U; y < 16U; ++y)
    {
        for (x = 0U; x < 16U; ++x)
        {
            size_t o = ((size_t)y * 16U + (size_t)x) * 4U;

            pixels[o + 0U] = (uint8_t)(x * 16U);
            pixels[o + 1U] = (uint8_t)(y * 16U);
            pixels[o + 2U] = (uint8_t)((x + y) * 8U);
            pixels[o + 3U] = 255;
        }
    }

    memset(&qA, 0, sizeof qA);
    qA.indices = indicesA;
    memset(&qB, 0, sizeof qB);
    qB.indices = indicesB;

    CHECK(Quantize_Rgba(pixels, 16, 16, 64, false, &qA) == TERMAGE_STATUS_OK);
    CHECK(Quantize_Rgba(pixels, 16, 16, 64, false, &qB) == TERMAGE_STATUS_OK);
    CHECK(qA.paletteCount == qB.paletteCount);
    CHECK(memcmp(qA.palette, qB.palette, sizeof qA.palette) == 0);
    CHECK(memcmp(indicesA, indicesB, sizeof indicesA) == 0);

    return 0;
}

static int TestDitherDiffers(void)
{
    /* >256 unique colors forces median-cut (lossy palette). Quantization
     * error then makes Floyd–Steinberg change some indices vs plain remap. */
    uint8_t *big = NULL;
    uint8_t *idxPlain = NULL;
    uint8_t *idxDith = NULL;
    QuantizeResult q;
    uint32_t yy;
    uint32_t xx;
    uint32_t i;
    int differ = 0;
    const uint32_t w = 64U;
    const uint32_t h = 64U;
    const size_t n = (size_t)w * (size_t)h;

    big = malloc(n * 4U);
    idxPlain = malloc(n);
    idxDith = malloc(n);
    CHECK(big != NULL && idxPlain != NULL && idxDith != NULL);

    for (yy = 0U; yy < h; ++yy)
    {
        for (xx = 0U; xx < w; ++xx)
        {
            size_t o = ((size_t)yy * (size_t)w + (size_t)xx) * 4U;

            /* Smooth RGB field with many distinct 8-bit triples. */
            big[o + 0U] = (uint8_t)((xx * 4U + yy) & 0xFFU);
            big[o + 1U] = (uint8_t)((yy * 4U + xx) & 0xFFU);
            big[o + 2U] = (uint8_t)((xx * 3U + yy * 5U) & 0xFFU);
            big[o + 3U] = 255;
        }
    }

    memset(&q, 0, sizeof q);
    q.indices = idxPlain;
    CHECK(Quantize_Rgba(big, w, h, w * 4U, false, &q) == TERMAGE_STATUS_OK);
    CHECK(q.paletteCount <= 256);

    memset(&q, 0, sizeof q);
    q.indices = idxDith;
    CHECK(Quantize_Rgba(big, w, h, w * 4U, true, &q) == TERMAGE_STATUS_OK);

    for (i = 0U; i < n; ++i)
    {
        if (idxPlain[i] != idxDith[i])
        {
            differ = 1;
            break;
        }
    }

    CHECK(differ == 1);

    free(big);
    free(idxPlain);
    free(idxDith);
    return 0;
}

static int TestTinyShapes(void)
{
    uint8_t px1[4] = {10, 20, 30, 255};
    uint8_t idx1[1];
    uint8_t pxRow[5 * 4];
    uint8_t idxRow[5];
    uint8_t pxCol[5 * 4];
    uint8_t idxCol[5];
    QuantizeResult q;
    uint32_t i;

    memset(&q, 0, sizeof q);
    q.indices = idx1;
    CHECK(Quantize_Rgba(px1, 1, 1, 4, false, &q) == TERMAGE_STATUS_OK);
    CHECK(q.paletteCount == 1);
    CHECK(q.palette[0][0] == 10 && q.palette[0][1] == 20 &&
          q.palette[0][2] == 30);
    CHECK(idx1[0] == 0);

    FillSolid(pxRow, 5, 1, 20, 1, 2, 3);
    memset(&q, 0, sizeof q);
    q.indices = idxRow;
    CHECK(Quantize_Rgba(pxRow, 5, 1, 20, false, &q) == TERMAGE_STATUS_OK);
    CHECK(q.paletteCount == 1);

    for (i = 0U; i < 5U; ++i)
    {
        pxCol[i * 4U + 0U] = 4;
        pxCol[i * 4U + 1U] = 5;
        pxCol[i * 4U + 2U] = 6;
        pxCol[i * 4U + 3U] = 255;
    }

    memset(&q, 0, sizeof q);
    q.indices = idxCol;
    CHECK(Quantize_Rgba(pxCol, 1, 5, 4, false, &q) == TERMAGE_STATUS_OK);
    CHECK(q.paletteCount == 1);

    return 0;
}

int main(void)
{
    if (TestThreeColorLossless() != 0)
    {
        return 1;
    }

    if (TestManyColorsBounded() != 0)
    {
        return 1;
    }

    if (TestDeterminism() != 0)
    {
        return 1;
    }

    if (TestDitherDiffers() != 0)
    {
        return 1;
    }

    if (TestTinyShapes() != 0)
    {
        return 1;
    }

    return 0;
}
