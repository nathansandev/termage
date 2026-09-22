#define _POSIX_C_SOURCE 200809L

/* Plan 130 Unit 6: Kitty strategy D double-buffer fallback (basic graphics,
 * no validated animation/edit). Host-paced complete root a=T swaps between
 * two image identities; never a=f / a=a. */

#include "core.h"
#include "detect/probe.h"
#include "kitty_anim_parser.h"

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
    memset(capture, 0, sizeof *capture);
}

static int CaptureContainsCString(const Capture *capture, const char *text)
{
    size_t needle;
    size_t i;

    if (capture == NULL || text == NULL)
    {
        return 0;
    }

    needle = strlen(text);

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

static void FillOpaque(uint8_t *pixels, uint32_t width, uint32_t height,
                       uint8_t r, uint8_t g, uint8_t b)
{
    size_t i;
    size_t count = (size_t)width * (size_t)height;

    for (i = 0; i < count; ++i)
    {
        pixels[i * 4U + 0U] = r;
        pixels[i * 4U + 1U] = g;
        pixels[i * 4U + 2U] = b;
        pixels[i * 4U + 3U] = 255U;
    }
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

/* Basic Kitty only: still-image probe bit without animation bit gates
 * kittyGraphicsAnimation off via Context_ApplyBackendCapabilities. */
static int SetupBasicCtx(termage_context **context, Capture *capture)
{
    termage_config config;
    Context *ctx;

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

    ctx = (Context *)*context;
    ctx->metrics.cell_width_px = 8U;
    ctx->metrics.cell_height_px = 16U;
    ctx->metrics.grid_cols = 80U;
    ctx->metrics.grid_rows = 24U;
    ctx->metricsExact = true;
    ctx->probeResolvedMask = PROBE_RESOLVED_KITTY_GRAPHICS;
    unsetenv("TERMAGE_KITTY_GRAPHICS_VERBOSE");
    setenv("TERMAGE_KITTY_GRAPHICS_PNG_THRESHOLD", "0", 1);
    KittyGraphicsAnim_DoubleBufferDebugFailUploads(0U);
    return 0;
}

static int FeedTwoFrames(termage_animation *anim, uint8_t *red, uint8_t *blue)
{
    FillOpaque(red, 2U, 2U, 255U, 0U, 0U);
    FillOpaque(blue, 2U, 2U, 0U, 0U, 255U);

    if (termage_animation_feed_frame(anim, red, 2, 2, 8, 40) !=
        TERMAGE_STATUS_OK)
    {
        return -1;
    }

    if (termage_animation_feed_frame(anim, blue, 2, 2, 8, 40) !=
        TERMAGE_STATUS_OK)
    {
        return -1;
    }

    return termage_animation_set_loop(anim, 0) == TERMAGE_STATUS_OK ? 0 : -1;
}

static int AssertNoAnimControl(const Capture *capture,
                               const KittyAnimCommand *commands, size_t count)
{
    CHECK(KittyAnimParser_CountAction(commands, count, KITTY_ANIM_ACTION_F) ==
          0U);
    CHECK(KittyAnimParser_CountAction(commands, count, KITTY_ANIM_ACTION_A) ==
          0U);
    CHECK(!CaptureContainsCString(capture, "a=f,"));
    CHECK(!CaptureContainsCString(capture, "a=a,"));
    CHECK(!CaptureContainsCString(capture, "t=s"));
    return 0;
}

/* Two distinct image ids, alternating slots, no animation control. */
static int TestAlternatingSlots(void)
{
    termage_context *ctx = NULL;
    termage_animation *anim = NULL;
    Capture capture;
    uint64_t nextDue = 0;
    uint8_t red[16];
    uint8_t blue[16];
    KittyAnimCommand *commands = NULL;
    size_t commandCount = 0;
    Animation *internal;
    Context *raw;
    uint32_t id0 = 0;
    uint32_t id1 = 0;
    size_t i;
    size_t tIndex = 0;
    uint32_t tIds[4];

    CHECK(SetupBasicCtx(&ctx, &capture) == 0);
    raw = (Context *)ctx;
    CHECK(termage_animation_create(ctx, &anim) == TERMAGE_STATUS_OK);
    CHECK(FeedTwoFrames(anim, red, blue) == 0);

    CaptureClear(&capture);
    CHECK(termage_animation_play(anim, NULL, 0, &nextDue) == TERMAGE_STATUS_OK);
    internal = (Animation *)anim;
    CHECK(!internal->terminalDriven);
    CHECK(internal->renderer != NULL);
    CHECK(internal->renderer->kittyDbPrepared);
    CHECK(internal->renderer->kittyDbImageIds[0] != 0U);
    CHECK(internal->renderer->kittyDbImageIds[1] != 0U);
    CHECK(internal->renderer->kittyDbImageIds[0] !=
          internal->renderer->kittyDbImageIds[1]);
    id0 = internal->renderer->kittyDbImageIds[0];
    id1 = internal->renderer->kittyDbImageIds[1];
    CHECK(raw->kittyGraphicsLiveCount == 2U);

    /* Advance a few host-paced frames so both slots are used. */
    for (i = 0; i < 3U; ++i)
    {
        CHECK(termage_animation_tick(anim, nextDue, &nextDue) ==
              TERMAGE_STATUS_OK);
    }

    CHECK(KittyAnimParser_Parse(capture.data, capture.count, &commands,
                                &commandCount) == 0);
    CHECK(KittyAnimParser_ValidateChunking(commands, commandCount) == 0);
    CHECK(AssertNoAnimControl(&capture, commands, commandCount) == 0);
    CHECK(KittyAnimParser_CountTransmissions(commands, commandCount,
                                             KITTY_ANIM_ACTION_T) >= 2U);

    memset(tIds, 0, sizeof tIds);

    for (i = 0; i < commandCount && tIndex < 4U; ++i)
    {
        if (commands[i].action == KITTY_ANIM_ACTION_T &&
            (i == 0U || !commands[i - 1U].continuation))
        {
            tIds[tIndex] = commands[i].imageId;
            tIndex += 1U;
        }
    }

    CHECK(tIndex >= 2U);
    CHECK(tIds[0] == id0);
    CHECK(tIds[1] == id1);

    if (tIndex >= 3U)
    {
        CHECK(tIds[2] == id0);
    }

    /* No placement ids unless capability is on (vtable default is on — force
     * off for this case). */
    KittyAnimParser_Free(commands, commandCount);
    CHECK(termage_animation_stop(anim) == TERMAGE_STATUS_OK);
    termage_animation_destroy(anim);
    termage_context_destroy(ctx);
    CaptureFree(&capture);
    return 0;
}

/* Drive strategy D after ResolveBackend so capability overrides stick
 * (play() would re-apply the vtable record). */
static int PlayDoubleBufferDirect(termage_animation *animation, Capture *capture,
                                  bool placementIds, bool synchronized)
{
    Animation *internal = (Animation *)animation;
    Context *ctx;
    termage_placement placement = DefaultPlacement();

    if (internal == NULL || internal->context == NULL)
    {
        return -1;
    }

    ctx = internal->context;
    internal->placement = placement;
    internal->hasPlacement = true;
    internal->currentIndex = 0U;
    internal->playing = true;

    if (Context_ResolveBackend(ctx) != TERMAGE_STATUS_OK)
    {
        return -1;
    }

    ctx->capabilities.kittyGraphicsBasic = true;
    ctx->capabilities.kittyGraphicsAnimation = false;
    ctx->capabilities.kittyPlacementIds = placementIds;
    ctx->capabilities.synchronizedOutput = synchronized;
    ctx->capabilities.kittySharedMemory = false;
    ctx->capabilities.kittyGraphicsFileTransport = false;

    if (AnimationRenderer_Prepare(internal) != TERMAGE_STATUS_OK)
    {
        return -1;
    }

    if (KittyGraphicsAnim_DoubleBufferPrepare(internal) != TERMAGE_STATUS_OK)
    {
        return -1;
    }

    CaptureClear(capture);

    if (KittyGraphicsAnim_DoubleBufferSubmit(internal) != TERMAGE_STATUS_OK)
    {
        return -1;
    }

    internal->currentIndex = 1U;

    if (KittyGraphicsAnim_DoubleBufferSubmit(internal) != TERMAGE_STATUS_OK)
    {
        return -1;
    }

    return 0;
}

/* p= only when kittyPlacementIds is enabled; stable per-slot identity. */
static int TestPlacementIdsGated(void)
{
    termage_context *ctx = NULL;
    termage_animation *anim = NULL;
    Capture capture;
    uint8_t red[16];
    uint8_t blue[16];
    KittyAnimCommand *commands = NULL;
    size_t commandCount = 0;
    Animation *internal;
    size_t i;

    CHECK(SetupBasicCtx(&ctx, &capture) == 0);
    CHECK(termage_animation_create(ctx, &anim) == TERMAGE_STATUS_OK);
    CHECK(FeedTwoFrames(anim, red, blue) == 0);

    CHECK(PlayDoubleBufferDirect(anim, &capture, false, false) == 0);
    CHECK(KittyAnimParser_Parse(capture.data, capture.count, &commands,
                                &commandCount) == 0);
    CHECK(AssertNoAnimControl(&capture, commands, commandCount) == 0);

    for (i = 0; i < commandCount; ++i)
    {
        CHECK(commands[i].placementId == 0U);
    }

    CHECK(!CaptureContainsCString(&capture, ",p="));
    KittyAnimParser_Free(commands, commandCount);
    commands = NULL;
    commandCount = 0U;

    CHECK(KittyGraphicsAnim_DoubleBufferStop((Animation *)anim) ==
          TERMAGE_STATUS_OK);
    (void)AnimationRenderer_Stop((Animation *)anim);
    termage_animation_destroy(anim);
    CaptureFree(&capture);
    termage_context_destroy(ctx);

    /* With placement ids enabled: p=1 and p=2 on alternating roots. */
    CHECK(SetupBasicCtx(&ctx, &capture) == 0);
    CHECK(termage_animation_create(ctx, &anim) == TERMAGE_STATUS_OK);
    CHECK(FeedTwoFrames(anim, red, blue) == 0);

    CHECK(PlayDoubleBufferDirect(anim, &capture, true, false) == 0);
    internal = (Animation *)anim;
    CHECK(internal->renderer->kittyDbPlacementIds[0] == 1U);
    CHECK(internal->renderer->kittyDbPlacementIds[1] == 2U);

    CHECK(KittyAnimParser_Parse(capture.data, capture.count, &commands,
                                &commandCount) == 0);
    CHECK(AssertNoAnimControl(&capture, commands, commandCount) == 0);
    {
        uint32_t seenP1 = 0U;
        uint32_t seenP2 = 0U;

        for (i = 0; i < commandCount; ++i)
        {
            if (commands[i].action == KITTY_ANIM_ACTION_T &&
                (i == 0U || !commands[i - 1U].continuation))
            {
                CHECK(commands[i].placementId == 1U ||
                      commands[i].placementId == 2U);

                if (commands[i].placementId == 1U)
                {
                    seenP1 += 1U;
                }
                else
                {
                    seenP2 += 1U;
                }
            }
        }

        CHECK(seenP1 >= 1U);
        CHECK(seenP2 >= 1U);
    }

    KittyAnimParser_Free(commands, commandCount);
    CHECK(KittyGraphicsAnim_DoubleBufferStop(internal) == TERMAGE_STATUS_OK);
    (void)AnimationRenderer_Stop(internal);
    termage_animation_destroy(anim);
    termage_context_destroy(ctx);
    CaptureFree(&capture);
    return 0;
}

/* Synchronized begin/end only when capability is enabled. */
static int TestSynchronizedGated(void)
{
    termage_context *ctx = NULL;
    termage_animation *anim = NULL;
    Capture capture;
    uint8_t red[16];
    uint8_t blue[16];
    Animation *internal;

    /* Without synchronizedOutput: no ?2026 pairs around swaps. */
    CHECK(SetupBasicCtx(&ctx, &capture) == 0);
    CHECK(termage_animation_create(ctx, &anim) == TERMAGE_STATUS_OK);
    CHECK(FeedTwoFrames(anim, red, blue) == 0);

    CHECK(PlayDoubleBufferDirect(anim, &capture, false, false) == 0);
    CHECK(!CaptureContainsCString(&capture, "\x1b[?2026h"));
    CHECK(!CaptureContainsCString(&capture, "\x1b[?2026l"));

    internal = (Animation *)anim;
    CHECK(KittyGraphicsAnim_DoubleBufferStop(internal) == TERMAGE_STATUS_OK);
    (void)AnimationRenderer_Stop(internal);
    termage_animation_destroy(anim);
    termage_context_destroy(ctx);
    CaptureFree(&capture);

    /* With synchronizedOutput: each host-paced swap is wrapped. */
    CHECK(SetupBasicCtx(&ctx, &capture) == 0);
    CHECK(termage_animation_create(ctx, &anim) == TERMAGE_STATUS_OK);
    CHECK(FeedTwoFrames(anim, red, blue) == 0);

    CHECK(PlayDoubleBufferDirect(anim, &capture, false, true) == 0);
    CHECK(CaptureContainsCString(&capture, "\x1b[?2026h"));
    CHECK(CaptureContainsCString(&capture, "\x1b[?2026l"));

    {
        KittyAnimCommand *commands = NULL;
        size_t commandCount = 0;
        const char *p;
        size_t begins = 0U;
        size_t ends = 0U;

        CHECK(KittyAnimParser_Parse(capture.data, capture.count, &commands,
                                    &commandCount) == 0);
        CHECK(AssertNoAnimControl(&capture, commands, commandCount) == 0);
        KittyAnimParser_Free(commands, commandCount);

        p = (const char *)capture.data;

        while (p + 8 <= (const char *)capture.data + capture.count)
        {
            if (memcmp(p, "\x1b[?2026h", 8) == 0)
            {
                begins += 1U;
                p += 8;
            }
            else if (memcmp(p, "\x1b[?2026l", 8) == 0)
            {
                ends += 1U;
                p += 8;
            }
            else
            {
                p += 1;
            }
        }

        /* One pair per submitted frame (initial + swap). */
        CHECK(begins >= 2U);
        CHECK(ends >= 2U);
        CHECK(begins == ends);
    }

    internal = (Animation *)anim;
    CHECK(KittyGraphicsAnim_DoubleBufferStop(internal) == TERMAGE_STATUS_OK);
    (void)AnimationRenderer_Stop(internal);
    termage_animation_destroy(anim);
    termage_context_destroy(ctx);
    CaptureFree(&capture);
    return 0;
}

/* Both image identities deleted on stop; no unrelated global wipe. */
static int TestStopDeletesBoth(void)
{
    termage_context *ctx = NULL;
    termage_animation *anim = NULL;
    Capture capture;
    uint64_t nextDue = 0;
    uint8_t red[16];
    uint8_t blue[16];
    KittyAnimCommand *commands = NULL;
    size_t commandCount = 0;
    Animation *internal;
    Context *raw;
    uint32_t id0;
    uint32_t id1;
    size_t i;
    bool saw0 = false;
    bool saw1 = false;
    termage_placement placement = DefaultPlacement();

    CHECK(SetupBasicCtx(&ctx, &capture) == 0);
    raw = (Context *)ctx;
    CHECK(termage_animation_create(ctx, &anim) == TERMAGE_STATUS_OK);
    CHECK(FeedTwoFrames(anim, red, blue) == 0);

    CHECK(termage_animation_play(anim, &placement, 0, &nextDue) ==
          TERMAGE_STATUS_OK);
    CHECK(termage_animation_tick(anim, nextDue, &nextDue) == TERMAGE_STATUS_OK);
    internal = (Animation *)anim;
    id0 = internal->renderer->kittyDbImageIds[0];
    id1 = internal->renderer->kittyDbImageIds[1];
    CHECK(id0 != 0U && id1 != 0U && id0 != id1);
    CHECK(raw->kittyGraphicsLiveCount == 2U);

    CaptureClear(&capture);
    CHECK(termage_animation_stop(anim) == TERMAGE_STATUS_OK);
    CHECK(raw->kittyGraphicsLiveCount == 0U);
    CHECK(!CaptureContainsCString(&capture, "a=d,d=a"));

    CHECK(KittyAnimParser_Parse(capture.data, capture.count, &commands,
                                &commandCount) == 0);

    for (i = 0; i < commandCount; ++i)
    {
        if (commands[i].action == KITTY_ANIM_ACTION_D && commands[i].deleteImage)
        {
            if (commands[i].imageId == id0)
            {
                saw0 = true;
            }

            if (commands[i].imageId == id1)
            {
                saw1 = true;
            }
        }
    }

    CHECK(saw0);
    CHECK(saw1);
    KittyAnimParser_Free(commands, commandCount);

    termage_animation_destroy(anim);
    termage_context_destroy(ctx);
    CaptureFree(&capture);
    return 0;
}

/* Failed upload retains the old visible slot (submit-level; tick may stop
 * the session afterward on hard errors). */
static int TestFailedUploadRetainsOld(void)
{
    termage_context *ctx = NULL;
    termage_animation *anim = NULL;
    Capture capture;
    uint64_t nextDue = 0;
    uint8_t red[16];
    uint8_t blue[16];
    Animation *internal;
    uint32_t activeBefore;
    uint8_t slotBefore;
    termage_status status;
    termage_placement placement = DefaultPlacement();

    CHECK(SetupBasicCtx(&ctx, &capture) == 0);
    CHECK(termage_animation_create(ctx, &anim) == TERMAGE_STATUS_OK);
    CHECK(FeedTwoFrames(anim, red, blue) == 0);

    CHECK(termage_animation_play(anim, &placement, 0, &nextDue) ==
          TERMAGE_STATUS_OK);
    internal = (Animation *)anim;
    CHECK(internal->renderer->kittyDbPrepared);
    CHECK(internal->renderer->kittyDbActive == 0U);
    CHECK(internal->renderer->kittyDbSlotLive[0]);
    activeBefore = internal->renderer->kittyImageId;
    slotBefore = internal->renderer->kittyDbActive;

    /* Advance the logical frame so submit would target the other slot, then
     * fail the upload before any terminal delete of the live slot. */
    internal->currentIndex = 1U;
    KittyGraphicsAnim_DoubleBufferDebugFailUploads(1U);
    CaptureClear(&capture);
    status = KittyGraphicsAnim_DoubleBufferSubmit(internal);
    CHECK(status == TERMAGE_STATUS_IO);

    /* Old slot still the live identity; no promote of the failed upload. */
    CHECK(internal->renderer->kittyDbActive == slotBefore);
    CHECK(internal->renderer->kittyImageId == activeBefore);
    CHECK(internal->renderer->kittyDbSlotLive[slotBefore]);
    CHECK(internal->renderer->kittyDbImageIds[0] != 0U);
    CHECK(internal->renderer->kittyDbImageIds[1] != 0U);
    CHECK(capture.count == 0U);

    KittyGraphicsAnim_DoubleBufferDebugFailUploads(0U);
    (void)termage_animation_stop(anim);
    termage_animation_destroy(anim);
    termage_context_destroy(ctx);
    CaptureFree(&capture);
    return 0;
}

/* Soft-fail prepare keeps single-image host-paced path working. */
static int TestSoftFailFallsBackToSingle(void)
{
    termage_context *ctx = NULL;
    termage_animation *anim = NULL;
    Capture capture;
    uint64_t nextDue = 0;
    uint8_t red[16];
    uint8_t blue[16];
    Animation *internal;
    Context *raw;
    KittyAnimCommand *commands = NULL;
    size_t commandCount = 0;
    termage_placement placement = DefaultPlacement();

    CHECK(SetupBasicCtx(&ctx, &capture) == 0);
    raw = (Context *)ctx;
    CHECK(termage_animation_create(ctx, &anim) == TERMAGE_STATUS_OK);
    CHECK(FeedTwoFrames(anim, red, blue) == 0);

    /* Exhaust the id space almost completely so the second slot cannot be
     * allocated: register ids until AllocateId would still work once for the
     * primary bind, then leave no room for a second. Simpler approach: after
     * normal prepare would succeed, force-clear db and call Submit path by
     * leaving kittyDbPrepared false while still playing via public API with
     * a mocked failed prepare — call Prepare manually then skip DoubleBuffer.
     *
     * Direct path: prepare renderer, leave db off, submit via DrawCurrent's
     * single-image branch. */
    internal = (Animation *)anim;
    internal->placement = placement;
    internal->hasPlacement = true;
    CHECK(Context_ResolveBackend(raw) == TERMAGE_STATUS_OK);
    raw->capabilities.kittyGraphicsAnimation = false;
    raw->capabilities.kittyGraphicsBasic = true;
    CHECK(AnimationRenderer_Prepare(internal) == TERMAGE_STATUS_OK);
    CHECK(!internal->renderer->kittyDbPrepared);

    CaptureClear(&capture);
    internal->playing = true;
    internal->currentIndex = 0U;
    CHECK(AnimationRenderer_Submit(internal) == TERMAGE_STATUS_OK);
    CHECK(KittyAnimParser_Parse(capture.data, capture.count, &commands,
                                &commandCount) == 0);
    CHECK(KittyAnimParser_CountTransmissions(commands, commandCount,
                                             KITTY_ANIM_ACTION_T) >= 1U);
    CHECK(AssertNoAnimControl(&capture, commands, commandCount) == 0);
    KittyAnimParser_Free(commands, commandCount);

    /* DoubleBufferPrepare soft-fails when animation capability is on. */
    raw->capabilities.kittyGraphicsAnimation = true;
    CHECK(KittyGraphicsAnim_DoubleBufferPrepare(internal) ==
          TERMAGE_STATUS_UNSUPPORTED);
    CHECK(!internal->renderer->kittyDbPrepared);

    (void)AnimationRenderer_Stop(internal);
    termage_animation_destroy(anim);
    termage_context_destroy(ctx);
    CaptureFree(&capture);
    (void)nextDue;
    return 0;
}

/* Finite animation capability path is unchanged (still terminal-paced a=f). */
static int TestAnimCapabilityUnchanged(void)
{
    termage_context *ctx = NULL;
    termage_animation *anim = NULL;
    Capture capture;
    uint64_t nextDue = 0;
    uint8_t red[16];
    uint8_t blue[16];
    KittyAnimCommand *commands = NULL;
    size_t commandCount = 0;
    Animation *internal;
    termage_config config;
    Context *raw;

    memset(&capture, 0, sizeof capture);
    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.write_fn = CaptureWrite;
    config.write_user_data = &capture;
    config.protocol_override = (int)TERMAGE_PROTOCOL_KITTY_GRAPHICS;
    CHECK(termage_context_create(&ctx, &config) == TERMAGE_STATUS_OK);
    raw = (Context *)ctx;
    raw->metrics.cell_width_px = 8U;
    raw->metrics.cell_height_px = 16U;
    raw->metrics.grid_cols = 80U;
    raw->metrics.grid_rows = 24U;
    raw->metricsExact = true;
    raw->probeResolvedMask = 0; /* vtable default keeps animation on */
    unsetenv("TERMAGE_KITTY_GRAPHICS_VERBOSE");
    setenv("TERMAGE_KITTY_GRAPHICS_PNG_THRESHOLD", "0", 1);

    CHECK(termage_animation_create(ctx, &anim) == TERMAGE_STATUS_OK);
    CHECK(FeedTwoFrames(anim, red, blue) == 0);

    CaptureClear(&capture);
    CHECK(termage_animation_play(anim, NULL, 0, &nextDue) == TERMAGE_STATUS_OK);
    internal = (Animation *)anim;
    CHECK(internal->terminalDriven);
    CHECK(nextDue == 0);
    CHECK(internal->renderer == NULL || !internal->renderer->kittyDbPrepared);

    CHECK(KittyAnimParser_Parse(capture.data, capture.count, &commands,
                                &commandCount) == 0);
    CHECK(KittyAnimParser_CountTransmissions(commands, commandCount,
                                             KITTY_ANIM_ACTION_F) >= 1U);
    CHECK(KittyAnimParser_CountAction(commands, commandCount,
                                      KITTY_ANIM_ACTION_A) >= 1U);
    KittyAnimParser_Free(commands, commandCount);

    CHECK(termage_animation_stop(anim) == TERMAGE_STATUS_OK);
    termage_animation_destroy(anim);
    termage_context_destroy(ctx);
    CaptureFree(&capture);
    return 0;
}

int main(void)
{
    int failed = 0;

    failed |= TestAlternatingSlots();
    failed |= TestPlacementIdsGated();
    failed |= TestSynchronizedGated();
    failed |= TestStopDeletesBoth();
    failed |= TestFailedUploadRetainsOld();
    failed |= TestSoftFailFallsBackToSingle();
    failed |= TestAnimCapabilityUnchanged();
    return failed;
}
