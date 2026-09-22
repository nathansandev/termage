#include "geometry.h"

#include <stdlib.h>

#if defined(__GNUC__) || defined(__clang__)
#    if defined(__x86_64__) || defined(__i386__)
#        include <immintrin.h>
#    endif
#    if defined(__aarch64__) || defined(__ARM_NEON)
#        include <arm_neon.h>
#    endif
#endif

static void Scale_SampleNearest(const Image *src, uint32_t dstW, uint32_t dstH,
                                uint8_t *dst)
{
    uint32_t y;
    uint32_t dstStride = dstW * 4U;

    for (y = 0U; y < dstH; ++y)
    {
        uint32_t srcY = (uint32_t)(((uint64_t)y * (uint64_t)src->height) /
                                   (uint64_t)dstH);
        const uint8_t *srcRow = src->pixels + (size_t)srcY * (size_t)src->stride;
        uint8_t *dstRow = dst + (size_t)y * (size_t)dstStride;
        uint32_t x;

        if (srcY >= src->height)
        {
            srcY = src->height - 1U;
            srcRow = src->pixels + (size_t)srcY * (size_t)src->stride;
        }

        for (x = 0U; x < dstW; ++x)
        {
            uint32_t srcX = (uint32_t)(((uint64_t)x * (uint64_t)src->width) /
                                       (uint64_t)dstW);
            const uint8_t *sp;
            uint8_t *dp = dstRow + (size_t)x * 4U;

            if (srcX >= src->width)
            {
                srcX = src->width - 1U;
            }

            sp = srcRow + (size_t)srcX * 4U;
            dp[0] = sp[0];
            dp[1] = sp[1];
            dp[2] = sp[2];
            dp[3] = sp[3];
        }
    }
}

static void Scale_SampleBox(const Image *src, uint32_t dstW, uint32_t dstH,
                            uint8_t *dst)
{
    uint32_t y;
    uint32_t dstStride = dstW * 4U;

    for (y = 0U; y < dstH; ++y)
    {
        uint32_t y0 =
            (uint32_t)(((uint64_t)y * (uint64_t)src->height) / (uint64_t)dstH);
        uint32_t y1 = (uint32_t)(((uint64_t)(y + 1U) * (uint64_t)src->height) /
                                 (uint64_t)dstH);
        uint8_t *dstRow = dst + (size_t)y * (size_t)dstStride;
        uint32_t x;

        if (y1 <= y0)
        {
            y1 = y0 + 1U;
        }

        if (y1 > src->height)
        {
            y1 = src->height;
        }

        for (x = 0U; x < dstW; ++x)
        {
            uint32_t x0 =
                (uint32_t)(((uint64_t)x * (uint64_t)src->width) / (uint64_t)dstW);
            uint32_t x1 =
                (uint32_t)(((uint64_t)(x + 1U) * (uint64_t)src->width) /
                           (uint64_t)dstW);
            uint64_t sumR = 0;
            uint64_t sumG = 0;
            uint64_t sumB = 0;
            uint64_t sumA = 0;
            uint64_t count = 0;
            uint32_t sy;
            uint8_t *dp = dstRow + (size_t)x * 4U;

            if (x1 <= x0)
            {
                x1 = x0 + 1U;
            }

            if (x1 > src->width)
            {
                x1 = src->width;
            }

            for (sy = y0; sy < y1; ++sy)
            {
                const uint8_t *srcRow =
                    src->pixels + (size_t)sy * (size_t)src->stride;
                uint32_t sx;

                for (sx = x0; sx < x1; ++sx)
                {
                    const uint8_t *sp = srcRow + (size_t)sx * 4U;

                    sumR += sp[0];
                    sumG += sp[1];
                    sumB += sp[2];
                    sumA += sp[3];
                    count += 1ULL;
                }
            }

            if (count == 0ULL)
            {
                dp[0] = 0;
                dp[1] = 0;
                dp[2] = 0;
                dp[3] = 0;
            }
            else
            {
                /* Round-nearest integer average per channel. */
                dp[0] = (uint8_t)((sumR + count / 2ULL) / count);
                dp[1] = (uint8_t)((sumG + count / 2ULL) / count);
                dp[2] = (uint8_t)((sumB + count / 2ULL) / count);
                dp[3] = (uint8_t)((sumA + count / 2ULL) / count);
            }
        }
    }
}

#if defined(__GNUC__) || defined(__clang__)

#    if defined(__x86_64__) || defined(__i386__)

/* Horizontal box sum over [x0, x1) on one row. Accumulates into 8x u32 lanes
 * holding two interleaved RGBA pixels (R G B A R G B A), then reduces. Per-row
 * u32 is safe: width <= TERMAGE_MAX_IMAGE_DIMENSION keeps channel sums in range.
 * Tail (width not a multiple of 8) is scalar. */
__attribute__((target("avx2"))) static void
Scale_AccRowAvx2(const uint8_t *row, uint32_t x0, uint32_t x1, uint64_t *sumR,
                 uint64_t *sumG, uint64_t *sumB, uint64_t *sumA)
{
    uint32_t sx = x0;
    uint32_t x1v = x0 + ((x1 - x0) & ~7U);
    __m256i vacc = _mm256_setzero_si256();

    for (; sx < x1v; sx += 8U)
    {
        const uint8_t *p = row + (size_t)sx * 4U;
        __m256i pix = _mm256_loadu_si256((const __m256i *)(const void *)p);
        __m128i lo8 = _mm256_castsi256_si128(pix);
        __m128i hi8 = _mm256_extracti128_si256(pix, 1);
        __m256i lo16 = _mm256_cvtepu8_epi16(lo8);
        __m256i hi16 = _mm256_cvtepu8_epi16(hi8);
        __m256i p01 = _mm256_cvtepu16_epi32(_mm256_castsi256_si128(lo16));
        __m256i p23 =
            _mm256_cvtepu16_epi32(_mm256_extracti128_si256(lo16, 1));
        __m256i p45 = _mm256_cvtepu16_epi32(_mm256_castsi256_si128(hi16));
        __m256i p67 =
            _mm256_cvtepu16_epi32(_mm256_extracti128_si256(hi16, 1));

        vacc = _mm256_add_epi32(vacc, p01);
        vacc = _mm256_add_epi32(vacc, p23);
        vacc = _mm256_add_epi32(vacc, p45);
        vacc = _mm256_add_epi32(vacc, p67);
    }

    {
        /* Lanes: R0 G0 B0 A0 R1 G1 B1 A1 → reduce pairs to RGBA. */
        __m128i low = _mm256_castsi256_si128(vacc);
        __m128i high = _mm256_extracti128_si256(vacc, 1);
        __m128i rgba = _mm_add_epi32(low, high);
        uint32_t tmp[4];

        _mm_storeu_si128((__m128i *)(void *)tmp, rgba);
        *sumR += tmp[0];
        *sumG += tmp[1];
        *sumB += tmp[2];
        *sumA += tmp[3];
    }

    for (; sx < x1; ++sx)
    {
        const uint8_t *sp = row + (size_t)sx * 4U;

        *sumR += sp[0];
        *sumG += sp[1];
        *sumB += sp[2];
        *sumA += sp[3];
    }
}

__attribute__((target("avx2"))) static void
Scale_SampleBoxAvx2(const Image *src, uint32_t dstW, uint32_t dstH, uint8_t *dst)
{
    uint32_t y;
    uint32_t dstStride = dstW * 4U;

    for (y = 0U; y < dstH; ++y)
    {
        uint32_t y0 =
            (uint32_t)(((uint64_t)y * (uint64_t)src->height) / (uint64_t)dstH);
        uint32_t y1 = (uint32_t)(((uint64_t)(y + 1U) * (uint64_t)src->height) /
                                 (uint64_t)dstH);
        uint8_t *dstRow = dst + (size_t)y * (size_t)dstStride;
        uint32_t x;

        if (y1 <= y0)
        {
            y1 = y0 + 1U;
        }

        if (y1 > src->height)
        {
            y1 = src->height;
        }

        for (x = 0U; x < dstW; ++x)
        {
            uint32_t x0 =
                (uint32_t)(((uint64_t)x * (uint64_t)src->width) / (uint64_t)dstW);
            uint32_t x1 =
                (uint32_t)(((uint64_t)(x + 1U) * (uint64_t)src->width) /
                           (uint64_t)dstW);
            uint64_t sumR = 0;
            uint64_t sumG = 0;
            uint64_t sumB = 0;
            uint64_t sumA = 0;
            uint64_t count;
            uint32_t sy;
            uint8_t *dp = dstRow + (size_t)x * 4U;

            if (x1 <= x0)
            {
                x1 = x0 + 1U;
            }

            if (x1 > src->width)
            {
                x1 = src->width;
            }

            count = (uint64_t)(x1 - x0) * (uint64_t)(y1 - y0);

            for (sy = y0; sy < y1; ++sy)
            {
                const uint8_t *srcRow =
                    src->pixels + (size_t)sy * (size_t)src->stride;

                Scale_AccRowAvx2(srcRow, x0, x1, &sumR, &sumG, &sumB, &sumA);
            }

            if (count == 0ULL)
            {
                dp[0] = 0;
                dp[1] = 0;
                dp[2] = 0;
                dp[3] = 0;
            }
            else
            {
                dp[0] = (uint8_t)((sumR + count / 2ULL) / count);
                dp[1] = (uint8_t)((sumG + count / 2ULL) / count);
                dp[2] = (uint8_t)((sumB + count / 2ULL) / count);
                dp[3] = (uint8_t)((sumA + count / 2ULL) / count);
            }
        }
    }
}

#    endif /* x86 */

#    if defined(__aarch64__) || defined(__ARM_NEON)

/* Horizontal box sum over [x0, x1): 4 pixels/iter via u8→u16→u32 widen into
 * RGBA uint32x4_t lanes. Tail is scalar. */
static void Scale_AccRowNeon(const uint8_t *row, uint32_t x0, uint32_t x1,
                             uint64_t *sumR, uint64_t *sumG, uint64_t *sumB,
                             uint64_t *sumA)
{
    uint32_t sx = x0;
    uint32_t x1v = x0 + ((x1 - x0) & ~3U);
    uint32x4_t vacc = vdupq_n_u32(0);

    for (; sx < x1v; sx += 4U)
    {
        const uint8_t *p = row + (size_t)sx * 4U;
        uint8x16_t v8 = vld1q_u8(p);
        uint16x8_t v16l = vmovl_u8(vget_low_u8(v8));
        uint16x8_t v16h = vmovl_u8(vget_high_u8(v8));
        uint32x4_t p0 = vmovl_u16(vget_low_u16(v16l));
        uint32x4_t p1 = vmovl_u16(vget_high_u16(v16l));
        uint32x4_t p2 = vmovl_u16(vget_low_u16(v16h));
        uint32x4_t p3 = vmovl_u16(vget_high_u16(v16h));

        vacc = vaddq_u32(vacc, p0);
        vacc = vaddq_u32(vacc, p1);
        vacc = vaddq_u32(vacc, p2);
        vacc = vaddq_u32(vacc, p3);
    }

    *sumR += vgetq_lane_u32(vacc, 0);
    *sumG += vgetq_lane_u32(vacc, 1);
    *sumB += vgetq_lane_u32(vacc, 2);
    *sumA += vgetq_lane_u32(vacc, 3);

    for (; sx < x1; ++sx)
    {
        const uint8_t *sp = row + (size_t)sx * 4U;

        *sumR += sp[0];
        *sumG += sp[1];
        *sumB += sp[2];
        *sumA += sp[3];
    }
}

static void Scale_SampleBoxNeon(const Image *src, uint32_t dstW, uint32_t dstH,
                                uint8_t *dst)
{
    uint32_t y;
    uint32_t dstStride = dstW * 4U;

    for (y = 0U; y < dstH; ++y)
    {
        uint32_t y0 =
            (uint32_t)(((uint64_t)y * (uint64_t)src->height) / (uint64_t)dstH);
        uint32_t y1 = (uint32_t)(((uint64_t)(y + 1U) * (uint64_t)src->height) /
                                 (uint64_t)dstH);
        uint8_t *dstRow = dst + (size_t)y * (size_t)dstStride;
        uint32_t x;

        if (y1 <= y0)
        {
            y1 = y0 + 1U;
        }

        if (y1 > src->height)
        {
            y1 = src->height;
        }

        for (x = 0U; x < dstW; ++x)
        {
            uint32_t x0 =
                (uint32_t)(((uint64_t)x * (uint64_t)src->width) / (uint64_t)dstW);
            uint32_t x1 =
                (uint32_t)(((uint64_t)(x + 1U) * (uint64_t)src->width) /
                           (uint64_t)dstW);
            uint64_t sumR = 0;
            uint64_t sumG = 0;
            uint64_t sumB = 0;
            uint64_t sumA = 0;
            uint64_t count;
            uint32_t sy;
            uint8_t *dp = dstRow + (size_t)x * 4U;

            if (x1 <= x0)
            {
                x1 = x0 + 1U;
            }

            if (x1 > src->width)
            {
                x1 = src->width;
            }

            count = (uint64_t)(x1 - x0) * (uint64_t)(y1 - y0);

            for (sy = y0; sy < y1; ++sy)
            {
                const uint8_t *srcRow =
                    src->pixels + (size_t)sy * (size_t)src->stride;

                Scale_AccRowNeon(srcRow, x0, x1, &sumR, &sumG, &sumB, &sumA);
            }

            if (count == 0ULL)
            {
                dp[0] = 0;
                dp[1] = 0;
                dp[2] = 0;
                dp[3] = 0;
            }
            else
            {
                dp[0] = (uint8_t)((sumR + count / 2ULL) / count);
                dp[1] = (uint8_t)((sumG + count / 2ULL) / count);
                dp[2] = (uint8_t)((sumB + count / 2ULL) / count);
                dp[3] = (uint8_t)((sumA + count / 2ULL) / count);
            }
        }
    }
}

#    endif /* ARM NEON */

#endif /* GNUC || clang */

termage_status Scale_BoxToBuffer(const Image *src, uint32_t width,
                                 uint32_t height, uint8_t *outPixels,
                                 size_t outCapacity)
{
    termage_status status;
    uint32_t stride;
    size_t bytes;
    bool upscale;

    if (src == NULL || src->pixels == NULL || outPixels == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (width == 0U || height == 0U)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (width > TERMAGE_MAX_IMAGE_DIMENSION ||
        height > TERMAGE_MAX_IMAGE_DIMENSION)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (width > UINT32_MAX / 4U)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    status = Image_CheckLimits(width, height, width * 4U);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    stride = width * 4U;

    if (!Termage_SizeMul((size_t)stride, (size_t)height, &bytes))
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    if (bytes > outCapacity)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    upscale = (width >= src->width && height >= src->height);

    if (upscale)
    {
        Scale_SampleNearest(src, width, height, outPixels);
    }
    else
    {
#if defined(__GNUC__) || defined(__clang__)
#    if defined(__x86_64__) || defined(__i386__)
        if (__builtin_cpu_supports("avx2"))
        {
            Scale_SampleBoxAvx2(src, width, height, outPixels);
        }
        else
        {
            Scale_SampleBox(src, width, height, outPixels);
        }
#    elif defined(__aarch64__) || defined(__ARM_NEON)
        Scale_SampleBoxNeon(src, width, height, outPixels);
#    else
        Scale_SampleBox(src, width, height, outPixels);
#    endif
#else
        Scale_SampleBox(src, width, height, outPixels);
#endif
    }

    return TERMAGE_STATUS_OK;
}

termage_status Scale_BoxTo(const Image *src, uint32_t width, uint32_t height,
                           Image **out)
{
    termage_status status;
    uint8_t *pixels;
    uint32_t stride;
    size_t bytes;
    Image *image;

    if (out == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (src == NULL || src->pixels == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (width == 0U || height == 0U)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (width > TERMAGE_MAX_IMAGE_DIMENSION ||
        height > TERMAGE_MAX_IMAGE_DIMENSION)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (width > UINT32_MAX / 4U)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    stride = width * 4U;

    status = Image_CheckLimits(width, height, stride);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    if (!Termage_SizeMul((size_t)stride, (size_t)height, &bytes))
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }
    pixels = malloc(bytes);

    if (pixels == NULL)
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    status = Scale_BoxToBuffer(src, width, height, pixels, bytes);

    if (status != TERMAGE_STATUS_OK)
    {
        free(pixels);
        return status;
    }

    image = NULL;
    status = Image_CreateOwned(&image, pixels, width, height, stride, false);

    if (status != TERMAGE_STATUS_OK)
    {
        free(pixels);
        return status;
    }

    *out = image;

    return TERMAGE_STATUS_OK;
}

void Composite_OverBg(Image *image, uint32_t bgRgba)
{
    uint8_t bgR;
    uint8_t bgG;
    uint8_t bgB;
    uint32_t y;

    if (image == NULL || image->pixels == NULL)
    {
        return;
    }

    if (image->isOpaque)
    {
        return;
    }

    /* Background is treated as opaque; channel layout is 0xAARRGGBB. */
    bgR = (uint8_t)((bgRgba >> 16) & 0xFFu);
    bgG = (uint8_t)((bgRgba >> 8) & 0xFFu);
    bgB = (uint8_t)(bgRgba & 0xFFu);

    for (y = 0U; y < image->height; ++y)
    {
        uint8_t *row = image->pixels + (size_t)y * (size_t)image->stride;
        uint32_t x;

        for (x = 0U; x < image->width; ++x)
        {
            uint8_t *px = row + (size_t)x * 4U;
            uint32_t a = px[3];
            uint32_t inv = 255U - a;

            if (a == 255U)
            {
                continue;
            }

            if (a == 0U)
            {
                px[0] = bgR;
                px[1] = bgG;
                px[2] = bgB;
                px[3] = 255;
                continue;
            }

            /* out = (src * a + bg * (255 - a) + 127) / 255 */
            px[0] = (uint8_t)(((uint32_t)px[0] * a + (uint32_t)bgR * inv + 127U) /
                              255U);
            px[1] = (uint8_t)(((uint32_t)px[1] * a + (uint32_t)bgG * inv + 127U) /
                              255U);
            px[2] = (uint8_t)(((uint32_t)px[2] * a + (uint32_t)bgB * inv + 127U) /
                              255U);
            px[3] = 255;
        }
    }

    image->isOpaque = true;
}
