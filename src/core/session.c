#include "core.h"

#include "geometry.h"

#include <stdlib.h>

enum
{
    ANIMATION_RENDERER_MAX_CHUNK_B64 = ((TERMAGE_KITTY_GRAPHICS_MAX_CHUNK_RAW + 2U) / 3U) * 4U
};

static void AnimationRenderer_DestroySessionImage(AnimationRenderer *renderer)
{
    if (renderer == NULL || renderer->sessionImage == NULL)
    {
        return;
    }

    /* sessionImage borrows animation/stream pixel storage; only detach the
     * registry back-link here, rather than asking Image_Destroy to free those
     * borrowed pixels. */
    Context_KittyGraphics_DetachImage(renderer->sessionImage);
    free(renderer->sessionImage);
    renderer->sessionImage = NULL;
}

static void AnimationRenderer_DestroyBuffers(AnimationRenderer *renderer)
{
    if (renderer == NULL)
    {
        return;
    }

    Buffer_Destroy(&renderer->scratch);
    Buffer_Destroy(&renderer->payloadBuf);
    Buffer_Destroy(&renderer->compressedBuf);
    Buffer_Destroy(&renderer->b64Buf);
    Buffer_Destroy(&renderer->previousFrame);
    renderer->previousWidth = 0U;
    renderer->previousHeight = 0U;
}

static void AnimationRenderer_ClearSource(Context *context)
{
    if (context == NULL)
    {
        return;
    }

    context->rendererSourceBytes = NULL;
    context->rendererSourceSize = 0U;
    context->rendererSourceFormat = ImageFormat_Unknown;
    context->rendererSourceWidth = 0U;
    context->rendererSourceHeight = 0U;
    context->rendererSourceFinite = false;
}

static bool AnimationRenderer_InitBuffers(AnimationRenderer *renderer)
{
    if (renderer == NULL)
    {
        return false;
    }

    if (!Buffer_InitLimited(&renderer->scratch, 4096U, TERMAGE_WRITER_MAX_PACKET_BYTES))
    {
        return false;
    }

    if (!Buffer_InitLimited(&renderer->payloadBuf, 4096U, TERMAGE_WRITER_MAX_PACKET_BYTES))
    {
        Buffer_Destroy(&renderer->scratch);
        return false;
    }

    if (!Buffer_InitLimited(&renderer->compressedBuf, 4096U, TERMAGE_WRITER_MAX_PACKET_BYTES))
    {
        Buffer_Destroy(&renderer->payloadBuf);
        Buffer_Destroy(&renderer->scratch);
        return false;
    }

    if (!Buffer_InitLimited(&renderer->b64Buf, ANIMATION_RENDERER_MAX_CHUNK_B64 + 16U,
                            ANIMATION_RENDERER_MAX_CHUNK_B64 + 16U))
    {
        Buffer_Destroy(&renderer->compressedBuf);
        Buffer_Destroy(&renderer->payloadBuf);
        Buffer_Destroy(&renderer->scratch);
        return false;
    }

    if (!Buffer_InitLimited(&renderer->previousFrame, 0U, TERMAGE_MAX_PNG_UNCOMPRESSED_BYTES))
    {
        Buffer_Destroy(&renderer->b64Buf);
        Buffer_Destroy(&renderer->compressedBuf);
        Buffer_Destroy(&renderer->payloadBuf);
        Buffer_Destroy(&renderer->scratch);
        return false;
    }

    renderer->previousWidth = 0U;
    renderer->previousHeight = 0U;
    return true;
}

static void AnimationRenderer_ClearKittyImageId(AnimationRenderer *renderer, Animation *animation)
{
    uint32_t imageId;
    uint8_t slot;

    if (renderer == NULL)
    {
        return;
    }

    imageId = renderer->kittyImageId;
    renderer->kittyImageId = 0U;

    if (animation != NULL && animation->kittyGraphicsImageId == imageId)
    {
        animation->kittyGraphicsImageId = 0U;
    }

    if (imageId != 0U && renderer->context != NULL &&
        Context_KittyGraphics_HasId(renderer->context, imageId))
    {
        Context_KittyGraphics_UnregisterId(renderer->context, imageId);
    }

    /* Drop any leftover strategy-D slot registrations without a second a=d
     * (Stop/DoubleBufferStop already emitted deletes when the session was
     * live). Safe when ids were already unregistered. */
    for (slot = 0U; slot < 2U; ++slot)
    {
        uint32_t dbId = renderer->kittyDbImageIds[slot];

        renderer->kittyDbImageIds[slot] = 0U;
        renderer->kittyDbPlacementIds[slot] = 0U;
        renderer->kittyDbSlotLive[slot] = false;

        if (dbId == 0U || dbId == imageId || renderer->context == NULL)
        {
            continue;
        }

        if (Context_KittyGraphics_HasId(renderer->context, dbId))
        {
            Context_KittyGraphics_UnregisterId(renderer->context, dbId);
        }

        if (animation != NULL && animation->kittyGraphicsImageId == dbId)
        {
            animation->kittyGraphicsImageId = 0U;
        }
    }

    renderer->kittyDbActive = 0xFFU;
    renderer->kittyDbPrepared = false;
}

static termage_status AnimationRenderer_BindKittyImageId(AnimationRenderer *renderer,
                                                         Animation *animation)
{
    uint32_t imageId;
    termage_status status;

    if (renderer == NULL || animation == NULL || renderer->backend == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (renderer->backend->protocol != TERMAGE_PROTOCOL_KITTY_GRAPHICS)
    {
        return TERMAGE_STATUS_OK;
    }

    if (animation->kittyGraphicsImageId != 0U &&
        Context_KittyGraphics_HasId(renderer->context, animation->kittyGraphicsImageId))
    {
        renderer->kittyImageId = animation->kittyGraphicsImageId;
        return TERMAGE_STATUS_OK;
    }

    imageId = Context_KittyGraphics_AllocateId(renderer->context);

    if (imageId == 0U)
    {
        return TERMAGE_STATUS_PROTOCOL;
    }

    status = Context_KittyGraphics_RegisterId(renderer->context, imageId, NULL);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    renderer->kittyImageId = imageId;
    animation->kittyGraphicsImageId = imageId;
    return TERMAGE_STATUS_OK;
}

static termage_status AnimationRenderer_ComputeTarget(AnimationRenderer *renderer,
                                                      const Animation *animation)
{
    Place_Input input;
    Place_Result result;
    uint32_t cellW;
    uint32_t cellH;
    termage_status status;

    cellW = renderer->context->metrics.cell_width_px;
    cellH = renderer->context->metrics.cell_height_px;

    if (!renderer->context->metricsExact || cellW == 0U || cellH == 0U)
    {
        cellW = 8U;
        cellH = 16U;
    }

    memset(&input, 0, sizeof input);
    input.imageW = animation->width;
    input.imageH = animation->height;
    input.targetCols = renderer->placement.cols;
    input.targetRows = renderer->placement.rows;
    input.preserveAspect = renderer->placement.preserve_aspect != 0;
    input.halign = renderer->placement.halign;
    input.valign = renderer->placement.valign;
    input.metrics.cell_width_px = cellW;
    input.metrics.cell_height_px = cellH;
    input.metrics.grid_cols = renderer->context->metrics.grid_cols;
    input.metrics.grid_rows = renderer->context->metrics.grid_rows;
    input.windowPixelWidth = renderer->context->windowPixelWidth;
    input.windowPixelHeight = renderer->context->windowPixelHeight;
    input.windowGridCols = renderer->context->windowGridCols;
    input.windowGridRows = renderer->context->windowGridRows;

    status = Place_Compute(&input, &result);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    renderer->targetPixelWidth = result.outWpx;
    renderer->targetPixelHeight = result.outHpx;
    renderer->targetCellCol = result.cellCol;
    renderer->targetCellRow = result.cellRow;
    renderer->targetCellCols = result.cellCols;
    renderer->targetCellRows = result.cellRows;
    renderer->context->rendererTargetPixelWidth = result.outWpx;
    renderer->context->rendererTargetPixelHeight = result.outHpx;
    renderer->context->rendererTargetCellCol = result.cellCol;
    renderer->context->rendererTargetCellRow = result.cellRow;
    renderer->context->rendererTargetCellCols = result.cellCols;
    renderer->context->rendererTargetCellRows = result.cellRows;
    renderer->context->rendererTargetValid = true;
    renderer->context->rendererTargetExactStretch = renderer->placement.cols != 0U &&
                                                    renderer->placement.rows != 0U &&
                                                    renderer->placement.preserve_aspect == 0;
    return TERMAGE_STATUS_OK;
}

termage_status AnimationRenderer_Prepare(Animation *animation)
{
    AnimationRenderer *renderer;
    termage_status status;

    if (animation == NULL || animation->context == NULL || animation->context->backend == NULL ||
        (animation->frameCount == 0U && !animation->streaming))
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (animation->renderer != NULL)
    {
        AnimationRenderer_Destroy(animation);
    }

    renderer = calloc(1U, sizeof *renderer);

    if (renderer == NULL)
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    renderer->context = animation->context;
    renderer->backend = animation->context->backend;
    renderer->placement = animation->placement;
    renderer->sessionImage = calloc(1U, sizeof *renderer->sessionImage);

    if (renderer->sessionImage == NULL)
    {
        free(renderer);
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    status = AnimationRenderer_ComputeTarget(renderer, animation);

    if (status != TERMAGE_STATUS_OK)
    {
        AnimationRenderer_DestroySessionImage(renderer);
        free(renderer);
        return status;
    }

    if (!AnimationRenderer_InitBuffers(renderer))
    {
        renderer->context->rendererTargetValid = false;
        AnimationRenderer_DestroySessionImage(renderer);
        free(renderer);
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    /* A caller may have emitted one-shot output before play. Drain it before
     * the session captures its origin so packets from unrelated operations
     * cannot interleave with the session marker. */
    status = Writer_FlushSession(renderer->context);

    if (status != TERMAGE_STATUS_OK)
    {
        renderer->context->rendererTargetValid = false;
        AnimationRenderer_DestroyBuffers(renderer);
        AnimationRenderer_DestroySessionImage(renderer);
        free(renderer);
        return status;
    }

    animation->renderer = renderer;
    renderer->prepared = true;
    renderer->originCaptured = true;
    renderer->context->rendererSessionActive = true;

    renderer->context->rendererSourceBytes = animation->streaming ? NULL : animation->sourceBytes;
    renderer->context->rendererSourceSize = animation->streaming ? 0U : animation->sourceSize;
    renderer->context->rendererSourceFormat =
        animation->streaming ? ImageFormat_Unknown : animation->sourceFormat;
    renderer->context->rendererSourceWidth = animation->width;
    renderer->context->rendererSourceHeight = animation->height;
    renderer->context->rendererSourceFinite = !animation->streaming;

    if (renderer->backend->PrepareSession != NULL)
    {
        status = renderer->backend->PrepareSession(renderer->context);

        if (status != TERMAGE_STATUS_OK)
        {
            renderer->context->rendererSessionActive = false;
            renderer->context->rendererTargetValid = false;
            AnimationRenderer_ClearSource(renderer->context);
            renderer->prepared = false;
            AnimationRenderer_DestroyBuffers(renderer);
            AnimationRenderer_DestroySessionImage(renderer);
            free(renderer);
            animation->renderer = NULL;
            return status;
        }
    }

    status = AnimationRenderer_BindKittyImageId(renderer, animation);

    if (status != TERMAGE_STATUS_OK)
    {
        renderer->context->rendererSessionActive = false;
        renderer->context->rendererTargetValid = false;
        AnimationRenderer_ClearSource(renderer->context);
        renderer->prepared = false;
        AnimationRenderer_DestroyBuffers(renderer);
        AnimationRenderer_DestroySessionImage(renderer);
        free(renderer);
        animation->renderer = NULL;
        return status;
    }

    /* DEC save/restore is the session's origin identity. It captures the
     * caller's current cursor without an input query and never addresses
     * outside the session-owned region. */
    status = Writer_EmitCursorSave(renderer->context);

    if (status == TERMAGE_STATUS_OK)
    {
        status = Writer_BeginSynchronized(renderer->context);
    }

    if (status == TERMAGE_STATUS_OK)
    {
        status = Writer_FlushSession(renderer->context);
    }

    if (status != TERMAGE_STATUS_OK)
    {
        renderer->context->rendererSessionActive = false;
        renderer->context->rendererTargetValid = false;

        if (renderer->backend->StopSession != NULL)
        {
            renderer->backend->StopSession(renderer->context);
        }

        AnimationRenderer_ClearSource(renderer->context);

        Buffer_Clear(&renderer->context->emitBuffer);
        renderer->prepared = false;
        AnimationRenderer_ClearKittyImageId(renderer, animation);
        AnimationRenderer_DestroyBuffers(renderer);
        AnimationRenderer_DestroySessionImage(renderer);
        free(renderer);
        animation->renderer = NULL;
        return status;
    }

    return TERMAGE_STATUS_OK;
}

termage_status AnimationRenderer_Submit(Animation *animation)
{
    AnimationRenderer *renderer;
    const AnimFrame *frame = NULL;
    Image *image;
    size_t start;
    termage_status status;

    if (animation == NULL || animation->renderer == NULL || animation->context == NULL ||
        (animation->frameCount == 0U && !animation->streaming))
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    renderer = animation->renderer;
    image = renderer->sessionImage;
    if (image == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (!animation->streaming)
    {
        frame = &animation->frames[animation->currentIndex];
    }

    if (animation->height == 0U || renderer->targetPixelHeight == 0U)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    /* Encoded size is backend-specific (and may be much smaller than raw
     * RGBA). EndPacket applies the actual serialized packet bound; zero here
     * means that no raw-pixel estimate is available or appropriate. */
    status = Writer_BeginPacket(renderer->context, 0U);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    start = renderer->context->emitBuffer.count;
    Buffer_Clear(&renderer->scratch);

    status = renderer->backend->capabilities.cellText
                 ? TERMAGE_STATUS_OK
                 : Writer_EmitCursorRestore(renderer->context);

    if (status == TERMAGE_STATUS_OK)
    {
        if (animation->streaming)
        {
            status = Animation_StreamPrepareImage(animation, image);
        }
        else
        {
            image->pixels = frame->pixels;
            image->width = animation->width;
            image->height = animation->height;
            image->stride = animation->width * 4U;
            image->frameCount = 1U;
            image->isOpaque = false;
        }

        /* This is intentionally a direct backend submit. Calling the public
         * one-shot ABI here would recompute lifetime and cursor policy per
         * frame and would make replacement impossible. */
        if (status == TERMAGE_STATUS_OK)
        {
            renderer->context->rendererSubmitting = true;
            status = renderer->backend->Draw(renderer->context, image, &renderer->placement);
            renderer->context->rendererSubmitting = false;
        }
    }

    if (status == TERMAGE_STATUS_OK)
    {
        status = Writer_EndPacket(renderer->context, start);
    }
    else if (start <= renderer->context->emitBuffer.count)
    {
        renderer->context->emitBuffer.count = start;
    }

    if (status == TERMAGE_STATUS_OK)
    {
        status = Writer_FlushSession(renderer->context);
    }

    if (status == TERMAGE_STATUS_OK)
    {
        animation->redrawCount += 1U;
    }

    return status;
}

termage_status AnimationRenderer_Stop(Animation *animation)
{
    AnimationRenderer *renderer;
    termage_status status = TERMAGE_STATUS_OK;
    termage_status restoreStatus;

    if (animation == NULL || animation->renderer == NULL)
    {
        return TERMAGE_STATUS_OK;
    }

    renderer = animation->renderer;

    if (!renderer->prepared)
    {
        AnimationRenderer_ClearKittyImageId(renderer, animation);
        AnimationRenderer_DestroySessionImage(renderer);
        renderer->context->rendererTargetValid = false;
        animation->terminalDriven = false;
        animation->playing = false;
        return TERMAGE_STATUS_OK;
    }

    if (renderer->terminalDriven && animation->context != NULL &&
        animation->kittyGraphicsImageId != 0U)
    {
        status = KittyGraphicsAnim_Stop(animation->context, animation);
    }

    if (renderer->kittyDbPrepared)
    {
        termage_status dbStatus = KittyGraphicsAnim_DoubleBufferStop(animation);

        if (status == TERMAGE_STATUS_OK)
        {
            status = dbStatus;
        }
    }
    else if (renderer->kittyImageId != 0U && renderer->context != NULL)
    {
        termage_status deleteStatus =
            KittyGraphicsAnim_DeleteImage(renderer->context, renderer->kittyImageId);

        if (status == TERMAGE_STATUS_OK)
        {
            status = deleteStatus;
        }

        AnimationRenderer_ClearKittyImageId(renderer, animation);
    }

    if (renderer->backend->StopSession != NULL)
    {
        renderer->backend->StopSession(renderer->context);
    }

    AnimationRenderer_ClearSource(renderer->context);

    if (renderer->sessionImage != NULL)
    {
        termage_status imageStatus =
            KittyGraphics_DestroyImage(renderer->context, renderer->sessionImage);

        if (status == TERMAGE_STATUS_OK)
        {
            status = imageStatus;
        }

        AnimationRenderer_DestroySessionImage(renderer);
    }

    renderer->context->rendererSessionActive = false;
    renderer->context->rendererTargetValid = false;
    restoreStatus = Writer_EndSynchronized(renderer->context);

    if (restoreStatus == TERMAGE_STATUS_OK)
    {
        restoreStatus = Writer_EmitCursorRestore(renderer->context);
    }

    if (restoreStatus == TERMAGE_STATUS_OK)
    {
        restoreStatus = Writer_FlushSession(renderer->context);
    }

    if (status == TERMAGE_STATUS_OK)
    {
        status = restoreStatus;
    }

    renderer->prepared = false;
    renderer->terminalDriven = false;
    animation->terminalDriven = false;
    animation->playing = false;
    return status;
}

void AnimationRenderer_Destroy(Animation *animation)
{
    AnimationRenderer *renderer;

    if (animation == NULL || animation->renderer == NULL)
    {
        return;
    }

    renderer = animation->renderer;
    (void)AnimationRenderer_Stop(animation);
    /* Stop deletes the terminal image. Any leftover registry entry is dropped
     * here without a second a=d command. */
    AnimationRenderer_ClearKittyImageId(renderer, animation);
    AnimationRenderer_DestroySessionImage(renderer);
    AnimationRenderer_DestroyBuffers(renderer);
    free(renderer);
    animation->renderer = NULL;
}

termage_status AnimationRenderer_ReprepareResize(Animation *animation)
{
    if (animation == NULL || animation->renderer == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    /* The initial synchronous session has no resize event source. Refusing a
     * stale-target submit is safer than silently using old cell dimensions;
     * the handle remains fully destroyable. */
    return TERMAGE_STATUS_UNSUPPORTED;
}
