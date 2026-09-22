#include "core.h"
#include "passthrough/tmux.h"
#include "termage.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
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

static int DrainNonblocking(int fd, uint8_t *data, size_t capacity,
                            size_t *count)
{
    for (;;)
    {
        ssize_t readCount;

        if (*count == capacity)
        {
            return 0;
        }

        readCount = read(fd, data + *count, capacity - *count);
        if (readCount > 0)
        {
            *count += (size_t)readCount;
            continue;
        }

        if (readCount < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
        {
            return 0;
        }

        if (readCount < 0 && errno == EINTR)
        {
            continue;
        }

        return readCount == 0 ? 0 : -1;
    }
}

static int TestPartialFdWriteOrdering(void)
{
    const size_t payloadSize = 2u * 1024u * 1024u;
    int pipeFds[2] = {-1, -1};
    termage_context *context = NULL;
    Context *raw;
    termage_config config;
    uint8_t *expected = NULL;
    uint8_t *observed = NULL;
    size_t observedSize = 0u;
    int flags;
    int attempt;
    termage_status status;
    int result = 1;

    expected = malloc(payloadSize);
    observed = malloc(payloadSize);
    CHECK(expected != NULL && observed != NULL);
    for (size_t index = 0u; index < payloadSize; ++index)
    {
        expected[index] = (uint8_t)((index * 37u + 11u) & 0xffu);
    }

    CHECK(pipe(pipeFds) == 0);
    flags = fcntl(pipeFds[0], F_GETFL, 0);
    CHECK(flags >= 0 && fcntl(pipeFds[0], F_SETFL, flags | O_NONBLOCK) == 0);
    flags = fcntl(pipeFds[1], F_GETFL, 0);
    CHECK(flags >= 0 && fcntl(pipeFds[1], F_SETFL, flags | O_NONBLOCK) == 0);

    memset(&config, 0, sizeof config);
    config.write_fd = pipeFds[1];
    CHECK(termage_context_create(&context, &config) == TERMAGE_STATUS_OK);
    raw = (Context *)context;
    CHECK(Context_Emit(raw, expected, payloadSize) == TERMAGE_STATUS_OK);

    status = termage_flush(context);
    CHECK(status == TERMAGE_STATUS_IO);
    CHECK(raw->emitBuffer.count < payloadSize);
    CHECK(raw->writerBytesWritten > 0u);

    for (attempt = 0; attempt < 256 && raw->emitBuffer.count != 0u; ++attempt)
    {
        CHECK(DrainNonblocking(pipeFds[0], observed, payloadSize,
                               &observedSize) == 0);
        status = termage_flush(context);
        CHECK(status == TERMAGE_STATUS_OK || status == TERMAGE_STATUS_IO);
    }

    CHECK(raw->emitBuffer.count == 0u);
    CHECK(DrainNonblocking(pipeFds[0], observed, payloadSize, &observedSize) ==
          0);
    CHECK(observedSize == payloadSize);
    CHECK(memcmp(observed, expected, payloadSize) == 0);
    CHECK(raw->writerBytesWritten == (uint64_t)payloadSize);
    result = 0;

    termage_context_destroy(context);
    context = NULL;
    (void)close(pipeFds[0]);
    (void)close(pipeFds[1]);
    free(observed);
    free(expected);
    return result;
}

static int TestPartialTmuxWriteOrdering(void)
{
    static const uint8_t sequence[] = "\x1b[31m";
    const size_t rawCapacity = 2U * 1024U * 1024U;
    const size_t sequenceSize = sizeof sequence - 1U;
    const size_t repetitionCount = rawCapacity / sequenceSize;
    const size_t payloadSize = repetitionCount * sequenceSize;
    int pipeFds[2] = {-1, -1};
    termage_context *context = NULL;
    Context *rawContext;
    termage_config config;
    Buffer rawPacket;
    Buffer expectedPacket;
    Buffer trailerRaw;
    Buffer trailerPacket;
    uint8_t *payload = NULL;
    uint8_t *observed = NULL;
    size_t observedSize = 0U;
    size_t observedCapacity;
    int flags;
    int attempt;
    termage_status status;

    memset(&rawPacket, 0, sizeof rawPacket);
    memset(&expectedPacket, 0, sizeof expectedPacket);
    memset(&trailerRaw, 0, sizeof trailerRaw);
    memset(&trailerPacket, 0, sizeof trailerPacket);
    payload = malloc(payloadSize);
    CHECK(payload != NULL);

    for (size_t index = 0U; index < repetitionCount; ++index)
    {
        memcpy(payload + index * sequenceSize, sequence, sequenceSize);
    }

    CHECK(Buffer_Init(&rawPacket, 0U));
    CHECK(Buffer_Init(&expectedPacket, 0U));
    CHECK(Buffer_Append(&rawPacket, payload, payloadSize));
    CHECK(Tmux_Wrap(&expectedPacket, &rawPacket) == TERMAGE_STATUS_OK);
    CHECK(expectedPacket.count <= (size_t)TERMAGE_WRITER_MAX_PACKET_BYTES);
    observedCapacity = expectedPacket.count + 64U;
    observed = malloc(observedCapacity);
    CHECK(observed != NULL);

    CHECK(pipe(pipeFds) == 0);
    flags = fcntl(pipeFds[0], F_GETFL, 0);
    CHECK(flags >= 0 && fcntl(pipeFds[0], F_SETFL, flags | O_NONBLOCK) == 0);
    flags = fcntl(pipeFds[1], F_GETFL, 0);
    CHECK(flags >= 0 && fcntl(pipeFds[1], F_SETFL, flags | O_NONBLOCK) == 0);

    memset(&config, 0, sizeof config);
    config.write_fd = pipeFds[1];
    CHECK(termage_context_create(&context, &config) == TERMAGE_STATUS_OK);
    rawContext = (Context *)context;
    rawContext->tmuxWrap = true;
    CHECK(Context_Emit(rawContext, payload, payloadSize) == TERMAGE_STATUS_OK);

    status = Writer_FlushSession(rawContext);
    CHECK(status == TERMAGE_STATUS_IO);
    CHECK(rawContext->emitBuffer.count == 0U);
    CHECK(rawContext->writerWrappedPending.count > 0U);
    CHECK(Buffer_Init(&trailerRaw, 0U));
    CHECK(Buffer_Init(&trailerPacket, 0U));
    CHECK(Buffer_AppendCString(&trailerRaw, "\x1b[32m"));
    CHECK(Tmux_Wrap(&trailerPacket, &trailerRaw) == TERMAGE_STATUS_OK);
    CHECK(Context_Emit(rawContext, trailerRaw.data, trailerRaw.count) ==
          TERMAGE_STATUS_OK);
    CHECK(Buffer_Append(&expectedPacket, trailerPacket.data,
                        trailerPacket.count));
    CHECK(expectedPacket.count <= (size_t)TERMAGE_WRITER_MAX_PACKET_BYTES);

    for (attempt = 0;
         attempt < 256 && rawContext->writerWrappedPending.count != 0U;
         ++attempt)
    {
        CHECK(DrainNonblocking(pipeFds[0], observed, expectedPacket.count,
                               &observedSize) == 0);
        status = Writer_FlushSession(rawContext);
        CHECK(status == TERMAGE_STATUS_OK || status == TERMAGE_STATUS_IO);
    }

    CHECK(rawContext->emitBuffer.count == 0U);
    CHECK(rawContext->writerWrappedPending.count == 0U);
    if (observedSize < expectedPacket.count)
    {
        CHECK(DrainNonblocking(pipeFds[0], observed, expectedPacket.count,
                               &observedSize) == 0);
    }
    CHECK(observedSize == expectedPacket.count);
    CHECK(memcmp(observed, expectedPacket.data, expectedPacket.count) == 0);
    CHECK(rawContext->writerBytesWritten == (uint64_t)expectedPacket.count);

    termage_context_destroy(context);
    (void)close(pipeFds[0]);
    (void)close(pipeFds[1]);
    Buffer_Destroy(&trailerPacket);
    Buffer_Destroy(&trailerRaw);
    Buffer_Destroy(&expectedPacket);
    Buffer_Destroy(&rawPacket);
    free(observed);
    free(payload);
    return 0;
}

int main(void)
{
    termage_context *context = NULL;
    termage_config config;
    Capture capture;
    Context *ctx;
    const char payload[] = "termage-bytes";
    uint8_t *limitPayload;
    termage_status status;

    memset(&capture, 0, sizeof capture);
    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.write_fn = CaptureWrite;
    config.write_user_data = &capture;

    CHECK(termage_context_create(&context, &config) == TERMAGE_STATUS_OK);
    ctx = (Context *)context;

    limitPayload = malloc((size_t)TERMAGE_WRITER_MAX_PACKET_BYTES);
    CHECK(limitPayload != NULL);
    memset(limitPayload, 0xA5, (size_t)TERMAGE_WRITER_MAX_PACKET_BYTES);
    CHECK(Context_Emit(ctx, limitPayload,
                       (size_t)TERMAGE_WRITER_MAX_PACKET_BYTES) ==
          TERMAGE_STATUS_OK);
    CHECK(Context_Emit(ctx, payload, 1U) == TERMAGE_STATUS_IO);
    Buffer_Clear(&ctx->emitBuffer);
    free(limitPayload);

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

    CHECK(TestPartialFdWriteOrdering() == 0);
    CHECK(TestPartialTmuxWriteOrdering() == 0);
    free(capture.data);
    return 0;
}
