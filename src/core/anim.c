#include "core.h"

#include "codec/codec.h"

#include <stdlib.h>

/* Host-driven animation core + public playback.
 *
 * Kitty graphics protocol:
 *   - Finite + verified animation capability: preload once (strategy A) and
 *     let the terminal pace.
 *   - Finite + Kitty basic only: host-paced session submit (strategy D).
 *   - Streaming + Kitty basic only: host-paced complete-root replacement
 *     (strategy D), with the same PTS pacing and bounded queue.
 *   - Streaming + validated Kitty animation: live root-frame edits (strategy
 *     B), host PTS pacing.
 * Other backends: play/tick submit through one prepared renderer session with
 * skip-late policy. */

#define ANIM_DEFAULT_DELAY_MS 100U
#define ANIM_INITIAL_CAPACITY 8U

static uint32_t Animation_NormalizeDelay(uint32_t delayMs)
{
    if (delayMs == 0U)
    {
        return ANIM_DEFAULT_DELAY_MS;
    }

    return delayMs;
}

static uint64_t Animation_SaturatingAdd(uint64_t value, uint64_t increment)
{
    if (UINT64_MAX - value < increment)
    {
        return UINT64_MAX;
    }

    return value + increment;
}

static uint64_t Animation_SaturatingMultiply(uint64_t value,
                                              uint64_t multiplier)
{
    if (value != 0u && multiplier > UINT64_MAX / value)
    {
        return UINT64_MAX;
    }

    return value * multiplier;
}

static uint64_t Animation_DelayToNs(uint32_t delayMs)
{
    return Animation_SaturatingMultiply((uint64_t)delayMs, 1000000ULL);
}

static termage_status Animation_EnsureCapacity(Animation *animation,
                                               uint32_t need)
{
    AnimFrame *grown;
    uint32_t capacity;

    if (need <= animation->frameCapacity)
    {
        return TERMAGE_STATUS_OK;
    }

    capacity = animation->frameCapacity == 0U ? ANIM_INITIAL_CAPACITY
                                              : animation->frameCapacity;

    while (capacity < need)
    {
        if (capacity > UINT32_MAX / 2U)
        {
            capacity = need;
            break;
        }

        capacity *= 2U;
    }

#if SIZE_MAX <= UINT32_MAX
    if (capacity > (uint32_t)(SIZE_MAX / sizeof *grown))
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }
#endif

    grown = realloc(animation->frames, (size_t)capacity * sizeof *grown);

    if (grown == NULL)
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    animation->frames = grown;
    animation->frameCapacity = capacity;
    return TERMAGE_STATUS_OK;
}

static bool Animation_BackendIsKitty(const Animation *animation)
{
    return animation != NULL && animation->context != NULL &&
           animation->context->backend != NULL &&
           animation->context->backend->protocol ==
               TERMAGE_PROTOCOL_KITTY_GRAPHICS;
}

static termage_status Animation_DrawCurrent(Animation *animation)
{
    termage_status status;

    if (animation == NULL || animation->context == NULL ||
        animation->renderer == NULL ||
        (animation->frameCount == 0U && animation->streamCurrent == NULL))
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (animation->streaming && Animation_BackendIsKitty(animation) &&
        animation->context->capabilities.kittyGraphicsAnimation)
    {
        status = KittyGraphicsAnim_LiveSubmit(animation);
    }
    else if (animation->renderer->kittyDbPrepared)
    {
        /* Strategy D: basic Kitty host-paced double-buffer (no a=f / a=a). */
        status = KittyGraphicsAnim_DoubleBufferSubmit(animation);
    }
    else
    {
        status = AnimationRenderer_Submit(animation);
    }

    if (animation->streaming)
    {
        Animation_StreamReleaseCurrent(animation);
    }

    if (status == TERMAGE_STATUS_OK)
    {
        return TERMAGE_STATUS_OK;
    }

    return status;
}

static bool Animation_AdvanceOne(Animation *animation)
{
    animation->currentIndex += 1U;

    if (animation->currentIndex >= animation->frameCount)
    {
        animation->currentIndex = 0U;
        animation->loopsCompleted += 1U;

        if (animation->loopCount != 0U &&
            animation->loopsCompleted >= animation->loopCount)
        {
            animation->playing = false;
            return false;
        }
    }

    return true;
}

termage_status Animation_Create(Context *context, Animation **out)
{
    Animation *animation;

    if (out == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    *out = NULL;
    animation = calloc(1U, sizeof *animation);

    if (animation == NULL)
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    animation->context = context;
    animation->loopCount = 0U;
    animation->sourceBytes = NULL;
    animation->sourceSize = 0U;
    animation->sourceFormat = ImageFormat_Unknown;
    animation->streamOptions = (termage_animation_options)TERMAGE_ANIMATION_OPTIONS_INIT;
    animation->streamQueueDepth = animation->streamOptions.queue_depth;
    *out = animation;
    return TERMAGE_STATUS_OK;
}

void Animation_Destroy(Animation *animation)
{
    uint32_t index;

    if (animation == NULL)
    {
        return;
    }

    if (animation->renderer != NULL)
    {
        AnimationRenderer_Destroy(animation);
    }

    if (animation->context != NULL && animation->kittyGraphicsImageId != 0U)
    {
        (void)KittyGraphicsAnim_Destroy(animation->context, animation);
    }

    free(animation->sourceBytes);
    animation->sourceBytes = NULL;
    animation->sourceSize = 0U;
    animation->sourceFormat = ImageFormat_Unknown;

    if (animation->streaming || animation->streamQueue != NULL ||
        animation->streamRenderPixels != NULL || animation->sourceConfigured)
    {
        Animation_StreamDestroy(animation);
    }

    if (animation->frames != NULL)
    {
        for (index = 0U; index < animation->frameCount; ++index)
        {
            free(animation->frames[index].pixels);
            animation->frames[index].pixels = NULL;
        }

        free(animation->frames);
        animation->frames = NULL;
    }

    free(animation);
}

termage_status Animation_AttachSourceCopy(Animation *animation,
                                          const uint8_t *bytes, size_t size,
                                          ImageFormat format)
{
    uint8_t *copy;

    if (animation == NULL || (size > 0U && bytes == NULL) ||
        format == ImageFormat_Unknown)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    copy = NULL;

    if (size > 0U)
    {
        if (size > (size_t)TERMAGE_MAX_SOURCE_BYTES)
        {
            return TERMAGE_STATUS_DECODE;
        }

        copy = malloc(size);

        if (copy == NULL)
        {
            return TERMAGE_STATUS_OUT_OF_MEMORY;
        }

        memcpy(copy, bytes, size);
    }

    free(animation->sourceBytes);
    animation->sourceBytes = copy;
    animation->sourceSize = size;
    animation->sourceFormat = format;
    return TERMAGE_STATUS_OK;
}

termage_status Animation_FeedFrame(Animation *animation, const uint8_t *rgba,
                                   uint32_t width, uint32_t height,
                                   uint32_t stride, uint32_t delayMs)
{
    termage_status status;
    uint8_t *copy;
    size_t rowBytes;
    size_t total;
    uint32_t y;
    AnimFrame *slot;

    if (animation == NULL || rgba == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (animation->playing || animation->streaming || animation->sourceConfigured)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    status = Image_CheckLimits(width, height, stride);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    if (animation->frameCount == 0U)
    {
        animation->width = width;
        animation->height = height;
    }
    else if (width != animation->width || height != animation->height)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (!Termage_SizeMul((size_t)width, 4U, &rowBytes) ||
        !Termage_SizeMul(rowBytes, (size_t)height, &total))
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    if (animation->frameCount >= 4096U)
    {
        return TERMAGE_STATUS_DECODE;
    }

    /* Cumulative byte budget (see TERMAGE_ANIMATION_MAX_TOTAL_BYTES above).
     * Reject before allocating so the partially built animation stays valid:
     * already-stored frames remain owned and Animation_Destroy frees them.
     * totalBytes accumulates below on every accepted frame, so the running
     * total across all frames is bounded by the budget. */
    if (total > TERMAGE_ANIMATION_MAX_TOTAL_BYTES - animation->totalBytes)
    {
        return TERMAGE_STATUS_DECODE;
    }

    status = Animation_EnsureCapacity(animation, animation->frameCount + 1U);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    copy = malloc(total);

    if (copy == NULL)
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    if (stride == (uint32_t)rowBytes)
    {
        memcpy(copy, rgba, total);
    }
    else
    {
        for (y = 0U; y < height; ++y)
        {
            memcpy(copy + (size_t)y * rowBytes, rgba + (size_t)y * (size_t)stride,
                   rowBytes);
        }
    }

    slot = &animation->frames[animation->frameCount];
    slot->pixels = copy;
    slot->delayMs = Animation_NormalizeDelay(delayMs);
    slot->durationNs = Animation_DelayToNs(slot->delayMs);
    slot->ptsNs = animation->frameCount == 0U
                      ? 0U
                      : Animation_SaturatingAdd(
                            animation->frames[animation->frameCount - 1U].ptsNs,
                            animation->frames[animation->frameCount - 1U]
                                .durationNs);
    slot->sourceX = 0U;
    slot->sourceY = 0U;
    slot->sourceW = 0U;
    slot->sourceH = 0U;
    slot->disposal = 0U;
    slot->blend = 0U;
    animation->totalBytes += total;
    animation->frameCount += 1U;
    return TERMAGE_STATUS_OK;
}

termage_status Animation_SetLastFrameSource(Animation *animation,
                                            uint32_t sourceX, uint32_t sourceY,
                                            uint32_t sourceW, uint32_t sourceH,
                                            uint8_t disposal, uint8_t blend)
{
    AnimFrame *slot;

    if (animation == NULL || animation->frameCount == 0U ||
        animation->frames == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    slot = &animation->frames[animation->frameCount - 1U];
    slot->sourceX = sourceX;
    slot->sourceY = sourceY;
    slot->sourceW = sourceW;
    slot->sourceH = sourceH;
    slot->disposal = disposal;
    slot->blend = blend;
    return TERMAGE_STATUS_OK;
}

termage_status Animation_SetLoop(Animation *animation, uint32_t loopCount)
{
    if (animation == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    animation->loopCount = loopCount;
    return TERMAGE_STATUS_OK;
}

termage_status Animation_Play(Animation *animation,
                              const termage_placement *placement,
                              uint64_t nowMs, uint64_t *nextDueMs)
{
    termage_status status;

    if (animation == NULL ||
        (animation->frameCount == 0U && !Animation_HasStreamingFrames(animation)))
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (animation->context == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    status = Context_ResolveBackend(animation->context);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    if (placement != NULL)
    {
        animation->placement = *placement;
        animation->hasPlacement = true;
    }
    else
    {
        memset(&animation->placement, 0, sizeof animation->placement);
        animation->placement.preserve_aspect = 1;
        animation->hasPlacement = true;
    }

    if (animation->playing)
    {
        status = Animation_Stop(animation);

        if (status != TERMAGE_STATUS_OK)
        {
            return status;
        }
    }

    animation->currentIndex = 0U;
    animation->loopsCompleted = 0U;
    animation->playing = true;
    animation->redrawCount = 0U;
    animation->nextDueMs = nowMs;

    if (animation->streaming)
    {
        status = Animation_StreamPlay(animation, nowMs, nextDueMs);

        if (status != TERMAGE_STATUS_OK)
        {
            if (status != TERMAGE_STATUS_WOULD_BLOCK)
            {
                (void)Animation_StreamStop(animation);
            }
            animation->playing = false;
            return status;
        }
    }

    status = AnimationRenderer_Prepare(animation);

    if (status != TERMAGE_STATUS_OK)
    {
        animation->playing = false;
        if (animation->streaming)
        {
            (void)Animation_StreamStop(animation);
        }
        return status;
    }

    if (!animation->streaming &&
        animation->context->capabilities.kittyGraphicsAnimation)
    {
        status = KittyGraphicsAnim_Play(animation);

        if (status != TERMAGE_STATUS_OK)
        {
            (void)AnimationRenderer_Stop(animation);
            animation->playing = false;
            return status;
        }

        animation->terminalDriven = true;
        animation->renderer->terminalDriven = true;

        if (nextDueMs != NULL)
        {
            /* Terminal paces; host need not tick. */
            *nextDueMs = 0U;
        }

        return TERMAGE_STATUS_OK;
    }

    /* Basic-only Kitty without animation/edit: try strategy D double-buffer
     * for finite and streaming frames. Soft-fail keeps the existing
     * single-image host-paced submit path. */
    if (Animation_BackendIsKitty(animation) &&
        animation->context->capabilities.kittyGraphicsBasic &&
        !animation->context->capabilities.kittyGraphicsAnimation)
    {
        (void)KittyGraphicsAnim_DoubleBufferPrepare(animation);
    }

    if (animation->streaming && Animation_BackendIsKitty(animation) &&
        animation->context->capabilities.kittyGraphicsAnimation)
    {
        status = KittyGraphicsAnim_LivePrepare(animation);

        if (status != TERMAGE_STATUS_OK)
        {
            (void)AnimationRenderer_Stop(animation);
            (void)Animation_StreamStop(animation);
            animation->playing = false;
            return status;
        }

        Animation_StreamReleaseCurrent(animation);
        animation->terminalDriven = false;

        if (nextDueMs != NULL)
        {
            *nextDueMs = animation->nextDueMs;
        }

        return TERMAGE_STATUS_OK;
    }

    animation->terminalDriven = false;
    status = Animation_DrawCurrent(animation);

    if (status != TERMAGE_STATUS_OK)
    {
        (void)AnimationRenderer_Stop(animation);
        if (animation->streaming)
        {
            (void)Animation_StreamStop(animation);
        }
        animation->playing = false;
        return status;
    }

    if (!animation->streaming)
    {
        animation->nextDueMs = Animation_SaturatingAdd(
            nowMs, (uint64_t)animation->frames[animation->currentIndex].delayMs);
    }

    if (nextDueMs != NULL)
    {
        *nextDueMs = animation->nextDueMs;
    }

    return TERMAGE_STATUS_OK;
}

termage_status Animation_Tick(Animation *animation, uint64_t nowMs,
                              uint64_t *nextDueMs)
{
    termage_status status;
    bool advanced = false;

    if (animation == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (!animation->playing)
    {
        if (nextDueMs != NULL)
        {
            *nextDueMs = 0U;
        }

        return TERMAGE_STATUS_OK;
    }

    if (animation->streaming)
    {
        status = Animation_StreamTick(animation, nowMs, nextDueMs);

        if (status != TERMAGE_STATUS_OK)
        {
            if (status != TERMAGE_STATUS_WOULD_BLOCK)
            {
                (void)AnimationRenderer_Stop(animation);
                (void)Animation_StreamStop(animation);
            }
            return status;
        }

        if (animation->streamCurrent != NULL)
        {
            status = Animation_DrawCurrent(animation);

            if (status != TERMAGE_STATUS_OK)
            {
                (void)AnimationRenderer_Stop(animation);
                (void)Animation_StreamStop(animation);
                return status;
            }
        }
        else if (!animation->playing)
        {
            status = AnimationRenderer_Stop(animation);
            (void)Animation_StreamStop(animation);
            if (nextDueMs != NULL)
            {
                *nextDueMs = 0U;
            }
            return status;
        }

        return TERMAGE_STATUS_OK;
    }

    if (animation->terminalDriven)
    {
        if (nextDueMs != NULL)
        {
            *nextDueMs = 0U;
        }

        return TERMAGE_STATUS_OK;
    }

    /* Skip-late policy: advance until nextDue is in the future or stopped.
     * At most one redraw per tick (never queue unbounded work). */
    while (animation->playing && animation->nextDueMs <= nowMs)
    {
        if (!Animation_AdvanceOne(animation))
        {
            status = AnimationRenderer_Stop(animation);

            if (status != TERMAGE_STATUS_OK)
            {
                return status;
            }

            break;
        }

        animation->nextDueMs = Animation_SaturatingAdd(
            animation->nextDueMs,
            (uint64_t)animation->frames[animation->currentIndex].delayMs);
        advanced = true;

        /* Bound work per tick: if still late after a full loop of frames,
         * snap nextDue forward to avoid spinning. */
        if (animation->currentIndex == 0U &&
            Animation_SaturatingAdd(
                animation->nextDueMs,
                Animation_SaturatingMultiply(
                    (uint64_t)animation->frames[0].delayMs,
                    (uint64_t)animation->frameCount)) <= nowMs)
        {
            animation->nextDueMs = Animation_SaturatingAdd(
                nowMs,
                (uint64_t)animation->frames[animation->currentIndex].delayMs);
            break;
        }
    }

    if (advanced && animation->playing)
    {
        status = Animation_DrawCurrent(animation);

        if (status != TERMAGE_STATUS_OK)
        {
            (void)AnimationRenderer_Stop(animation);
            animation->playing = false;
            return status;
        }
    }

    if (nextDueMs != NULL)
    {
        *nextDueMs = animation->playing ? animation->nextDueMs : 0U;
    }

    return TERMAGE_STATUS_OK;
}

termage_status Animation_Stop(Animation *animation)
{
    termage_status status = TERMAGE_STATUS_OK;

    if (animation == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (animation->renderer != NULL)
    {
        status = AnimationRenderer_Stop(animation);
    }
    else if (animation->terminalDriven && animation->context != NULL &&
             animation->kittyGraphicsImageId != 0U)
    {
        status = KittyGraphicsAnim_Stop(animation->context, animation);
    }

    animation->playing = false;
    animation->terminalDriven = false;
    animation->nextDueMs = 0U;

    if (animation->streaming)
    {
        termage_status streamStatus = Animation_StreamStop(animation);

        if (status == TERMAGE_STATUS_OK)
        {
            status = streamStatus;
        }
    }

    return status;
}
