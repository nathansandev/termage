#include "core.h"

#include "geometry.h"

#include <stdlib.h>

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

static termage_status AnimationRenderer_ComputeTarget(
    AnimationRenderer *renderer, const Animation *animation)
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
    return TERMAGE_STATUS_OK;
}

termage_status AnimationRenderer_Prepare(Animation *animation)
{
    AnimationRenderer *renderer;
    termage_status status;

    if (animation == NULL || animation->context == NULL ||
        animation->context->backend == NULL ||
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

    if (!Buffer_Init(&renderer->scratch, 4096U))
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
        Buffer_Destroy(&renderer->scratch);
        AnimationRenderer_DestroySessionImage(renderer);
        free(renderer);
        return status;
    }

    animation->renderer = renderer;
    renderer->prepared = true;
    renderer->originCaptured = true;
    renderer->context->rendererSessionActive = true;

    if (renderer->backend->PrepareSession != NULL)
    {
        status = renderer->backend->PrepareSession(renderer->context);

        if (status != TERMAGE_STATUS_OK)
        {
            renderer->context->rendererSessionActive = false;
            renderer->context->rendererTargetValid = false;
            renderer->prepared = false;
            Buffer_Destroy(&renderer->scratch);
            AnimationRenderer_DestroySessionImage(renderer);
            free(renderer);
            animation->renderer = NULL;
            return status;
        }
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

        Buffer_Clear(&renderer->context->emitBuffer);
        renderer->prepared = false;
        Buffer_Destroy(&renderer->scratch);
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

    if (animation == NULL || animation->renderer == NULL ||
        animation->context == NULL ||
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

    status = Writer_EmitCursorRestore(renderer->context);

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
            status = renderer->backend->Draw(renderer->context, image,
                                              &renderer->placement);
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

    if (renderer->backend->StopSession != NULL)
    {
        renderer->backend->StopSession(renderer->context);
    }

    if (renderer->sessionImage != NULL)
    {
        termage_status imageStatus = KittyGraphics_DestroyImage(
            renderer->context, renderer->sessionImage);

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
    AnimationRenderer_DestroySessionImage(renderer);
    Buffer_Destroy(&renderer->scratch);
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
