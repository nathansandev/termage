#include "core.h"

#include <limits.h>
#include <stdlib.h>

#define STREAM_DEFAULT_DURATION_NS (100ULL * 1000ULL * 1000ULL)
#define STREAM_PRODUCER_WAIT_NS (1ULL * 1000ULL * 1000ULL)

static uint64_t Stream_SaturatingAdd(uint64_t value, uint64_t increment)
{
    if (UINT64_MAX - value < increment)
    {
        return UINT64_MAX;
    }

    return value + increment;
}

static uint64_t Stream_MillisecondsToNanoseconds(uint64_t milliseconds)
{
    if (milliseconds > UINT64_MAX / 1000000ULL)
    {
        return UINT64_MAX;
    }

    return milliseconds * 1000000ULL;
}

static uint64_t Stream_NanosecondsToMilliseconds(uint64_t nanoseconds)
{
    if (nanoseconds == UINT64_MAX ||
        nanoseconds > (UINT64_MAX - 999999ULL))
    {
        return UINT64_MAX;
    }

    return (nanoseconds + 999999ULL) / 1000000ULL;
}

static bool Stream_StructValid(uint32_t size, uint32_t version,
                               size_t expected, uint32_t expectedVersion)
{
    return size >= expected && version == expectedVersion;
}

static termage_status Stream_ValidateColor(const termage_color_info *color)
{
    if (color == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (color->struct_size == 0U && color->version == 0U)
    {
        return TERMAGE_STATUS_OK;
    }

    if (!Stream_StructValid(color->struct_size, color->version,
                            sizeof *color, TERMAGE_COLOR_INFO_VERSION))
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    return TERMAGE_STATUS_OK;
}

static termage_status Stream_ValidateView(const termage_frame_view *view,
                                           size_t *spanBytes)
{
    uint64_t pixels;
    uint64_t rowBytes64;
    uint64_t span64;
    ptrdiff_t stride;

    if (view == NULL || spanBytes == NULL ||
        !Stream_StructValid(view->struct_size, view->version, sizeof *view,
                            TERMAGE_FRAME_VIEW_VERSION))
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (view->width == 0U || view->height == 0U)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (view->width > TERMAGE_MAX_IMAGE_DIMENSION ||
        view->height > TERMAGE_MAX_IMAGE_DIMENSION)
    {
        return TERMAGE_STATUS_DECODE;
    }

    pixels = (uint64_t)view->width * (uint64_t)view->height;

    if (pixels > (uint64_t)TERMAGE_MAX_IMAGE_PIXELS)
    {
        return TERMAGE_STATUS_DECODE;
    }

    switch (view->format)
    {
    case TERMAGE_PIXFMT_RGB24:
        rowBytes64 = (uint64_t)view->width * 3ULL;
        break;
    case TERMAGE_PIXFMT_RGBA32:
    case TERMAGE_PIXFMT_BGRA32:
        rowBytes64 = (uint64_t)view->width * 4ULL;
        break;
    case TERMAGE_PIXFMT_YUV420P:
    case TERMAGE_PIXFMT_NV12:
        return TERMAGE_STATUS_UNSUPPORTED;
    default:
        return TERMAGE_STATUS_UNSUPPORTED;
    }

    if (view->plane_count != 1U || view->planes[0] == NULL ||
        view->strides[0] <= 0)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    stride = view->strides[0];

    if ((uint64_t)stride < rowBytes64 ||
        (uint64_t)stride > (uint64_t)SIZE_MAX)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if ((uint64_t)(view->height - 1U) >
        (UINT64_MAX - rowBytes64) / (uint64_t)stride)
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    span64 = (uint64_t)(view->height - 1U) * (uint64_t)stride + rowBytes64;

    if (span64 > (uint64_t)SIZE_MAX)
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    if (Stream_ValidateColor(&view->color) != TERMAGE_STATUS_OK)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    *spanBytes = (size_t)span64;
    return TERMAGE_STATUS_OK;
}

static void Stream_ReleaseExternal(AnimationFrameRef *frame)
{
    if (frame->release != NULL && !frame->releaseCalled)
    {
        termage_frame_release_fn release = frame->release;
        void *userData = frame->releaseUserData;

        frame->releaseCalled = true;
        release(userData);
    }
}

static void Stream_DestroyFrame(AnimationFrameRef *frame)
{
    Animation *owner;
    uint32_t plane;

    if (frame == NULL)
    {
        return;
    }

    owner = frame->owner;

    if (owner != NULL && owner->streamWorkingBytes >= frame->accountedBytes)
    {
        owner->streamWorkingBytes -= frame->accountedBytes;
    }

    Stream_ReleaseExternal(frame);

    for (plane = 0U; plane < 4U; ++plane)
    {
        free(frame->ownedPlanes[plane]);
        frame->ownedPlanes[plane] = NULL;
    }

    free(frame);
}

static void Stream_ReleaseFrame(AnimationFrameRef *frame)
{
    if (frame == NULL || frame->refCount == 0U)
    {
        return;
    }

    frame->refCount -= 1U;

    if (frame->refCount == 0U)
    {
        Stream_DestroyFrame(frame);
    }
}

static void Stream_RejectInputRef(termage_frame_ref *ownedRef)
{
    if (ownedRef != NULL && ownedRef->release != NULL)
    {
        termage_frame_release_fn release = ownedRef->release;
        void *userData = ownedRef->release_userdata;

        ownedRef->release = NULL;
        ownedRef->release_userdata = NULL;
        release(userData);
    }

    if (ownedRef != NULL)
    {
        memset(ownedRef, 0, sizeof *ownedRef);
    }
}

static termage_status Stream_ValidateRef(const termage_frame_ref *ownedRef,
                                         size_t *spanBytes)
{
    if (ownedRef == NULL ||
        !Stream_StructValid(ownedRef->struct_size, ownedRef->version,
                            sizeof *ownedRef, TERMAGE_FRAME_REF_VERSION))
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    return Stream_ValidateView(&ownedRef->view, spanBytes);
}

static termage_status Stream_EnsureQueue(Animation *animation)
{
    AnimationFrameRef **queue;

    if (animation == NULL || animation->streamQueueDepth == 0U ||
        sizeof *queue > SIZE_MAX / animation->streamQueueDepth)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (animation->streamQueue != NULL)
    {
        return TERMAGE_STATUS_OK;
    }

    queue = calloc((size_t)animation->streamQueueDepth, sizeof *queue);

    if (queue == NULL)
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    animation->streamQueue = queue;
    animation->streamQueueHead = 0U;
    return TERMAGE_STATUS_OK;
}

static uint64_t Stream_FrameDueNs(const Animation *animation,
                                  const AnimationFrameRef *frame)
{
    uint64_t offset;

    if (!animation->streamHavePts || frame->view.pts_ns <= animation->streamOriginPtsNs)
    {
        return animation->streamOriginNowNs;
    }

    offset = frame->view.pts_ns - animation->streamOriginPtsNs;
    return Stream_SaturatingAdd(animation->streamOriginNowNs, offset);
}

static AnimationFrameRef *Stream_Peek(const Animation *animation)
{
    if (animation->streamQueueCount == 0U)
    {
        return NULL;
    }

    return animation->streamQueue[animation->streamQueueHead];
}

static AnimationFrameRef *Stream_Pop(Animation *animation)
{
    AnimationFrameRef *frame;
    uint32_t index;

    frame = Stream_Peek(animation);

    if (frame == NULL)
    {
        return NULL;
    }

    index = animation->streamQueueHead;
    animation->streamQueue[index] = NULL;
    animation->streamQueueHead =
        (index + 1U) % animation->streamQueueDepth;
    animation->streamQueueCount -= 1U;
    return frame;
}

static termage_status Stream_Enqueue(Animation *animation,
                                      AnimationFrameRef *frame)
{
    uint64_t due;
    uint32_t index;

    if (animation->streamQueueCount >= animation->streamQueueDepth)
    {
        if (animation->streamOptions.drop_policy ==
            TERMAGE_ANIMATION_DROP_OLDEST)
        {
            Stream_ReleaseFrame(Stream_Pop(animation));
        }
        else if (animation->streamOptions.drop_policy ==
                 TERMAGE_ANIMATION_DROP_UNTIL_DUE)
        {
            while (animation->streamQueueCount >= animation->streamQueueDepth)
            {
                AnimationFrameRef *oldest = Stream_Peek(animation);

                if (oldest == NULL || !animation->streamHavePts)
                {
                    break;
                }

                due = Stream_FrameDueNs(animation, oldest);

                if (due > animation->streamLastNowNs)
                {
                    break;
                }

                Stream_ReleaseFrame(Stream_Pop(animation));
            }

            if (animation->streamQueueCount >= animation->streamQueueDepth)
            {
                return TERMAGE_STATUS_WOULD_BLOCK;
            }
        }
        else
        {
            return TERMAGE_STATUS_WOULD_BLOCK;
        }
    }

    index = (animation->streamQueueHead + animation->streamQueueCount) %
            animation->streamQueueDepth;

    if (frame->accountedBytes > UINT64_MAX - animation->streamWorkingBytes)
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    animation->streamQueue[index] = frame;
    animation->streamQueueCount += 1U;
    animation->streamWorkingBytes += frame->accountedBytes;

    if (animation->streamWorkingBytes > animation->streamPeakWorkingBytes)
    {
        animation->streamPeakWorkingBytes = animation->streamWorkingBytes;
    }

    return TERMAGE_STATUS_OK;
}

static void Stream_NormalizePts(const Animation *animation,
                                termage_frame_view *view)
{
    uint64_t pts;
    uint64_t duration;

    duration = view->duration_ns == 0U ? STREAM_DEFAULT_DURATION_NS
                                      : view->duration_ns;

    if (view->pts_ns == TERMAGE_FRAME_PTS_UNKNOWN)
    {
        pts = animation->streamHavePts
                  ? Stream_SaturatingAdd(animation->streamLastPtsNs,
                                         animation->streamLastDurationNs)
                  : 0U;
    }
    else
    {
        pts = view->pts_ns;
    }

    if (animation->streamHavePts && pts < animation->streamLastPtsNs)
    {
        pts = animation->streamLastPtsNs;
    }

    view->pts_ns = pts;
    view->duration_ns = duration;
}

static void Stream_CommitPts(Animation *animation,
                             const termage_frame_view *view)
{
    animation->streamHavePts = true;
    animation->streamLastPtsNs = view->pts_ns;
    animation->streamLastDurationNs = view->duration_ns;
}

static termage_status Stream_NewRef(Animation *animation,
                                     const termage_frame_ref *input,
                                     size_t spanBytes,
                                     AnimationFrameRef **out)
{
    AnimationFrameRef *frame;

    frame = calloc(1U, sizeof *frame);

    if (frame == NULL)
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    frame->refCount = 1U;
    frame->view = input->view;
    frame->release = input->release;
    frame->releaseUserData = input->release_userdata;
    frame->accountedBytes = (uint64_t)spanBytes;
    frame->owner = animation;
    *out = frame;
    return TERMAGE_STATUS_OK;
}

static termage_status Stream_NewCopy(Animation *animation,
                                      const termage_frame_view *view,
                                      size_t spanBytes, AnimationFrameRef **out)
{
    AnimationFrameRef *frame;
    size_t rowBytes;
    size_t copyStride;
    size_t bytes;
    uint32_t y;

    frame = calloc(1U, sizeof *frame);

    if (frame == NULL)
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    if (!Termage_SizeMul((size_t)view->width,
                         view->format == TERMAGE_PIXFMT_RGB24 ? 3U : 4U,
                         &rowBytes) ||
        !Termage_SizeMul(rowBytes, (size_t)view->height, &bytes))
    {
        free(frame);
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    copyStride = rowBytes;
    frame->ownedPlanes[0] = malloc(bytes);

    if (frame->ownedPlanes[0] == NULL)
    {
        free(frame);
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    for (y = 0U; y < view->height; ++y)
    {
        memcpy(frame->ownedPlanes[0] + (size_t)y * copyStride,
               view->planes[0] + (size_t)y * (size_t)view->strides[0], rowBytes);
    }

    frame->refCount = 1U;
    frame->view = *view;
    frame->view.planes[0] = frame->ownedPlanes[0];
    frame->view.strides[0] = (ptrdiff_t)copyStride;
    frame->release = NULL;
    frame->releaseUserData = NULL;
    frame->accountedBytes = (uint64_t)bytes;
    frame->owner = animation;
    (void)spanBytes;
    *out = frame;
    return TERMAGE_STATUS_OK;
}

static termage_status Stream_ValidateDimensions(Animation *animation,
                                                const termage_frame_view *view)
{
    if (animation->frameCount != 0U || animation->streamHavePts)
    {
        if (view->width != animation->width || view->height != animation->height)
        {
            return TERMAGE_STATUS_INVALID_ARGUMENT;
        }
    }
    else
    {
        animation->width = view->width;
        animation->height = view->height;
    }

    return TERMAGE_STATUS_OK;
}

static termage_status Stream_Accept(Animation *animation,
                                    AnimationFrameRef *frame)
{
    termage_status status;

    status = Stream_ValidateDimensions(animation, &frame->view);

    if (status != TERMAGE_STATUS_OK)
    {
        Stream_ReleaseFrame(frame);
        return status;
    }

    if (frame->accountedBytes >
        (uint64_t)animation->streamOptions.working_set_bytes ||
        animation->streamWorkingBytes >
            (uint64_t)animation->streamOptions.working_set_bytes -
                frame->accountedBytes)
    {
        Stream_ReleaseFrame(frame);
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    Stream_NormalizePts(animation, &frame->view);
    status = Stream_Enqueue(animation, frame);

    if (status != TERMAGE_STATUS_OK)
    {
        Stream_ReleaseFrame(frame);
        return status;
    }

    Stream_CommitPts(animation, &frame->view);
    animation->streaming = true;
    return TERMAGE_STATUS_OK;
}

static void Stream_CloseSource(Animation *animation, bool cancel)
{
    if (!animation->sourceConfigured || animation->sourceClosed)
    {
        return;
    }

    if (cancel && animation->sourceOps.cancel != NULL)
    {
        animation->sourceOps.cancel(animation->sourceUserData);
    }

    if (animation->sourceOps.close != NULL)
    {
        animation->sourceOps.close(animation->sourceUserData);
    }

    animation->sourceClosed = true;
}

static void Stream_ClearQueue(Animation *animation)
{
    while (animation->streamQueueCount != 0U)
    {
        Stream_ReleaseFrame(Stream_Pop(animation));
    }
}

static void Stream_ReleaseCurrent(Animation *animation)
{
    if (animation->streamCurrent != NULL)
    {
        Stream_ReleaseFrame(animation->streamCurrent);
        animation->streamCurrent = NULL;
    }
}

bool Animation_HasStreamingFrames(const Animation *animation)
{
    return animation != NULL && animation->streaming;
}

termage_status Animation_PushFrameCopy(Animation *animation,
                                       const termage_frame_view *view,
                                       uint64_t ptsNs, uint64_t durationNs)
{
    AnimationFrameRef *frame = NULL;
    termage_frame_view normalized;
    size_t spanBytes;
    termage_status status;

    if (animation == NULL || view == NULL ||
        (animation->playing && !animation->streaming))
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    status = Stream_ValidateView(view, &spanBytes);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    status = Stream_EnsureQueue(animation);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    if ((uint64_t)spanBytes >
        (uint64_t)animation->streamOptions.working_set_bytes)
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    normalized = *view;
    normalized.pts_ns = ptsNs;
    normalized.duration_ns = durationNs;
    status = Stream_NewCopy(animation, &normalized, spanBytes, &frame);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    return Stream_Accept(animation, frame);
}

termage_status Animation_PushFrameRef(Animation *animation,
                                      termage_frame_ref *ownedRef)
{
    AnimationFrameRef *frame = NULL;
    size_t spanBytes;
    termage_status status;

    if (animation == NULL || ownedRef == NULL ||
        (animation->playing && !animation->streaming))
    {
        Stream_RejectInputRef(ownedRef);
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    status = Stream_ValidateRef(ownedRef, &spanBytes);

    if (status != TERMAGE_STATUS_OK)
    {
        Stream_RejectInputRef(ownedRef);
        return status;
    }

    status = Stream_EnsureQueue(animation);

    if (status == TERMAGE_STATUS_OK)
    {
        status = Stream_NewRef(animation, ownedRef, spanBytes, &frame);
    }

    if (status == TERMAGE_STATUS_OK)
    {
        memset(ownedRef, 0, sizeof *ownedRef);
        status = Stream_Accept(animation, frame);
    }

    if (status != TERMAGE_STATUS_OK && frame == NULL)
    {
        Stream_RejectInputRef(ownedRef);
    }

    return status;
}

termage_status Animation_SetSource(Animation *animation,
                                   const termage_frame_source_ops *ops,
                                   void *userData)
{
    if (animation == NULL || ops == NULL || animation->playing ||
        !Stream_StructValid(ops->struct_size, ops->version, sizeof *ops,
                            TERMAGE_FRAME_SOURCE_OPS_VERSION) ||
        ops->next_frame == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    Stream_CloseSource(animation, true);
    animation->sourceOps = *ops;
    animation->sourceUserData = userData;
    animation->sourceConfigured = true;
    animation->sourceClosed = false;
    animation->streamEnded = false;
    animation->streamCancelled = false;
    animation->streamError = false;
    animation->streaming = true;
    return TERMAGE_STATUS_OK;
}

termage_status Animation_EndStream(Animation *animation)
{
    if (animation == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    animation->streamEnded = true;
    Stream_CloseSource(animation, false);
    return TERMAGE_STATUS_OK;
}

termage_status Animation_SetOptions(Animation *animation,
                                    const termage_animation_options *options)
{
    if (animation == NULL || options == NULL || animation->playing ||
        animation->streamQueueCount != 0U ||
        !Stream_StructValid(options->struct_size, options->version,
                            sizeof *options, TERMAGE_ANIMATION_OPTIONS_VERSION) ||
        options->queue_depth == 0U || options->queue_depth > 4096U ||
        options->working_set_bytes == 0U ||
        options->drop_policy > TERMAGE_ANIMATION_BACKPRESSURE ||
        options->prepared_queue_depth > 2U)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    animation->streamOptions = *options;
    animation->streamQueueDepth = options->queue_depth;

    if (animation->streamQueue != NULL)
    {
        free(animation->streamQueue);
        animation->streamQueue = NULL;
    }

    animation->streamQueueHead = 0U;

    return TERMAGE_STATUS_OK;
}

termage_status Animation_StreamPump(Animation *animation)
{
    if (animation == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (!animation->sourceConfigured || animation->streamEnded ||
        animation->sourceClosed)
    {
        return TERMAGE_STATUS_OK;
    }

    while (animation->streamQueueCount < animation->streamQueueDepth)
    {
        termage_frame_ref ownedRef = TERMAGE_FRAME_REF_INIT;
        int result = animation->sourceOps.next_frame(animation->sourceUserData,
                                                     &ownedRef);

        if (result == 0)
        {
            animation->streamEnded = true;
            Stream_CloseSource(animation, false);
            return TERMAGE_STATUS_OK;
        }

        if (result < 0)
        {
            Stream_RejectInputRef(&ownedRef);
            animation->streamError = true;
            Stream_CloseSource(animation, true);
            return TERMAGE_STATUS_IO;
        }

        if (result != 1)
        {
            if (result == TERMAGE_FRAME_SOURCE_NOT_READY)
            {
                Stream_RejectInputRef(&ownedRef);
                return animation->streamQueueCount != 0U
                           ? TERMAGE_STATUS_OK
                           : TERMAGE_STATUS_WOULD_BLOCK;
            }

            Stream_RejectInputRef(&ownedRef);
            animation->streamError = true;
            Stream_CloseSource(animation, true);
            return TERMAGE_STATUS_PROTOCOL;
        }

        if (Animation_PushFrameRef(animation, &ownedRef) != TERMAGE_STATUS_OK)
        {
            animation->streamError = true;
            Stream_CloseSource(animation, true);
            return TERMAGE_STATUS_IO;
        }
    }

    return TERMAGE_STATUS_OK;
}

termage_status Animation_StreamPlay(Animation *animation, uint64_t nowMs,
                                    uint64_t *nextDueMs)
{
    termage_status status;
    AnimationFrameRef *frame;

    status = Animation_StreamPump(animation);

    if (status == TERMAGE_STATUS_WOULD_BLOCK)
    {
        animation->streamNextDueNs = Stream_SaturatingAdd(
            Stream_MillisecondsToNanoseconds(nowMs), STREAM_PRODUCER_WAIT_NS);
        animation->nextDueMs = Stream_NanosecondsToMilliseconds(
            animation->streamNextDueNs);
        if (nextDueMs != NULL)
        {
            *nextDueMs = Stream_NanosecondsToMilliseconds(
                animation->streamNextDueNs);
        }
        return status;
    }

    Stream_ReleaseCurrent(animation);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    frame = Stream_Pop(animation);

    if (frame == NULL)
    {
        return animation->streamError ? TERMAGE_STATUS_IO
                                       : TERMAGE_STATUS_TIMEOUT;
    }

    animation->streamOriginPtsNs = frame->view.pts_ns;
    animation->streamOriginNowNs = Stream_MillisecondsToNanoseconds(nowMs);
    animation->streamLastNowNs = animation->streamOriginNowNs;
    animation->streamNextDueNs = Stream_SaturatingAdd(
        Stream_FrameDueNs(animation, frame), frame->view.duration_ns);
    animation->streamCurrent = frame;

    if (nextDueMs != NULL)
    {
        *nextDueMs = Stream_NanosecondsToMilliseconds(animation->streamNextDueNs);
    }

    animation->nextDueMs = Stream_NanosecondsToMilliseconds(
        animation->streamNextDueNs);

    return TERMAGE_STATUS_OK;
}

termage_status Animation_StreamTick(Animation *animation, uint64_t nowMs,
                                    uint64_t *nextDueMs)
{
    uint64_t nowNs;
    termage_status status;
    AnimationFrameRef *selected = NULL;

    nowNs = Stream_MillisecondsToNanoseconds(nowMs);
    animation->streamLastNowNs = nowNs;
    Stream_ReleaseCurrent(animation);
    status = Animation_StreamPump(animation);

    if (status == TERMAGE_STATUS_WOULD_BLOCK)
    {
        animation->streamNextDueNs = Stream_SaturatingAdd(
            nowNs, STREAM_PRODUCER_WAIT_NS);
        animation->nextDueMs = Stream_NanosecondsToMilliseconds(
            animation->streamNextDueNs);
        if (nextDueMs != NULL)
        {
            *nextDueMs = Stream_NanosecondsToMilliseconds(
                animation->streamNextDueNs);
        }
        return status;
    }

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    if (nowNs < animation->streamNextDueNs)
    {
        if (nextDueMs != NULL)
        {
            *nextDueMs = Stream_NanosecondsToMilliseconds(
                animation->streamNextDueNs);
        }

        return TERMAGE_STATUS_OK;
    }

    while (animation->streamQueueCount != 0U)
    {
        AnimationFrameRef *candidate = Stream_Peek(animation);

        if (candidate == NULL || Stream_FrameDueNs(animation, candidate) > nowNs)
        {
            break;
        }

        Stream_ReleaseFrame(selected);
        selected = Stream_Pop(animation);
    }

    if (selected != NULL && animation->streamOptions.max_lateness_ns != 0U)
    {
        uint64_t selectedDue = Stream_FrameDueNs(animation, selected);

        if (nowNs > selectedDue &&
            nowNs - selectedDue > animation->streamOptions.max_lateness_ns)
        {
            Stream_ReleaseFrame(selected);
            selected = NULL;
        }
    }

    if (selected == NULL)
    {
        if (animation->streamQueueCount != 0U)
        {
            animation->streamNextDueNs = Stream_FrameDueNs(
                animation, Stream_Peek(animation));
        }

        if (nextDueMs != NULL)
        {
            *nextDueMs = Stream_NanosecondsToMilliseconds(
                animation->streamNextDueNs);
        }

        if (animation->streamQueueCount != 0U)
        {
            return TERMAGE_STATUS_OK;
        }

        if (animation->streamEnded || animation->streamError)
        {
            animation->playing = false;
            if (nextDueMs != NULL)
            {
                *nextDueMs = 0U;
            }
            return animation->streamError ? TERMAGE_STATUS_IO
                                           : TERMAGE_STATUS_OK;
        }

        animation->streamNextDueNs = Stream_SaturatingAdd(
            nowNs, STREAM_PRODUCER_WAIT_NS);
        animation->nextDueMs = Stream_NanosecondsToMilliseconds(
            animation->streamNextDueNs);
        if (nextDueMs != NULL)
        {
            *nextDueMs = Stream_NanosecondsToMilliseconds(
                animation->streamNextDueNs);
        }

        return TERMAGE_STATUS_WOULD_BLOCK;
    }

    animation->streamNextDueNs = Stream_SaturatingAdd(
        Stream_FrameDueNs(animation, selected), selected->view.duration_ns);
    animation->streamCurrent = selected;

    if (nextDueMs != NULL)
    {
        *nextDueMs = Stream_NanosecondsToMilliseconds(animation->streamNextDueNs);
    }

    animation->nextDueMs = Stream_NanosecondsToMilliseconds(
        animation->streamNextDueNs);

    return TERMAGE_STATUS_OK;
}

termage_status Animation_StreamStop(Animation *animation)
{
    if (animation == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    Stream_ReleaseCurrent(animation);
    Stream_ClearQueue(animation);
    Stream_CloseSource(animation, true);
    animation->streamCancelled = true;
    animation->streamEnded = true;
    animation->playing = false;
    return TERMAGE_STATUS_OK;
}

termage_status Animation_StreamPrepareImage(Animation *animation, Image *image)
{
    const termage_frame_view *view;
    size_t bytes;
    size_t rowBytes;
    size_t renderStride;
    uint32_t y;
    uint32_t x;

    if (animation == NULL || image == NULL || animation->streamCurrent == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    view = &animation->streamCurrent->view;
    if (!Termage_SizeMul((size_t)animation->width, 4U, &bytes) ||
        !Termage_SizeMul(bytes, (size_t)animation->height, &bytes))
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    if (!Termage_SizeMul((size_t)animation->width, 4U, &renderStride))
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    if (bytes > animation->streamRenderBytes)
    {
        uint64_t oldBytes = (uint64_t)animation->streamRenderBytes;
        uint64_t newTotal;
        uint8_t *grown;

        if (oldBytes > animation->streamWorkingBytes ||
            (uint64_t)bytes > UINT64_MAX -
                                   (animation->streamWorkingBytes - oldBytes))
        {
            return TERMAGE_STATUS_OUT_OF_MEMORY;
        }

        newTotal = animation->streamWorkingBytes - oldBytes + (uint64_t)bytes;

        if (newTotal > (uint64_t)animation->streamOptions.working_set_bytes)
        {
            return TERMAGE_STATUS_OUT_OF_MEMORY;
        }

        grown = realloc(animation->streamRenderPixels, bytes);

        if (grown == NULL)
        {
            return TERMAGE_STATUS_OUT_OF_MEMORY;
        }

        animation->streamRenderPixels = grown;
        animation->streamRenderBytes = bytes;
        animation->streamWorkingBytes = newTotal;
    }

    if (!Termage_SizeMul((size_t)view->width,
                         view->format == TERMAGE_PIXFMT_RGB24 ? 3U : 4U,
                         &rowBytes))
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    for (y = 0U; y < view->height; ++y)
    {
        const uint8_t *source =
            view->planes[0] + (size_t)y * (size_t)view->strides[0];
        uint8_t *destination =
            animation->streamRenderPixels + (size_t)y * renderStride;

        if (view->format == TERMAGE_PIXFMT_RGB24)
        {
            for (x = 0U; x < view->width; ++x)
            {
                destination[(size_t)x * 4U] = source[(size_t)x * 3U];
                destination[(size_t)x * 4U + 1U] = source[(size_t)x * 3U + 1U];
                destination[(size_t)x * 4U + 2U] = source[(size_t)x * 3U + 2U];
                destination[(size_t)x * 4U + 3U] = 255U;
            }
        }
        else if (view->format == TERMAGE_PIXFMT_RGBA32)
        {
            memcpy(destination, source, rowBytes);
        }
        else
        {
            for (x = 0U; x < view->width; ++x)
            {
                destination[(size_t)x * 4U] = source[(size_t)x * 4U + 2U];
                destination[(size_t)x * 4U + 1U] = source[(size_t)x * 4U + 1U];
                destination[(size_t)x * 4U + 2U] = source[(size_t)x * 4U];
                destination[(size_t)x * 4U + 3U] = source[(size_t)x * 4U + 3U];
            }
        }
    }

    image->pixels = animation->streamRenderPixels;
    image->width = animation->width;
    image->height = animation->height;
    image->stride = (uint32_t)renderStride;
    image->frameCount = 1U;
    image->isOpaque = false;
    return TERMAGE_STATUS_OK;
}

void Animation_StreamReleaseCurrent(Animation *animation)
{
    if (animation != NULL)
    {
        Stream_ReleaseCurrent(animation);
    }
}

void Animation_StreamDestroy(Animation *animation)
{
    if (animation == NULL)
    {
        return;
    }

    (void)Animation_StreamStop(animation);
    free(animation->streamQueue);
    animation->streamQueue = NULL;
    free(animation->streamRenderPixels);
    animation->streamRenderPixels = NULL;
    animation->streamRenderBytes = 0U;
    animation->streamWorkingBytes = 0U;
}
