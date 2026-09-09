#define _POSIX_C_SOURCE 200809L

#include "core.h"
#include "geometry.h"
#include "base64.h"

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

#define TERMAGE_KITTY_GRAPHICS_MAX_CHUNK_B64 4096U
/* TERMAGE_KITTY_GRAPHICS_MAX_CHUNK_RAW comes from termage.h (3072). */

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

static int CaptureContains(const Capture *capture, const void *needle,
                           size_t needleSize)
{
    size_t i;

    if (needleSize == 0 || needleSize > capture->count)
    {
        return 0;
    }

    for (i = 0; i + needleSize <= capture->count; ++i)
    {
        if (memcmp(capture->data + i, needle, needleSize) == 0)
        {
            return 1;
        }
    }

    return 0;
}

static int CaptureContainsCString(const Capture *capture, const char *text)
{
    return CaptureContains(capture, text, strlen(text));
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

static void ForceRawPath(void)
{
    /* Disable f=100 so tests can assert on t=d f=24/32 chunking. */
    setenv("TERMAGE_KITTY_GRAPHICS_PNG_THRESHOLD", "0", 1);
    unsetenv("TERMAGE_KITTY_GRAPHICS_VERBOSE");
}

static void AllowPngPath(void)
{
    unsetenv("TERMAGE_KITTY_GRAPHICS_PNG_THRESHOLD");
    unsetenv("TERMAGE_KITTY_GRAPHICS_VERBOSE");
}

/* Count APC frames (ESC _ G ... ESC \) and record max base64 payload length. */
static int InspectApcFrames(const Capture *capture, size_t *frameCount,
                            size_t *maxPayload, size_t *m1Count)
{
    size_t i = 0;
    size_t frames = 0;
    size_t maxPay = 0;
    size_t m1 = 0;

    while (i + 3U < capture->count)
    {
        /* ESC _ G */
        if (capture->data[i] == 0x1Bu && capture->data[i + 1U] == (uint8_t)'_' &&
            capture->data[i + 2U] == (uint8_t)'G')
        {
            size_t start = i + 3U;
            size_t semi = start;
            size_t end;
            size_t payloadLen = 0;

            frames += 1U;

            /* Find ST terminator ESC \ */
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
                return -1;
            }

            /* Control is [start, semi); payload is after first ';' if any. */
            for (semi = start; semi < end; ++semi)
            {
                if (capture->data[semi] == (uint8_t)';')
                {
                    payloadLen = end - (semi + 1U);
                    break;
                }
            }

            if (payloadLen > maxPay)
            {
                maxPay = payloadLen;
            }

            /* m=1 inside the control region. */
            {
                size_t ctrlEnd = (semi < end && capture->data[semi] == (uint8_t)';')
                                     ? semi
                                     : end;
                size_t c;

                for (c = start; c + 2U < ctrlEnd; ++c)
                {
                    if (capture->data[c] == (uint8_t)'m' &&
                        capture->data[c + 1U] == (uint8_t)'=' &&
                        capture->data[c + 2U] == (uint8_t)'1')
                    {
                        m1 += 1U;
                        break;
                    }
                }
            }

            i = end + 2U;
            continue;
        }

        i += 1U;
    }

    if (frameCount != NULL)
    {
        *frameCount = frames;
    }

    if (maxPayload != NULL)
    {
        *maxPayload = maxPay;
    }

    if (m1Count != NULL)
    {
        *m1Count = m1;
    }

    return 0;
}

/* Concatenate all APC base64 payloads and decode; verify equals expected raw. */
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

static int CollectAllPayloads(const Capture *capture, uint8_t **outB64,
                              size_t *outLen)
{
    size_t i = 0;
    uint8_t *acc = NULL;
    size_t accCap = 0;
    size_t accLen = 0;

    *outB64 = NULL;
    *outLen = 0;

    while (i + 3U < capture->count)
    {
        if (capture->data[i] == 0x1Bu && capture->data[i + 1U] == (uint8_t)'_' &&
            capture->data[i + 2U] == (uint8_t)'G')
        {
            size_t start = i + 3U;
            size_t end;
            size_t semi;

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
                free(acc);
                return -1;
            }

            for (semi = start; semi < end; ++semi)
            {
                if (capture->data[semi] == (uint8_t)';')
                {
                    size_t payLen = end - (semi + 1U);
                    size_t need = accLen + payLen;
                    uint8_t *grown;

                    if (need > accCap)
                    {
                        size_t cap = accCap == 0 ? 256 : accCap;

                        while (cap < need)
                        {
                            cap *= 2;
                        }

                        grown = realloc(acc, cap);

                        if (grown == NULL)
                        {
                            free(acc);
                            return -1;
                        }

                        acc = grown;
                        accCap = cap;
                    }

                    if (payLen > 0)
                    {
                        memcpy(acc + accLen, capture->data + semi + 1U, payLen);
                        accLen += payLen;
                    }

                    break;
                }
            }

            i = end + 2U;
            continue;
        }

        i += 1U;
    }

    *outB64 = acc;
    *outLen = accLen;
    return 0;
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

    /* Mark protocol resolved so DeleteAll runs on destroy. */
    {
        Context *ctx = (Context *)*context;
        ctx->protocolResolved = true;
        ctx->protocol = TERMAGE_PROTOCOL_KITTY_GRAPHICS;
        ctx->backend = KittyGraphics_GetVTable();
        ctx->metrics.cell_width_px = 8U;
        ctx->metrics.cell_height_px = 16U;
        ctx->metrics.grid_cols = 80U;
        ctx->metrics.grid_rows = 24U;
        ctx->metricsExact = true;
    }

    return 0;
}

static int TestVtableAndDeleteAll(void)
{
    termage_context *context = NULL;
    Capture capture;
    const BackendVTable *vtable;
    Context *ctx;
    termage_status status;
    size_t frames = 0;
    size_t maxPay = 0;
    size_t m1 = 0;

    ForceRawPath();
    CHECK(SetupCtx(&context, &capture) == 0);

    vtable = KittyGraphics_GetVTable();
    CHECK(vtable != NULL);
    CHECK(vtable->protocol == TERMAGE_PROTOCOL_KITTY_GRAPHICS);
    CHECK(vtable->Draw != NULL);
    CHECK(vtable->ClearScreen != NULL);
    CHECK(vtable->ClearRegion != NULL);
    CHECK(vtable->DeleteAll != NULL);

    ctx = (Context *)context;
    status = vtable->DeleteAll(ctx);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);

    CHECK(CaptureContainsCString(&capture, "\x1b_Ga=d,d=a,q=2\x1b\\"));
    CHECK(InspectApcFrames(&capture, &frames, &maxPay, &m1) == 0);
    CHECK(frames == 1);
    CHECK(maxPay == 0);

    /* Teardown: destroy must flush exactly one delete-all batch. */
    CaptureClear(&capture);
    termage_context_destroy(context);
    /* Context_Deinit emits DeleteAll into the emit buffer and flushes before
     * the buffer is destroyed, so the cleanup reaches the sink. */
    CHECK(CaptureContainsCString(&capture, "\x1b_Ga=d,d=a,q=2\x1b\\"));
    CHECK(InspectApcFrames(&capture, &frames, &maxPay, &m1) == 0);
    CHECK(frames == 1);
    CHECK(maxPay == 0);
    CaptureFree(&capture);

    /* Fresh context: destroy path still emits + flushes, and does not crash
     * when nothing was drawn. */
    CHECK(SetupCtx(&context, &capture) == 0);
    termage_context_destroy(context);
    CHECK(CaptureContainsCString(&capture, "\x1b_Ga=d,d=a,q=2\x1b\\"));
    CaptureFree(&capture);
    return 0;
}

static int TestOverrideTeardownFlush(void)
{
    termage_context *context = NULL;
    termage_image *image = NULL;
    termage_placement placement;
    termage_config config;
    Capture capture;
    Context *ctx;
    termage_status status;
    uint8_t pixels[4] = {1, 2, 3, 128};
    size_t frames = 0;
    size_t maxPay = 0;
    size_t m1 = 0;

    ForceRawPath();
    memset(&capture, 0, sizeof capture);
    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.write_fn = CaptureWrite;
    config.write_user_data = &capture;
    config.protocol_override = (int)TERMAGE_PROTOCOL_KITTY_GRAPHICS;
    config.background_rgba = 0xFF000000u;

    CHECK(termage_context_create(&context, &config) == TERMAGE_STATUS_OK);
    ctx = (Context *)context;

    /* Metrics normally come from detection; without them no backend draws.
     * The override resolution itself must happen via the public draw path
     * (Context_ResolveBackend) so the teardown gate covers overrides. */
    ctx->metrics.cell_width_px = 8U;
    ctx->metrics.cell_height_px = 16U;
    ctx->metrics.grid_cols = 80U;
    ctx->metrics.grid_rows = 24U;
    ctx->metricsExact = true;

    status = termage_image_create_rgba(context, pixels, 1, 1, 4, &image);
    CHECK(status == TERMAGE_STATUS_OK);

    memset(&placement, 0, sizeof placement);
    placement.cols = 1;
    placement.rows = 1;
    placement.preserve_aspect = 0;
    placement.halign = -1;
    placement.valign = -1;

    CHECK(termage_draw(context, image, &placement) == TERMAGE_STATUS_OK);
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);
    CHECK(ctx->protocolResolved);

    /* Destroy of the override-resolved context must reach the sink with the
     * Kitty graphics protocol delete-all (flush happens in Context_Deinit). */
    CaptureClear(&capture);
    termage_context_destroy(context);

    CHECK(CaptureContainsCString(&capture, "\x1b_Ga=d,d=a,q=2\x1b\\"));
    CHECK(InspectApcFrames(&capture, &frames, &maxPay, &m1) == 0);
    CHECK(frames == 1);
    CHECK(maxPay == 0);

    /* Images are caller-owned: destroying the context did not free it. */
    termage_image_destroy(image);
    CaptureFree(&capture);
    return 0;
}

static int TestDrawSmallRgba(void)
{
    termage_context *context = NULL;
    termage_image *image = NULL;
    termage_placement placement;
    Capture capture;
    const BackendVTable *vtable;
    Context *ctx;
    Image *img;
    termage_status status;
    /* 2x2 with translucent pixel → f=32 path. */
    uint8_t pixels[2 * 2 * 4] = {
        255, 0,   0,   255, 0,   255, 0,   255,
        0,   0,   255, 128, 255, 255, 0,   255,
    };
    size_t frames = 0;
    size_t maxPay = 0;
    size_t m1 = 0;
    uint8_t *b64 = NULL;
    size_t b64Len = 0;
    uint8_t *raw = NULL;
    size_t rawLen = 0;

    ForceRawPath();
    CHECK(SetupCtx(&context, &capture) == 0);

    status = termage_image_create_rgba(context, pixels, 2, 2, 8, &image);
    CHECK(status == TERMAGE_STATUS_OK);

    memset(&placement, 0, sizeof placement);
    placement.cols = 4;
    placement.rows = 2;
    placement.preserve_aspect = 0;
    placement.halign = -1;
    placement.valign = -1;
    placement.z_index = 10;
    placement.offset_x_px = 3;
    placement.offset_y_px = 1;

    vtable = KittyGraphics_GetVTable();
    ctx = (Context *)context;
    img = (Image *)image;

    status = vtable->Draw(ctx, img, &placement);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);
    CHECK(capture.count > 0);

    /* Id assigned. */
    CHECK(img->kittyGraphicsId == 1U);
    CHECK(ctx->nextKittyGraphicsId == 2U);

    CHECK(CaptureContainsCString(&capture, "\x1b_G"));
    CHECK(CaptureContainsCString(&capture, "a=T,f=32"));
    CHECK(CaptureContainsCString(&capture, "t=d,i=1"));
    CHECK(CaptureContainsCString(&capture, "c=4,r=2"));
    CHECK(CaptureContainsCString(&capture, "x=3"));
    CHECK(CaptureContainsCString(&capture, "y=1"));
    CHECK(CaptureContainsCString(&capture, "z=10"));
    CHECK(CaptureContainsCString(&capture, "q=2"));
    CHECK(CaptureContains(&capture, "\x1b\\", 2));

    /* c/r describe the Kitty graphics image footprint, not a screen position. The
     * direct draw must leave placement at the caller's cursor. */
    CHECK(!CaptureContainsCString(&capture, "\x1b[3;1H"));

    CHECK(InspectApcFrames(&capture, &frames, &maxPay, &m1) == 0);
    /* Scaled to 4*8 x 2*16 = 32x32 RGBA = 4096 bytes → 2 chunks
     * (3072 + 1024), so exactly one m=1 continuation. */
    CHECK(frames == 2);
    CHECK(maxPay <= TERMAGE_KITTY_GRAPHICS_MAX_CHUNK_B64);
    CHECK(m1 == 1);

    CHECK(CollectAllPayloads(&capture, &b64, &b64Len) == 0);
    CHECK(B64Decode(b64, b64Len, &raw, &rawLen) == 0);
    CHECK(rawLen == 32U * 32U * 4U);

    free(raw);
    free(b64);

    /* Second draw reuses the same id. */
    CaptureClear(&capture);
    status = vtable->Draw(ctx, img, &placement);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);
    CHECK(img->kittyGraphicsId == 1U);
    CHECK(CaptureContainsCString(&capture, "i=1"));

    termage_image_destroy(image);
    termage_context_destroy(context);
    CaptureFree(&capture);
    return 0;
}

static int TestDrawOpaqueRgb(void)
{
    termage_context *context = NULL;
    termage_image *image = NULL;
    termage_placement placement;
    Capture capture;
    const BackendVTable *vtable;
    Context *ctx;
    Image *img;
    termage_status status;
    uint8_t pixels[2 * 2 * 4] = {
        255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 0, 255,
    };

    ForceRawPath();
    CHECK(SetupCtx(&context, &capture) == 0);

    status = termage_image_create_rgba(context, pixels, 2, 2, 8, &image);
    CHECK(status == TERMAGE_STATUS_OK);
    img = (Image *)image;
    CHECK(img->isOpaque);

    memset(&placement, 0, sizeof placement);
    placement.cols = 2;
    placement.rows = 1;
    placement.preserve_aspect = 0;
    placement.halign = -1;
    placement.valign = -1;

    vtable = KittyGraphics_GetVTable();
    ctx = (Context *)context;
    status = vtable->Draw(ctx, img, &placement);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);
    CHECK(CaptureContainsCString(&capture, "a=T,f=24"));

    termage_image_destroy(image);
    termage_context_destroy(context);
    CaptureFree(&capture);
    return 0;
}

static int TestChunkBoundaries(void)
{
    termage_context *context = NULL;
    termage_image *image = NULL;
    termage_placement placement;
    Capture capture;
    const BackendVTable *vtable;
    Context *ctx;
    Image *img;
    termage_status status;
    /* 64x64 RGBA natural; place at natural-ish size so scaled raw >> 3072.
     * With cell 8x16 and cols=8 rows=4 → 64x64 px → 64*64*4 = 16384 raw
     * → ceil(16384/3072) = 6 chunks. */
    uint8_t *pixels;
    size_t pixelBytes;
    size_t i;
    size_t frames = 0;
    size_t maxPay = 0;
    size_t m1 = 0;
    uint8_t *b64 = NULL;
    size_t b64Len = 0;
    uint8_t *raw = NULL;
    size_t rawLen = 0;
    const size_t expectedRaw = 64U * 64U * 4U;
    const size_t expectedChunks =
        (expectedRaw + TERMAGE_KITTY_GRAPHICS_MAX_CHUNK_RAW - 1U) /
        TERMAGE_KITTY_GRAPHICS_MAX_CHUNK_RAW;

    ForceRawPath();
    CHECK(SetupCtx(&context, &capture) == 0);

    pixelBytes = 64U * 64U * 4U;
    pixels = malloc(pixelBytes);
    CHECK(pixels != NULL);

    for (i = 0; i < pixelBytes; i += 4U)
    {
        pixels[i + 0U] = (uint8_t)(i & 0xFFU);
        pixels[i + 1U] = (uint8_t)((i >> 8) & 0xFFU);
        pixels[i + 2U] = 0x55U;
        pixels[i + 3U] = 0x80U; /* translucent → f=32, no composite */
    }

    status = termage_image_create_rgba(context, pixels, 64, 64, 64U * 4U,
                                       &image);
    free(pixels);
    CHECK(status == TERMAGE_STATUS_OK);

    memset(&placement, 0, sizeof placement);
    placement.cols = 8;
    placement.rows = 4;
    placement.preserve_aspect = 0;
    placement.halign = -1;
    placement.valign = -1;

    vtable = KittyGraphics_GetVTable();
    ctx = (Context *)context;
    img = (Image *)image;
    status = vtable->Draw(ctx, img, &placement);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);

    CHECK(InspectApcFrames(&capture, &frames, &maxPay, &m1) == 0);
    CHECK(frames == expectedChunks);
    CHECK(maxPay <= TERMAGE_KITTY_GRAPHICS_MAX_CHUNK_B64);
    /* All but last carry m=1. */
    CHECK(m1 == expectedChunks - 1U);

    /* First frame has m=1 and geometry; last has placement, no m=1. */
    CHECK(CaptureContainsCString(&capture, "m=1"));
    CHECK(CaptureContainsCString(&capture, "c=8,r=4"));

    CHECK(CollectAllPayloads(&capture, &b64, &b64Len) == 0);
    CHECK(B64Decode(b64, b64Len, &raw, &rawLen) == 0);
    CHECK(rawLen == expectedRaw);

    free(raw);
    free(b64);
    termage_image_destroy(image);
    termage_context_destroy(context);
    CaptureFree(&capture);
    return 0;
}

static int TestOddPayloadTail(void)
{
    termage_context *context = NULL;
    termage_image *image = NULL;
    termage_placement placement;
    Capture capture;
    const BackendVTable *vtable;
    Context *ctx;
    termage_status status;
    /* 1x1 translucent → 4 raw bytes (odd relative to 3-byte base64 groups). */
    uint8_t pixels[4] = {10, 20, 30, 128};
    uint8_t *b64 = NULL;
    size_t b64Len = 0;
    uint8_t *raw = NULL;
    size_t rawLen = 0;
    size_t maxPay = 0;

    ForceRawPath();
    CHECK(SetupCtx(&context, &capture) == 0);

    status = termage_image_create_rgba(context, pixels, 1, 1, 4, &image);
    CHECK(status == TERMAGE_STATUS_OK);

    memset(&placement, 0, sizeof placement);
    placement.cols = 1;
    placement.rows = 1;
    placement.preserve_aspect = 0;
    placement.halign = -1;
    placement.valign = -1;

    vtable = KittyGraphics_GetVTable();
    ctx = (Context *)context;
    /* Natural 1x1 with cols=1 rows=1 cell 8x16 → scale to 8x16 = 512 RGBA. */
    status = vtable->Draw(ctx, (Image *)image, &placement);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);

    CHECK(InspectApcFrames(&capture, NULL, &maxPay, NULL) == 0);
    CHECK(maxPay <= TERMAGE_KITTY_GRAPHICS_MAX_CHUNK_B64);

    CHECK(CollectAllPayloads(&capture, &b64, &b64Len) == 0);
    CHECK(B64Decode(b64, b64Len, &raw, &rawLen) == 0);
    CHECK(rawLen == 8U * 16U * 4U);

    free(raw);
    free(b64);
    termage_image_destroy(image);
    termage_context_destroy(context);
    CaptureFree(&capture);
    return 0;
}

static int TestClearScreenAndRegion(void)
{
    termage_context *context = NULL;
    Capture capture;
    const BackendVTable *vtable;
    Context *ctx;
    termage_status status;

    ForceRawPath();
    CHECK(SetupCtx(&context, &capture) == 0);

    vtable = KittyGraphics_GetVTable();
    ctx = (Context *)context;

    status = vtable->ClearScreen(ctx);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);
    CHECK(CaptureContainsCString(&capture, "\x1b_Ga=d,d=a,q=2\x1b\\"));
    CHECK(CaptureContainsCString(&capture, "\x1b[2J"));
    CHECK(CaptureContainsCString(&capture, "\x1b[H"));

    CaptureClear(&capture);
    status = vtable->ClearRegion(ctx, 5, 3, 10, 2);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);
    CHECK(CaptureContainsCString(&capture, "a=d,d=r,X=5,Y=3,W=10,H=2"));
    CHECK(CaptureContainsCString(&capture, "\x1b[3;5H"));
    CHECK(CaptureContainsCString(&capture, "\x1b[10X"));
    CHECK(CaptureContainsCString(&capture, "\x1b[4;5H"));

    /* Zero-size region is a no-op. */
    CaptureClear(&capture);
    status = vtable->ClearRegion(ctx, 1, 1, 0, 5);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);
    CHECK(capture.count == 0);

    termage_context_destroy(context);
    CaptureFree(&capture);
    return 0;
}

static int TestIdAllocationMany(void)
{
    termage_context *context = NULL;
    Capture capture;
    Context *ctx;
    const BackendVTable *vtable;
    termage_placement placement;
    uint32_t n;
    uint8_t pixel[4] = {1, 2, 3, 128};

    ForceRawPath();
    CHECK(SetupCtx(&context, &capture) == 0);
    ctx = (Context *)context;
    vtable = KittyGraphics_GetVTable();

    memset(&placement, 0, sizeof placement);
    placement.cols = 1;
    placement.rows = 1;
    placement.preserve_aspect = 0;
    placement.halign = -1;
    placement.valign = -1;

    for (n = 0; n < 100U; ++n)
    {
        termage_image *image = NULL;
        Image *img;
        termage_status status;

        status =
            termage_image_create_rgba(context, pixel, 1, 1, 4, &image);
        CHECK(status == TERMAGE_STATUS_OK);
        img = (Image *)image;
        status = vtable->Draw(ctx, img, &placement);
        CHECK(status == TERMAGE_STATUS_OK);
        CHECK(img->kittyGraphicsId == n + 1U);
        termage_image_destroy(image);
        CaptureClear(&capture);
        Buffer_Clear(&ctx->emitBuffer);
    }

    CHECK(ctx->nextKittyGraphicsId == 101U);

    termage_context_destroy(context);
    CaptureFree(&capture);
    return 0;
}

static int TestPngFastPath(void)
{
    termage_context *context = NULL;
    termage_image *image = NULL;
    termage_placement placement;
    Capture capture;
    const BackendVTable *vtable;
    Context *ctx;
    termage_status status;
    /* Large flat opaque image → PNG much smaller than raw RGB. */
    uint8_t *pixels;
    size_t pixelBytes;
    size_t i;
    const uint32_t w = 64;
    const uint32_t h = 64;

    AllowPngPath();
    CHECK(SetupCtx(&context, &capture) == 0);

    pixelBytes = (size_t)w * (size_t)h * 4U;
    pixels = malloc(pixelBytes);
    CHECK(pixels != NULL);

    for (i = 0; i < pixelBytes; i += 4U)
    {
        pixels[i + 0U] = 40;
        pixels[i + 1U] = 80;
        pixels[i + 2U] = 120;
        pixels[i + 3U] = 255;
    }

    status = termage_image_create_rgba(context, pixels, w, h, w * 4U, &image);
    free(pixels);
    CHECK(status == TERMAGE_STATUS_OK);

    memset(&placement, 0, sizeof placement);
    placement.cols = 8;
    placement.rows = 4;
    placement.preserve_aspect = 0;
    placement.halign = -1;
    placement.valign = -1;

    vtable = KittyGraphics_GetVTable();
    ctx = (Context *)context;
    status = vtable->Draw(ctx, (Image *)image, &placement);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);

    CHECK(CaptureContainsCString(&capture, "a=T,f=100"));
    CHECK(CaptureContainsCString(&capture, "t=d"));

    /* Decoded payload should be a PNG signature. */
    {
        uint8_t *b64 = NULL;
        size_t b64Len = 0;
        uint8_t *decoded = NULL;
        size_t decodedLen = 0;

        CHECK(CollectAllPayloads(&capture, &b64, &b64Len) == 0);
        CHECK(B64Decode(b64, b64Len, &decoded, &decodedLen) == 0);
        CHECK(decodedLen > 8);
        CHECK(decoded[0] == 0x89u && decoded[1] == (uint8_t)'P' &&
              decoded[2] == (uint8_t)'N' && decoded[3] == (uint8_t)'G');
        free(decoded);
        free(b64);
    }

    termage_image_destroy(image);
    termage_context_destroy(context);
    CaptureFree(&capture);
    return 0;
}

static int TestUnicodePlaceholdersUnderTmux(void)
{
    termage_context *context = NULL;
    termage_image *image = NULL;
    termage_placement placement;
    Capture capture;
    const BackendVTable *vtable;
    Context *ctx;
    termage_status status;
    uint8_t pixels[4] = {1, 2, 3, 128};
    /* U+10EEEE in UTF-8 */
    const uint8_t placeholder[4] = {0xF4u, 0x8Eu, 0xBBu, 0xAEu};

    ForceRawPath();
    CHECK(SetupCtx(&context, &capture) == 0);
    ctx = (Context *)context;
    ctx->tmuxWrap = true;

    status = termage_image_create_rgba(context, pixels, 1, 1, 4, &image);
    CHECK(status == TERMAGE_STATUS_OK);

    memset(&placement, 0, sizeof placement);
    placement.cols = 2;
    placement.rows = 2;
    placement.preserve_aspect = 0;
    placement.halign = -1;
    placement.valign = -1;

    vtable = KittyGraphics_GetVTable();
    status = vtable->Draw(ctx, (Image *)image, &placement);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);

    CHECK(CaptureContainsCString(&capture, "U=1"));
    CHECK(CaptureContainsCString(&capture, "C=1"));
    CHECK(CaptureContains(&capture, placeholder, sizeof placeholder));

    termage_image_destroy(image);
    termage_context_destroy(context);
    CaptureFree(&capture);
    return 0;
}

static int TestDrawNullArgs(void)
{
    termage_context *context = NULL;
    Capture capture;
    const BackendVTable *vtable;
    Context *ctx;
    termage_placement placement;
    termage_status status;

    ForceRawPath();
    CHECK(SetupCtx(&context, &capture) == 0);

    memset(&placement, 0, sizeof placement);
    placement.cols = 1;
    placement.rows = 1;

    vtable = KittyGraphics_GetVTable();
    ctx = (Context *)context;
    status = vtable->Draw(ctx, NULL, &placement);
    CHECK(status == TERMAGE_STATUS_INVALID_ARGUMENT);
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);
    CHECK(capture.count == 0);

    status = vtable->ClearScreen(NULL);
    CHECK(status == TERMAGE_STATUS_INVALID_ARGUMENT);

    status = vtable->DeleteAll(NULL);
    CHECK(status == TERMAGE_STATUS_INVALID_ARGUMENT);

    termage_context_destroy(context);
    CaptureFree(&capture);
    return 0;
}

static int TestRegistryWiresKittyGraphics(void)
{
    const BackendVTable *backend = Backend_Get(TERMAGE_PROTOCOL_KITTY_GRAPHICS);

    CHECK(backend != NULL);
    CHECK(backend == KittyGraphics_GetVTable());
    CHECK(backend->protocol == TERMAGE_PROTOCOL_KITTY_GRAPHICS);
    return 0;
}

static int TestQuietDefaultAndVerbose(void)
{
    termage_context *context = NULL;
    Capture capture;
    const BackendVTable *vtable;
    Context *ctx;

    ForceRawPath();
    CHECK(SetupCtx(&context, &capture) == 0);
    vtable = KittyGraphics_GetVTable();
    ctx = (Context *)context;

    CHECK(vtable->DeleteAll(ctx) == TERMAGE_STATUS_OK);
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);
    CHECK(CaptureContainsCString(&capture, "q=2"));

    CaptureClear(&capture);
    Buffer_Clear(&ctx->emitBuffer);
    setenv("TERMAGE_KITTY_GRAPHICS_VERBOSE", "1", 1);
    CHECK(vtable->DeleteAll(ctx) == TERMAGE_STATUS_OK);
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);
    CHECK(CaptureContainsCString(&capture, "q=0"));
    unsetenv("TERMAGE_KITTY_GRAPHICS_VERBOSE");

    termage_context_destroy(context);
    CaptureFree(&capture);
    return 0;
}

int main(void)
{
    if (TestRegistryWiresKittyGraphics() != 0)
    {
        return 1;
    }

    if (TestVtableAndDeleteAll() != 0)
    {
        return 1;
    }

    if (TestOverrideTeardownFlush() != 0)
    {
        return 1;
    }

    if (TestDrawSmallRgba() != 0)
    {
        return 1;
    }

    if (TestDrawOpaqueRgb() != 0)
    {
        return 1;
    }

    if (TestChunkBoundaries() != 0)
    {
        return 1;
    }

    if (TestOddPayloadTail() != 0)
    {
        return 1;
    }

    if (TestClearScreenAndRegion() != 0)
    {
        return 1;
    }

    if (TestIdAllocationMany() != 0)
    {
        return 1;
    }

    if (TestPngFastPath() != 0)
    {
        return 1;
    }

    if (TestUnicodePlaceholdersUnderTmux() != 0)
    {
        return 1;
    }

    if (TestDrawNullArgs() != 0)
    {
        return 1;
    }

    if (TestQuietDefaultAndVerbose() != 0)
    {
        return 1;
    }

    return 0;
}
