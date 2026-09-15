#include "core.h"

#include "codec/codec_svg.h"
#include "detect/resp_parser.h"
#include "passthrough/tmux.h"

#include <errno.h>
#include <stdlib.h>
#include <unistd.h>

static void Context_KittyGraphics_UnlinkImageEntry(
    KittyGraphicsLiveId *entry)
{
    KittyGraphicsLiveId **cursor;

    if (entry == NULL || entry->image == NULL)
    {
        return;
    }

    cursor = &entry->image->kittyGraphicsBindings;

    while (*cursor != NULL)
    {
        if (*cursor == entry)
        {
            *cursor = entry->nextImage;
            break;
        }

        cursor = &(*cursor)->nextImage;
    }

    entry->nextImage = NULL;
    entry->image = NULL;
}

static void Context_KittyGraphics_UnlinkContextEntry(
    Context *context, KittyGraphicsLiveId *entry)
{
    KittyGraphicsLiveId **cursor;

    if (context == NULL || entry == NULL)
    {
        return;
    }

    cursor = &context->kittyGraphicsLiveIds;

    while (*cursor != NULL)
    {
        if (*cursor == entry)
        {
            *cursor = entry->nextContext;
            break;
        }

        cursor = &(*cursor)->nextContext;
    }

    entry->nextContext = NULL;
}

static void Context_KittyGraphics_RemoveEntry(Context *context,
                                              KittyGraphicsLiveId *entry)
{
    if (context == NULL || entry == NULL)
    {
        return;
    }

    Context_KittyGraphics_UnlinkContextEntry(context, entry);
    Context_KittyGraphics_UnlinkImageEntry(entry);

    if (context->kittyGraphicsLiveCount > 0U)
    {
        context->kittyGraphicsLiveCount -= 1U;
    }

    free(entry);
}

uint32_t Context_KittyGraphics_AllocateId(Context *context)
{
    uint32_t id;

    if (context == NULL)
    {
        return 0U;
    }

    if (context->nextKittyGraphicsId == 0U)
    {
        context->nextKittyGraphicsId = 1U;
    }

    id = context->nextKittyGraphicsId;

    if (context->nextKittyGraphicsId < UINT32_MAX)
    {
        context->nextKittyGraphicsId += 1U;
    }

    return id;
}

bool Context_KittyGraphics_HasId(const Context *context, uint32_t id)
{
    const KittyGraphicsLiveId *entry;

    if (context == NULL || id == 0U)
    {
        return false;
    }

    for (entry = context->kittyGraphicsLiveIds; entry != NULL;
         entry = entry->nextContext)
    {
        if (entry->id == id)
        {
            return true;
        }
    }

    return false;
}

uint32_t Context_KittyGraphics_FindImageId(const Context *context,
                                           const Image *image)
{
    const KittyGraphicsLiveId *entry;

    if (context == NULL || image == NULL)
    {
        return 0U;
    }

    for (entry = context->kittyGraphicsLiveIds; entry != NULL;
         entry = entry->nextContext)
    {
        if (entry->image == image)
        {
            return entry->id;
        }
    }

    return 0U;
}

termage_status Context_KittyGraphics_RegisterId(Context *context, uint32_t id,
                                                Image *image)
{
    KittyGraphicsLiveId *entry;

    if (context == NULL || id == 0U)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    for (entry = context->kittyGraphicsLiveIds; entry != NULL;
         entry = entry->nextContext)
    {
        if (entry->id == id)
        {
            return entry->image == image ? TERMAGE_STATUS_OK
                                         : TERMAGE_STATUS_INVALID_ARGUMENT;
        }
    }

    entry = malloc(sizeof *entry);

    if (entry == NULL)
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    entry->id = id;
    entry->context = context;
    entry->image = image;
    entry->nextContext = context->kittyGraphicsLiveIds;
    entry->nextImage = NULL;
    context->kittyGraphicsLiveIds = entry;
    context->kittyGraphicsLiveCount += 1U;

    if (image != NULL)
    {
        entry->nextImage = image->kittyGraphicsBindings;
        image->kittyGraphicsBindings = entry;
    }

    return TERMAGE_STATUS_OK;
}

void Context_KittyGraphics_UnregisterId(Context *context, uint32_t id)
{
    KittyGraphicsLiveId *entry;

    if (context == NULL || id == 0U)
    {
        return;
    }

    for (entry = context->kittyGraphicsLiveIds; entry != NULL;
         entry = entry->nextContext)
    {
        if (entry->id == id)
        {
            Context_KittyGraphics_RemoveEntry(context, entry);
            return;
        }
    }
}

void Context_KittyGraphics_DetachImage(Image *image)
{
    KittyGraphicsLiveId *entry;

    if (image == NULL)
    {
        return;
    }

    entry = image->kittyGraphicsBindings;
    image->kittyGraphicsBindings = NULL;

    while (entry != NULL)
    {
        KittyGraphicsLiveId *next = entry->nextImage;

        entry->nextImage = NULL;
        entry->image = NULL;
        entry = next;
    }
}

void Context_KittyGraphics_ClearIds(Context *context)
{
    KittyGraphicsLiveId *entry;

    if (context == NULL)
    {
        return;
    }

    entry = context->kittyGraphicsLiveIds;
    context->kittyGraphicsLiveIds = NULL;
    context->kittyGraphicsLiveCount = 0U;

    while (entry != NULL)
    {
        KittyGraphicsLiveId *next = entry->nextContext;

        if (entry->image != NULL)
        {
            if (entry->image->kittyGraphicsId == entry->id)
            {
                entry->image->kittyGraphicsId = 0U;
            }

            Context_KittyGraphics_UnlinkImageEntry(entry);
        }

        entry->nextContext = NULL;
        free(entry);
        entry = next;
    }
}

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

    if (!Buffer_Init(&context->probePassthrough, 0))
    {
        Buffer_Destroy(&context->emitBuffer);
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
        (void)context->backend->DeleteAll(context);
    }

    /* Flush pending teardown bytes (e.g. per-id Kitty graphics cleanup) before
     * the emit buffer is destroyed. */
    (void)Context_Flush(context);

    /* DeleteAll normally clears this list after its command has been buffered.
     * Keep deinit robust if a backend failed while building cleanup output. */
    Context_KittyGraphics_ClearIds(context);

    if (context->probeParser != NULL)
    {
        RespParser_Destroy(context->probeParser);
        free(context->probeParser);
        context->probeParser = NULL;
    }

    if (context->sixelParser != NULL)
    {
        RespParser_Destroy(context->sixelParser);
        free(context->sixelParser);
        context->sixelParser = NULL;
    }

    Svg_Runtime_Destroy(context->svgRuntime);
    context->svgRuntime = NULL;

    Buffer_Destroy(&context->emitBuffer);
    Buffer_Destroy(&context->probePassthrough);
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
        else if (offset > 0U && !hasWrappedBuffer)
        {
            /* Keep only bytes which the fd has not accepted.  Retaining the
             * already-written prefix would duplicate output when the caller
             * retries after a short write followed by an error.  Wrapped
             * streams cannot be mapped back byte-for-byte (tmux doubles ESC
             * bytes), so retain the original stream in that case rather than
             * risk dropping data. */
            memmove(context->emitBuffer.data,
                    context->emitBuffer.data + offset, remaining);
            context->emitBuffer.count = remaining;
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
