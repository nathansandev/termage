#include "core.h"
#include "geometry.h"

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

static size_t CaptureCountByte(const Capture *capture, uint8_t byte)
{
    size_t count = 0;
    size_t index;

    for (index = 0; index < capture->count; ++index)
    {
        if (capture->data[index] == byte)
        {
            count += 1U;
        }
    }

    return count;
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

static int TestDrawEmits(void)
{
    termage_config config;
    termage_context *context = NULL;
    termage_image *image = NULL;
    termage_placement placement;
    Capture capture;
    const BackendVTable *vtable;
    Context *ctx;
    Image *img;
    termage_status status;
    /* 4x2 RGBA: two cell-rows of distinct colors after halfblock sample.
     * Placement cols=4 rows=2 with default cell 8x16 → sample 32x4.
     * Use a small image; halfblock scales it. Four horizontal color bands. */
    uint8_t pixels[4 * 2 * 4];
    uint32_t i;
    const uint8_t halfUtf8[3] = {0xE2u, 0x96u, 0x80u};

    memset(&capture, 0, sizeof capture);
    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.write_fn = CaptureWrite;
    config.write_user_data = &capture;
    config.protocol_override = (int)TERMAGE_PROTOCOL_HALFBLOCK;
    config.color_depth_hint = 24;
    config.background_rgba = 0xFF000000u;

    CHECK(termage_context_create(&context, &config) == TERMAGE_STATUS_OK);

    /* Top row: pure red; bottom row: pure green. */
    for (i = 0U; i < 4U; ++i)
    {
        pixels[i * 4U + 0U] = 255;
        pixels[i * 4U + 1U] = 0;
        pixels[i * 4U + 2U] = 0;
        pixels[i * 4U + 3U] = 255;
        pixels[16U + i * 4U + 0U] = 0;
        pixels[16U + i * 4U + 1U] = 255;
        pixels[16U + i * 4U + 2U] = 0;
        pixels[16U + i * 4U + 3U] = 255;
    }

    status = termage_image_create_rgba(context, pixels, 4, 2, 16, &image);
    CHECK(status == TERMAGE_STATUS_OK);

    memset(&placement, 0, sizeof placement);
    placement.cols = 4;
    placement.rows = 2;
    placement.preserve_aspect = 0; /* fill exactly */
    placement.halign = -1;
    placement.valign = -1;

    /* Registry may still return stubs for HALFBLOCK until it is wired to
     * Halfblock_GetVTable. Exercise the real backend via the vtable entry
     * point, then flush through the public context path. */
    vtable = Halfblock_GetVTable();
    CHECK(vtable != NULL);
    CHECK(vtable->protocol == TERMAGE_PROTOCOL_HALFBLOCK);
    CHECK(vtable->Draw != NULL);

    ctx = (Context *)context;
    img = (Image *)image;
    status = vtable->Draw(ctx, img, &placement);
    CHECK(status == TERMAGE_STATUS_OK);

    status = termage_flush(context);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(capture.count > 0);

    /* Cursor-relative draw: no absolute CUP home (must not overwrite content). */
    CHECK(!CaptureContainsCString(&capture, "\x1b[1;1H"));
    CHECK(!CaptureContainsCString(&capture, "\x1b[3;1H"));

    /* Truecolor SGR with red foreground (upper half of first cell row). */
    CHECK(CaptureContainsCString(&capture, "38;2;255;0;0"));

    /* Half-block glyph UTF-8. */
    CHECK(CaptureContains(&capture, halfUtf8, sizeof halfUtf8));

    /* Every cell row ends with SGR reset + newline. Reset-before-LF prevents
     * BCE bleed (bg color filling to the right margin). No CUD/CUB. */
    CHECK(CaptureCountByte(&capture, (uint8_t)'\n') == 2U);
    CHECK(!CaptureContainsCString(&capture, "\x1b[1B"));
    CHECK(!CaptureContainsCString(&capture, "\x1b[4D"));
    CHECK(CaptureContainsCString(&capture, "\x1b[0m\n"));

    CaptureClear(&capture);
    termage_image_destroy(image);
    image = NULL;
    termage_context_destroy(context);
    context = NULL;
    CaptureFree(&capture);
    return 0;
}

static int TestDrawNullImage(void)
{
    termage_config config;
    termage_context *context = NULL;
    Capture capture;
    termage_status status;

    memset(&capture, 0, sizeof capture);
    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.write_fn = CaptureWrite;
    config.write_user_data = &capture;
    config.protocol_override = (int)TERMAGE_PROTOCOL_HALFBLOCK;

    CHECK(termage_context_create(&context, &config) == TERMAGE_STATUS_OK);

    status = termage_draw(context, NULL, NULL);
    CHECK(status == TERMAGE_STATUS_INVALID_ARGUMENT);
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);
    CHECK(capture.count == 0);

    termage_context_destroy(context);
    CaptureFree(&capture);
    return 0;
}

static int TestClearRegion(void)
{
    termage_config config;
    termage_context *context = NULL;
    Capture capture;
    const BackendVTable *vtable;
    Context *ctx;
    termage_status status;

    memset(&capture, 0, sizeof capture);
    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.write_fn = CaptureWrite;
    config.write_user_data = &capture;
    config.protocol_override = (int)TERMAGE_PROTOCOL_HALFBLOCK;

    CHECK(termage_context_create(&context, &config) == TERMAGE_STATUS_OK);

    vtable = Halfblock_GetVTable();
    ctx = (Context *)context;
    status = vtable->ClearRegion(ctx, 5, 3, 10, 2);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);

    /* Row 3 and 4, col 5, ECH 10 */
    CHECK(CaptureContainsCString(&capture, "\x1b[3;5H"));
    CHECK(CaptureContainsCString(&capture, "\x1b[10X"));
    CHECK(CaptureContainsCString(&capture, "\x1b[4;5H"));

    CaptureClear(&capture);
    status = vtable->ClearScreen(ctx);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);
    CHECK(CaptureContainsCString(&capture, "\x1b[2J"));
    CHECK(CaptureContainsCString(&capture, "\x1b[H"));

    status = vtable->DeleteAll(ctx);
    CHECK(status == TERMAGE_STATUS_OK);

    termage_context_destroy(context);
    CaptureFree(&capture);
    return 0;
}

int main(void)
{
    if (TestDrawEmits() != 0)
    {
        return 1;
    }

    if (TestDrawNullImage() != 0)
    {
        return 1;
    }

    if (TestClearRegion() != 0)
    {
        return 1;
    }

    return 0;
}
