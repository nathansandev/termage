#include "core.h"

#include "codec/codec_svg.h"
#include "detect/probe.h"
#include "detect/resp_parser.h"
#include "passthrough/tmux.h"

#include <errno.h>
#include <stdlib.h>
#include <unistd.h>

static void Context_KittyGraphics_UnlinkImageEntry(KittyGraphicsLiveId *entry)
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

static void Context_KittyGraphics_UnlinkContextEntry(Context *context, KittyGraphicsLiveId *entry)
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

static void Context_KittyGraphics_RemoveEntry(Context *context, KittyGraphicsLiveId *entry)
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

    for (entry = context->kittyGraphicsLiveIds; entry != NULL; entry = entry->nextContext)
    {
        if (entry->id == id)
        {
            return true;
        }
    }

    return false;
}

uint32_t Context_KittyGraphics_FindImageId(const Context *context, const Image *image)
{
    const KittyGraphicsLiveId *entry;

    if (context == NULL || image == NULL)
    {
        return 0U;
    }

    for (entry = context->kittyGraphicsLiveIds; entry != NULL; entry = entry->nextContext)
    {
        if (entry->image == image)
        {
            return entry->id;
        }
    }

    return 0U;
}

termage_status Context_KittyGraphics_RegisterId(Context *context, uint32_t id, Image *image)
{
    KittyGraphicsLiveId *entry;

    if (context == NULL || id == 0U)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    for (entry = context->kittyGraphicsLiveIds; entry != NULL; entry = entry->nextContext)
    {
        if (entry->id == id)
        {
            return entry->image == image ? TERMAGE_STATUS_OK : TERMAGE_STATUS_INVALID_ARGUMENT;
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

    for (entry = context->kittyGraphicsLiveIds; entry != NULL; entry = entry->nextContext)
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

    if (config->protocol_override < 0 || config->protocol_override > (int)TERMAGE_PROTOCOL_DOT_CELL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (config->color_depth_hint != 0 && config->color_depth_hint != 24
        && config->color_depth_hint != 256 && config->color_depth_hint != 16)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (config->sixel_dither < 0 || config->sixel_dither > 1)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    return TERMAGE_STATUS_OK;
}

static void Context_ResolveCellConfig(Context *context, const termage_config *config)
{
    termage_cell_resolution resolution = TERMAGE_CELL_RESOLUTION_HIGH;
    termage_cell_dither dither = TERMAGE_CELL_DITHER_OFF;
    termage_blockfit_glyphs glyphs = TERMAGE_BLOCKFIT_GLYPHS_STANDARD;
    uint32_t grid = 8U;

    if (config != NULL && config->cell_resolution >= TERMAGE_CELL_RESOLUTION_LOW
        && config->cell_resolution <= TERMAGE_CELL_RESOLUTION_EXTRA)
    {
        resolution = config->cell_resolution;
        context->cellResolutionExplicit = true;
    }

    switch (resolution)
    {
    case TERMAGE_CELL_RESOLUTION_LOW:
        grid = 2U;
        glyphs = TERMAGE_BLOCKFIT_GLYPHS_MINIMAL;
        break;
    case TERMAGE_CELL_RESOLUTION_MEDIUM:
        grid = 4U;
        glyphs = TERMAGE_BLOCKFIT_GLYPHS_STANDARD;
        break;
    case TERMAGE_CELL_RESOLUTION_EXTRA:
        glyphs = TERMAGE_BLOCKFIT_GLYPHS_FULL;
        dither = TERMAGE_CELL_DITHER_FS;
        break;
    case TERMAGE_CELL_RESOLUTION_HIGH:
    default:
        glyphs = TERMAGE_BLOCKFIT_GLYPHS_STANDARD;
        break;
    }

    if (config != NULL
        && (config->cell_dither == TERMAGE_CELL_DITHER_OFF
            || config->cell_dither == TERMAGE_CELL_DITHER_FS))
    {
        dither = config->cell_dither;
        context->cellDitherExplicit = true;
    }
    if (config != NULL
        && (config->blockfit_grid == 2U || config->blockfit_grid == 4U
            || config->blockfit_grid == 8U))
    {
        grid = config->blockfit_grid;
        context->blockfitGridExplicit = true;
    }
    if (config != NULL && config->blockfit_glyphs >= TERMAGE_BLOCKFIT_GLYPHS_MINIMAL
        && config->blockfit_glyphs <= TERMAGE_BLOCKFIT_GLYPHS_FULL)
    {
        glyphs = config->blockfit_glyphs;
        context->blockfitGlyphsExplicit = true;
    }

    context->cellResolution = resolution;
    context->cellDither = dither;
    context->blockfitGrid = grid;
    context->blockfitGlyphs = glyphs;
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
    context->sixelPolicy = SixelPolicy_Auto;
    context->iterm2PngCompressionLevel = 0;
    Context_ResolveCellConfig(context, config);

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
        context->probeTimeoutMs = config->probe_timeout_ms == 0 ? TERMAGE_DEFAULT_PROBE_TIMEOUT_MS
                                                                : config->probe_timeout_ms;
        context->protocolOverride = config->protocol_override;
        context->colorDepthHint = config->color_depth_hint;
        context->colorDepthExplicit = config->color_depth_hint != 0;

        if (config->background_rgba != 0)
        {
            context->backgroundRgba = config->background_rgba;
        }

        context->sixelDither = config->sixel_dither;
    }

    if (!Buffer_InitLimited(&context->emitBuffer, 4096U, TERMAGE_WRITER_MAX_PACKET_BYTES))
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    if (!Buffer_InitLimited(&context->writerWrappedPending, 0U, TERMAGE_WRITER_MAX_PACKET_BYTES))
    {
        Buffer_Destroy(&context->emitBuffer);
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    if (!Buffer_Init(&context->probePassthrough, 0))
    {
        Buffer_Destroy(&context->writerWrappedPending);
        Buffer_Destroy(&context->emitBuffer);
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    if (context->protocolOverride != TERMAGE_PROTOCOL_NONE)
    {
        status = Context_ResolveBackend(context);

        if (status != TERMAGE_STATUS_OK)
        {
            Buffer_Destroy(&context->probePassthrough);
            Buffer_Destroy(&context->writerWrappedPending);
            Buffer_Destroy(&context->emitBuffer);
            return status;
        }
    }
    else
    {
        context->backend = Backend_Get(context->protocol);
    }

    return TERMAGE_STATUS_OK;
}

void Context_Deinit(Context *context)
{
    if (context == NULL)
    {
        return;
    }

    if (context->rendererSessionActive && context->backend != NULL
        && context->backend->StopSession != NULL)
    {
        context->backend->StopSession(context);
        context->rendererSessionActive = false;
    }

    if (context->backend != NULL && context->backend->DeleteAll != NULL
        && context->protocolResolved)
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
    Buffer_Destroy(&context->writerWrappedPending);
    Buffer_Destroy(&context->probePassthrough);
    context->backend = NULL;
}

termage_status Context_Emit(Context *context, const void *data, size_t size)
{
    if (context == NULL || (size > 0U && data == NULL))
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (context->emitBuffer.count > (size_t)TERMAGE_WRITER_MAX_PACKET_BYTES
        || size > (size_t)TERMAGE_WRITER_MAX_PACKET_BYTES - context->emitBuffer.count)
    {
        return TERMAGE_STATUS_IO;
    }

    if (!Buffer_Append(&context->emitBuffer, data, size))
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    return TERMAGE_STATUS_OK;
}

termage_status Context_Flush(Context *context)
{
    return Writer_Flush(context);
}

void Context_ApplyBackendCapabilities(Context *context)
{
    if (context == NULL || context->backend == NULL)
    {
        return;
    }

    context->capabilities = context->backend->capabilities;

    /* Terminal pacing needs a verified animation probe. A Kitty env name or a
     * successful still-image (a=q) reply is not enough. When no Kitty probe
     * bits are present (protocol_override / skipped probe), keep the vtable
     * default so explicit overrides still expose the backend's full record. */
    if ((context->probeResolvedMask
         & (PROBE_RESOLVED_KITTY_GRAPHICS | PROBE_RESOLVED_KITTY_GRAPHICS_ERROR
            | PROBE_RESOLVED_KITTY_ANIMATION | PROBE_RESOLVED_KITTY_ANIMATION_ERROR))
            != 0
        && (context->probeResolvedMask & PROBE_RESOLVED_KITTY_ANIMATION) == 0)
    {
        context->capabilities.kittyGraphicsAnimation = false;
    }
}

termage_status Context_ResolveBackend(Context *context)
{
    termage_protocol protocol = TERMAGE_PROTOCOL_NONE;
    const BackendVTable *backend;

    if (context == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (context->protocolResolved)
    {
        protocol = context->protocol;
    }
    else if (context->protocolOverride != 0)
    {
        protocol = (termage_protocol)context->protocolOverride;
    }

    backend = Backend_Get(protocol);

    if (backend == NULL)
    {
        return TERMAGE_STATUS_UNSUPPORTED;
    }

    context->backend = backend;
    context->protocol = protocol;
    Context_ApplyBackendCapabilities(context);
    /* Gate teardown cleanup on any successful resolution, including via
     * protocol_override (a context that never probes still emits DeleteAll
     * on destroy). */
    context->protocolResolved = true;

    return TERMAGE_STATUS_OK;
}
