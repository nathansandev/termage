#if !defined(_POSIX_C_SOURCE) && !defined(_GNU_SOURCE) && \
    !defined(_DEFAULT_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "core.h"

#include "passthrough/tmux.h"

#include <errno.h>
#include <time.h>
#include <unistd.h>

static uint64_t Writer_NowNs(void)
{
    struct timespec now;

    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0)
    {
        return 0U;
    }

    return (uint64_t)now.tv_sec * 1000000000ULL + (uint64_t)now.tv_nsec;
}

static void Writer_RecordDuration(Context *context, uint64_t started)
{
    uint64_t finished;

    if (context == NULL || started == 0U)
    {
        return;
    }

    finished = Writer_NowNs();

    if (finished >= started)
    {
        context->writerWriteDurationNs += finished - started;
    }
}

static termage_status Writer_FlushWrappedPending(Context *context)
{
    size_t offset = 0U;
    size_t remaining;
    termage_status status = TERMAGE_STATUS_OK;

    if (context == NULL || context->writerWrappedPending.count == 0U)
    {
        return TERMAGE_STATUS_OK;
    }

    if (context->writeFd < 0)
    {
        return TERMAGE_STATUS_IO;
    }

    remaining = context->writerWrappedPending.count;

    while (remaining > 0U)
    {
        ssize_t written = write(context->writeFd,
                                context->writerWrappedPending.data + offset,
                                remaining);

        if (written < 0)
        {
            if (errno == EINTR)
            {
                continue;
            }

            status = TERMAGE_STATUS_IO;
            break;
        }

        if (written == 0)
        {
            status = TERMAGE_STATUS_IO;
            break;
        }

        offset += (size_t)written;
        remaining -= (size_t)written;
        context->writerBytesWritten += (uint64_t)written;
    }

    if (status != TERMAGE_STATUS_OK)
    {
        if (offset > 0U)
        {
            memmove(context->writerWrappedPending.data,
                    context->writerWrappedPending.data + offset, remaining);
            context->writerWrappedPending.count = remaining;
        }

        return status;
    }

    Buffer_Clear(&context->writerWrappedPending);
    return TERMAGE_STATUS_OK;
}

termage_status Writer_Flush(Context *context)
{
    Buffer wrappedBuffer;
    const uint8_t *data;
    size_t remaining;
    size_t offset;
    bool hasWrappedBuffer = false;
    bool wrappedTransferred = false;
    termage_status status = TERMAGE_STATUS_OK;
    uint64_t started;

    if (context == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (context->emitBuffer.count == 0U &&
        context->writerWrappedPending.count == 0U)
    {
        return TERMAGE_STATUS_OK;
    }

    offset = 0U;
    started = Writer_NowNs();

    if (context->writerWrappedPending.count != 0U)
    {
        status = Writer_FlushWrappedPending(context);

        if (status != TERMAGE_STATUS_OK)
        {
            goto finish;
        }

        if (context->emitBuffer.count == 0U)
        {
            goto finish;
        }
    }

    data = context->emitBuffer.data;
    remaining = context->emitBuffer.count;

    /* Multiplexer framing is a writer concern, outside every encoder and
     * therefore outside packet boundaries visible to a callback. */
    if (context->tmuxWrap)
    {
        if (!Buffer_InitLimited(&wrappedBuffer, context->emitBuffer.count,
                                TERMAGE_WRITER_MAX_PACKET_BYTES))
        {
            return TERMAGE_STATUS_OUT_OF_MEMORY;
        }

        status = Tmux_Wrap(&wrappedBuffer, &context->emitBuffer);

        if (status != TERMAGE_STATUS_OK)
        {
            Buffer_Destroy(&wrappedBuffer);
            return status;
        }

        data = wrappedBuffer.data;
        remaining = wrappedBuffer.count;

        if (remaining > (size_t)TERMAGE_WRITER_MAX_PACKET_BYTES)
        {
            Buffer_Destroy(&wrappedBuffer);
            return TERMAGE_STATUS_IO;
        }

        hasWrappedBuffer = true;
    }

    if (context->writeFn != NULL)
    {
        /* The callback ABI has no progress result. A failed callback is
         * intentionally not retried by this layer. Public Context_Flush keeps
         * its historical retryable buffer for compatibility; sessions use
         * Writer_FlushSession below and drop this ambiguous packet. */
        if (context->writeFn(context->writeUserData, data + offset,
                             remaining) != 0)
        {
            status = TERMAGE_STATUS_IO;
        }
        else
        {
            context->writerBytesWritten += (uint64_t)remaining;
            Buffer_Clear(&context->emitBuffer);
        }
    }
    else if (context->writeFd >= 0)
    {
        while (remaining > 0U)
        {
            ssize_t written = write(context->writeFd, data + offset,
                                    remaining);

            if (written < 0)
            {
                if (errno == EINTR)
                {
                    continue;
                }

                status = TERMAGE_STATUS_IO;
                break;
            }

            if (written == 0)
            {
                status = TERMAGE_STATUS_IO;
                break;
            }

            offset += (size_t)written;
            remaining -= (size_t)written;
            context->writerBytesWritten += (uint64_t)written;
        }

        if (status == TERMAGE_STATUS_OK && remaining == 0U)
        {
            Buffer_Clear(&context->emitBuffer);
        }
        else if (hasWrappedBuffer && remaining > 0U)
        {
            memmove(wrappedBuffer.data, wrappedBuffer.data + offset, remaining);
            wrappedBuffer.count = remaining;
            Buffer_Destroy(&context->writerWrappedPending);
            context->writerWrappedPending = wrappedBuffer;
            memset(&wrappedBuffer, 0, sizeof wrappedBuffer);
            wrappedTransferred = true;
            Buffer_Clear(&context->emitBuffer);
        }
        else if (offset > 0U)
        {
            memmove(context->emitBuffer.data,
                    context->emitBuffer.data + offset, remaining);
            context->emitBuffer.count = remaining;
        }
    }
    else
    {
        status = TERMAGE_STATUS_IO;
    }

finish:
    if (hasWrappedBuffer && !wrappedTransferred)
    {
        Buffer_Destroy(&wrappedBuffer);
    }

    context->writerPacketCount += 1U;
    Writer_RecordDuration(context, started);
    return status;
}

termage_status Writer_FlushSession(Context *context)
{
    termage_status status;

    status = Writer_Flush(context);

    if (status != TERMAGE_STATUS_OK && context != NULL)
    {
        if (context->writerWrappedPending.count == 0U)
        {
            /* Without an exact fd suffix, session output has no safe retry
             * state and retains the existing drop-on-failure behavior. */
            Buffer_Clear(&context->emitBuffer);
        }
        context->writerPendingPacketBytes = 0U;
    }

    return status;
}

termage_status Writer_BeginPacket(Context *context, size_t estimate)
{
    if (context == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (context->emitBuffer.count != 0U)
    {
        return TERMAGE_STATUS_IO;
    }

    if (estimate > (size_t)TERMAGE_WRITER_MAX_PACKET_BYTES ||
        context->writerPendingPacketBytes != TERMAGE_WRITER_PENDING_PACKET_BYTES)
    {
        return TERMAGE_STATUS_IO;
    }

    return TERMAGE_STATUS_OK;
}

termage_status Writer_EndPacket(Context *context, size_t start)
{
    size_t packetSize;

    if (context == NULL || start > context->emitBuffer.count)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    packetSize = context->emitBuffer.count - start;

    if (packetSize > (size_t)TERMAGE_WRITER_MAX_PACKET_BYTES)
    {
        context->emitBuffer.count = start;
        return TERMAGE_STATUS_IO;
    }

    return TERMAGE_STATUS_OK;
}

termage_status Writer_EmitCursorSave(Context *context)
{
    static const char sequence[] = "\x1b" "7";

    return Context_Emit(context, sequence, sizeof sequence - 1U);
}

termage_status Writer_EmitCursorRestore(Context *context)
{
    static const char sequence[] = "\x1b" "8";

    return Context_Emit(context, sequence, sizeof sequence - 1U);
}

termage_status Writer_BeginSynchronized(Context *context)
{
    static const char sequence[] = "\x1b[?2026h";
    termage_status status;

    if (context == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    /* No current backend fixture proves this mode, so the capability record
     * keeps it disabled by default. The wrapper is ready for a fixture-backed
     * capability without changing one-shot output. */
    if (!context->capabilities.synchronizedOutput)
    {
        return TERMAGE_STATUS_OK;
    }

    status = Context_Emit(context, sequence, sizeof sequence - 1U);

    if (status == TERMAGE_STATUS_OK)
    {
        context->writerSynchronizedOpen = true;
    }

    return status;
}

termage_status Writer_EndSynchronized(Context *context)
{
    static const char sequence[] = "\x1b[?2026l";
    termage_status status;

    if (context == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (!context->writerSynchronizedOpen)
    {
        return TERMAGE_STATUS_OK;
    }

    status = Context_Emit(context, sequence, sizeof sequence - 1U);

    if (status == TERMAGE_STATUS_OK)
    {
        context->writerSynchronizedOpen = false;
    }

    return status;
}
