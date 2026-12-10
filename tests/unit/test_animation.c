#include "codec/codec.h"
#include "detect/probe.h"

#include <stdint.h>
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
    int failOnCall;
    int failedCalls;
} Capture;

static int CaptureWrite(void *userData, const void *data, size_t size)
{
    Capture *capture = userData;
    uint8_t *grown;

    capture->calls += 1;
    if (capture->failOnCall == capture->calls)
    {
        capture->failedCalls += 1;
        return 1;
    }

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

    return 0;
}

static int CaptureContainsCString(const Capture *capture, const char *text)
{
    size_t needle = strlen(text);
    size_t i;

    if (needle == 0 || needle > capture->count)
    {
        return 0;
    }

    for (i = 0; i + needle <= capture->count; ++i)
    {
        if (memcmp(capture->data + i, text, needle) == 0)
        {
            return 1;
        }
    }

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
    memset(capture, 0, sizeof *capture);
}

static size_t CaptureCountCString(const Capture *capture, const char *text)
{
    size_t needle = strlen(text);
    size_t i;
    size_t count = 0U;

    if (needle == 0U || needle > capture->count)
    {
        return 0U;
    }

    for (i = 0U; i + needle <= capture->count; ++i)
    {
        if (memcmp(capture->data + i, text, needle) == 0)
        {
            count += 1U;
        }
    }

    return count;
}

static void Test_FillRgba2x2(uint8_t *pixels, uint8_t r, uint8_t g, uint8_t b)
{
    int i;

    for (i = 0; i < 4; ++i)
    {
        pixels[(size_t)i * 4U + 0U] = r;
        pixels[(size_t)i * 4U + 1U] = g;
        pixels[(size_t)i * 4U + 2U] = b;
        pixels[(size_t)i * 4U + 3U] = 255U;
    }
}

static termage_frame_view Test_ViewRgba2x2(uint8_t *pixels)
{
    termage_frame_view view = TERMAGE_FRAME_VIEW_INIT;

    view.planes[0] = pixels;
    view.strides[0] = 8;
    view.width = 2;
    view.height = 2;
    view.plane_count = 1;
    view.format = TERMAGE_PIXFMT_RGBA32;
    return view;
}

static const char *const k_gifPrefixes[] = {
    "tests/fixtures/gif/",
    "../tests/fixtures/gif/",
    "../../tests/fixtures/gif/",
};

static const char *const k_webpPrefixes[] = {
    "tests/fixtures/webp/",
    "../tests/fixtures/webp/",
    "../../tests/fixtures/webp/",
};

static termage_status Test_ReadPath(const char *const *prefixes, size_t n,
                                    const char *name, uint8_t **data,
                                    size_t *size)
{
    char path[256];
    size_t i;

    for (i = 0; i < n; ++i)
    {
        int length = snprintf(path, sizeof path, "%s%s", prefixes[i], name);
        termage_status status;

        if (length < 0 || (size_t)length >= sizeof path)
        {
            return TERMAGE_STATUS_IO;
        }

        status = File_Read(path, data, size);

        if (status == TERMAGE_STATUS_OK)
        {
            return status;
        }
    }

    return TERMAGE_STATUS_IO;
}

static int Test_GifMultiFrame(void)
{
    uint8_t *data = NULL;
    size_t size = 0;
    termage_animation *anim = NULL;
    uint32_t count = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t delay = 0;
    const uint8_t *pixels = NULL;
    uint32_t stride = 0;
    termage_status status;

    status = Test_ReadPath(k_gifPrefixes,
                           sizeof k_gifPrefixes / sizeof k_gifPrefixes[0],
                           "animated.gif", &data, &size);
    CHECK(status == TERMAGE_STATUS_OK);

    status = termage_animation_load_gif(NULL, data, size, &anim);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(anim != NULL);
    CHECK(termage_animation_get_frame_count(anim, &count) == TERMAGE_STATUS_OK);
    CHECK(count == 3u);
    CHECK(termage_animation_get_size(anim, &width, &height) ==
          TERMAGE_STATUS_OK);
    CHECK(width == 4u && height == 4u);

    CHECK(termage_animation_get_frame_delay(anim, 0, &delay) ==
          TERMAGE_STATUS_OK);
    CHECK(delay == 100u);
    CHECK(termage_animation_get_frame_delay(anim, 1, &delay) ==
          TERMAGE_STATUS_OK);
    CHECK(delay == 200u);
    CHECK(termage_animation_get_frame_delay(anim, 2, &delay) ==
          TERMAGE_STATUS_OK);
    CHECK(delay == 300u);

    /* Frame 0: full red */
    CHECK(termage_animation_get_frame_pixels(anim, 0, &pixels, &stride) ==
          TERMAGE_STATUS_OK);
    CHECK(stride == 16u);
    CHECK(pixels[0] == 255 && pixels[1] == 0 && pixels[2] == 0 &&
          pixels[3] == 255);

    /* Frame 1: blue TL after disposal-2 cleared canvas to bg black */
    CHECK(termage_animation_get_frame_pixels(anim, 1, &pixels, &stride) ==
          TERMAGE_STATUS_OK);
    CHECK(pixels[0] == 0 && pixels[1] == 0 && pixels[2] == 255 &&
          pixels[3] == 255);
    /* pixel (2,0) should be background black opaque */
    CHECK(pixels[2 * 4] == 0 && pixels[2 * 4 + 1] == 0 &&
          pixels[2 * 4 + 2] == 0 && pixels[2 * 4 + 3] == 255);

    /* Frame 2: green BR on black (frame1 rect restored to bg) */
    CHECK(termage_animation_get_frame_pixels(anim, 2, &pixels, &stride) ==
          TERMAGE_STATUS_OK);
    {
        const uint8_t *br = pixels + ((size_t)3 * 4u + 3u) * 4u;
        const uint8_t *tl = pixels;

        CHECK(br[0] == 0 && br[1] == 255 && br[2] == 0 && br[3] == 255);
        CHECK(tl[0] == 0 && tl[1] == 0 && tl[2] == 0 && tl[3] == 255);
    }

    termage_animation_destroy(anim);
    free(data);
    return 0;
}

static int Test_GifDisposal3(void)
{
    uint8_t *data = NULL;
    size_t size = 0;
    termage_animation *anim = NULL;
    uint32_t count = 0;
    const uint8_t *pixels = NULL;
    uint32_t stride = 0;
    termage_status status;

    status = Test_ReadPath(k_gifPrefixes,
                           sizeof k_gifPrefixes / sizeof k_gifPrefixes[0],
                           "animated_disposal3.gif", &data, &size);
    CHECK(status == TERMAGE_STATUS_OK);

    status = termage_animation_load_gif(NULL, data, size, &anim);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(termage_animation_get_frame_count(anim, &count) == TERMAGE_STATUS_OK);
    CHECK(count == 3u);

    /* Frame 1 is full blue */
    CHECK(termage_animation_get_frame_pixels(anim, 1, &pixels, &stride) ==
          TERMAGE_STATUS_OK);
    CHECK(pixels[0] == 0 && pixels[2] == 255);

    /* Frame 2 restores previous (red) then green at (0,0) */
    CHECK(termage_animation_get_frame_pixels(anim, 2, &pixels, &stride) ==
          TERMAGE_STATUS_OK);
    CHECK(pixels[0] == 0 && pixels[1] == 255 && pixels[2] == 0); /* green */
    /* neighbor should be red from restored previous */
    CHECK(pixels[4] == 255 && pixels[5] == 0 && pixels[6] == 0);

    termage_animation_destroy(anim);
    free(data);
    return 0;
}

static int Test_WebpAnim(void)
{
    uint8_t *data = NULL;
    size_t size = 0;
    termage_animation *anim = NULL;
    uint32_t count = 0;
    uint32_t delay = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    const uint8_t *pixels = NULL;
    uint32_t stride = 0;
    termage_status status;

    status = Test_ReadPath(k_webpPrefixes,
                           sizeof k_webpPrefixes / sizeof k_webpPrefixes[0],
                           "animated.webp", &data, &size);
    CHECK(status == TERMAGE_STATUS_OK);

    status = termage_animation_load_webp(NULL, data, size, &anim);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(termage_animation_get_frame_count(anim, &count) == TERMAGE_STATUS_OK);
    CHECK(count == 3u);
    CHECK(termage_animation_get_size(anim, &width, &height) ==
          TERMAGE_STATUS_OK);
    CHECK(width == 4u && height == 4u);

    /* WebP timestamps are cumulative; first frame delay may be 0 → normalized
     * to 100, or the authored first duration depending on encoder. Accept
     * either 50 (if first timestamp is 50) or 100 (if 0 normalized). */
    CHECK(termage_animation_get_frame_delay(anim, 0, &delay) ==
          TERMAGE_STATUS_OK);
    CHECK(delay == 50u || delay == 100u);
    CHECK(termage_animation_get_frame_delay(anim, 1, &delay) ==
          TERMAGE_STATUS_OK);
    CHECK(delay == 50u || delay == 100u);
    CHECK(termage_animation_get_frame_delay(anim, 2, &delay) ==
          TERMAGE_STATUS_OK);
    CHECK(delay == 50u || delay == 150u);

    CHECK(termage_animation_get_frame_pixels(anim, 0, &pixels, &stride) ==
          TERMAGE_STATUS_OK);
    CHECK(pixels[0] == 255 && pixels[1] == 0 && pixels[2] == 0);
    CHECK(termage_animation_get_frame_pixels(anim, 1, &pixels, &stride) ==
          TERMAGE_STATUS_OK);
    CHECK(pixels[0] == 0 && pixels[2] == 255);
    CHECK(termage_animation_get_frame_pixels(anim, 2, &pixels, &stride) ==
          TERMAGE_STATUS_OK);
    CHECK(pixels[1] == 255);

    termage_animation_destroy(anim);
    free(data);
    return 0;
}

static int Test_HostLoopVirtualClock(void)
{
    termage_context *ctx = NULL;
    termage_animation *anim = NULL;
    termage_config config;
    Capture capture;
    termage_status status;
    uint64_t nextDue = 0;
    uint8_t red[4] = {255, 0, 0, 255};
    uint8_t blue[4] = {0, 0, 255, 255};
    uint8_t green[4] = {0, 255, 0, 255};
    Animation *internal;
    uint32_t redraws;

    memset(&capture, 0, sizeof capture);
    memset(&config, 0, sizeof config);
    config.write_fn = CaptureWrite;
    config.write_user_data = &capture;
    config.protocol_override = (int)TERMAGE_PROTOCOL_HALFBLOCK;
    config.write_fd = -1;

    status = termage_context_create(&ctx, &config);
    CHECK(status == TERMAGE_STATUS_OK);

    status = termage_animation_create(ctx, &anim);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(termage_animation_feed_frame(anim, red, 1, 1, 4, 10) ==
          TERMAGE_STATUS_OK);
    CHECK(termage_animation_feed_frame(anim, blue, 1, 1, 4, 10) ==
          TERMAGE_STATUS_OK);
    CHECK(termage_animation_feed_frame(anim, green, 1, 1, 4, 10) ==
          TERMAGE_STATUS_OK);
    CHECK(termage_animation_set_loop(anim, 1) == TERMAGE_STATUS_OK);

    status = termage_animation_play(anim, NULL, 1000, &nextDue);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(nextDue == 1010);

    internal = (Animation *)anim;
    redraws = internal->redrawCount;
    CHECK(redraws == 1u);

    /* On-time tick advances one frame */
    status = termage_animation_tick(anim, 1010, &nextDue);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(internal->redrawCount == 2u);
    CHECK(nextDue == 1020);

    /* Burst of late ticks: skip-late, at most one redraw per tick */
    status = termage_animation_tick(anim, 5000, &nextDue);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(internal->redrawCount <= 3u);

    /* 100 late ticks must not grow unbounded redraws */
    {
        uint32_t before = internal->redrawCount;
        int i;

        for (i = 0; i < 100; ++i)
        {
            status = termage_animation_tick(anim, 10000 + (uint64_t)i * 1000u,
                                            &nextDue);
            CHECK(status == TERMAGE_STATUS_OK);
        }

        /* Finite loop already finished or redraws stayed bounded */
        CHECK(internal->redrawCount <= before + 100u);
    }

    CHECK(termage_animation_stop(anim) == TERMAGE_STATUS_OK);
    termage_animation_destroy(anim);
    termage_context_destroy(ctx);
    CaptureFree(&capture);
    return 0;
}

static int Test_HostLoopNearUint64Max(void)
{
    termage_context *ctx = NULL;
    termage_animation *anim = NULL;
    termage_config config;
    Capture capture;
    termage_status status;
    uint64_t nextDue = 0;
    uint8_t red[4] = {255, 0, 0, 255};
    uint8_t blue[4] = {0, 0, 255, 255};
    Animation *internal;

    memset(&capture, 0, sizeof capture);
    memset(&config, 0, sizeof config);
    config.write_fn = CaptureWrite;
    config.write_user_data = &capture;
    config.protocol_override = (int)TERMAGE_PROTOCOL_HALFBLOCK;
    config.write_fd = -1;

    status = termage_context_create(&ctx, &config);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(termage_animation_create(ctx, &anim) == TERMAGE_STATUS_OK);
    CHECK(termage_animation_feed_frame(anim, red, 1, 1, 4, 10) ==
          TERMAGE_STATUS_OK);
    CHECK(termage_animation_feed_frame(anim, blue, 1, 1, 4, 10) ==
          TERMAGE_STATUS_OK);
    CHECK(termage_animation_set_loop(anim, 0) == TERMAGE_STATUS_OK);

    status = termage_animation_play(anim, NULL, UINT64_MAX - 5u, &nextDue);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(nextDue == UINT64_MAX);

    internal = (Animation *)anim;
    CHECK(internal->playing);
    CHECK(termage_animation_tick(anim, UINT64_MAX, &nextDue) ==
          TERMAGE_STATUS_OK);
    CHECK(internal->playing);
    CHECK(nextDue == UINT64_MAX);
    CHECK(internal->redrawCount == 2u);

    termage_animation_destroy(anim);
    termage_context_destroy(ctx);
    CaptureFree(&capture);
    return 0;
}

static int Test_KittyGraphicsProtocolAnimControl(void)
{
    termage_context *ctx = NULL;
    termage_animation *anim = NULL;
    termage_config config;
    Capture capture;
    termage_status status;
    uint64_t nextDue = 0;
    uint8_t red[16];
    uint8_t blue[16];
    int i;

    memset(&capture, 0, sizeof capture);
    memset(&config, 0, sizeof config);
    config.write_fn = CaptureWrite;
    config.write_user_data = &capture;
    config.protocol_override = (int)TERMAGE_PROTOCOL_KITTY_GRAPHICS;
    config.write_fd = -1;

    for (i = 0; i < 16; ++i)
    {
        red[i] = (i % 4 == 0) ? 255 : (i % 4 == 3) ? 255 : 0;
        blue[i] = (i % 4 == 2) ? 255 : (i % 4 == 3) ? 255 : 0;
    }

    /* solid red / blue 2x2 */
    for (i = 0; i < 4; ++i)
    {
        red[i * 4 + 0] = 255;
        red[i * 4 + 1] = 0;
        red[i * 4 + 2] = 0;
        red[i * 4 + 3] = 255;
        blue[i * 4 + 0] = 0;
        blue[i * 4 + 1] = 0;
        blue[i * 4 + 2] = 255;
        blue[i * 4 + 3] = 255;
    }

    status = termage_context_create(&ctx, &config);
    CHECK(status == TERMAGE_STATUS_OK);
    {
        Context *raw = (Context *)ctx;

        raw->metrics.cell_width_px = 8;
        raw->metrics.cell_height_px = 16;
        raw->metrics.grid_cols = 80;
        raw->metrics.grid_rows = 24;
        raw->metricsExact = true;
    }

    status = termage_animation_create(ctx, &anim);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(termage_animation_feed_frame(anim, red, 2, 2, 8, 40) ==
          TERMAGE_STATUS_OK);
    CHECK(termage_animation_feed_frame(anim, blue, 2, 2, 8, 80) ==
          TERMAGE_STATUS_OK);
    CHECK(termage_animation_feed_frame(anim, red, 2, 2, 8, 40) ==
          TERMAGE_STATUS_OK);
    CHECK(termage_animation_set_loop(anim, 0) == TERMAGE_STATUS_OK);

    CaptureClear(&capture);
    status = termage_animation_play(anim, NULL, 0, &nextDue);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(nextDue == 0); /* terminal-driven */

    /* Root transmit */
    CHECK(CaptureContainsCString(&capture, "a=T,f=24"));
    /* Frame transmit */
    CHECK(CaptureContainsCString(&capture, "a=f,f=24"));
    /* Root gap control */
    CHECK(CaptureContainsCString(&capture, "a=a,i="));
    CHECK(CaptureContainsCString(&capture, ",r=1,z=40"));
    /* Start animation s=3, infinite v=1 */
    CHECK(CaptureContainsCString(&capture, ",s=3,v=1"));

    CHECK(((Animation *)anim)->renderer != NULL);
    CHECK(((Animation *)anim)->renderer->kittyImageId != 0U);
    CHECK(((Animation *)anim)->renderer->kittyImageId ==
          ((Animation *)anim)->kittyGraphicsImageId);

    CaptureClear(&capture);
    CHECK(termage_animation_stop(anim) == TERMAGE_STATUS_OK);
    CHECK(CaptureContainsCString(&capture, ",s=1"));
    CHECK(CaptureContainsCString(&capture, "a=d,d=i"));

    CaptureClear(&capture);
    termage_animation_destroy(anim);
    /* Session Stop already deleted the image; destroy must not emit a=d. */
    CHECK(!CaptureContainsCString(&capture, "a=d,d=i"));

    termage_context_destroy(ctx);
    CaptureFree(&capture);
    return 0;
}

static int Test_KittyGraphicsBasicOnlyNoAnimControl(void)
{
    termage_context *ctx = NULL;
    termage_animation *anim = NULL;
    termage_config config;
    Capture capture;
    termage_status status;
    uint64_t nextDue = 0;
    uint8_t red[16];
    uint8_t blue[16];
    Animation *internal;

    memset(&capture, 0, sizeof capture);
    memset(&config, 0, sizeof config);
    config.write_fn = CaptureWrite;
    config.write_user_data = &capture;
    config.protocol_override = (int)TERMAGE_PROTOCOL_KITTY_GRAPHICS;
    config.write_fd = -1;

    Test_FillRgba2x2(red, 255U, 0U, 0U);
    Test_FillRgba2x2(blue, 0U, 0U, 255U);

    status = termage_context_create(&ctx, &config);
    CHECK(status == TERMAGE_STATUS_OK);
    {
        Context *raw = (Context *)ctx;

        raw->metrics.cell_width_px = 8;
        raw->metrics.cell_height_px = 16;
        raw->metrics.grid_cols = 80;
        raw->metrics.grid_rows = 24;
        raw->metricsExact = true;
        /* Verified still-image probe without animation: strategy D. */
        raw->probeResolvedMask = PROBE_RESOLVED_KITTY_GRAPHICS;
    }

    status = termage_animation_create(ctx, &anim);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(termage_animation_feed_frame(anim, red, 2, 2, 8, 40) ==
          TERMAGE_STATUS_OK);
    CHECK(termage_animation_feed_frame(anim, blue, 2, 2, 8, 40) ==
          TERMAGE_STATUS_OK);
    CHECK(termage_animation_set_loop(anim, 0) == TERMAGE_STATUS_OK);

    CaptureClear(&capture);
    status = termage_animation_play(anim, NULL, 0, &nextDue);
    CHECK(status == TERMAGE_STATUS_OK);
    internal = (Animation *)anim;
    CHECK(nextDue != 0);
    CHECK(!internal->terminalDriven);
    CHECK(!CaptureContainsCString(&capture, "a=f,"));
    CHECK(!CaptureContainsCString(&capture, "a=a,"));

    CaptureClear(&capture);
    CHECK(termage_animation_tick(anim, nextDue, &nextDue) == TERMAGE_STATUS_OK);
    CHECK(internal->redrawCount >= 2U);
    CHECK(!CaptureContainsCString(&capture, "a=f,"));
    CHECK(!CaptureContainsCString(&capture, "a=a,"));

    CHECK(termage_animation_stop(anim) == TERMAGE_STATUS_OK);
    termage_animation_destroy(anim);
    termage_context_destroy(ctx);
    CaptureFree(&capture);
    return 0;
}

static int Test_KittyGraphicsLiveRootEdit(void)
{
    termage_context *ctx = NULL;
    termage_animation *anim = NULL;
    termage_config config;
    Capture capture;
    termage_status status;
    uint64_t nextDue = 0;
    uint8_t red[16];
    uint8_t blue[16];
    Animation *internal;
    Context *raw;
    uint32_t imageId;
    uint32_t i;
    termage_frame_view view;

    memset(&capture, 0, sizeof capture);
    memset(&config, 0, sizeof config);
    config.write_fn = CaptureWrite;
    config.write_user_data = &capture;
    config.protocol_override = (int)TERMAGE_PROTOCOL_KITTY_GRAPHICS;
    config.write_fd = -1;

    Test_FillRgba2x2(red, 255U, 0U, 0U);
    Test_FillRgba2x2(blue, 0U, 0U, 255U);

    status = termage_context_create(&ctx, &config);
    CHECK(status == TERMAGE_STATUS_OK);
    raw = (Context *)ctx;
    raw->metrics.cell_width_px = 8;
    raw->metrics.cell_height_px = 16;
    raw->metrics.grid_cols = 80;
    raw->metrics.grid_rows = 24;
    raw->metricsExact = true;

    status = termage_animation_create(ctx, &anim);
    CHECK(status == TERMAGE_STATUS_OK);

    for (i = 0U; i < 3U; ++i)
    {
        view = Test_ViewRgba2x2((i % 2U) == 0U ? red : blue);
        CHECK(termage_animation_push_frame_copy(anim, &view, (uint64_t)i * 10000000ULL,
                                                10000000ULL) == TERMAGE_STATUS_OK);
    }

    CaptureClear(&capture);
    status = termage_animation_play(anim, NULL, 0, &nextDue);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(nextDue != 0);
    internal = (Animation *)anim;
    CHECK(!internal->terminalDriven);
    CHECK(internal->renderer != NULL);
    imageId = internal->renderer->kittyImageId;
    CHECK(imageId != 0U);
    CHECK(raw->kittyGraphicsLiveCount == 1U);
    CHECK(CaptureCountCString(&capture, "a=T") == 1U);
    CHECK(CaptureContainsCString(&capture, "a=T,i="));
    CHECK(!CaptureContainsCString(&capture, "a=a,"));
    CHECK(!CaptureContainsCString(&capture, "a=f,"));

    for (i = 3U; i < 103U; ++i)
    {
        view = Test_ViewRgba2x2((i % 2U) == 0U ? red : blue);
        CHECK(termage_animation_push_frame_copy(anim, &view, (uint64_t)i * 10000000ULL,
                                                10000000ULL) == TERMAGE_STATUS_OK);
        status = termage_animation_tick(anim, nextDue, &nextDue);
        CHECK(status == TERMAGE_STATUS_OK);
        CHECK(internal->renderer->kittyImageId == imageId);
        CHECK(raw->kittyGraphicsLiveCount == 1U);
        CHECK(!internal->terminalDriven);
    }

    CHECK(CaptureCountCString(&capture, "a=T") == 1U);
    CHECK(CaptureCountCString(&capture, "a=f,i=") >= 100U);
    CHECK(CaptureContainsCString(&capture, ",r=1,f=24"));
    CHECK(!CaptureContainsCString(&capture, "a=a,"));
    CHECK(raw->kittyGraphicsLiveCount == 1U);

    CaptureClear(&capture);
    CHECK(termage_animation_stop(anim) == TERMAGE_STATUS_OK);
    CHECK(CaptureContainsCString(&capture, "a=d,d=i"));
    CHECK(!CaptureContainsCString(&capture, "a=a,"));
    CHECK(raw->kittyGraphicsLiveCount == 0U);
    CHECK(internal->renderer->kittyImageId == 0U);

    termage_animation_destroy(anim);
    termage_context_destroy(ctx);
    CaptureFree(&capture);
    return 0;
}

static int Test_KittyGraphicsLiveStopDeletes(void)
{
    termage_context *ctx = NULL;
    termage_animation *anim = NULL;
    termage_config config;
    Capture capture;
    uint64_t nextDue = 0;
    uint8_t red[16];
    uint8_t blue[16];
    termage_frame_view view;
    Context *raw;
    char deleteNeedle[32];
    int length;

    memset(&capture, 0, sizeof capture);
    memset(&config, 0, sizeof config);
    config.write_fn = CaptureWrite;
    config.write_user_data = &capture;
    config.protocol_override = (int)TERMAGE_PROTOCOL_KITTY_GRAPHICS;
    config.write_fd = -1;

    Test_FillRgba2x2(red, 255U, 0U, 0U);
    Test_FillRgba2x2(blue, 0U, 0U, 255U);

    CHECK(termage_context_create(&ctx, &config) == TERMAGE_STATUS_OK);
    raw = (Context *)ctx;
    raw->metrics.cell_width_px = 8;
    raw->metrics.cell_height_px = 16;
    raw->metrics.grid_cols = 80;
    raw->metrics.grid_rows = 24;
    raw->metricsExact = true;

    CHECK(termage_animation_create(ctx, &anim) == TERMAGE_STATUS_OK);
    view = Test_ViewRgba2x2(red);
    CHECK(termage_animation_push_frame_copy(anim, &view, 0U, 10000000ULL) ==
          TERMAGE_STATUS_OK);
    view = Test_ViewRgba2x2(blue);
    CHECK(termage_animation_push_frame_copy(anim, &view, 10000000ULL,
                                             10000000ULL) == TERMAGE_STATUS_OK);

    CHECK(termage_animation_play(anim, NULL, 0, &nextDue) == TERMAGE_STATUS_OK);
    length = snprintf(deleteNeedle, sizeof deleteNeedle, "a=d,d=i,i=%u",
                      ((Animation *)anim)->renderer->kittyImageId);
    CHECK(length > 0 && (size_t)length < sizeof deleteNeedle);

    CaptureClear(&capture);
    CHECK(termage_animation_stop(anim) == TERMAGE_STATUS_OK);
    CHECK(CaptureContainsCString(&capture, deleteNeedle));
    CHECK(!CaptureContainsCString(&capture, "a=a,"));
    CHECK(raw->kittyGraphicsLiveCount == 0U);

    termage_animation_destroy(anim);
    termage_context_destroy(ctx);
    CaptureFree(&capture);
    return 0;
}

static int Test_FeedAndStaticGifStillWorks(void)
{
    uint8_t *data = NULL;
    size_t size = 0;
    termage_image *image = NULL;
    uint32_t w = 0;
    uint32_t h = 0;

    CHECK(Test_ReadPath(k_gifPrefixes,
                        sizeof k_gifPrefixes / sizeof k_gifPrefixes[0],
                        "basic.gif", &data, &size) == TERMAGE_STATUS_OK);
    CHECK(termage_image_load_gif(NULL, data, size, &image) == TERMAGE_STATUS_OK);
    CHECK(termage_image_get_size(image, &w, &h) == TERMAGE_STATUS_OK);
    CHECK(w == 8u && h == 8u);
    termage_image_destroy(image);
    free(data);
    return 0;
}

static int Test_ByteBudgetRejects(void)
{
    termage_animation *anim = NULL;
    uint8_t *frame = NULL;
    const uint32_t w = 1024u;
    const uint32_t h = 1024u;
    const uint32_t stride = w * 4u; /* 4 MiB per frame */
    const size_t bytes = (size_t)stride * (size_t)h;
    const uint32_t framesToBudget =
        (uint32_t)(TERMAGE_ANIMATION_MAX_TOTAL_BYTES / bytes);
    uint32_t i;
    termage_status status;

    /* 128 x 4 MiB frames exactly fill the 512 MiB budget; the 129th would
     * exceed it and must be rejected while the animation stays destroyable. */
    CHECK(termage_animation_create(NULL, &anim) == TERMAGE_STATUS_OK);
    CHECK(anim != NULL);

    frame = malloc(bytes);
    CHECK(frame != NULL);
    memset(frame, 0x80, bytes);

    for (i = 0u; i < framesToBudget; ++i)
    {
        status = termage_animation_feed_frame(anim, frame, w, h, stride, 40u);
        CHECK(status == TERMAGE_STATUS_OK);
    }

    status = termage_animation_feed_frame(anim, frame, w, h, stride, 40u);
    CHECK(status == TERMAGE_STATUS_DECODE);

    termage_animation_destroy(anim);
    free(frame);
    return 0;
}

static int Test_StopAndDestroyAfterWriterError(void)
{
    termage_context *context = NULL;
    termage_animation *animation = NULL;
    termage_config config;
    Capture capture;
    Context *raw;
    uint8_t pixels[4] = {200U, 100U, 50U, 255U};
    uint8_t secondPixels[4] = {201U, 100U, 50U, 255U};
    uint64_t nextDue = 0U;

    memset(&capture, 0, sizeof capture);
    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.write_fn = CaptureWrite;
    config.write_user_data = &capture;
    config.protocol_override = (int)TERMAGE_PROTOCOL_HALFBLOCK;
    CHECK(termage_context_create(&context, &config) == TERMAGE_STATUS_OK);
    raw = (Context *)context;
    raw->metrics.cell_width_px = 1U;
    raw->metrics.cell_height_px = 2U;
    raw->metrics.grid_cols = 80U;
    raw->metrics.grid_rows = 24U;
    raw->metricsExact = true;
    CHECK(termage_animation_create(context, &animation) == TERMAGE_STATUS_OK);
    CHECK(termage_animation_feed_frame(animation, pixels, 1U, 1U, 4U, 1U) ==
          TERMAGE_STATUS_OK);
    CHECK(termage_animation_feed_frame(animation, secondPixels, 1U, 1U, 4U, 1U) ==
          TERMAGE_STATUS_OK);
    CHECK(termage_animation_play(animation, NULL, 0U, &nextDue) ==
          TERMAGE_STATUS_OK);

    capture.failOnCall = capture.calls + 1;
    CHECK(termage_animation_tick(animation, nextDue, &nextDue) ==
          TERMAGE_STATUS_IO);
    CHECK(capture.failedCalls == 1);
    capture.failOnCall = 0;
    CHECK(termage_animation_stop(animation) == TERMAGE_STATUS_OK);
    termage_animation_destroy(animation);
    termage_context_destroy(context);
    CaptureFree(&capture);
    return 0;
}

int main(void)
{
    if (Test_GifMultiFrame() != 0 || Test_GifDisposal3() != 0 ||
        Test_WebpAnim() != 0 || Test_HostLoopVirtualClock() != 0 ||
        Test_HostLoopNearUint64Max() != 0 ||
        Test_KittyGraphicsProtocolAnimControl() != 0 ||
        Test_KittyGraphicsBasicOnlyNoAnimControl() != 0 ||
        Test_KittyGraphicsLiveRootEdit() != 0 ||
        Test_KittyGraphicsLiveStopDeletes() != 0 ||
        Test_FeedAndStaticGifStillWorks() != 0 ||
        Test_ByteBudgetRejects() != 0 ||
        Test_StopAndDestroyAfterWriterError() != 0)
    {
        return 1;
    }

    return 0;
}
