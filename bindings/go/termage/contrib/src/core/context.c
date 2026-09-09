#include "core.h"

#include "detect/resp_parser.h"
#include "passthrough/tmux.h"

#include <errno.h>
#include <stdlib.h>
#include <unistd.h>

static termage_status Context_ValidateConfig(const termage_config *config)
{
    if (config->probe_timeout_ms < 0 || config->probe_timeout_ms > 10000)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (config->protocol_override < 0 ||
        config->protocol_override > (int)TERMAGE_PROTOCOL_KITTY_GRAPHICS)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (config->color_depth_hint != 0 &&
        config->color_depth_hint != 24 &&
        config->color_depth_hint != 256 &&
        config->color_depth_hint != 16)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (config->sixel_dither < 0 || config->sixel_dither > 1)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    return TERMAGE_STATUS_OK;
}

termage_status Context_Init(Context *context, const termage_config *config)
{
    termage_status status;

    if (context == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    memset(context, 0, sizeof *context);
    context->writeFd = -1;
    context->probeTimeoutMs = TERMAGE_DEFAULT_PROBE_TIMEOUT_MS;
    context->backgroundRgba = TERMAGE_DEFAULT_BG_RGBA;
    context->protocol = TERMAGE_PROTOCOL_NONE;
    context->backend = Backend_Get(TERMAGE_PROTOCOL_NONE);

    if (config != NULL)
    {
        status = Context_ValidateConfig(config);

        if (status != TERMAGE_STATUS_OK)
        {
            return status;
        }

        context->writeFd = config->write_fd;
        context->writeFn = config->write_fn;
        context->writeUserData = config->write_user_data;
        context->probeTimeoutMs =
            config->probe_timeout_ms == 0
                ? TERMAGE_DEFAULT_PROBE_TIMEOUT_MS
                : config->probe_timeout_ms;
        context->protocolOverride = config->protocol_override;
        context->colorDepthHint = config->color_depth_hint;

        if (config->background_rgba != 0)
        {
            context->backgroundRgba = config->background_rgba;
        }

        context->sixelDither = config->sixel_dither;
    }

    if (!Buffer_Init(&context->emitBuffer, 4096))
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    context->backend = Backend_Get(context->protocol);

    return TERMAGE_STATUS_OK;
}

void Context_Deinit(Context *context)
{
    if (context == NULL)
    {
        return;
    }

    if (context->backend != NULL && context->backend->DeleteAll != NULL &&
        context->protocolResolved)
    {
        context->backend->DeleteAll(context);
    }

    /* Flush pending teardown bytes (e.g. Kitty graphics protocol delete-all) before the emit
     * buffer is destroyed. */
    (void)Context_Flush(context);

    if (context->probeParser != NULL)
    {
        RespParser_Destroy(context->probeParser);
        free(context->probeParser);
        context->probeParser = NULL;
    }

    Buffer_Destroy(&context->emitBuffer);
    context->backend = NULL;
}

termage_status Context_Emit(Context *context, const void *data, size_t size)
{
    if (!Buffer_Append(&context->emitBuffer, data, size))
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    return TERMAGE_STATUS_OK;
}

termage_status Context_Flush(Context *context)
{
    Buffer wrappedBuffer;
    const uint8_t *data;
    size_t remaining;
    size_t offset;
    bool hasWrappedBuffer = false;
    termage_status status = TERMAGE_STATUS_OK;

    if (context == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (context->emitBuffer.count == 0)
    {
        return TERMAGE_STATUS_OK;
    }

    data = context->emitBuffer.data;
    remaining = context->emitBuffer.count;
    offset = 0;

    if (context->tmuxWrap)
    {
        if (!Buffer_Init(&wrappedBuffer, context->emitBuffer.count))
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
        hasWrappedBuffer = true;
    }

    if (context->writeFn != NULL)
    {
        if (context->writeFn(context->writeUserData, data + offset,
                             remaining) != 0)
        {
            status = TERMAGE_STATUS_IO;
        }
        else
        {
            Buffer_Clear(&context->emitBuffer);
        }
    }
    else if (context->writeFd >= 0)
    {
        while (remaining > 0)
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
        }

        if (status == TERMAGE_STATUS_OK && remaining == 0u)
        {
            Buffer_Clear(&context->emitBuffer);
        }
    }
    else
    {
        status = TERMAGE_STATUS_IO;
    }

    if (hasWrappedBuffer)
    {
        Buffer_Destroy(&wrappedBuffer);
    }

    return status;
}

termage_status Context_ResolveBackend(Context *context)
{
    termage_protocol protocol = TERMAGE_PROTOCOL_NONE;
    const BackendVTable *backend;

    if (context == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (context->protocolOverride != 0)
    {
        protocol = (termage_protocol)context->protocolOverride;
    }
    else if (context->protocolResolved)
    {
        protocol = context->protocol;
    }

    backend = Backend_Get(protocol);

    if (backend == NULL)
    {
        return TERMAGE_STATUS_UNSUPPORTED;
    }

    context->backend = backend;
    context->protocol = protocol;
    /* Gate teardown cleanup on any successful resolution, including via
     * protocol_override (a context that never probes still emits DeleteAll
     * on destroy). */
    context->protocolResolved = true;

    return TERMAGE_STATUS_OK;
}
