#include "core.h"
#include "termage.h"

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
    int failNext;
    int calls;
} Capture;

static int Capture_Ensure(Capture *capture, size_t additional)
{
    size_t needed;
    uint8_t *grown;

    if (additional > SIZE_MAX - capture->count)
    {
        return -1;
    }

    needed = capture->count + additional;
    if (needed <= capture->capacity)
    {
        return 0;
    }

    if (capture->capacity == 0)
    {
        capture->capacity = 64;
    }
    while (capture->capacity < needed)
    {
        if (capture->capacity > SIZE_MAX / 2)
        {
            capture->capacity = needed;
            break;
        }
        capture->capacity *= 2;
    }

    grown = realloc(capture->data, capture->capacity);
    if (grown == NULL)
    {
        return -1;
    }
    capture->data = grown;
    return 0;
}

static int CaptureWrite(void *userData, const void *data, size_t size)
{
    Capture *capture = userData;

    capture->calls += 1;
    if (capture->failNext)
    {
        capture->failNext = 0;
        return 1;
    }

    if (Capture_Ensure(capture, size) != 0)
    {
        return 1;
    }

    if (size > 0)
    {
        memcpy(capture->data + capture->count, data, size);
    }
    capture->count += size;
    return 0;
}

int main(void)
{
    termage_context *context = NULL;
    termage_config config;
    Capture capture;
    Context *ctx;
    const char payload[] = "termage-bytes";
    termage_status status;

    memset(&capture, 0, sizeof capture);
    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.write_fn = CaptureWrite;
    config.write_user_data = &capture;

    CHECK(termage_context_create(&context, &config) == TERMAGE_STATUS_OK);
    ctx = (Context *)context;

    /* capturing write_fn receives exactly the bytes emitted */
    CHECK(Context_Emit(ctx, payload, sizeof payload - 1u) == TERMAGE_STATUS_OK);
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);
    CHECK(capture.calls == 1);
    CHECK(capture.count == sizeof payload - 1u);
    CHECK(memcmp(capture.data, payload, sizeof payload - 1u) == 0);

    /* write_fn returning nonzero -> IO */
    CHECK(Context_Emit(ctx, "x", 1) == TERMAGE_STATUS_OK);
    capture.failNext = 1;
    status = termage_flush(context);
    CHECK(status == TERMAGE_STATUS_IO);

    /* buffer still holds unflushed data after failed write_fn; clear via
     * successful path after resetting fail flag */
    capture.failNext = 0;
    capture.count = 0;
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);
    CHECK(capture.count == 1);
    CHECK(capture.data[0] == 'x');

    termage_context_destroy(context);
    context = NULL;

    /* flush with no sink returns IO when buffer is non-empty */
    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    CHECK(termage_context_create(&context, &config) == TERMAGE_STATUS_OK);
    ctx = (Context *)context;
    CHECK(Context_Emit(ctx, "y", 1) == TERMAGE_STATUS_OK);
    CHECK(termage_flush(context) == TERMAGE_STATUS_IO);
    /* empty flush with no sink is OK */
    Buffer_Clear(&ctx->emitBuffer);
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);
    termage_context_destroy(context);

    free(capture.data);
    return 0;
}
