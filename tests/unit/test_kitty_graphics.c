#define _POSIX_C_SOURCE 200809L

#include "codec/codec.h"
#include "core.h"
#include "geometry.h"
#include "base64.h"
#include "codec/png_encode.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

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

static int CaptureContainsFrom(const Capture *capture, size_t start,
                               const char *text)
{
    Capture suffix;

    if (capture == NULL || start > capture->count)
    {
        return 0;
    }

    suffix = *capture;
    suffix.data += start;
    suffix.count -= start;
    return CaptureContainsCString(&suffix, text);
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

typedef struct FileTransportEnv
{
    char *pngThreshold;
    char *verbose;
    char *kittyWindowId;
    char *term;
    char *termProgram;
    char *konsoleVersion;
    char *ghosttyResourcesPath;
    char *sshTty;
    char *sshConnection;
    char *sshClient;
} FileTransportEnv;

static char *DupEnvOrNull(const char *name)
{
    const char *value = getenv(name);

    if (value == NULL)
    {
        return NULL;
    }

    return strdup(value);
}

static void FileTransportEnv_Capture(FileTransportEnv *env)
{
    env->pngThreshold = DupEnvOrNull("TERMAGE_KITTY_GRAPHICS_PNG_THRESHOLD");
    env->verbose = DupEnvOrNull("TERMAGE_KITTY_GRAPHICS_VERBOSE");
    env->kittyWindowId = DupEnvOrNull("KITTY_WINDOW_ID");
    env->term = DupEnvOrNull("TERM");
    env->termProgram = DupEnvOrNull("TERM_PROGRAM");
    env->konsoleVersion = DupEnvOrNull("KONSOLE_VERSION");
    env->ghosttyResourcesPath = DupEnvOrNull("GHOSTTY_RESOURCES_PATH");
    env->sshTty = DupEnvOrNull("SSH_TTY");
    env->sshConnection = DupEnvOrNull("SSH_CONNECTION");
    env->sshClient = DupEnvOrNull("SSH_CLIENT");
}

static void FileTransportEnv_RestoreOne(const char *name, char *saved)
{
    if (saved != NULL)
    {
        setenv(name, saved, 1);
        free(saved);
    }
    else
    {
        unsetenv(name);
    }
}

static void FileTransportEnv_Restore(FileTransportEnv *env)
{
    FileTransportEnv_RestoreOne("TERMAGE_KITTY_GRAPHICS_PNG_THRESHOLD",
                                env->pngThreshold);
    FileTransportEnv_RestoreOne("TERMAGE_KITTY_GRAPHICS_VERBOSE",
                                env->verbose);
    FileTransportEnv_RestoreOne("KITTY_WINDOW_ID", env->kittyWindowId);
    FileTransportEnv_RestoreOne("TERM", env->term);
    FileTransportEnv_RestoreOne("TERM_PROGRAM", env->termProgram);
    FileTransportEnv_RestoreOne("KONSOLE_VERSION", env->konsoleVersion);
    FileTransportEnv_RestoreOne("GHOSTTY_RESOURCES_PATH",
                                env->ghosttyResourcesPath);
    FileTransportEnv_RestoreOne("SSH_TTY", env->sshTty);
    FileTransportEnv_RestoreOne("SSH_CONNECTION", env->sshConnection);
    FileTransportEnv_RestoreOne("SSH_CLIENT", env->sshClient);
    memset(env, 0, sizeof *env);
}

static void FileTransportEnv_ClearMarkers(void)
{
    unsetenv("KITTY_WINDOW_ID");
    unsetenv("TERM");
    unsetenv("TERM_PROGRAM");
    unsetenv("KONSOLE_VERSION");
    unsetenv("GHOSTTY_RESOURCES_PATH");
    unsetenv("SSH_TTY");
    unsetenv("SSH_CONNECTION");
    unsetenv("SSH_CLIENT");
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

static int ReadGoldenPng(uint8_t **data, size_t *size)
{
    static const char *const k_paths[] = {
        "tests/fixtures/png/rgb_gradient.png",
        "../tests/fixtures/png/rgb_gradient.png",
        "../../tests/fixtures/png/rgb_gradient.png"};
    size_t index;

    for (index = 0U; index < sizeof k_paths / sizeof k_paths[0]; ++index)
    {
        if (File_Read(k_paths[index], data, size) == TERMAGE_STATUS_OK)
        {
            return 0;
        }
    }

    return -1;
}

static int WriteAll(int descriptor, const uint8_t *data, size_t size)
{
    size_t offset = 0U;

    while (offset < size)
    {
        ssize_t written = write(descriptor, data + offset, size - offset);

        if (written < 0)
        {
            return -1;
        }

        if (written == 0)
        {
            return -1;
        }

        offset += (size_t)written;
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

    CHECK(capture.count == 0);
    CHECK(InspectApcFrames(&capture, &frames, &maxPay, &m1) == 0);
    CHECK(frames == 0);
    CHECK(maxPay == 0);

    /* Teardown with no live ids is a no-op. */
    CaptureClear(&capture);
    termage_context_destroy(context);
    CHECK(InspectApcFrames(&capture, &frames, &maxPay, &m1) == 0);
    CHECK(frames == 0);
    CHECK(maxPay == 0);
    CaptureFree(&capture);

    /* Fresh context: destroy path does not emit a global delete. */
    CHECK(SetupCtx(&context, &capture) == 0);
    termage_context_destroy(context);
    CHECK(capture.count == 0);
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

    /* Destroy of the override-resolved context must reach the sink with one
     * per-id cleanup (flush happens in Context_Deinit). */
    CaptureClear(&capture);
    termage_context_destroy(context);

    CHECK(CaptureContainsCString(&capture, "a=d,d=i,i=1,q=2"));
    CHECK(!CaptureContainsCString(&capture, "a=d,d=a"));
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

    /* First frame has m=1 and geometry; last has placement, no m=1.
     * Continuation chunks must not repeat a=T (that restarts the image). */
    CHECK(CaptureContainsCString(&capture, "m=1"));
    CHECK(CaptureContainsCString(&capture, "c=8,r=4"));
    {
        size_t atCount = 0;
        size_t pos;

        for (pos = 0; pos + 4U <= capture.count; ++pos)
        {
            if (memcmp(capture.data + pos, "a=T,", 4U) == 0)
            {
                atCount += 1;
            }
        }

        CHECK(atCount == 1U);
    }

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
    CHECK(!CaptureContainsCString(&capture, "a=d,d=a"));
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
    FileTransportEnv savedEnv;

    FileTransportEnv_Capture(&savedEnv);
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
    FileTransportEnv_Restore(&savedEnv);
    CaptureFree(&capture);
    return 0;
}

static int TestOversizedRetainedPng(void)
{
    termage_context *context = NULL;
    termage_image *image = NULL;
    termage_placement placement;
    Capture capture;
    const BackendVTable *vtable;
    Context *ctx;
    Buffer png;
    uint8_t *pixels;
    uint8_t *payload = NULL;
    uint8_t *decoded = NULL;
    size_t payloadSize = 0U;
    size_t decodedSize = 0U;
    const uint32_t nativeWidth = 16384U;
    size_t pixelSize = (size_t)nativeWidth * 4U;
    termage_status status;
    FileTransportEnv savedEnv;

    FileTransportEnv_Capture(&savedEnv);
    AllowPngPath();
    CHECK(SetupCtx(&context, &capture) == 0);
    CHECK(Buffer_Init(&png, 0U));

    pixels = calloc(pixelSize, 1U);
    CHECK(pixels != NULL);
    status = PngEncode_RgbaToPng(pixels, nativeWidth, 1U, nativeWidth * 4U,
                                 &png);
    free(pixels);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(termage_image_load_png(context, png.data, png.count, &image) ==
          TERMAGE_STATUS_OK);

    memset(&placement, 0, sizeof placement);
    placement.cols = 1U;
    placement.rows = 1U;
    placement.preserve_aspect = 0;
    placement.halign = -1;
    placement.valign = -1;

    vtable = KittyGraphics_GetVTable();
    ctx = (Context *)context;
    CHECK(vtable->Draw(ctx, (Image *)image, &placement) == TERMAGE_STATUS_OK);
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);

    /* Native 16384x1 exceeds Kitty's protocol dimension limit. The retained
     * source must therefore be replaced by a valid scaled PNG payload. */
    CHECK(CaptureContainsCString(&capture, "a=T,f=100,s=8,v=16,t=d"));
    CHECK(!CaptureContainsCString(&capture, "s=16384"));
    CHECK(CollectAllPayloads(&capture, &payload, &payloadSize) == 0);
    CHECK(B64Decode(payload, payloadSize, &decoded, &decodedSize) == 0);
    CHECK(decodedSize > 24U);
    CHECK(decoded[0] == 0x89U && decoded[1] == (uint8_t)'P' &&
          decoded[2] == (uint8_t)'N' && decoded[3] == (uint8_t)'G');
    CHECK(decoded[16] == 0U && decoded[17] == 0U && decoded[18] == 0U &&
          decoded[19] == 8U);
    CHECK(decoded[20] == 0U && decoded[21] == 0U && decoded[22] == 0U &&
          decoded[23] == 16U);

    free(decoded);
    free(payload);
    termage_image_destroy(image);
    termage_context_destroy(context);
    Buffer_Destroy(&png);
    FileTransportEnv_Restore(&savedEnv);
    CaptureFree(&capture);
    return 0;
}

static int TestLocalFilePathAndFallbacks(void)
{
    termage_context *context = NULL;
    termage_image *image = NULL;
    termage_image *relativeImage = NULL;
    termage_placement placement;
    Capture capture;
    Context *ctx;
    const BackendVTable *vtable;
    uint8_t *source = NULL;
    size_t sourceSize = 0U;
    char path[] = "/tmp/termage-kitty-XXXXXX";
    /* Relative path in the test cwd: Kitty t=f must receive an absolute path. */
    char relativePath[] = "termage-kitty-rel-XXXXXX";
    int descriptor = -1;
    uint8_t *encodedPath = NULL;
    size_t encodedPathSize = 0U;
    uint8_t *payload = NULL;
    size_t payloadSize = 0U;
    Buffer replacementPng;
    uint8_t replacementPixel[4] = {0U, 255U, 0U, 255U};
    char cwd[4096];
    char expectedAbsolute[4096 + 64];
    size_t cwdLength;
    size_t separatorLength;
    int relativeCreated = 0;
    FileTransportEnv savedEnv;

    FileTransportEnv_Capture(&savedEnv);
    AllowPngPath();
    FileTransportEnv_ClearMarkers();
    /* Local-file fast path is Kitty/Ghostty only; pin a Kitty marker here. */
    setenv("KITTY_WINDOW_ID", "1", 1);
    CHECK(Buffer_Init(&replacementPng, 0U));
    CHECK(PngEncode_RgbaToPng(replacementPixel, 1U, 1U, 4U,
                              &replacementPng) == TERMAGE_STATUS_OK);
    CHECK(ReadGoldenPng(&source, &sourceSize) == 0);
    /* rgb_gradient.png is 8x6; retained f=100 transport must advertise that. */
    CHECK(getcwd(cwd, sizeof cwd) != NULL);
    cwdLength = strlen(cwd);
    separatorLength = cwdLength > 0U && cwd[cwdLength - 1U] == '/' ? 0U : 1U;

    descriptor = mkstemp(path);
    CHECK(descriptor >= 0);
    CHECK(WriteAll(descriptor, source, sourceSize) == 0);
    CHECK(close(descriptor) == 0);

    descriptor = mkstemp(relativePath);
    CHECK(descriptor >= 0);
    CHECK(WriteAll(descriptor, source, sourceSize) == 0);
    CHECK(close(descriptor) == 0);
    relativeCreated = 1;
    CHECK(cwdLength + separatorLength + strlen(relativePath) + 1U <=
          sizeof expectedAbsolute);
    memcpy(expectedAbsolute, cwd, cwdLength);
    if (separatorLength != 0U)
    {
        expectedAbsolute[cwdLength] = '/';
    }
    memcpy(expectedAbsolute + cwdLength + separatorLength, relativePath,
           strlen(relativePath) + 1U);

    CHECK(SetupCtx(&context, &capture) == 0);
    ctx = (Context *)context;
    vtable = KittyGraphics_GetVTable();
    CHECK(termage_image_load_png_file(context, path, &image) ==
          TERMAGE_STATUS_OK);
    CHECK(((Image *)image)->sourcePath != NULL);
    CHECK(strcmp(((Image *)image)->sourcePath, path) == 0);
    CHECK(((Image *)image)->width == 8U);
    CHECK(((Image *)image)->height == 6U);

    memset(&placement, 0, sizeof placement);
    placement.cols = 4U;
    placement.rows = 2U;
    placement.preserve_aspect = 0;
    placement.halign = -1;
    placement.valign = -1;

    CHECK(vtable->Draw(ctx, (Image *)image, &placement) == TERMAGE_STATUS_OK);
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);
    CHECK(CaptureContainsCString(&capture, "a=T,f=100,t=f"));
    CHECK(!CaptureContainsCString(&capture, "t=d"));
    CHECK(CollectAllPayloads(&capture, &payload, &payloadSize) == 0);
    CHECK(B64Decode(payload, payloadSize, &encodedPath, &encodedPathSize) == 0);
    CHECK(encodedPathSize == strlen(path));
    CHECK(memcmp(encodedPath, path, encodedPathSize) == 0);
    free(encodedPath);
    encodedPath = NULL;
    free(payload);
    payload = NULL;

    /* Relative retained paths stay relative on the Image, but t=f payload is
     * absolute so Kitty resolves against its own cwd correctly. */
    CaptureClear(&capture);
    Buffer_Clear(&ctx->emitBuffer);
    CHECK(termage_image_load_png_file(context, relativePath, &relativeImage) ==
          TERMAGE_STATUS_OK);
    CHECK(((Image *)relativeImage)->sourcePath != NULL);
    CHECK(strcmp(((Image *)relativeImage)->sourcePath, relativePath) == 0);
    CHECK(vtable->Draw(ctx, (Image *)relativeImage, &placement) ==
          TERMAGE_STATUS_OK);
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);
    CHECK(CaptureContainsCString(&capture, "a=T,f=100,t=f"));
    CHECK(!CaptureContainsCString(&capture, "t=d"));
    CHECK(CollectAllPayloads(&capture, &payload, &payloadSize) == 0);
    CHECK(B64Decode(payload, payloadSize, &encodedPath, &encodedPathSize) == 0);
    CHECK(encodedPathSize == strlen(expectedAbsolute));
    CHECK(memcmp(encodedPath, expectedAbsolute, encodedPathSize) == 0);
    free(encodedPath);
    encodedPath = NULL;
    free(payload);
    payload = NULL;
    termage_image_destroy(relativeImage);
    relativeImage = NULL;
    CHECK(unlink(relativePath) == 0);
    relativeCreated = 0;

    /* Replacing the pathname with another valid PNG must not make Kitty read
     * content different from the retained bytes captured at load time. */
    descriptor = open(path, O_WRONLY | O_TRUNC);
    CHECK(descriptor >= 0);
    CHECK(WriteAll(descriptor, replacementPng.data, replacementPng.count) == 0);
    CHECK(close(descriptor) == 0);
    descriptor = -1;
    CaptureClear(&capture);
    Buffer_Clear(&ctx->emitBuffer);
    CHECK(vtable->Draw(ctx, (Image *)image, &placement) == TERMAGE_STATUS_OK);
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);
    CHECK(CaptureContainsCString(&capture, "a=T,f=100,s=8,v=6,t=d"));
    CHECK(!CaptureContainsCString(&capture, "t=f"));
    CHECK(CollectAllPayloads(&capture, &payload, &payloadSize) == 0);
    CHECK(B64Decode(payload, payloadSize, &encodedPath, &encodedPathSize) == 0);
    CHECK(encodedPathSize == sourceSize);
    CHECK(memcmp(encodedPath, source, sourceSize) == 0);
    free(encodedPath);
    encodedPath = NULL;
    free(payload);
    payload = NULL;

    /* SSH must not ask the terminal to open the local path. */
    CaptureClear(&capture);
    Buffer_Clear(&ctx->emitBuffer);
    setenv("SSH_TTY", "/dev/pts/termage-test", 1);
    CHECK(vtable->Draw(ctx, (Image *)image, &placement) == TERMAGE_STATUS_OK);
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);
    CHECK(CaptureContainsCString(&capture, "a=T,f=100"));
    CHECK(CaptureContainsCString(&capture, "s=8,v=6"));
    CHECK(CaptureContainsCString(&capture, "t=d"));
    CHECK(!CaptureContainsCString(&capture, "t=f"));
    unsetenv("SSH_TTY");

    /* A path race / deletion also falls back to the retained source bytes. */
    CaptureClear(&capture);
    Buffer_Clear(&ctx->emitBuffer);
    CHECK(unlink(path) == 0);
    CHECK(vtable->Draw(ctx, (Image *)image, &placement) == TERMAGE_STATUS_OK);
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);
    CHECK(CaptureContainsCString(&capture, "a=T,f=100"));
    CHECK(CaptureContainsCString(&capture, "s=8,v=6"));
    CHECK(CaptureContainsCString(&capture, "t=d"));
    CHECK(!CaptureContainsCString(&capture, "t=f"));

    termage_image_destroy(image);
    termage_context_destroy(context);
    free(source);
    Buffer_Destroy(&replacementPng);
    CaptureFree(&capture);
    if (relativeCreated != 0)
    {
        (void)unlink(relativePath);
    }
    FileTransportEnv_Restore(&savedEnv);
    return 0;
}

static int DrawRetainedPngFileOnce(const char *path, Capture *capture)
{
    termage_context *context = NULL;
    termage_image *image = NULL;
    termage_placement placement;
    Context *ctx;
    const BackendVTable *vtable;

    CaptureClear(capture);
    CHECK(SetupCtx(&context, capture) == 0);
    ctx = (Context *)context;
    vtable = KittyGraphics_GetVTable();
    CHECK(termage_image_load_png_file(context, path, &image) ==
          TERMAGE_STATUS_OK);

    memset(&placement, 0, sizeof placement);
    placement.cols = 4U;
    placement.rows = 2U;
    placement.preserve_aspect = 0;
    placement.halign = -1;
    placement.valign = -1;

    Buffer_Clear(&ctx->emitBuffer);
    CHECK(vtable->Draw(ctx, (Image *)image, &placement) == TERMAGE_STATUS_OK);
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);

    termage_image_destroy(image);
    termage_context_destroy(context);
    return 0;
}

static int TestFileTransportByHost(void)
{
    Capture capture;
    uint8_t *source = NULL;
    size_t sourceSize = 0U;
    char path[] = "/tmp/termage-kitty-host-XXXXXX";
    int descriptor = -1;
    int pathCreated = 0;
    FileTransportEnv savedEnv;

    FileTransportEnv_Capture(&savedEnv);
    AllowPngPath();
    FileTransportEnv_ClearMarkers();
    memset(&capture, 0, sizeof capture);
    CHECK(ReadGoldenPng(&source, &sourceSize) == 0);

    descriptor = mkstemp(path);
    CHECK(descriptor >= 0);
    CHECK(WriteAll(descriptor, source, sourceSize) == 0);
    CHECK(close(descriptor) == 0);
    descriptor = -1;
    pathCreated = 1;

    /* Kitty marker -> optimized local file transport. */
    FileTransportEnv_ClearMarkers();
    setenv("KITTY_WINDOW_ID", "1", 1);
    CHECK(DrawRetainedPngFileOnce(path, &capture) == 0);
    CHECK(CaptureContainsCString(&capture, "a=T,f=100,t=f"));
    CHECK(!CaptureContainsCString(&capture, "t=d"));

    /* Ghostty marker -> same optimized file transport. */
    FileTransportEnv_ClearMarkers();
    setenv("TERM_PROGRAM", "ghostty", 1);
    CHECK(DrawRetainedPngFileOnce(path, &capture) == 0);
    CHECK(CaptureContainsCString(&capture, "a=T,f=100,t=f"));
    CHECK(!CaptureContainsCString(&capture, "t=d"));

    /* Konsole must never emit t=f (inline retained PNG only). */
    FileTransportEnv_ClearMarkers();
    setenv("KONSOLE_VERSION", "230400", 1);
    CHECK(DrawRetainedPngFileOnce(path, &capture) == 0);
    CHECK(CaptureContainsCString(&capture, "a=T,f=100,s=8,v=6,t=d"));
    CHECK(!CaptureContainsCString(&capture, "t=f"));

    /* An empty Konsole marker is still a present marker and must override
     * Kitty's file transport claim. */
    FileTransportEnv_ClearMarkers();
    setenv("KITTY_WINDOW_ID", "1", 1);
    setenv("KONSOLE_VERSION", "", 1);
    CHECK(DrawRetainedPngFileOnce(path, &capture) == 0);
    CHECK(CaptureContainsCString(&capture, "a=T,f=100,s=8,v=6,t=d"));
    CHECK(!CaptureContainsCString(&capture, "t=f"));

    /* TERM_PROGRAM=konsole is an equivalent Konsole marker. */
    FileTransportEnv_ClearMarkers();
    setenv("TERM_PROGRAM", "konsole", 1);
    CHECK(DrawRetainedPngFileOnce(path, &capture) == 0);
    CHECK(CaptureContainsCString(&capture, "t=d"));
    CHECK(!CaptureContainsCString(&capture, "t=f"));

    /* Konsole takes precedence over Kitty markers. */
    FileTransportEnv_ClearMarkers();
    setenv("KITTY_WINDOW_ID", "1", 1);
    setenv("KONSOLE_VERSION", "230400", 1);
    CHECK(DrawRetainedPngFileOnce(path, &capture) == 0);
    CHECK(CaptureContainsCString(&capture, "t=d"));
    CHECK(!CaptureContainsCString(&capture, "t=f"));

    /* Unknown host: safest default is inline data, never t=f. */
    FileTransportEnv_ClearMarkers();
    CHECK(DrawRetainedPngFileOnce(path, &capture) == 0);
    CHECK(CaptureContainsCString(&capture, "a=T,f=100,s=8,v=6,t=d"));
    CHECK(!CaptureContainsCString(&capture, "t=f"));

    free(source);
    CaptureFree(&capture);
    if (pathCreated != 0)
    {
        (void)unlink(path);
    }
    FileTransportEnv_Restore(&savedEnv);
    return 0;
}

static int TestTwoContextTeardownIsolation(void)
{
    termage_context *first = NULL;
    termage_context *second = NULL;
    termage_image *firstImage = NULL;
    termage_image *secondImage = NULL;
    termage_placement placement;
    Capture capture;
    Context *secondRaw;
    size_t beforeSecondDestroy;
    uint8_t pixel[4] = {20U, 40U, 60U, 128U};

    ForceRawPath();
    memset(&capture, 0, sizeof capture);
    CHECK(SetupCtx(&first, &capture) == 0);
    CHECK(SetupCtx(&second, &capture) == 0);
    secondRaw = (Context *)second;
    /* Keep the two context-owned namespaces visibly distinct for the
     * regression while retaining the per-context allocator contract. */
    secondRaw->nextKittyGraphicsId = 2U;

    memset(&placement, 0, sizeof placement);
    placement.cols = 1U;
    placement.rows = 1U;
    placement.preserve_aspect = 0;
    placement.halign = -1;
    placement.valign = -1;
    CHECK(termage_image_create_rgba(first, pixel, 1U, 1U, 4U, &firstImage) ==
          TERMAGE_STATUS_OK);
    CHECK(termage_image_create_rgba(second, pixel, 1U, 1U, 4U, &secondImage) ==
          TERMAGE_STATUS_OK);
    CHECK(termage_draw(first, firstImage, &placement) == TERMAGE_STATUS_OK);
    CHECK(termage_flush(first) == TERMAGE_STATUS_OK);
    CHECK(termage_draw(second, secondImage, &placement) == TERMAGE_STATUS_OK);
    CHECK(termage_flush(second) == TERMAGE_STATUS_OK);
    CHECK(CaptureContainsCString(&capture, "i=1"));
    CHECK(CaptureContainsCString(&capture, "i=2"));

    beforeSecondDestroy = capture.count;
    termage_context_destroy(second);
    CHECK(capture.count > beforeSecondDestroy);
    CHECK(CaptureContainsFrom(&capture, beforeSecondDestroy, "a=d,d=i,i=2"));
    CHECK(!CaptureContainsCString(&capture, "a=d,d=a"));

    /* The first context remains live and cleans only its own id later. */
    termage_context_destroy(first);
    CHECK(CaptureContainsCString(&capture, "a=d,d=i,i=1"));
    CHECK(!CaptureContainsCString(&capture, "a=d,d=a"));
    termage_image_destroy(firstImage);
    termage_image_destroy(secondImage);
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
    /* U+030D (hex digit 1), U+0305 (hex digit 0): row 0x10, column 0. */
    const uint8_t largeCoordinate[10] = {
        0xF4u, 0x8Eu, 0xBBu, 0xAEu, 0xCCu, 0x8Du, 0xCCu, 0x85u,
        0xCCu, 0x85u};

    ForceRawPath();
    CHECK(SetupCtx(&context, &capture) == 0);
    ctx = (Context *)context;
    ctx->tmuxWrap = true;

    status = termage_image_create_rgba(context, pixels, 1, 1, 4, &image);
    CHECK(status == TERMAGE_STATUS_OK);

    memset(&placement, 0, sizeof placement);
    placement.cols = 17;
    placement.rows = 17;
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
    CHECK(CaptureContains(&capture, largeCoordinate, sizeof largeCoordinate));
    /* U=1 placeholders begin at the caller's current cursor. Alignment
     * offsets must not be turned into an absolute CUP prefix. */
    CHECK(!CaptureContainsCString(&capture, "\x1b[1;1H"));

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
    /* Plan 130 capability record (internal). */
    CHECK(backend->capabilities.kittyGraphicsBasic);
    CHECK(backend->capabilities.kittyGraphicsAnimation);
    CHECK(backend->capabilities.kittyGraphicsPartialFrames);
    CHECK(backend->capabilities.kittyGraphicsFileTransport);
    CHECK(backend->capabilities.truecolor);
    CHECK(backend->capabilities.kittyComposition);
    CHECK(backend->capabilities.kittyPlacementIds);
    CHECK(!backend->capabilities.kittySharedMemory);
    CHECK(backend->capabilities.kittyZlib);
    return 0;
}

static int TestQuietDefaultAndVerbose(void)
{
    termage_context *context = NULL;
    Capture capture;
    const BackendVTable *vtable;
    Context *ctx;
    FileTransportEnv savedEnv;

    FileTransportEnv_Capture(&savedEnv);
    ForceRawPath();
    CHECK(SetupCtx(&context, &capture) == 0);
    vtable = KittyGraphics_GetVTable();
    ctx = (Context *)context;

    /* Empty ownership set: no protocol-wide delete is emitted. */
    CHECK(vtable->DeleteAll(ctx) == TERMAGE_STATUS_OK);
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);
    CHECK(capture.count == 0);

    CaptureClear(&capture);
    Buffer_Clear(&ctx->emitBuffer);
    CHECK(Context_KittyGraphics_RegisterId(ctx, 1U, NULL) ==
          TERMAGE_STATUS_OK);
    unsetenv("TERMAGE_KITTY_GRAPHICS_VERBOSE");
    CHECK(vtable->DeleteAll(ctx) == TERMAGE_STATUS_OK);
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);
    CHECK(CaptureContainsCString(&capture, "a=d,d=i,i=1,q=2"));

    CaptureClear(&capture);
    Buffer_Clear(&ctx->emitBuffer);
    CHECK(Context_KittyGraphics_RegisterId(ctx, 2U, NULL) ==
          TERMAGE_STATUS_OK);
    setenv("TERMAGE_KITTY_GRAPHICS_VERBOSE", "1", 1);
    CHECK(vtable->DeleteAll(ctx) == TERMAGE_STATUS_OK);
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);
    CHECK(CaptureContainsCString(&capture, "a=d,d=i,i=2,q=0"));

    FileTransportEnv_Restore(&savedEnv);
    termage_context_destroy(context);
    CaptureFree(&capture);
    return 0;
}

static int TestStreamingSessionImageLifetime(void)
{
    termage_context *context = NULL;
    termage_animation *animation = NULL;
    termage_placement placement;
    Capture capture;
    Context *ctx;
    Animation *internal;
    Image *sessionImage;
    uint8_t first[4] = {255U, 0U, 0U, 255U};
    uint8_t second[4] = {0U, 0U, 255U, 255U};
    uint64_t nextDue = 0U;
    uint32_t imageId;

    ForceRawPath();
    CHECK(SetupCtx(&context, &capture) == 0);
    ctx = (Context *)context;
    CHECK(termage_animation_create(context, &animation) == TERMAGE_STATUS_OK);
    CHECK(termage_animation_push_frame_copy(
              animation, &(termage_frame_view){
                             .struct_size = sizeof(termage_frame_view),
                             .version = TERMAGE_FRAME_VIEW_VERSION,
                             .planes = {first, NULL, NULL, NULL},
                             .strides = {4, 0, 0, 0},
                             .width = 1,
                             .height = 1,
                             .plane_count = 1,
                             .format = TERMAGE_PIXFMT_RGBA32},
              0U, 10000000U) == TERMAGE_STATUS_OK);
    CHECK(termage_animation_push_frame_copy(
              animation, &(termage_frame_view){
                             .struct_size = sizeof(termage_frame_view),
                             .version = TERMAGE_FRAME_VIEW_VERSION,
                             .planes = {second, NULL, NULL, NULL},
                             .strides = {4, 0, 0, 0},
                             .width = 1,
                             .height = 1,
                             .plane_count = 1,
                             .format = TERMAGE_PIXFMT_RGBA32},
              10000000U, 10000000U) == TERMAGE_STATUS_OK);

    memset(&placement, 0, sizeof placement);
    placement.cols = 1U;
    placement.rows = 1U;
    placement.preserve_aspect = 0;
    placement.halign = -1;
    placement.valign = -1;
    CHECK(termage_animation_play(animation, &placement, 0U, &nextDue) ==
          TERMAGE_STATUS_OK);

    internal = (Animation *)animation;
    CHECK(internal->renderer != NULL);
    sessionImage = internal->renderer->sessionImage;
    CHECK(sessionImage != NULL);
    CHECK(internal->renderer->kittyImageId != 0U);
    CHECK(ctx->kittyGraphicsLiveCount == 1U);
    CHECK(Context_KittyGraphics_HasId(ctx, internal->renderer->kittyImageId));
    imageId = internal->renderer->kittyImageId;
    CHECK(imageId != 0U);

    CHECK(termage_animation_tick(animation, nextDue, &nextDue) ==
          TERMAGE_STATUS_OK);
    CHECK(ctx->kittyGraphicsLiveCount == 1U);
    CHECK(internal->renderer->kittyImageId == imageId);
    CHECK(Context_KittyGraphics_HasId(ctx, imageId));

    CHECK(termage_animation_stop(animation) == TERMAGE_STATUS_OK);
    CHECK(ctx->kittyGraphicsLiveCount == 0U);
    CHECK(internal->renderer->sessionImage == NULL);
    CHECK(internal->renderer->kittyImageId == 0U);
    CHECK(CaptureContainsCString(&capture, "a=d,d=i,i=1,q=2"));

    termage_animation_destroy(animation);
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

    if (TestOversizedRetainedPng() != 0)
    {
        return 1;
    }

    if (TestLocalFilePathAndFallbacks() != 0)
    {
        return 1;
    }

    if (TestFileTransportByHost() != 0)
    {
        return 1;
    }

    if (TestTwoContextTeardownIsolation() != 0)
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

    if (TestStreamingSessionImageLifetime() != 0)
    {
        return 1;
    }

    return 0;
}
