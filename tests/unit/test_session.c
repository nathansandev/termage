#include "core.h"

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
    size_t count;
    size_t capacity;
    int calls;
    int failNext;
} Capture;

static int CaptureWrite(void *userData, const void *data, size_t size)
{
    Capture *capture = userData;
    uint8_t *grown;
    size_t capacity;

    if (size > SIZE_MAX - capture->count)
    {
        return 1;
    }

    capture->calls += 1;

    if (capture->failNext != 0)
    {
        capture->failNext = 0;
        return 1;
    }

    if (capture->count + size > capture->capacity)
    {
        capacity = capture->capacity == 0U ? 256U : capture->capacity;

        while (capacity < capture->count + size)
        {
            if (capacity > SIZE_MAX / 2U)
            {
                capacity = capture->count + size;
                break;
            }

            capacity *= 2U;
        }

        grown = realloc(capture->data, capacity);

        if (grown == NULL)
        {
            return 1;
        }

        capture->data = grown;
        capture->capacity = capacity;
    }

    if (size > 0U)
    {
        memcpy(capture->data + capture->count, data, size);
        capture->count += size;
    }

    return 0;
}

static int CaptureContains(const Capture *capture, const char *text)
{
    size_t length = strlen(text);
    size_t index;

    if (length == 0U || length > capture->count)
    {
        return 0;
    }

    for (index = 0U; index + length <= capture->count; ++index)
    {
        if (memcmp(capture->data + index, text, length) == 0)
        {
            return 1;
        }
    }

    return 0;
}

static termage_status TestSmallEncodedDraw(Context *context,
                                           const Image *image,
                                           const termage_placement *placement)
{
    (void)image;
    (void)placement;
    return Context_Emit(context, "x", 1U);
}

static const BackendVTable s_smallEncodedBackend = {
    TERMAGE_PROTOCOL_NONE,
    TestSmallEncodedDraw,
    NULL,
    NULL,
    NULL,
    {false, false, false, false, false, false, false, false, false, false,
     false, false, false, false},
    NULL,
    NULL};

static int TestSessionRegionAndCursor(void)
{
    static const uint8_t red[4] = {255U, 0U, 0U, 255U};
    static const uint8_t blue[4] = {0U, 0U, 255U, 255U};
    termage_config config;
    termage_context *publicContext = NULL;
    termage_animation *publicAnimation = NULL;
    Context *context;
    Animation *animation;
    Capture capture;
    uint64_t nextDue = 0U;
    int callsAfterFailure;

    memset(&config, 0, sizeof config);
    memset(&capture, 0, sizeof capture);
    config.write_fd = -1;
    config.write_fn = CaptureWrite;
    config.write_user_data = &capture;
    config.protocol_override = (int)TERMAGE_PROTOCOL_HALFBLOCK;

    CHECK(termage_context_create(&publicContext, &config) == TERMAGE_STATUS_OK);
    context = (Context *)publicContext;
    context->metrics.cell_width_px = 1U;
    context->metrics.cell_height_px = 2U;
    context->metrics.grid_cols = 80U;
    context->metrics.grid_rows = 24U;
    context->metricsExact = true;

    CHECK(termage_animation_create(publicContext, &publicAnimation) ==
          TERMAGE_STATUS_OK);
    CHECK(termage_animation_feed_frame(publicAnimation, red, 1U, 1U, 4U, 10U) ==
          TERMAGE_STATUS_OK);
    CHECK(termage_animation_feed_frame(publicAnimation, blue, 1U, 1U, 4U, 10U) ==
          TERMAGE_STATUS_OK);
    CHECK(termage_animation_set_loop(publicAnimation, 0U) == TERMAGE_STATUS_OK);

    CHECK(termage_animation_play(publicAnimation, NULL, 100U, &nextDue) ==
          TERMAGE_STATUS_OK);
    animation = (Animation *)publicAnimation;
    CHECK(animation->renderer != NULL);
    CHECK(animation->renderer->targetCellCols == 1U);
    CHECK(animation->renderer->targetCellRows == 1U);
    CHECK(CaptureContains(&capture, "\x1b" "7"));
    CHECK(context->writerPendingPacketBytes == TERMAGE_WRITER_PENDING_PACKET_BYTES);
    CHECK(AnimationRenderer_ReprepareResize(animation) ==
          TERMAGE_STATUS_UNSUPPORTED);

    CHECK(termage_animation_tick(publicAnimation, nextDue, &nextDue) ==
          TERMAGE_STATUS_OK);
    CHECK(animation->redrawCount == 2U);
    CHECK(capture.calls == 3);
    CHECK(CaptureContains(&capture, "\x1b" "8"));

    capture.failNext = 1;
    CHECK(termage_animation_tick(publicAnimation, nextDue, &nextDue) ==
          TERMAGE_STATUS_IO);
    CHECK(animation->renderer != NULL);
    CHECK(animation->renderer->prepared == false);
    CHECK(context->rendererSessionActive == false);
    callsAfterFailure = capture.calls;
    CHECK(context->emitBuffer.count == 0U);
    CHECK(termage_flush(publicContext) == TERMAGE_STATUS_OK);
    CHECK(capture.calls == callsAfterFailure);

    CHECK(termage_animation_stop(publicAnimation) == TERMAGE_STATUS_OK);
    CHECK(capture.count >= 2U);
    CHECK(memcmp(capture.data + capture.count - 2U, "\x1b" "8", 2U) == 0);
    CHECK(context->rendererSessionActive == false);

    termage_animation_destroy(publicAnimation);
    termage_context_destroy(publicContext);
    free(capture.data);
    return 0;
}

static int TestWriterBudgetAndTmux(void)
{
    termage_config config;
    termage_context *publicContext = NULL;
    Context *context;
    Capture capture;
    size_t start;

    memset(&config, 0, sizeof config);
    memset(&capture, 0, sizeof capture);
    config.write_fd = -1;
    config.write_fn = CaptureWrite;
    config.write_user_data = &capture;
    CHECK(termage_context_create(&publicContext, &config) == TERMAGE_STATUS_OK);
    context = (Context *)publicContext;
    context->tmuxWrap = true;

    CHECK(Writer_BeginPacket(context,
                             (size_t)TERMAGE_WRITER_MAX_PACKET_BYTES + 1U) ==
          TERMAGE_STATUS_IO);
    CHECK(Writer_BeginPacket(context, 1U) == TERMAGE_STATUS_OK);
    start = context->emitBuffer.count;
    CHECK(Context_Emit(context, "\x1b[2J", 4U) == TERMAGE_STATUS_OK);
    CHECK(Writer_EndPacket(context, start) == TERMAGE_STATUS_OK);
    CHECK(Writer_FlushSession(context) == TERMAGE_STATUS_OK);
    CHECK(CaptureContains(&capture, "\x1bPtmux;"));
    CHECK(context->writerBytesWritten > 0U);
    CHECK(context->writerPacketCount > 0U);

    termage_context_destroy(publicContext);
    free(capture.data);
    return 0;
}

static int TestEncodedPacketBudgetDoesNotUseRawEstimate(void)
{
    termage_config config;
    termage_context *publicContext = NULL;
    termage_animation *publicAnimation = NULL;
    Context *context;
    Animation *animation;
    Capture capture;

    memset(&config, 0, sizeof config);
    memset(&capture, 0, sizeof capture);
    config.write_fd = -1;
    config.write_fn = CaptureWrite;
    config.write_user_data = &capture;
    CHECK(termage_context_create(&publicContext, &config) == TERMAGE_STATUS_OK);
    context = (Context *)publicContext;
    context->backend = &s_smallEncodedBackend;
    context->metrics.cell_width_px = 1U;
    context->metrics.cell_height_px = 1U;
    context->metrics.grid_cols = 4096U;
    context->metrics.grid_rows = 4096U;
    context->metricsExact = true;

    CHECK(termage_animation_create(publicContext, &publicAnimation) ==
          TERMAGE_STATUS_OK);
    animation = (Animation *)publicAnimation;
    animation->width = 4096U;
    animation->height = 4096U;
    animation->placement.preserve_aspect = 1;
    animation->frames = calloc(1U, sizeof *animation->frames);
    CHECK(animation->frames != NULL);
    animation->frameCapacity = 1U;
    animation->frameCount = 1U;
    animation->frames[0].pixels = calloc(1U, 1U);
    CHECK(animation->frames[0].pixels != NULL);

    /* 4096*4096*4 is greater than the writer packet cap, while the fake
     * backend emits one encoded byte. The actual packet must be accepted. */
    CHECK(AnimationRenderer_Prepare(animation) == TERMAGE_STATUS_OK);
    CHECK(AnimationRenderer_Submit(animation) == TERMAGE_STATUS_OK);
    CHECK(capture.count > 0U);

    AnimationRenderer_Destroy(animation);
    termage_animation_destroy(publicAnimation);
    termage_context_destroy(publicContext);
    free(capture.data);
    return 0;
}

int main(void)
{
    return TestSessionRegionAndCursor() != 0 || TestWriterBudgetAndTmux() != 0 ||
           TestEncodedPacketBudgetDoesNotUseRawEstimate() != 0;
}
