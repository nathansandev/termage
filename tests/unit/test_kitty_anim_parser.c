#define _POSIX_C_SOURCE 200809L

/* Plan 130 acceptance tests for the Kitty premium animation backend
 * (finite preload, live root-frame editing, capability fallback) using the
 * fake Kitty animation parser (kitty_anim_parser.h).
 *
 * Units 1-3 own the probe/capability gating, the live/finite dispatch, and
 * the RGB24/RGBA32 + zlib payload work; this file asserts the exact command
 * sequences the backend emits and the boundedness of each mode. */

#include "codec/codec.h"
#include "core.h"
#include "detect/probe.h"
#include "kitty_anim_parser.h"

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

/* Deterministic raw transport: no PNG fast path, quiet q=2. */
static void Test_ForceRawPath(void)
{
    setenv("TERMAGE_KITTY_GRAPHICS_PNG_THRESHOLD", "0", 1);
    unsetenv("TERMAGE_KITTY_GRAPHICS_VERBOSE");
}

/* Create a Kitty-override context with fixed metrics. probeMask 0 keeps the
 * vtable default (animation capability on); PROBE_RESOLVED_KITTY_GRAPHICS
 * alone forces the basic-only fallback (animation capability off). */
static int Test_SetupCtx(termage_context **context, Capture *capture,
                         int probeMask)
{
    termage_config config;

    memset(capture, 0, sizeof *capture);
    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.write_fn = CaptureWrite;
    config.write_user_data = capture;
    config.protocol_override = (int)TERMAGE_PROTOCOL_KITTY_GRAPHICS;

    if (termage_context_create(context, &config) != TERMAGE_STATUS_OK)
    {
        return -1;
    }

    {
        Context *ctx = (Context *)*context;

        ctx->metrics.cell_width_px = 8U;
        ctx->metrics.cell_height_px = 16U;
        ctx->metrics.grid_cols = 80U;
        ctx->metrics.grid_rows = 24U;
        ctx->metricsExact = true;
        ctx->probeResolvedMask = probeMask;
    }

    return 0;
}

/* Sum of decoded payload bytes across all commands of one action. */
static size_t Test_SumPayload(const KittyAnimCommand *commands, size_t count,
                              KittyAnimAction action)
{
    size_t i;
    size_t total = 0U;

    for (i = 0U; i < count; ++i)
    {
        if (commands[i].action == action)
        {
            total += commands[i].payloadSize;
        }
    }

    return total;
}

/* Acceptance 1: finite preload emits root a=T first, then all a=f frames,
 * then a=a controls; chunk ordering valid; all frames share the root image
 * id; m=1 continuations correct; no interleaving. 64x64 frames force
 * multi-chunk transmissions. */
static int Test_FinitePreloadCommandStream(void)
{
    termage_context *ctx = NULL;
    termage_animation *anim = NULL;
    Capture capture;
    termage_status status;
    const uint32_t w = 64U;
    const uint32_t h = 64U;
    const uint32_t stride = w * 4U;
    const size_t frameBytes = (size_t)stride * (size_t)h;
    uint8_t *red = NULL;
    uint8_t *blue = NULL;
    KittyAnimCommand *commands = NULL;
    size_t commandCount = 0;
    uint32_t rootId = 0;
    size_t i;

    Test_ForceRawPath();
    CHECK(Test_SetupCtx(&ctx, &capture, 0) == 0);

    red = malloc(frameBytes);
    blue = malloc(frameBytes);
    CHECK(red != NULL && blue != NULL);
    memset(red, 0x40, frameBytes);
    memset(blue, 0x80, frameBytes);

    status = termage_animation_create(ctx, &anim);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(termage_animation_feed_frame(anim, red, w, h, stride, 40) ==
          TERMAGE_STATUS_OK);
    CHECK(termage_animation_feed_frame(anim, blue, w, h, stride, 80) ==
          TERMAGE_STATUS_OK);
    CHECK(termage_animation_feed_frame(anim, red, w, h, stride, 40) ==
          TERMAGE_STATUS_OK);
    CHECK(termage_animation_set_loop(anim, 0) == TERMAGE_STATUS_OK);

    /* This acceptance test sums decoded transport bytes. Keep compression
     * coverage in test_kitty_payload.c; here make the payload-size assertion
     * deterministic without requiring the parser to inflate zlib. Resolve
     * first because Animation_Play reapplies the vtable capabilities. */
    {
        Animation *internal = (Animation *)anim;
        Context *rawContext = (Context *)ctx;

        internal->placement.preserve_aspect = 1;
        internal->hasPlacement = true;
        CHECK(Context_ResolveBackend(rawContext) == TERMAGE_STATUS_OK);
        rawContext->capabilities.kittyZlib = false;
        CHECK(AnimationRenderer_Prepare(internal) == TERMAGE_STATUS_OK);
        CaptureClear(&capture);
        CHECK(KittyGraphicsAnim_Play(internal) == TERMAGE_STATUS_OK);
    }

    CHECK(KittyAnimParser_Parse(capture.data, capture.count, &commands,
                                &commandCount) == 0);
    CHECK(commandCount > 0U);
    CHECK(KittyAnimParser_ValidateChunking(commands, commandCount) == 0);

    /* Root first, then frames, then controls. */
    CHECK(commands[0].action == KITTY_ANIM_ACTION_T);
    CHECK(KittyAnimParser_CountTransmissions(commands, commandCount,
                                             KITTY_ANIM_ACTION_T) == 1U);
    CHECK(KittyAnimParser_CountTransmissions(commands, commandCount,
                                             KITTY_ANIM_ACTION_F) == 2U);
    CHECK(KittyAnimParser_CountTransmissions(commands, commandCount,
                                             KITTY_ANIM_ACTION_A) == 2U);

    /* 64x64 RGBA really chunked: the root spans multiple APCs. */
    CHECK(KittyAnimParser_CountAction(commands, commandCount,
                                      KITTY_ANIM_ACTION_T) > 1U);

    /* All frames reference the root image id. */
    rootId = commands[0].imageId;
    CHECK(rootId != 0U);

    for (i = 0U; i < commandCount; ++i)
    {
        if (commands[i].action == KITTY_ANIM_ACTION_F)
        {
            CHECK(commands[i].imageId == rootId);
        }
    }

    /* Root carries placement on its final chunk. */
    {
        const KittyAnimCommand *rootLast = NULL;

        for (i = 0U; i < commandCount; ++i)
        {
            if (commands[i].action == KITTY_ANIM_ACTION_T)
            {
                rootLast = &commands[i];
            }
        }

        CHECK(rootLast != NULL);
        CHECK(rootLast->cellCols > 0U);
        CHECK(rootLast->cellRows > 0U);
    }

    /* Decoded payloads reassemble the full RGBA canvases. */
    CHECK(Test_SumPayload(commands, commandCount, KITTY_ANIM_ACTION_T) ==
          frameBytes);
    CHECK(Test_SumPayload(commands, commandCount, KITTY_ANIM_ACTION_F) ==
          2U * frameBytes);

    /* Every chunk carries a non-empty payload; every continuation chunk
     * continues the same action (a=f stays a=f, never a=T). */
    for (i = 0U; i < commandCount; ++i)
    {
        if (commands[i].action == KITTY_ANIM_ACTION_T ||
            commands[i].action == KITTY_ANIM_ACTION_F)
        {
            CHECK(commands[i].payloadSize > 0U);
            CHECK(commands[i].payloadB64Len > 0U);
        }

        if (i > 0U && commands[i - 1U].continuation)
        {
            CHECK(commands[i].action == commands[i - 1U].action);
        }
    }

    KittyAnimParser_Free(commands, commandCount);
    termage_animation_destroy(anim);
    termage_context_destroy(ctx);
    CaptureFree(&capture);
    free(red);
    free(blue);
    return 0;
}

/* Acceptance 2: frame gaps (z=) match the fed delays; loop value mapping
 * v=N+1 for N loops and v=1 for infinite. */
static int Test_DelaysAndLoops(void)
{
    termage_context *ctx = NULL;
    termage_animation *anim = NULL;
    Capture capture;
    termage_status status;
    uint64_t nextDue = 0;
    uint8_t red[16];
    uint8_t blue[16];
    KittyAnimCommand *commands = NULL;
    size_t commandCount = 0;
    uint32_t rootId = 0;
    size_t i;
    size_t frameSeen = 0;
    const KittyAnimCommand *gap = NULL;
    const KittyAnimCommand *start = NULL;

    Test_ForceRawPath();
    CHECK(Test_SetupCtx(&ctx, &capture, 0) == 0);

    Test_FillRgba2x2(red, 255U, 0U, 0U);
    Test_FillRgba2x2(blue, 0U, 0U, 255U);

    status = termage_animation_create(ctx, &anim);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(termage_animation_feed_frame(anim, red, 2, 2, 8, 40) ==
          TERMAGE_STATUS_OK);
    CHECK(termage_animation_feed_frame(anim, blue, 2, 2, 8, 80) ==
          TERMAGE_STATUS_OK);
    CHECK(termage_animation_feed_frame(anim, red, 2, 2, 8, 40) ==
          TERMAGE_STATUS_OK);
    CHECK(termage_animation_set_loop(anim, 3) == TERMAGE_STATUS_OK);

    CaptureClear(&capture);
    status = termage_animation_play(anim, NULL, 0, &nextDue);
    CHECK(status == TERMAGE_STATUS_OK);

    CHECK(KittyAnimParser_Parse(capture.data, capture.count, &commands,
                                &commandCount) == 0);
    CHECK(KittyAnimParser_ValidateChunking(commands, commandCount) == 0);
    rootId = commands[0].imageId;
    CHECK(rootId != 0U);

    /* Frame 1 (first a=f) carries z=80; frame 2 carries z=40. */
    for (i = 0U; i < commandCount; ++i)
    {
        if (commands[i].action == KITTY_ANIM_ACTION_F)
        {
            if (frameSeen == 0U)
            {
                CHECK(commands[i].gapMs == 80U);
            }
            else
            {
                CHECK(commands[i].gapMs == 40U);
            }

            frameSeen += 1U;
        }
    }

    CHECK(frameSeen == 2U);

    /* Root gap control a=a,i=<id>,r=1,z=<frame0 delay>. */
    for (i = 0U; i < commandCount; ++i)
    {
        if (commands[i].action == KITTY_ANIM_ACTION_A &&
            commands[i].frameIndex == 1U)
        {
            gap = &commands[i];
        }
    }

    CHECK(gap != NULL);
    CHECK(gap->imageId == rootId);
    CHECK(gap->gapMs == 40U);

    /* Start control a=a,i=<id>,s=3,v=4 (3 loops -> v=4). */
    for (i = 0U; i < commandCount; ++i)
    {
        if (commands[i].action == KITTY_ANIM_ACTION_A &&
            commands[i].state == 3U)
        {
            start = &commands[i];
        }
    }

    CHECK(start != NULL);
    CHECK(start->imageId == rootId);
    CHECK(start->loopValue == 4U);

    KittyAnimParser_Free(commands, commandCount);

    /* Infinite loop maps to v=1. */
    CHECK(termage_animation_stop(anim) == TERMAGE_STATUS_OK);
    CHECK(termage_animation_set_loop(anim, 0) == TERMAGE_STATUS_OK);
    CaptureClear(&capture);
    status = termage_animation_play(anim, NULL, 0, &nextDue);
    CHECK(status == TERMAGE_STATUS_OK);

    CHECK(KittyAnimParser_Parse(capture.data, capture.count, &commands,
                                &commandCount) == 0);
    start = NULL;

    for (i = 0U; i < commandCount; ++i)
    {
        if (commands[i].action == KITTY_ANIM_ACTION_A &&
            commands[i].state == 3U)
        {
            start = &commands[i];
        }
    }

    CHECK(start != NULL);
    CHECK(start->loopValue == 1U);

    KittyAnimParser_Free(commands, commandCount);
    termage_animation_destroy(anim);
    termage_context_destroy(ctx);
    CaptureFree(&capture);
    return 0;
}

/* Acceptance 3: stop emits a=a,i,s=1; destroy emits a=d,d=i,i=<id>; no
 * unterminated APC. */
static int Test_StopAndDelete(void)
{
    termage_context *ctx = NULL;
    termage_animation *anim = NULL;
    Capture capture;
    termage_status status;
    uint64_t nextDue = 0;
    uint8_t red[16];
    uint8_t blue[16];
    KittyAnimCommand *commands = NULL;
    size_t commandCount = 0;
    uint32_t rootId = 0;
    const KittyAnimCommand *stop = NULL;
    const KittyAnimCommand *del = NULL;

    Test_ForceRawPath();
    CHECK(Test_SetupCtx(&ctx, &capture, 0) == 0);

    Test_FillRgba2x2(red, 255U, 0U, 0U);
    Test_FillRgba2x2(blue, 0U, 0U, 255U);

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

    CHECK(KittyAnimParser_Parse(capture.data, capture.count, &commands,
                                &commandCount) == 0);
    CHECK(commandCount > 0U);
    rootId = commands[0].imageId;
    CHECK(rootId != 0U);
    KittyAnimParser_Free(commands, commandCount);

    /* Stop: a=a,i=<id>,s=1 then a=d,d=i,i=<id>. */
    CaptureClear(&capture);
    CHECK(termage_animation_stop(anim) == TERMAGE_STATUS_OK);
    CHECK(KittyAnimParser_Parse(capture.data, capture.count, &commands,
                                &commandCount) == 0);
    CHECK(commandCount == 2U);

    stop = KittyAnimParser_FindAction(commands, commandCount,
                                      KITTY_ANIM_ACTION_A);
    del = KittyAnimParser_FindAction(commands, commandCount,
                                     KITTY_ANIM_ACTION_D);
    CHECK(stop != NULL);
    CHECK(stop->state == 1U);
    CHECK(stop->imageId == rootId);
    CHECK(del != NULL);
    CHECK(del->deleteImage);
    CHECK(del->imageId == rootId);
    KittyAnimParser_Free(commands, commandCount);

    /* Destroy after stop must not emit a second delete. */
    CaptureClear(&capture);
    termage_animation_destroy(anim);
    CHECK(KittyAnimParser_Parse(capture.data, capture.count, &commands,
                                &commandCount) == 0);
    CHECK(KittyAnimParser_CountAction(commands, commandCount,
                                      KITTY_ANIM_ACTION_D) == 0U);
    KittyAnimParser_Free(commands, commandCount);

    termage_context_destroy(ctx);
    CaptureFree(&capture);
    return 0;
}

/* Acceptance 4: finite mode uploads once (one root + N frames + controls)
 * and terminal pacing requires no host redraw ticks. */
static int Test_FiniteUploadsOnceTerminalPaced(void)
{
    termage_context *ctx = NULL;
    termage_animation *anim = NULL;
    Capture capture;
    termage_status status;
    uint64_t nextDue = 0;
    uint8_t red[16];
    uint8_t blue[16];
    KittyAnimCommand *commands = NULL;
    size_t commandCount = 0;
    Animation *internal;

    Test_ForceRawPath();
    CHECK(Test_SetupCtx(&ctx, &capture, 0) == 0);

    Test_FillRgba2x2(red, 255U, 0U, 0U);
    Test_FillRgba2x2(blue, 0U, 0U, 255U);

    status = termage_animation_create(ctx, &anim);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(termage_animation_feed_frame(anim, red, 2, 2, 8, 40) ==
          TERMAGE_STATUS_OK);
    CHECK(termage_animation_feed_frame(anim, blue, 2, 2, 8, 40) ==
          TERMAGE_STATUS_OK);
    CHECK(termage_animation_feed_frame(anim, red, 2, 2, 8, 40) ==
          TERMAGE_STATUS_OK);
    CHECK(termage_animation_set_loop(anim, 0) == TERMAGE_STATUS_OK);

    CaptureClear(&capture);
    status = termage_animation_play(anim, NULL, 0, &nextDue);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(nextDue == 0);
    internal = (Animation *)anim;
    CHECK(internal->terminalDriven);

    /* One upload: 1 root + 2 frames + 2 controls, all single-chunk. */
    CHECK(KittyAnimParser_Parse(capture.data, capture.count, &commands,
                                &commandCount) == 0);
    CHECK(commandCount == 5U);
    CHECK(KittyAnimParser_CountTransmissions(commands, commandCount,
                                             KITTY_ANIM_ACTION_T) == 1U);
    CHECK(KittyAnimParser_CountTransmissions(commands, commandCount,
                                             KITTY_ANIM_ACTION_F) == 2U);
    CHECK(KittyAnimParser_CountTransmissions(commands, commandCount,
                                             KITTY_ANIM_ACTION_A) == 2U);
    KittyAnimParser_Free(commands, commandCount);

    /* Terminal paces: ticks produce no output and no redraw. */
    CaptureClear(&capture);
    status = termage_animation_tick(anim, 1000, &nextDue);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(nextDue == 0);
    CHECK(capture.count == 0);
    CHECK(internal->redrawCount == 0U);

    termage_animation_destroy(anim);
    termage_context_destroy(ctx);
    CaptureFree(&capture);
    return 0;
}

/* Acceptance 5: a basic-only profile (animation capability forced off) never
 * receives animation control commands — play falls back to the host-paced
 * submit path. */
static int Test_BasicOnlyNoAnimControl(void)
{
    termage_context *ctx = NULL;
    termage_animation *anim = NULL;
    Capture capture;
    termage_status status;
    uint64_t nextDue = 0;
    uint8_t red[16];
    uint8_t blue[16];
    KittyAnimCommand *commands = NULL;
    size_t commandCount = 0;
    Animation *internal;

    Test_ForceRawPath();
    CHECK(Test_SetupCtx(&ctx, &capture, PROBE_RESOLVED_KITTY_GRAPHICS) == 0);

    Test_FillRgba2x2(red, 255U, 0U, 0U);
    Test_FillRgba2x2(blue, 0U, 0U, 255U);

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

    CHECK(KittyAnimParser_Parse(capture.data, capture.count, &commands,
                                &commandCount) == 0);
    CHECK(KittyAnimParser_CountAction(commands, commandCount,
                                      KITTY_ANIM_ACTION_F) == 0U);
    CHECK(KittyAnimParser_CountAction(commands, commandCount,
                                      KITTY_ANIM_ACTION_A) == 0U);
    CHECK(!CaptureContainsCString(&capture, "a=f,"));
    CHECK(!CaptureContainsCString(&capture, "a=a,"));
    KittyAnimParser_Free(commands, commandCount);

    /* Host-paced tick advances frames; still no animation control. */
    CaptureClear(&capture);
    status = termage_animation_tick(anim, nextDue, &nextDue);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(internal->redrawCount >= 2U);

    CHECK(KittyAnimParser_Parse(capture.data, capture.count, &commands,
                                &commandCount) == 0);
    CHECK(KittyAnimParser_CountAction(commands, commandCount,
                                      KITTY_ANIM_ACTION_F) == 0U);
    CHECK(KittyAnimParser_CountAction(commands, commandCount,
                                      KITTY_ANIM_ACTION_A) == 0U);
    KittyAnimParser_Free(commands, commandCount);

    CHECK(termage_animation_stop(anim) == TERMAGE_STATUS_OK);
    termage_animation_destroy(anim);
    termage_context_destroy(ctx);
    CaptureFree(&capture);
    return 0;
}

/* Acceptance 6: live mode keeps one bounded root image/placement over a long
 * stream — exactly one root a=T, every submit an a=f,i=<id>,r=1 edit, no
 * a=a control commands, image id never changes. */
static int Test_LiveModeBoundedState(void)
{
    termage_context *ctx = NULL;
    termage_animation *anim = NULL;
    Capture capture;
    termage_status status;
    uint64_t nextDue = 0;
    uint8_t red[16];
    uint8_t blue[16];
    termage_frame_view view;
    Animation *internal;
    Context *raw;
    KittyAnimCommand *commands = NULL;
    size_t commandCount = 0;
    uint32_t imageId = 0;
    uint32_t rootId = 0;
    uint32_t i;
    size_t j;

    Test_ForceRawPath();
    CHECK(Test_SetupCtx(&ctx, &capture, 0) == 0);
    raw = (Context *)ctx;

    Test_FillRgba2x2(red, 255U, 0U, 0U);
    Test_FillRgba2x2(blue, 0U, 0U, 255U);

    status = termage_animation_create(ctx, &anim);
    CHECK(status == TERMAGE_STATUS_OK);

    for (i = 0U; i < 3U; ++i)
    {
        view = Test_ViewRgba2x2((i % 2U) == 0U ? red : blue);
        CHECK(termage_animation_push_frame_copy(
                  anim, &view, (uint64_t)i * 10000000ULL, 10000000ULL) ==
              TERMAGE_STATUS_OK);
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

    /* Long stream: 100 more frames through the live submit path. */
    for (i = 3U; i < 103U; ++i)
    {
        view = Test_ViewRgba2x2((i % 2U) == 0U ? red : blue);
        CHECK(termage_animation_push_frame_copy(
                  anim, &view, (uint64_t)i * 10000000ULL, 10000000ULL) ==
              TERMAGE_STATUS_OK);
        status = termage_animation_tick(anim, nextDue, &nextDue);
        CHECK(status == TERMAGE_STATUS_OK);
        CHECK(internal->renderer->kittyImageId == imageId);
        CHECK(raw->kittyGraphicsLiveCount == 1U);
        CHECK(!internal->terminalDriven);
    }

    CHECK(KittyAnimParser_Parse(capture.data, capture.count, &commands,
                                &commandCount) == 0);
    CHECK(KittyAnimParser_ValidateChunking(commands, commandCount) == 0);

    /* One bounded root image/placement. */
    CHECK(KittyAnimParser_CountTransmissions(commands, commandCount,
                                             KITTY_ANIM_ACTION_T) == 1U);
    CHECK(KittyAnimParser_CountAction(commands, commandCount,
                                      KITTY_ANIM_ACTION_A) == 0U);
    CHECK(KittyAnimParser_CountAction(commands, commandCount,
                                      KITTY_ANIM_ACTION_F) >= 100U);

    rootId = commands[0].imageId;
    CHECK(rootId != 0U);
    CHECK(rootId == imageId);

    /* Every submit is an a=f,i=<id>,r=1 root-frame edit on the same id. */
    for (j = 0U; j < commandCount; ++j)
    {
        if (commands[j].action == KITTY_ANIM_ACTION_F)
        {
            CHECK(commands[j].imageId == rootId);
            CHECK(commands[j].frameIndex == 1U);
        }
    }

    KittyAnimParser_Free(commands, commandCount);

    CHECK(termage_animation_stop(anim) == TERMAGE_STATUS_OK);
    CHECK(raw->kittyGraphicsLiveCount == 0U);
    termage_animation_destroy(anim);
    termage_context_destroy(ctx);
    CaptureFree(&capture);
    return 0;
}

/* Acceptance 7: the unsupported-animation fallback still renders — the
 * basic-only profile draws complete roots (a=T with the frame payload), never
 * a=f/a=a. */
static int Test_BasicOnlyFallbackRenders(void)
{
    termage_context *ctx = NULL;
    termage_animation *anim = NULL;
    Capture capture;
    termage_status status;
    uint64_t nextDue = 0;
    uint8_t red[16];
    uint8_t blue[16];
    KittyAnimCommand *commands = NULL;
    size_t commandCount = 0;
    size_t i;
    size_t transmits = 0;

    Test_ForceRawPath();
    CHECK(Test_SetupCtx(&ctx, &capture, PROBE_RESOLVED_KITTY_GRAPHICS) == 0);

    Test_FillRgba2x2(red, 255U, 0U, 0U);
    Test_FillRgba2x2(blue, 0U, 0U, 255U);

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

    CHECK(KittyAnimParser_Parse(capture.data, capture.count, &commands,
                                &commandCount) == 0);
    CHECK(KittyAnimParser_CountAction(commands, commandCount,
                                      KITTY_ANIM_ACTION_F) == 0U);
    CHECK(KittyAnimParser_CountAction(commands, commandCount,
                                      KITTY_ANIM_ACTION_A) == 0U);

    /* Frame 0 rendered via the complete-root path: a=T with a real format and
     * a non-empty payload. (Exact f=24/f=32 sizes are Unit 3 territory.) */
    transmits = KittyAnimParser_CountTransmissions(commands, commandCount,
                                                   KITTY_ANIM_ACTION_T);
    CHECK(transmits >= 1U);

    for (i = 0U; i < commandCount; ++i)
    {
        if (commands[i].action == KITTY_ANIM_ACTION_T)
        {
            CHECK(commands[i].format != 0U);
            CHECK(commands[i].payloadSize > 0U);
        }
    }

    KittyAnimParser_Free(commands, commandCount);

    /* A host tick renders frame 1 as another complete root. */
    CaptureClear(&capture);
    status = termage_animation_tick(anim, nextDue, &nextDue);
    CHECK(status == TERMAGE_STATUS_OK);

    CHECK(KittyAnimParser_Parse(capture.data, capture.count, &commands,
                                &commandCount) == 0);
    CHECK(KittyAnimParser_CountAction(commands, commandCount,
                                      KITTY_ANIM_ACTION_F) == 0U);
    CHECK(KittyAnimParser_CountAction(commands, commandCount,
                                      KITTY_ANIM_ACTION_A) == 0U);
    CHECK(KittyAnimParser_CountTransmissions(commands, commandCount,
                                             KITTY_ANIM_ACTION_T) >= 1U);

    for (i = 0U; i < commandCount; ++i)
    {
        if (commands[i].action == KITTY_ANIM_ACTION_T)
        {
            CHECK(commands[i].format != 0U);
            CHECK(commands[i].payloadSize > 0U);
        }
    }

    KittyAnimParser_Free(commands, commandCount);

    CHECK(termage_animation_stop(anim) == TERMAGE_STATUS_OK);
    termage_animation_destroy(anim);
    termage_context_destroy(ctx);
    CaptureFree(&capture);
    return 0;
}

/* A basic-only Kitty stream uses the bounded complete-root replacement path,
 * not the live a=f/a=a protocol. Host PTS scheduling and queue ownership are
 * still exercised by the play/tick pair. */
static int Test_BasicOnlyStreamingFallback(void)
{
    termage_context *ctx = NULL;
    termage_animation *anim = NULL;
    Capture capture;
    termage_status status;
    uint64_t nextDue = 0U;
    uint8_t red[16];
    uint8_t blue[16];
    uint8_t green[16];
    termage_frame_view view;
    KittyAnimCommand *commands = NULL;
    size_t commandCount = 0U;
    Animation *internal;

    Test_ForceRawPath();
    CHECK(Test_SetupCtx(&ctx, &capture, PROBE_RESOLVED_KITTY_GRAPHICS) == 0);
    Test_FillRgba2x2(red, 255U, 0U, 0U);
    Test_FillRgba2x2(blue, 0U, 0U, 255U);
    Test_FillRgba2x2(green, 0U, 255U, 0U);

    CHECK(termage_animation_create(ctx, &anim) == TERMAGE_STATUS_OK);
    view = Test_ViewRgba2x2(red);
    CHECK(termage_animation_push_frame_copy(anim, &view, 0U, 10000000U) ==
          TERMAGE_STATUS_OK);
    view = Test_ViewRgba2x2(blue);
    CHECK(termage_animation_push_frame_copy(anim, &view, 10000000U,
                                            10000000U) == TERMAGE_STATUS_OK);
    view = Test_ViewRgba2x2(green);
    CHECK(termage_animation_push_frame_copy(anim, &view, 20000000U,
                                            10000000U) == TERMAGE_STATUS_OK);

    CaptureClear(&capture);
    status = termage_animation_play(anim, NULL, 0U, &nextDue);
    CHECK(status == TERMAGE_STATUS_OK);
    internal = (Animation *)anim;
    CHECK(!internal->terminalDriven);
    CHECK(internal->renderer != NULL);
    CHECK(internal->renderer->kittyDbPrepared);

    CHECK(termage_animation_tick(anim, nextDue, &nextDue) ==
          TERMAGE_STATUS_OK);
    CHECK(termage_animation_tick(anim, nextDue, &nextDue) ==
          TERMAGE_STATUS_OK);
    CHECK(KittyAnimParser_Parse(capture.data, capture.count, &commands,
                                &commandCount) == 0);
    CHECK(KittyAnimParser_ValidateChunking(commands, commandCount) == 0);
    CHECK(KittyAnimParser_CountTransmissions(commands, commandCount,
                                             KITTY_ANIM_ACTION_T) >= 2U);
    CHECK(KittyAnimParser_CountAction(commands, commandCount,
                                      KITTY_ANIM_ACTION_F) == 0U);
    CHECK(KittyAnimParser_CountAction(commands, commandCount,
                                      KITTY_ANIM_ACTION_A) == 0U);
    KittyAnimParser_Free(commands, commandCount);

    CHECK(termage_animation_stop(anim) == TERMAGE_STATUS_OK);
    termage_animation_destroy(anim);
    termage_context_destroy(ctx);
    CaptureFree(&capture);
    return 0;
}

int main(void)
{
    if (Test_FinitePreloadCommandStream() != 0)
    {
        return 1;
    }

    if (Test_DelaysAndLoops() != 0)
    {
        return 1;
    }

    if (Test_StopAndDelete() != 0)
    {
        return 1;
    }

    if (Test_FiniteUploadsOnceTerminalPaced() != 0)
    {
        return 1;
    }

    if (Test_BasicOnlyNoAnimControl() != 0)
    {
        return 1;
    }

    if (Test_LiveModeBoundedState() != 0)
    {
        return 1;
    }

    if (Test_BasicOnlyFallbackRenders() != 0)
    {
        return 1;
    }

    if (Test_BasicOnlyStreamingFallback() != 0)
    {
        return 1;
    }

    return 0;
}
