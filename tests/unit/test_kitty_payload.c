#define _POSIX_C_SOURCE 200809L

#include "core.h"

#include "miniz.h"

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

typedef struct Capture
{
    uint8_t *data;
    size_t capacity;
    size_t count;
    int calls;
} Capture;

static int CaptureWrite(void *userData, const void *data, size_t size)
{
    Capture *capture = userData;
    uint8_t *grown;

    if (size > 0 && data == NULL)
    {
        return 1;
    }

    if (capture->count + size > capture->capacity)
    {
        size_t need = capture->count + size;
        size_t cap = capture->capacity == 0 ? 256 : capture->capacity;

        while (cap < need)
        {
            cap *= 2;
        }

        grown = realloc(capture->data, cap);

        if (grown == NULL)
        {
            return 1;
        }

        capture->data = grown;
        capture->capacity = cap;
    }

    if (size > 0)
    {
        memcpy(capture->data + capture->count, data, size);
        capture->count += size;
    }

    capture->calls += 1;
    return 0;
}

static void CaptureClear(Capture *capture)
{
    capture->count = 0;
    capture->calls = 0;
}

static void CaptureFree(Capture *capture)
{
    free(capture->data);
    capture->data = NULL;
    capture->capacity = 0;
    capture->count = 0;
    capture->calls = 0;
}

static int CaptureContainsCString(const Capture *capture, const char *text)
{
    size_t needleSize;
    size_t i;

    if (capture == NULL || text == NULL)
    {
        return 0;
    }

    needleSize = strlen(text);

    if (needleSize == 0 || needleSize > capture->count)
    {
        return 0;
    }

    for (i = 0; i + needleSize <= capture->count; ++i)
    {
        if (memcmp(capture->data + i, text, needleSize) == 0)
        {
            return 1;
        }
    }

    return 0;
}

static int B64Decode(const uint8_t *in, size_t inSize, uint8_t **outData,
                     size_t *outSize)
{
    static const int8_t s_dec[256] = {
        -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
        -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
        -1, -1, -1, -1, -1, -1, -1, 62, -1, -1, -1, 63, 52, 53, 54, 55, 56, 57,
        58, 59, 60, 61, -1, -1, -1, -1, -1, -1, -1, 0,  1,  2,  3,  4,  5,  6,
        7,  8,  9,  10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24,
        25, -1, -1, -1, -1, -1, -1, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36,
        37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, -1, -1, -1,
        -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
        -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
        -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
        -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
        -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
        -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
        -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
        -1, -1, -1, -1};
    size_t i;
    size_t o = 0;
    uint8_t *buf;
    int pad = 0;

    *outData = NULL;
    *outSize = 0;

    if (inSize == 0)
    {
        *outData = malloc(1);
        *outSize = 0;
        return *outData == NULL ? -1 : 0;
    }

    if ((inSize % 4U) != 0U)
    {
        return -1;
    }

    buf = malloc((inSize / 4U) * 3U);

    if (buf == NULL)
    {
        return -1;
    }

    for (i = 0; i < inSize; i += 4U)
    {
        int a = s_dec[in[i]];
        int b = s_dec[in[i + 1U]];
        int c;
        int d;
        uint32_t triple;

        if (in[i + 2U] == (uint8_t)'=')
        {
            c = 0;
            pad = 2;
        }
        else
        {
            c = s_dec[in[i + 2U]];
        }

        if (in[i + 3U] == (uint8_t)'=')
        {
            d = 0;
            pad = (pad == 0) ? 1 : pad;
        }
        else
        {
            d = s_dec[in[i + 3U]];
        }

        if (a < 0 || b < 0 || c < 0 || d < 0)
        {
            free(buf);
            return -1;
        }

        triple = ((uint32_t)a << 18U) | ((uint32_t)b << 12U) |
                 ((uint32_t)c << 6U) | (uint32_t)d;
        buf[o++] = (uint8_t)((triple >> 16U) & 0xFFU);

        if (pad < 2)
        {
            buf[o++] = (uint8_t)((triple >> 8U) & 0xFFU);
        }

        if (pad < 1)
        {
            buf[o++] = (uint8_t)(triple & 0xFFU);
        }
    }

    *outData = buf;
    *outSize = o;
    return 0;
}

/* One logical Kitty transmit (first chunk + continuations). */
typedef struct TransmitGroup
{
    char control[256];
    uint8_t *b64;
    size_t b64Len;
    uint8_t *raw;
    size_t rawLen;
    uint32_t format;
    bool hasOz;
} TransmitGroup;

static void TransmitGroup_Free(TransmitGroup *group)
{
    if (group == NULL)
    {
        return;
    }

    free(group->b64);
    free(group->raw);
    group->b64 = NULL;
    group->raw = NULL;
    group->b64Len = 0;
    group->rawLen = 0;
}

static int CtrlHasKey(const char *ctrl, size_t ctrlLen, const char *key)
{
    size_t keyLen;
    size_t i;

    if (ctrl == NULL || key == NULL)
    {
        return 0;
    }

    keyLen = strlen(key);

    if (keyLen == 0 || keyLen > ctrlLen)
    {
        return 0;
    }

    for (i = 0; i + keyLen <= ctrlLen; ++i)
    {
        if (memcmp(ctrl + i, key, keyLen) == 0)
        {
            return 1;
        }
    }

    return 0;
}

static uint32_t CtrlFormat(const char *ctrl, size_t ctrlLen)
{
    size_t i;

    for (i = 0; i + 4U <= ctrlLen; ++i)
    {
        if (ctrl[i] == 'f' && ctrl[i + 1U] == '=' &&
            (i == 0U || ctrl[i - 1U] == ','))
        {
            if (i + 4U <= ctrlLen && ctrl[i + 2U] == '2' &&
                ctrl[i + 3U] == '4')
            {
                return 24U;
            }

            if (i + 4U <= ctrlLen && ctrl[i + 2U] == '3' &&
                ctrl[i + 3U] == '2')
            {
                return 32U;
            }
        }
    }

    return 0U;
}

static int CollectTransmitGroups(const Capture *capture, TransmitGroup **outGroups,
                                 size_t *outCount)
{
    size_t i = 0;
    TransmitGroup *groups = NULL;
    size_t groupCount = 0;
    size_t groupCap = 0;
    TransmitGroup *current = NULL;

    *outGroups = NULL;
    *outCount = 0;

    while (i + 3U < capture->count)
    {
        if (capture->data[i] == 0x1Bu && capture->data[i + 1U] == (uint8_t)'_' &&
            capture->data[i + 2U] == (uint8_t)'G')
        {
            size_t start = i + 3U;
            size_t end;
            size_t semi;
            size_t ctrlLen;
            size_t payLen = 0;
            const uint8_t *pay = NULL;
            uint32_t format;
            bool isFirst;
            bool more;

            for (end = start; end + 1U < capture->count; ++end)
            {
                if (capture->data[end] == 0x1Bu &&
                    capture->data[end + 1U] == (uint8_t)'\\')
                {
                    break;
                }
            }

            if (end + 1U >= capture->count)
            {
                free(groups);
                return -1;
            }

            semi = end;

            for (size_t s = start; s < end; ++s)
            {
                if (capture->data[s] == (uint8_t)';')
                {
                    semi = s;
                    pay = capture->data + s + 1U;
                    payLen = end - (s + 1U);
                    break;
                }
            }

            ctrlLen = semi - start;
            format = CtrlFormat((const char *)(capture->data + start), ctrlLen);
            isFirst = format == 24U || format == 32U;
            more = CtrlHasKey((const char *)(capture->data + start), ctrlLen,
                              "m=1") != 0;

            if (isFirst)
            {
                if (groupCount == groupCap)
                {
                    size_t cap = groupCap == 0U ? 4U : groupCap * 2U;
                    TransmitGroup *grown =
                        realloc(groups, cap * sizeof *grown);

                    if (grown == NULL)
                    {
                        free(groups);
                        return -1;
                    }

                    groups = grown;
                    groupCap = cap;
                }

                current = &groups[groupCount];
                memset(current, 0, sizeof *current);

                if (ctrlLen >= sizeof current->control)
                {
                    ctrlLen = sizeof current->control - 1U;
                }

                memcpy(current->control, capture->data + start, ctrlLen);
                current->control[ctrlLen] = '\0';
                current->format = format;
                current->hasOz =
                    CtrlHasKey(current->control, ctrlLen, "o=z") != 0;
                groupCount += 1U;
            }

            if (current != NULL && payLen > 0U && pay != NULL)
            {
                size_t need = current->b64Len + payLen;
                uint8_t *grown = realloc(current->b64, need);

                if (grown == NULL)
                {
                    size_t g;

                    for (g = 0; g < groupCount; ++g)
                    {
                        TransmitGroup_Free(&groups[g]);
                    }

                    free(groups);
                    return -1;
                }

                current->b64 = grown;
                memcpy(current->b64 + current->b64Len, pay, payLen);
                current->b64Len = need;
            }

            if (current != NULL && !more)
            {
                current = NULL;
            }

            i = end + 2U;
            continue;
        }

        i += 1U;
    }

    for (i = 0; i < groupCount; ++i)
    {
        if (B64Decode(groups[i].b64, groups[i].b64Len, &groups[i].raw,
                      &groups[i].rawLen) != 0)
        {
            size_t g;

            for (g = 0; g < groupCount; ++g)
            {
                TransmitGroup_Free(&groups[g]);
            }

            free(groups);
            return -1;
        }
    }

    *outGroups = groups;
    *outCount = groupCount;
    return 0;
}

static void FreeTransmitGroups(TransmitGroup *groups, size_t count)
{
    size_t i;

    if (groups == NULL)
    {
        return;
    }

    for (i = 0; i < count; ++i)
    {
        TransmitGroup_Free(&groups[i]);
    }

    free(groups);
}

static int SetupCtx(termage_context **context, Capture *capture)
{
    termage_config config;

    memset(capture, 0, sizeof *capture);
    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.write_fn = CaptureWrite;
    config.write_user_data = capture;
    config.protocol_override = (int)TERMAGE_PROTOCOL_KITTY_GRAPHICS;
    config.background_rgba = 0xFF000000u;

    if (termage_context_create(context, &config) != TERMAGE_STATUS_OK)
    {
        return -1;
    }

    {
        Context *ctx = (Context *)*context;
        ctx->protocolResolved = true;
        ctx->protocol = TERMAGE_PROTOCOL_KITTY_GRAPHICS;
        ctx->backend = KittyGraphics_GetVTable();
        ctx->capabilities = ctx->backend->capabilities;
        ctx->metrics.cell_width_px = 8U;
        ctx->metrics.cell_height_px = 16U;
        ctx->metrics.grid_cols = 80U;
        ctx->metrics.grid_rows = 24U;
        ctx->metricsExact = true;
    }

    unsetenv("TERMAGE_KITTY_GRAPHICS_VERBOSE");
    return 0;
}

static void FillOpaqueRgba(uint8_t *pixels, uint32_t width, uint32_t height,
                           uint8_t r, uint8_t g, uint8_t b)
{
    size_t count = (size_t)width * (size_t)height;
    size_t i;

    for (i = 0; i < count; ++i)
    {
        pixels[i * 4U] = r;
        pixels[i * 4U + 1U] = g;
        pixels[i * 4U + 2U] = b;
        pixels[i * 4U + 3U] = 255U;
    }
}

static void FillAlphaRgba(uint8_t *pixels, uint32_t width, uint32_t height,
                          uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
    size_t count = (size_t)width * (size_t)height;
    size_t i;

    for (i = 0; i < count; ++i)
    {
        pixels[i * 4U] = r;
        pixels[i * 4U + 1U] = g;
        pixels[i * 4U + 2U] = b;
        pixels[i * 4U + 3U] = a;
    }
}

/* High-entropy pattern that typically does not shrink under zlib. */
static void FillNoiseRgba(uint8_t *pixels, uint32_t width, uint32_t height)
{
    size_t count = (size_t)width * (size_t)height;
    size_t i;

    for (i = 0; i < count; ++i)
    {
        uint32_t x = (uint32_t)(i * 2654435761u + 0x9E3779B9u);
        pixels[i * 4U] = (uint8_t)(x & 0xFFu);
        pixels[i * 4U + 1U] = (uint8_t)((x >> 8) & 0xFFu);
        pixels[i * 4U + 2U] = (uint8_t)((x >> 16) & 0xFFu);
        pixels[i * 4U + 3U] = 255U;
    }
}

static int DecompressZlib(const uint8_t *src, size_t srcLen, size_t expected,
                          uint8_t **outData, size_t *outLen)
{
    uint8_t *dest;
    mz_ulong destLen;

    *outData = NULL;
    *outLen = 0;

    dest = malloc(expected == 0U ? 1U : expected);

    if (dest == NULL)
    {
        return -1;
    }

    destLen = (mz_ulong)expected;

    if (mz_uncompress(dest, &destLen, src, (mz_ulong)srcLen) != MZ_OK)
    {
        free(dest);
        return -1;
    }

    *outData = dest;
    *outLen = (size_t)destLen;
    return 0;
}

/* Resolve transport bytes to the packed RGB/RGBA payload (inflate if o=z). */
static int GroupLogicalPayload(const TransmitGroup *group, size_t expected,
                               uint8_t **outData, size_t *outLen,
                               bool *owned)
{
    *outData = NULL;
    *outLen = 0;
    *owned = false;

    if (group == NULL)
    {
        return -1;
    }

    if (group->hasOz)
    {
        if (DecompressZlib(group->raw, group->rawLen, expected, outData,
                           outLen) != 0)
        {
            return -1;
        }

        *owned = true;
        return 0;
    }

    *outData = group->raw;
    *outLen = group->rawLen;
    return 0;
}

static int ExpectRgbPayload(const TransmitGroup *group, const uint8_t *rgba,
                            uint32_t width, uint32_t height)
{
    size_t expected = (size_t)width * (size_t)height * 3U;
    uint8_t *payload = NULL;
    size_t payloadLen = 0;
    bool owned = false;
    size_t i;

    CHECK(group->format == 24U);
    CHECK(GroupLogicalPayload(group, expected, &payload, &payloadLen, &owned) ==
          0);
    CHECK(payloadLen == expected);

    for (i = 0; i < (size_t)width * (size_t)height; ++i)
    {
        CHECK(payload[i * 3U] == rgba[i * 4U]);
        CHECK(payload[i * 3U + 1U] == rgba[i * 4U + 1U]);
        CHECK(payload[i * 3U + 2U] == rgba[i * 4U + 2U]);
    }

    if (owned)
    {
        free(payload);
    }

    return 0;
}

static int ExpectRgbaPayload(const TransmitGroup *group, const uint8_t *rgba,
                             uint32_t width, uint32_t height)
{
    size_t expected = (size_t)width * (size_t)height * 4U;
    uint8_t *payload = NULL;
    size_t payloadLen = 0;
    bool owned = false;

    CHECK(group->format == 32U);
    CHECK(GroupLogicalPayload(group, expected, &payload, &payloadLen, &owned) ==
          0);
    CHECK(payloadLen == expected);
    CHECK(memcmp(payload, rgba, expected) == 0);

    if (owned)
    {
        free(payload);
    }

    return 0;
}

static termage_placement DefaultPlacement(void)
{
    termage_placement placement;

    memset(&placement, 0, sizeof placement);
    placement.cols = 1U;
    placement.rows = 1U;
    placement.preserve_aspect = 0;
    placement.halign = -1;
    placement.valign = -1;
    return placement;
}

static int TestOpaqueFrameRgb24(void)
{
    termage_context *context = NULL;
    termage_animation *animation = NULL;
    Capture capture;
    termage_placement placement = DefaultPlacement();
    uint64_t nextDue = 0U;
    uint8_t pixels[2U * 2U * 4U];
    TransmitGroup *groups = NULL;
    size_t groupCount = 0;

    FillOpaqueRgba(pixels, 2U, 2U, 255U, 0U, 0U);
    CHECK(SetupCtx(&context, &capture) == 0);
    CHECK(termage_animation_create(context, &animation) == TERMAGE_STATUS_OK);
    CHECK(termage_animation_feed_frame(animation, pixels, 2U, 2U, 8U, 40U) ==
          TERMAGE_STATUS_OK);
    CaptureClear(&capture);
    CHECK(termage_animation_play(animation, &placement, 0U, &nextDue) ==
          TERMAGE_STATUS_OK);
    CHECK(CollectTransmitGroups(&capture, &groups, &groupCount) == 0);
    CHECK(groupCount >= 1U);
    CHECK(groups[0].format == 24U);
    CHECK(ExpectRgbPayload(&groups[0], pixels, 2U, 2U) == 0);

    FreeTransmitGroups(groups, groupCount);
    termage_animation_destroy(animation);
    termage_context_destroy(context);
    CaptureFree(&capture);
    return 0;
}

static int TestAlphaFrameRgba32(void)
{
    termage_context *context = NULL;
    termage_animation *animation = NULL;
    Capture capture;
    termage_placement placement = DefaultPlacement();
    uint64_t nextDue = 0U;
    uint8_t pixels[2U * 2U * 4U];
    TransmitGroup *groups = NULL;
    size_t groupCount = 0;

    FillAlphaRgba(pixels, 2U, 2U, 0U, 255U, 0U, 128U);
    CHECK(SetupCtx(&context, &capture) == 0);
    CHECK(termage_animation_create(context, &animation) == TERMAGE_STATUS_OK);
    CHECK(termage_animation_feed_frame(animation, pixels, 2U, 2U, 8U, 40U) ==
          TERMAGE_STATUS_OK);
    CaptureClear(&capture);
    CHECK(termage_animation_play(animation, &placement, 0U, &nextDue) ==
          TERMAGE_STATUS_OK);
    CHECK(CollectTransmitGroups(&capture, &groups, &groupCount) == 0);
    CHECK(groupCount >= 1U);
    CHECK(groups[0].format == 32U);
    CHECK(ExpectRgbaPayload(&groups[0], pixels, 2U, 2U) == 0);

    FreeTransmitGroups(groups, groupCount);
    termage_animation_destroy(animation);
    termage_context_destroy(context);
    CaptureFree(&capture);
    return 0;
}

static int TestMixedRootOpaqueLaterAlpha(void)
{
    termage_context *context = NULL;
    termage_animation *animation = NULL;
    Capture capture;
    termage_placement placement = DefaultPlacement();
    uint64_t nextDue = 0U;
    uint8_t root[2U * 2U * 4U];
    uint8_t later[2U * 2U * 4U];
    TransmitGroup *groups = NULL;
    size_t groupCount = 0;

    FillOpaqueRgba(root, 2U, 2U, 10U, 20U, 30U);
    FillAlphaRgba(later, 2U, 2U, 40U, 50U, 60U, 200U);
    CHECK(SetupCtx(&context, &capture) == 0);
    CHECK(termage_animation_create(context, &animation) == TERMAGE_STATUS_OK);
    CHECK(termage_animation_feed_frame(animation, root, 2U, 2U, 8U, 40U) ==
          TERMAGE_STATUS_OK);
    CHECK(termage_animation_feed_frame(animation, later, 2U, 2U, 8U, 40U) ==
          TERMAGE_STATUS_OK);
    CaptureClear(&capture);
    CHECK(termage_animation_play(animation, &placement, 0U, &nextDue) ==
          TERMAGE_STATUS_OK);
    CHECK(CollectTransmitGroups(&capture, &groups, &groupCount) == 0);
    CHECK(groupCount >= 2U);
    CHECK(groups[0].format == 24U);
    CHECK(groups[1].format == 32U);
    CHECK(ExpectRgbPayload(&groups[0], root, 2U, 2U) == 0);
    CHECK(ExpectRgbaPayload(&groups[1], later, 2U, 2U) == 0);

    FreeTransmitGroups(groups, groupCount);
    termage_animation_destroy(animation);
    termage_context_destroy(context);
    CaptureFree(&capture);
    return 0;
}

static int TestZlibEnabledCompresses(void)
{
    termage_context *context = NULL;
    termage_animation *animation = NULL;
    Capture capture;
    termage_placement placement = DefaultPlacement();
    uint64_t nextDue = 0U;
    /* Larger solid frame so zlib is clearly smaller than raw RGB. */
    enum
    {
        W = 32,
        H = 32
    };
    uint8_t *pixels = NULL;
    TransmitGroup *groups = NULL;
    size_t groupCount = 0;
    uint8_t *inflated = NULL;
    size_t inflatedLen = 0;
    size_t expectedRgb;

    pixels = malloc((size_t)W * (size_t)H * 4U);
    CHECK(pixels != NULL);
    FillOpaqueRgba(pixels, (uint32_t)W, (uint32_t)H, 7U, 8U, 9U);
    expectedRgb = (size_t)W * (size_t)H * 3U;

    CHECK(SetupCtx(&context, &capture) == 0);
    CHECK(((Context *)context)->capabilities.kittyZlib);
    CHECK(termage_animation_create(context, &animation) == TERMAGE_STATUS_OK);
    CHECK(termage_animation_feed_frame(animation, pixels, (uint32_t)W,
                                       (uint32_t)H, (uint32_t)W * 4U, 40U) ==
          TERMAGE_STATUS_OK);
    CaptureClear(&capture);
    CHECK(termage_animation_play(animation, &placement, 0U, &nextDue) ==
          TERMAGE_STATUS_OK);
    CHECK(CaptureContainsCString(&capture, "o=z"));
    CHECK(CollectTransmitGroups(&capture, &groups, &groupCount) == 0);
    CHECK(groupCount >= 1U);
    CHECK(groups[0].hasOz);
    CHECK(groups[0].format == 24U);
    CHECK(groups[0].rawLen < expectedRgb);
    CHECK(DecompressZlib(groups[0].raw, groups[0].rawLen, expectedRgb,
                         &inflated, &inflatedLen) == 0);
    CHECK(inflatedLen == expectedRgb);
    {
        size_t i;

        for (i = 0; i < (size_t)W * (size_t)H; ++i)
        {
            CHECK(inflated[i * 3U] == 7U);
            CHECK(inflated[i * 3U + 1U] == 8U);
            CHECK(inflated[i * 3U + 2U] == 9U);
        }
    }

    free(inflated);
    FreeTransmitGroups(groups, groupCount);
    free(pixels);
    termage_animation_destroy(animation);
    termage_context_destroy(context);
    CaptureFree(&capture);
    return 0;
}

static int TestZlibDisabledNoOz(void)
{
    termage_context *context = NULL;
    termage_animation *animation = NULL;
    Capture capture;
    Animation *internal;
    Context *ctx;
    termage_placement placement = DefaultPlacement();
    uint8_t pixels[4U * 4U * 4U];
    TransmitGroup *groups = NULL;
    size_t groupCount = 0;

    FillOpaqueRgba(pixels, 4U, 4U, 1U, 2U, 3U);
    CHECK(SetupCtx(&context, &capture) == 0);
    ctx = (Context *)context;
    CHECK(termage_animation_create(context, &animation) == TERMAGE_STATUS_OK);
    CHECK(termage_animation_feed_frame(animation, pixels, 4U, 4U, 16U, 40U) ==
          TERMAGE_STATUS_OK);
    internal = (Animation *)animation;
    internal->placement = placement;
    internal->hasPlacement = true;

    CHECK(Context_ResolveBackend(ctx) == TERMAGE_STATUS_OK);
    ctx->capabilities.kittyZlib = false;
    CHECK(AnimationRenderer_Prepare(internal) == TERMAGE_STATUS_OK);
    CaptureClear(&capture);
    CHECK(KittyGraphicsAnim_Play(internal) == TERMAGE_STATUS_OK);
    CHECK(!CaptureContainsCString(&capture, "o=z"));
    CHECK(CollectTransmitGroups(&capture, &groups, &groupCount) == 0);
    CHECK(groupCount >= 1U);
    CHECK(!groups[0].hasOz);
    CHECK(ExpectRgbPayload(&groups[0], pixels, 4U, 4U) == 0);

    FreeTransmitGroups(groups, groupCount);
    termage_animation_destroy(animation);
    termage_context_destroy(context);
    CaptureFree(&capture);
    return 0;
}

static int TestCompressOnlyWhenSmaller(void)
{
    termage_context *context = NULL;
    termage_animation *animation = NULL;
    Capture capture;
    termage_placement placement = DefaultPlacement();
    uint64_t nextDue = 0U;
    enum
    {
        W = 16,
        H = 16
    };
    uint8_t *pixels = NULL;
    uint8_t *rgb = NULL;
    uint8_t *comp = NULL;
    TransmitGroup *groups = NULL;
    size_t groupCount = 0;
    size_t expectedRgb;
    size_t i;
    mz_ulong bound;
    mz_ulong destLen;
    bool expectOz = false;

    pixels = malloc((size_t)W * (size_t)H * 4U);
    CHECK(pixels != NULL);
    FillNoiseRgba(pixels, (uint32_t)W, (uint32_t)H);
    expectedRgb = (size_t)W * (size_t)H * 3U;
    rgb = malloc(expectedRgb);
    CHECK(rgb != NULL);

    for (i = 0; i < (size_t)W * (size_t)H; ++i)
    {
        rgb[i * 3U] = pixels[i * 4U];
        rgb[i * 3U + 1U] = pixels[i * 4U + 1U];
        rgb[i * 3U + 2U] = pixels[i * 4U + 2U];
    }

    bound = mz_compressBound((mz_ulong)expectedRgb);
    comp = malloc((size_t)bound);
    CHECK(comp != NULL);
    destLen = bound;

    if (mz_compress2(comp, &destLen, rgb, (mz_ulong)expectedRgb,
                     MZ_DEFAULT_COMPRESSION) == MZ_OK &&
        (size_t)destLen + 4U < expectedRgb)
    {
        expectOz = true;
    }

    /* This case must exercise the raw path: high-entropy RGB that does not
     * shrink under the same zlib policy the backend uses. */
    CHECK(!expectOz);

    CHECK(SetupCtx(&context, &capture) == 0);
    CHECK(((Context *)context)->capabilities.kittyZlib);
    CHECK(termage_animation_create(context, &animation) == TERMAGE_STATUS_OK);
    CHECK(termage_animation_feed_frame(animation, pixels, (uint32_t)W,
                                       (uint32_t)H, (uint32_t)W * 4U, 40U) ==
          TERMAGE_STATUS_OK);
    CaptureClear(&capture);
    CHECK(termage_animation_play(animation, &placement, 0U, &nextDue) ==
          TERMAGE_STATUS_OK);
    CHECK(CollectTransmitGroups(&capture, &groups, &groupCount) == 0);
    CHECK(groupCount >= 1U);
    CHECK(!groups[0].hasOz);
    CHECK(!CaptureContainsCString(&capture, "o=z"));
    CHECK(groups[0].rawLen == expectedRgb);
    CHECK(ExpectRgbPayload(&groups[0], pixels, (uint32_t)W, (uint32_t)H) == 0);

    FreeTransmitGroups(groups, groupCount);
    free(comp);
    free(rgb);
    free(pixels);
    termage_animation_destroy(animation);
    termage_context_destroy(context);
    CaptureFree(&capture);
    return 0;
}

static int TestReusableBuffersMultiFrame(void)
{
    termage_context *context = NULL;
    termage_animation *animation = NULL;
    Capture capture;
    termage_placement placement = DefaultPlacement();
    uint64_t nextDue = 0U;
    uint8_t frame0[3U * 3U * 4U];
    uint8_t frame1[3U * 3U * 4U];
    uint8_t frame2[3U * 3U * 4U];
    TransmitGroup *groups = NULL;
    size_t groupCount = 0;

    FillOpaqueRgba(frame0, 3U, 3U, 11U, 22U, 33U);
    FillOpaqueRgba(frame1, 3U, 3U, 44U, 55U, 66U);
    FillAlphaRgba(frame2, 3U, 3U, 77U, 88U, 99U, 64U);

    CHECK(SetupCtx(&context, &capture) == 0);
    CHECK(termage_animation_create(context, &animation) == TERMAGE_STATUS_OK);
    CHECK(termage_animation_feed_frame(animation, frame0, 3U, 3U, 12U, 10U) ==
          TERMAGE_STATUS_OK);
    CHECK(termage_animation_feed_frame(animation, frame1, 3U, 3U, 12U, 10U) ==
          TERMAGE_STATUS_OK);
    CHECK(termage_animation_feed_frame(animation, frame2, 3U, 3U, 12U, 10U) ==
          TERMAGE_STATUS_OK);
    CaptureClear(&capture);
    CHECK(termage_animation_play(animation, &placement, 0U, &nextDue) ==
          TERMAGE_STATUS_OK);
    CHECK(CollectTransmitGroups(&capture, &groups, &groupCount) == 0);
    CHECK(groupCount >= 3U);
    CHECK(ExpectRgbPayload(&groups[0], frame0, 3U, 3U) == 0);
    CHECK(ExpectRgbPayload(&groups[1], frame1, 3U, 3U) == 0);
    CHECK(ExpectRgbaPayload(&groups[2], frame2, 3U, 3U) == 0);

    FreeTransmitGroups(groups, groupCount);
    termage_animation_destroy(animation);
    termage_context_destroy(context);
    CaptureFree(&capture);
    return 0;
}

static int TestLivePathFormatAndZlib(void)
{
    termage_context *context = NULL;
    termage_animation *animation = NULL;
    Capture capture;
    termage_placement placement = DefaultPlacement();
    uint64_t nextDue = 0U;
    uint8_t opaque[2U * 2U * 4U];
    uint8_t alpha[2U * 2U * 4U];
    TransmitGroup *groups = NULL;
    size_t groupCount = 0;
    size_t afterPrepare = 0;

    FillOpaqueRgba(opaque, 2U, 2U, 100U, 110U, 120U);
    FillAlphaRgba(alpha, 2U, 2U, 130U, 140U, 150U, 180U);

    CHECK(SetupCtx(&context, &capture) == 0);
    CHECK(termage_animation_create(context, &animation) == TERMAGE_STATUS_OK);
    CHECK(termage_animation_push_frame_copy(
              animation,
              &(termage_frame_view){.struct_size = sizeof(termage_frame_view),
                                   .version = TERMAGE_FRAME_VIEW_VERSION,
                                   .planes = {opaque, NULL, NULL, NULL},
                                   .strides = {8, 0, 0, 0},
                                   .width = 2,
                                   .height = 2,
                                   .plane_count = 1,
                                   .format = TERMAGE_PIXFMT_RGBA32},
              0U, 10000000U) == TERMAGE_STATUS_OK);
    CHECK(termage_animation_push_frame_copy(
              animation,
              &(termage_frame_view){.struct_size = sizeof(termage_frame_view),
                                   .version = TERMAGE_FRAME_VIEW_VERSION,
                                   .planes = {alpha, NULL, NULL, NULL},
                                   .strides = {8, 0, 0, 0},
                                   .width = 2,
                                   .height = 2,
                                   .plane_count = 1,
                                   .format = TERMAGE_PIXFMT_RGBA32},
              10000000U, 10000000U) == TERMAGE_STATUS_OK);

    CaptureClear(&capture);
    CHECK(termage_animation_play(animation, &placement, 0U, &nextDue) ==
          TERMAGE_STATUS_OK);
    CHECK(CaptureContainsCString(&capture, "a=T"));
    CHECK(CaptureContainsCString(&capture, "f=24"));
    CHECK(CollectTransmitGroups(&capture, &groups, &groupCount) == 0);
    CHECK(groupCount >= 1U);
    CHECK(groups[0].format == 24U);
    /* Live root uses a=T,i=<id>,... ordering. */
    CHECK(strstr(groups[0].control, "a=T") != NULL);
    FreeTransmitGroups(groups, groupCount);
    groups = NULL;
    groupCount = 0;
    afterPrepare = capture.count;

    CHECK(termage_animation_tick(animation, nextDue, &nextDue) ==
          TERMAGE_STATUS_OK);
    {
        Capture suffix;

        memset(&suffix, 0, sizeof suffix);
        suffix.data = capture.data + afterPrepare;
        suffix.count = capture.count - afterPrepare;
        CHECK(CaptureContainsCString(&suffix, "a=f"));
        CHECK(CaptureContainsCString(&suffix, "r=1"));
        CHECK(CaptureContainsCString(&suffix, "f=32"));
        CHECK(CollectTransmitGroups(&suffix, &groups, &groupCount) == 0);
        CHECK(groupCount >= 1U);
        CHECK(groups[0].format == 32U);
        CHECK(strstr(groups[0].control, "a=f") != NULL);
        CHECK(strstr(groups[0].control, "r=1") != NULL);
        CHECK(strstr(groups[0].control, "X=1") != NULL);
        FreeTransmitGroups(groups, groupCount);
    }

    termage_animation_destroy(animation);
    termage_context_destroy(context);
    CaptureFree(&capture);
    return 0;
}

static int TestLivePathZlibOptional(void)
{
    termage_context *context = NULL;
    termage_animation *animation = NULL;
    Capture capture;
    termage_placement placement = DefaultPlacement();
    uint64_t nextDue = 0U;
    enum
    {
        W = 24,
        H = 24
    };
    uint8_t *pixels = NULL;
    TransmitGroup *groups = NULL;
    size_t groupCount = 0;
    uint8_t *inflated = NULL;
    size_t inflatedLen = 0;
    size_t expectedRgb;

    pixels = malloc((size_t)W * (size_t)H * 4U);
    CHECK(pixels != NULL);
    FillOpaqueRgba(pixels, (uint32_t)W, (uint32_t)H, 5U, 6U, 7U);
    expectedRgb = (size_t)W * (size_t)H * 3U;

    CHECK(SetupCtx(&context, &capture) == 0);
    CHECK(termage_animation_create(context, &animation) == TERMAGE_STATUS_OK);
    CHECK(termage_animation_push_frame_copy(
              animation,
              &(termage_frame_view){.struct_size = sizeof(termage_frame_view),
                                   .version = TERMAGE_FRAME_VIEW_VERSION,
                                   .planes = {pixels, NULL, NULL, NULL},
                                   .strides = {(ptrdiff_t)W * 4, 0, 0, 0},
                                   .width = (uint32_t)W,
                                   .height = (uint32_t)H,
                                   .plane_count = 1,
                                   .format = TERMAGE_PIXFMT_RGBA32},
              0U, 10000000U) == TERMAGE_STATUS_OK);
    CaptureClear(&capture);
    CHECK(termage_animation_play(animation, &placement, 0U, &nextDue) ==
          TERMAGE_STATUS_OK);
    CHECK(CaptureContainsCString(&capture, "o=z"));
    CHECK(CollectTransmitGroups(&capture, &groups, &groupCount) == 0);
    CHECK(groupCount >= 1U);
    CHECK(groups[0].hasOz);
    CHECK(groups[0].format == 24U);
    CHECK(DecompressZlib(groups[0].raw, groups[0].rawLen, expectedRgb,
                         &inflated, &inflatedLen) == 0);
    CHECK(inflatedLen == expectedRgb);

    free(inflated);
    FreeTransmitGroups(groups, groupCount);
    free(pixels);
    termage_animation_destroy(animation);
    termage_context_destroy(context);
    CaptureFree(&capture);
    return 0;
}

int main(void)
{
    if (TestOpaqueFrameRgb24() != 0)
    {
        return 1;
    }

    if (TestAlphaFrameRgba32() != 0)
    {
        return 1;
    }

    if (TestMixedRootOpaqueLaterAlpha() != 0)
    {
        return 1;
    }

    if (TestZlibEnabledCompresses() != 0)
    {
        return 1;
    }

    if (TestZlibDisabledNoOz() != 0)
    {
        return 1;
    }

    if (TestCompressOnlyWhenSmaller() != 0)
    {
        return 1;
    }

    if (TestReusableBuffersMultiFrame() != 0)
    {
        return 1;
    }

    if (TestLivePathFormatAndZlib() != 0)
    {
        return 1;
    }

    if (TestLivePathZlibOptional() != 0)
    {
        return 1;
    }

    return 0;
}
