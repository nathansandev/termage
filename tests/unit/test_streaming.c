#include "core.h"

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

static int Test_Write(void *userData, const void *data, size_t size)
{
    (void)userData;
    (void)data;
    (void)size;
    return 0;
}

typedef struct ReleaseState
{
    uint32_t releases;
    uint32_t closes;
    uint32_t cancels;
    uint32_t nextCalls;
    uint32_t notReadyCalls;
    uint32_t writeCalls;
} ReleaseState;

static int Test_SubmitFailureWrite(void *userData, const void *data,
                                   size_t size)
{
    ReleaseState *state = userData;

    (void)data;
    (void)size;
    state->writeCalls += 1U;
    return state->writeCalls == 2U ? 1 : 0;
}

static void Test_Release(void *userData)
{
    ReleaseState *state = userData;
    state->releases += 1U;
}

static termage_frame_ref Test_Ref(uint8_t *pixels, uint64_t ptsNs,
                                  uint64_t durationNs, ReleaseState *state)
{
    termage_frame_ref ref = TERMAGE_FRAME_REF_INIT;

    ref.view = (termage_frame_view)TERMAGE_FRAME_VIEW_INIT;
    ref.view.planes[0] = pixels;
    ref.view.strides[0] = 4;
    ref.view.width = 1;
    ref.view.height = 1;
    ref.view.plane_count = 1;
    ref.view.format = TERMAGE_PIXFMT_RGBA32;
    ref.view.pts_ns = ptsNs;
    ref.view.duration_ns = durationNs;
    ref.release = Test_Release;
    ref.release_userdata = state;
    return ref;
}

static termage_frame_view Test_View(uint8_t *pixels, uint64_t ptsNs,
                                    uint64_t durationNs)
{
    termage_frame_view view = TERMAGE_FRAME_VIEW_INIT;

    view.planes[0] = pixels;
    view.strides[0] = 4;
    view.width = 1;
    view.height = 1;
    view.plane_count = 1;
    view.format = TERMAGE_PIXFMT_RGBA32;
    view.pts_ns = ptsNs;
    view.duration_ns = durationNs;
    return view;
}

static int Test_Validation(void)
{
    termage_animation *animation = NULL;
    termage_frame_ref ref = TERMAGE_FRAME_REF_INIT;
    ReleaseState state;
    uint8_t pixel[4] = {255U, 0U, 0U, 255U};
    termage_frame_view view;

    memset(&state, 0, sizeof state);
    CHECK(termage_animation_create(NULL, &animation) == TERMAGE_STATUS_OK);

    view = Test_View(pixel, 0U, 10000000U);
    view.planes[0] = NULL;
    CHECK(termage_animation_push_frame_copy(animation, &view, 0U, 0U) ==
          TERMAGE_STATUS_INVALID_ARGUMENT);

    ref.view = Test_View(pixel, 0U, 10000000U);
    ref.view.format = TERMAGE_PIXFMT_YUV420P;
    ref.release = Test_Release;
    ref.release_userdata = &state;
    CHECK(termage_animation_push_frame_ref(animation, &ref) ==
          TERMAGE_STATUS_UNSUPPORTED);
    CHECK(state.releases == 1U);

    ref = Test_Ref(pixel, 0U, 10000000U, &state);
    ref.view.strides[0] = 3;
    CHECK(termage_animation_push_frame_ref(animation, &ref) ==
          TERMAGE_STATUS_INVALID_ARGUMENT);
    CHECK(state.releases == 2U);

    termage_animation_destroy(animation);
    return 0;
}

static int Test_ReleaseLifecycle(void)
{
    termage_animation_options options = TERMAGE_ANIMATION_OPTIONS_INIT;
    termage_animation *animation = NULL;
    ReleaseState state;
    uint8_t pixel[4] = {0U, 1U, 2U, 255U};
    termage_frame_ref first;
    termage_frame_ref second;

    memset(&state, 0, sizeof state);
    options.queue_depth = 1U;
    CHECK(termage_animation_create(NULL, &animation) == TERMAGE_STATUS_OK);
    CHECK(termage_animation_set_options(animation, &options) ==
          TERMAGE_STATUS_OK);

    first = Test_Ref(pixel, 0U, 10000000U, &state);
    second = Test_Ref(pixel, 10000000U, 10000000U, &state);
    CHECK(termage_animation_push_frame_ref(animation, &first) ==
          TERMAGE_STATUS_OK);
    CHECK(termage_animation_push_frame_ref(animation, &second) ==
          TERMAGE_STATUS_OK);
    CHECK(state.releases == 1U);
    CHECK(termage_animation_stop(animation) == TERMAGE_STATUS_OK);
    CHECK(state.releases == 2U);
    termage_animation_destroy(animation);
    CHECK(state.releases == 2U);

    memset(&state, 0, sizeof state);
    options.drop_policy = TERMAGE_ANIMATION_BACKPRESSURE;
    CHECK(termage_animation_create(NULL, &animation) == TERMAGE_STATUS_OK);
    CHECK(termage_animation_set_options(animation, &options) ==
          TERMAGE_STATUS_OK);
    first = Test_Ref(pixel, 0U, 10000000U, &state);
    second = Test_Ref(pixel, 10000000U, 10000000U, &state);
    CHECK(termage_animation_push_frame_ref(animation, &first) ==
          TERMAGE_STATUS_OK);
    CHECK(termage_animation_push_frame_ref(animation, &second) ==
          TERMAGE_STATUS_WOULD_BLOCK);
    CHECK(state.releases == 1U);
    termage_animation_destroy(animation);
    CHECK(state.releases == 2U);
    return 0;
}

static int Test_SourceNext(void *userData, termage_frame_ref *out)
{
    ReleaseState *state = userData;
    static uint8_t pixel[4] = {0U, 0U, 255U, 255U};

    state->nextCalls += 1U;
    if (state->nextCalls > 1U)
    {
        return 0;
    }

    *out = Test_Ref(pixel, 0U, 10000000U, state);
    return 1;
}

static void Test_SourceClose(void *userData)
{
    ReleaseState *state = userData;
    state->closes += 1U;
}

static void Test_SourceCancel(void *userData)
{
    ReleaseState *state = userData;
    state->cancels += 1U;
}

static int Test_SourceInfinite(void *userData, termage_frame_ref *out)
{
    ReleaseState *state = userData;
    static uint8_t pixel[4] = {0U, 255U, 0U, 255U};

    state->nextCalls += 1U;
    *out = Test_Ref(pixel, (uint64_t)state->nextCalls * 10000000U,
                    10000000U, state);
    return 1;
}

static int Test_SourceError(void *userData, termage_frame_ref *out)
{
    ReleaseState *state = userData;
    static uint8_t pixel[4] = {255U, 0U, 255U, 255U};

    *out = Test_Ref(pixel, 0U, 10000000U, state);
    return -1;
}

static int Test_SourceNotReady(void *userData, termage_frame_ref *out)
{
    ReleaseState *state = userData;
    static uint8_t pixel[4] = {32U, 64U, 128U, 255U};

    state->nextCalls += 1U;
    if (state->nextCalls == 1U || state->nextCalls == 3U)
    {
        state->notReadyCalls += 1U;
        return TERMAGE_FRAME_SOURCE_NOT_READY;
    }

    if (state->nextCalls > 3U)
    {
        return 0;
    }

    *out = Test_Ref(pixel, 0U, 10000000U, state);
    return 1;
}

static int Test_SourceEofAndCancel(void)
{
    termage_frame_source_ops ops = {
        .struct_size = (uint32_t)sizeof(termage_frame_source_ops),
        .version = TERMAGE_FRAME_SOURCE_OPS_VERSION,
        .next_frame = NULL,
        .seek = NULL,
        .close = NULL,
        .cancel = NULL};
    termage_animation *animation = NULL;
    ReleaseState state;

    memset(&state, 0, sizeof state);
    ops.next_frame = Test_SourceNext;
    ops.close = Test_SourceClose;
    ops.cancel = Test_SourceCancel;
    CHECK(termage_animation_create(NULL, &animation) == TERMAGE_STATUS_OK);
    CHECK(termage_animation_set_source(animation, &ops, &state) ==
          TERMAGE_STATUS_OK);
    CHECK(Animation_StreamPump((Animation *)animation) == TERMAGE_STATUS_OK);
    CHECK(state.nextCalls == 2U && state.closes == 1U);
    CHECK(state.releases == 0U);
    termage_animation_destroy(animation);
    CHECK(state.releases == 1U && state.cancels == 0U);

    memset(&state, 0, sizeof state);
    ops.next_frame = Test_SourceInfinite;
    CHECK(termage_animation_create(NULL, &animation) == TERMAGE_STATUS_OK);
    CHECK(termage_animation_set_source(animation, &ops, &state) ==
          TERMAGE_STATUS_OK);
    CHECK(Animation_StreamPump((Animation *)animation) == TERMAGE_STATUS_OK);
    CHECK(termage_animation_stop(animation) == TERMAGE_STATUS_OK);
    CHECK(state.releases == 3U && state.cancels == 1U && state.closes == 1U);
    termage_animation_destroy(animation);

    memset(&state, 0, sizeof state);
    ops.next_frame = Test_SourceError;
    CHECK(termage_animation_create(NULL, &animation) == TERMAGE_STATUS_OK);
    CHECK(termage_animation_set_source(animation, &ops, &state) ==
          TERMAGE_STATUS_OK);
    CHECK(Animation_StreamPump((Animation *)animation) == TERMAGE_STATUS_IO);
    CHECK(state.releases == 1U && state.cancels == 1U && state.closes == 1U);
    termage_animation_destroy(animation);
    return 0;
}

static int Test_QueueReplacementAndPtsRollback(void)
{
    termage_animation_options options = TERMAGE_ANIMATION_OPTIONS_INIT;
    termage_animation *animation = NULL;
    Animation *internal;
    termage_frame_view view;
    uint8_t pixel[4] = {1U, 2U, 3U, 255U};
    uint64_t nextDue = 0U;

    options.queue_depth = 3U;
    CHECK(termage_animation_create(NULL, &animation) == TERMAGE_STATUS_OK);
    CHECK(termage_animation_set_options(animation, &options) ==
          TERMAGE_STATUS_OK);
    view = Test_View(pixel, 0U, 10000000U);
    CHECK(termage_animation_push_frame_copy(animation, &view, 0U,
                                             10000000U) == TERMAGE_STATUS_OK);
    CHECK(termage_animation_push_frame_copy(animation, &view, 10000000U,
                                             10000000U) == TERMAGE_STATUS_OK);
    internal = (Animation *)animation;
    CHECK(Animation_StreamPlay(internal, 0U, &nextDue) == TERMAGE_STATUS_OK);
    Animation_StreamReleaseCurrent(internal);
    CHECK(Animation_StreamTick(internal, 10U, &nextDue) == TERMAGE_STATUS_OK);
    Animation_StreamReleaseCurrent(internal);
    CHECK(internal->streamQueueCount == 0U);

    options.queue_depth = 1U;
    CHECK(termage_animation_set_options(animation, &options) ==
          TERMAGE_STATUS_OK);
    CHECK(internal->streamQueueHead == 0U);
    CHECK(termage_animation_push_frame_copy(animation, &view, 20000000U,
                                             10000000U) == TERMAGE_STATUS_OK);
    CHECK(Animation_StreamPlay(internal, 20U, &nextDue) == TERMAGE_STATUS_OK);
    CHECK(internal->streamCurrent != NULL);
    CHECK(internal->streamCurrent->view.pts_ns == 20000000U);
    Animation_StreamReleaseCurrent(internal);
    termage_animation_destroy(animation);

    options.queue_depth = 1U;
    options.drop_policy = TERMAGE_ANIMATION_BACKPRESSURE;
    animation = NULL;
    CHECK(termage_animation_create(NULL, &animation) == TERMAGE_STATUS_OK);
    CHECK(termage_animation_set_options(animation, &options) ==
          TERMAGE_STATUS_OK);
    view = Test_View(pixel, 0U, 10000000U);
    CHECK(termage_animation_push_frame_copy(animation, &view, 0U,
                                             10000000U) == TERMAGE_STATUS_OK);
    view.pts_ns = TERMAGE_FRAME_PTS_UNKNOWN;
    CHECK(termage_animation_push_frame_copy(animation, &view,
                                             TERMAGE_FRAME_PTS_UNKNOWN,
                                             10000000U) ==
          TERMAGE_STATUS_WOULD_BLOCK);
    internal = (Animation *)animation;
    CHECK(Animation_StreamPlay(internal, 0U, &nextDue) == TERMAGE_STATUS_OK);
    CHECK(termage_animation_push_frame_copy(animation, &view,
                                             TERMAGE_FRAME_PTS_UNKNOWN,
                                             10000000U) == TERMAGE_STATUS_OK);
    CHECK(internal->streamQueue[internal->streamQueueHead]->view.pts_ns ==
          10000000U);
    termage_animation_destroy(animation);
    return 0;
}

static int Test_SourceNotReadyAndProducerWait(void)
{
    termage_frame_source_ops ops = {
        .struct_size = (uint32_t)sizeof(termage_frame_source_ops),
        .version = TERMAGE_FRAME_SOURCE_OPS_VERSION,
        .next_frame = NULL,
        .seek = NULL,
        .close = NULL,
        .cancel = NULL};
    termage_animation_options options = TERMAGE_ANIMATION_OPTIONS_INIT;
    termage_animation *animation = NULL;
    Animation *internal;
    ReleaseState state;
    uint64_t nextDue = 0U;

    memset(&state, 0, sizeof state);
    ops.next_frame = Test_SourceNotReady;
    ops.close = Test_SourceClose;
    ops.cancel = Test_SourceCancel;
    CHECK(termage_animation_create(NULL, &animation) == TERMAGE_STATUS_OK);
    options.queue_depth = 1U;
    CHECK(termage_animation_set_options(animation, &options) ==
          TERMAGE_STATUS_OK);
    CHECK(termage_animation_set_source(animation, &ops, &state) ==
          TERMAGE_STATUS_OK);
    internal = (Animation *)animation;
    CHECK(Animation_StreamPlay(internal, 100U, &nextDue) ==
          TERMAGE_STATUS_WOULD_BLOCK);
    CHECK(nextDue > 100U);
    CHECK(!internal->sourceClosed);

    CHECK(Animation_StreamPlay(internal, 101U, &nextDue) ==
          TERMAGE_STATUS_OK);
    CHECK(internal->streamCurrent != NULL);
    Animation_StreamReleaseCurrent(internal);
    internal->playing = true;
    CHECK(Animation_StreamTick(internal, 111U, &nextDue) ==
          TERMAGE_STATUS_WOULD_BLOCK);
    CHECK(nextDue > 111U);
    CHECK(internal->playing);
    CHECK(!internal->sourceClosed);
    CHECK(state.notReadyCalls == 2U);
    termage_animation_destroy(animation);
    CHECK(state.cancels == 1U && state.closes == 1U);

    {
        termage_config config;
        termage_context *publicContext = NULL;
        termage_animation *publicAnimation = NULL;
        ReleaseState publicState;

        memset(&config, 0, sizeof config);
        memset(&publicState, 0, sizeof publicState);
        config.write_fd = -1;
        config.write_fn = Test_Write;
        config.protocol_override = (int)TERMAGE_PROTOCOL_HALFBLOCK;
        CHECK(termage_context_create(&publicContext, &config) ==
              TERMAGE_STATUS_OK);
        CHECK(termage_animation_create(publicContext, &publicAnimation) ==
              TERMAGE_STATUS_OK);
        CHECK(termage_animation_set_source(publicAnimation, &ops, &publicState) ==
              TERMAGE_STATUS_OK);
        CHECK(termage_animation_play(publicAnimation, NULL, 100U, &nextDue) ==
              TERMAGE_STATUS_WOULD_BLOCK);
        CHECK(nextDue > 100U);
        CHECK(!((Animation *)publicAnimation)->sourceClosed);
        termage_animation_destroy(publicAnimation);
        termage_context_destroy(publicContext);
    }

    return 0;
}

static int Test_AllocationFailureAndCancellationDuringSubmit(void)
{
    termage_animation_options options = TERMAGE_ANIMATION_OPTIONS_INIT;
    termage_animation_options submitOptions = TERMAGE_ANIMATION_OPTIONS_INIT;
    termage_animation *animation = NULL;
    termage_frame_ref ref;
    ReleaseState state;
    uint8_t pixel[4] = {9U, 8U, 7U, 255U};

    memset(&state, 0, sizeof state);
    options.queue_depth = 1U;
    options.working_set_bytes = 3U;
    CHECK(termage_animation_create(NULL, &animation) == TERMAGE_STATUS_OK);
    CHECK(termage_animation_set_options(animation, &options) ==
          TERMAGE_STATUS_OK);
    ref = Test_Ref(pixel, 0U, 10000000U, &state);
    CHECK(termage_animation_push_frame_ref(animation, &ref) ==
          TERMAGE_STATUS_OUT_OF_MEMORY);
    CHECK(state.releases == 1U);
    CHECK(termage_animation_stop(animation) == TERMAGE_STATUS_OK);
    termage_animation_destroy(animation);
    CHECK(state.releases == 1U);

    {
        termage_config config;
        termage_context *context = NULL;
        termage_animation *errorAnimation = NULL;
        termage_frame_source_ops ops = {
            .struct_size = (uint32_t)sizeof(termage_frame_source_ops),
            .version = TERMAGE_FRAME_SOURCE_OPS_VERSION,
            .next_frame = Test_SourceInfinite,
            .seek = NULL,
            .close = Test_SourceClose,
            .cancel = Test_SourceCancel};
        Context *raw;

        memset(&config, 0, sizeof config);
        config.write_fd = -1;
        config.write_fn = Test_SubmitFailureWrite;
        config.write_user_data = &state;
        config.protocol_override = (int)TERMAGE_PROTOCOL_HALFBLOCK;
        CHECK(termage_context_create(&context, &config) == TERMAGE_STATUS_OK);
        raw = (Context *)context;
        raw->metrics.cell_width_px = 1U;
        raw->metrics.cell_height_px = 2U;
        raw->metrics.grid_cols = 80U;
        raw->metrics.grid_rows = 24U;
        raw->metricsExact = true;
        CHECK(termage_animation_create(context, &errorAnimation) ==
              TERMAGE_STATUS_OK);
        submitOptions.queue_depth = 1U;
        submitOptions.working_set_bytes = 8U;
        CHECK(termage_animation_set_options(errorAnimation, &submitOptions) ==
              TERMAGE_STATUS_OK);
        CHECK(termage_animation_set_source(errorAnimation, &ops, &state) ==
              TERMAGE_STATUS_OK);
        CHECK(termage_animation_play(errorAnimation, NULL, 0U, NULL) ==
              TERMAGE_STATUS_IO);
        CHECK(state.writeCalls >= 2U);
        CHECK(state.releases == 2U);
        CHECK(state.cancels == 1U && state.closes == 1U);

        CHECK(termage_animation_stop(errorAnimation) == TERMAGE_STATUS_OK);
        termage_animation_destroy(errorAnimation);
        CHECK(state.releases == 2U);
        CHECK(state.cancels == 1U && state.closes == 1U);
        termage_context_destroy(context);
    }

    return 0;
}

static int Test_PtsAndBoundedMemory(void)
{
    termage_animation *animation = NULL;
    Animation *internal;
    termage_animation_options options = TERMAGE_ANIMATION_OPTIONS_INIT;
    uint8_t pixel[4] = {255U, 255U, 255U, 255U};
    uint64_t nextDue = 0U;
    uint32_t i;
    termage_frame_view view;

    options.queue_depth = 3U;
    CHECK(termage_animation_create(NULL, &animation) == TERMAGE_STATUS_OK);
    CHECK(termage_animation_set_options(animation, &options) ==
          TERMAGE_STATUS_OK);
    view = Test_View(pixel, 0U, 10000000U);
    CHECK(termage_animation_push_frame_copy(animation, &view, 0U,
                                             10000000U) == TERMAGE_STATUS_OK);
    view = Test_View(pixel, 0U, 10000000U);
    CHECK(termage_animation_push_frame_copy(animation, &view, 0U,
                                             10000000U) == TERMAGE_STATUS_OK);
    view = Test_View(pixel, 30000000U, 10000000U);
    CHECK(termage_animation_push_frame_copy(animation, &view, 30000000U,
                                             10000000U) == TERMAGE_STATUS_OK);

    internal = (Animation *)animation;
    CHECK(Animation_StreamPlay(internal, 1000U, &nextDue) ==
          TERMAGE_STATUS_OK);
    CHECK(nextDue == 1010U);
    Animation_StreamReleaseCurrent(internal);
    CHECK(Animation_StreamTick(internal, 1010U, &nextDue) ==
          TERMAGE_STATUS_OK);
    CHECK(internal->streamCurrent != NULL);
    CHECK(internal->streamCurrent->view.pts_ns == 0U);
    Animation_StreamReleaseCurrent(internal);
    CHECK(Animation_StreamTick(internal, 1030U, &nextDue) ==
          TERMAGE_STATUS_OK);
    CHECK(internal->streamCurrent != NULL);
    Animation_StreamReleaseCurrent(internal);

    for (i = 0U; i < 10000U; ++i)
    {
        view = Test_View(pixel, i, 1U);
        CHECK(termage_animation_push_frame_copy(animation, &view, i, 1U) ==
              TERMAGE_STATUS_OK);
    }
    CHECK(internal->streamQueueCount <= options.queue_depth);
    CHECK(internal->streamPeakWorkingBytes <=
          (uint64_t)options.working_set_bytes);
    CHECK(termage_animation_stop(animation) == TERMAGE_STATUS_OK);
    CHECK(internal->streamWorkingBytes == 0U);
    termage_animation_destroy(animation);
    return 0;
}

static int Test_FrameSpanAndPreparedBudget(void)
{
    termage_animation_options options = TERMAGE_ANIMATION_OPTIONS_INIT;
    termage_animation *animation = NULL;
    termage_frame_view view = TERMAGE_FRAME_VIEW_INIT;
    uint8_t pixel[4] = {0U, 0U, 0U, 255U};

    options.working_set_bytes = 4U;
    CHECK(termage_animation_create(NULL, &animation) == TERMAGE_STATUS_OK);
    CHECK(termage_animation_set_options(animation, &options) ==
          TERMAGE_STATUS_OK);

    view.planes[0] = pixel;
    view.strides[0] = PTRDIFF_MAX;
    view.width = 1U;
    view.height = 2U;
    view.plane_count = 1U;
    view.format = TERMAGE_PIXFMT_RGBA32;
    CHECK(termage_animation_push_frame_copy(animation, &view, 0U, 1U) ==
          TERMAGE_STATUS_OUT_OF_MEMORY);

    view.strides[0] = 4;
    view.height = 1U;
    CHECK(termage_animation_push_frame_copy(animation, &view, 0U, 1U) ==
          TERMAGE_STATUS_OK);
    termage_animation_destroy(animation);
    return 0;
}

int main(void)
{
    if (Test_Validation() != 0 || Test_ReleaseLifecycle() != 0 ||
        Test_SourceEofAndCancel() != 0 ||
        Test_QueueReplacementAndPtsRollback() != 0 ||
        Test_SourceNotReadyAndProducerWait() != 0 ||
        Test_AllocationFailureAndCancellationDuringSubmit() != 0 ||
        Test_PtsAndBoundedMemory() != 0 ||
        Test_FrameSpanAndPreparedBudget() != 0)
    {
        return 1;
    }

    return 0;
}
