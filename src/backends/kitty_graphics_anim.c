#include "core.h"
#include "base64.h"
#include "geometry.h"

#include <stdio.h>
#include <stdlib.h>

/* Kitty graphics animation.
 *
 * Spec (sw.kovidgoyal.net/kitty/graphics-protocol/#animation):
 *   1. Transmit root image with a=T (base / frame 1).
 *   2. Add frames with a=f,i=<id>,z=<gap_ms> (full-canvas RGBA).
 *   3. Set root gap via a=a,i=<id>,r=1,z=<gap_ms>.
 *   4. Start with a=a,i=<id>,s=3,v=<loops> where v=1 infinite,
 *      v=N+1 means N finite loops.
 *   5. Stop with a=a,i=<id>,s=1; delete with a=d,d=i,i=<id>.
 */

#define TERMAGE_KITTY_GRAPHICS_MAX_CHUNK_B64 4096U
#define TERMAGE_KITTY_GRAPHICS_MAX_DIM 10000U

static int KittyGraphicsAnim_QuietMode(void)
{
    const char *verbose = getenv("TERMAGE_KITTY_GRAPHICS_VERBOSE");

    if (verbose != NULL && verbose[0] == '1' && verbose[1] == '\0')
    {
        return 0;
    }

    return 2;
}

static uint32_t KittyGraphicsAnim_AllocId(Context *context)
{
    return Context_KittyGraphics_AllocateId(context);
}

static bool KittyGraphicsAnim_WriteCommand(Buffer *out, const char *control,
                                   const uint8_t *payload, size_t payloadLen)
{
    if (out == NULL || control == NULL)
    {
        return false;
    }

    if (!Buffer_AppendCString(out, "\x1b_G") ||
        !Buffer_AppendCString(out, control))
    {
        return false;
    }

    if (payloadLen > 0U)
    {
        if (!Buffer_AppendByte(out, (uint8_t)';') ||
            !Buffer_Append(out, payload, payloadLen))
        {
            return false;
        }
    }

    return Buffer_AppendCString(out, "\x1b\\");
}

static termage_status KittyGraphicsAnim_TransmitChunked(
    Buffer *out, char action, uint32_t imageId, uint32_t width, uint32_t height,
    uint32_t gapMs, bool withPlace, const Place_Result *place,
    const termage_placement *placement, const uint8_t *raw, size_t rawLen,
    int quiet)
{
    size_t offset = 0U;
    bool first = true;
    Buffer b64Chunk;
    Buffer ctrl;
    termage_status status = TERMAGE_STATUS_OK;
    bool b64Ready = false;
    bool ctrlReady = false;

    if (!Buffer_Init(&b64Chunk, TERMAGE_KITTY_GRAPHICS_MAX_CHUNK_B64 + 16U))
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    b64Ready = true;

    if (!Buffer_Init(&ctrl, 256U))
    {
        status = TERMAGE_STATUS_OUT_OF_MEMORY;
        goto done;
    }

    ctrlReady = true;

    if (rawLen == 0U)
    {
        status = TERMAGE_STATUS_INVALID_ARGUMENT;
        goto done;
    }

    while (offset < rawLen)
    {
        size_t chunkRaw;
        size_t remaining = rawLen - offset;
        bool more;
        char head[160];
        int headLen;

        chunkRaw = remaining > TERMAGE_KITTY_GRAPHICS_MAX_CHUNK_RAW
                       ? TERMAGE_KITTY_GRAPHICS_MAX_CHUNK_RAW
                       : remaining;
        more = (offset + chunkRaw) < rawLen;

        Buffer_Clear(&b64Chunk);

        if (!Base64_Encode(&b64Chunk, raw + offset, chunkRaw))
        {
            status = TERMAGE_STATUS_ENCODE;
            goto done;
        }

        if (b64Chunk.count > TERMAGE_KITTY_GRAPHICS_MAX_CHUNK_B64)
        {
            status = TERMAGE_STATUS_ENCODE;
            goto done;
        }

        Buffer_Clear(&ctrl);

        if (first)
        {
            if (action == 'f')
            {
                headLen = snprintf(head, sizeof head,
                                   "a=f,f=32,s=%u,v=%u,t=d,i=%u", width, height,
                                   imageId);
            }
            else
            {
                headLen = snprintf(head, sizeof head,
                                   "a=T,f=32,s=%u,v=%u,t=d,i=%u", width, height,
                                   imageId);
            }

            if (headLen < 0 || (size_t)headLen >= sizeof head ||
                !Buffer_AppendCString(&ctrl, head))
            {
                status = TERMAGE_STATUS_ENCODE;
                goto done;
            }

            if (action == 'f' && gapMs > 0U)
            {
                char gap[32];
                int gapLen = snprintf(gap, sizeof gap, ",z=%u", gapMs);

                if (gapLen < 0 || (size_t)gapLen >= sizeof gap ||
                    !Buffer_AppendCString(&ctrl, gap))
                {
                    status = TERMAGE_STATUS_ENCODE;
                    goto done;
                }
            }

            if (action == 'T' && withPlace && place != NULL && placement != NULL &&
                !more)
            {
                char placeKeys[96];
                int placeLen = snprintf(placeKeys, sizeof placeKeys, ",c=%u,r=%u",
                                        place->cellCols, place->cellRows);

                if (placeLen < 0 || (size_t)placeLen >= sizeof placeKeys ||
                    !Buffer_AppendCString(&ctrl, placeKeys))
                {
                    status = TERMAGE_STATUS_ENCODE;
                    goto done;
                }

                if (placement->z_index != 0)
                {
                    char zKey[32];
                    int zLen = snprintf(zKey, sizeof zKey, ",z=%d",
                                        (int)placement->z_index);

                    if (zLen < 0 || (size_t)zLen >= sizeof zKey ||
                        !Buffer_AppendCString(&ctrl, zKey))
                    {
                        status = TERMAGE_STATUS_ENCODE;
                        goto done;
                    }
                }
            }

            first = false;
        }
        else
        {
            headLen = snprintf(head, sizeof head, "a=%c,i=%u", action, imageId);

            if (headLen < 0 || (size_t)headLen >= sizeof head ||
                !Buffer_AppendCString(&ctrl, head))
            {
                status = TERMAGE_STATUS_ENCODE;
                goto done;
            }

            if (action == 'T' && withPlace && place != NULL && !more)
            {
                char placeKeys[64];
                int placeLen = snprintf(placeKeys, sizeof placeKeys, ",c=%u,r=%u",
                                        place->cellCols, place->cellRows);

                if (placeLen < 0 || (size_t)placeLen >= sizeof placeKeys ||
                    !Buffer_AppendCString(&ctrl, placeKeys))
                {
                    status = TERMAGE_STATUS_ENCODE;
                    goto done;
                }
            }
        }

        if (more && !Buffer_AppendCString(&ctrl, ",m=1"))
        {
            status = TERMAGE_STATUS_OUT_OF_MEMORY;
            goto done;
        }

        {
            char qKey[16];
            int qLen = snprintf(qKey, sizeof qKey, ",q=%d", quiet);

            if (qLen < 0 || (size_t)qLen >= sizeof qKey ||
                !Buffer_AppendCString(&ctrl, qKey) ||
                !Buffer_AppendByte(&ctrl, 0U))
            {
                status = TERMAGE_STATUS_OUT_OF_MEMORY;
                goto done;
            }
        }

        if (!KittyGraphicsAnim_WriteCommand(out, (const char *)ctrl.data, b64Chunk.data,
                                    b64Chunk.count))
        {
            status = TERMAGE_STATUS_OUT_OF_MEMORY;
            goto done;
        }

        offset += chunkRaw;
    }

done:
    if (ctrlReady)
    {
        Buffer_Destroy(&ctrl);
    }

    if (b64Ready)
    {
        Buffer_Destroy(&b64Chunk);
    }

    return status;
}

static termage_status KittyGraphicsAnim_EmitControl(Context *context, Buffer *stream,
                                            const char *control)
{
    Buffer cmd;
    termage_status status;

    if (!Buffer_Init(&cmd, 128U))
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    if (!KittyGraphicsAnim_WriteCommand(&cmd, control, NULL, 0U))
    {
        Buffer_Destroy(&cmd);
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    if (stream != NULL)
    {
        if (!Buffer_Append(stream, cmd.data, cmd.count))
        {
            Buffer_Destroy(&cmd);
            return TERMAGE_STATUS_OUT_OF_MEMORY;
        }

        Buffer_Destroy(&cmd);
        return TERMAGE_STATUS_OK;
    }

    status = Context_Emit(context, cmd.data, cmd.count);
    Buffer_Destroy(&cmd);
    return status;
}

static uint32_t KittyGraphicsAnim_KittyGraphicsLoopValue(uint32_t loopCount)
{
    /* Kitty graphics protocol: v=1 infinite; v=N means loop (N-1) times for
     * N>=2. */
    if (loopCount == 0U)
    {
        return 1U;
    }

    if (loopCount >= 0xFFFFFFFEu)
    {
        return 0xFFFFFFFFU;
    }

    return loopCount + 1U;
}

termage_status KittyGraphicsAnim_Play(Context *context, Animation *animation,
                              const termage_placement *placement)
{
    Buffer stream;
    Place_Input placeIn;
    Place_Result placeOut;
    termage_status status;
    uint32_t imageId;
    uint32_t frameIndex;
    uint32_t outW;
    uint32_t outH;
    uint32_t cellW;
    uint32_t cellH;
    int quiet;
    bool streamReady = false;
    bool idIsNew = false;
    char control[96];
    int length;

    (void)TERMAGE_KITTY_GRAPHICS_MAX_DIM;

    if (context == NULL || animation == NULL || animation->frameCount == 0U)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    /* Kitty terminal-driven playback is one synchronous aggregate packet in
     * this phase. Reject before encoding when the bounded writer budget would
     * be exceeded rather than constructing an unbounded stream. */
    if (animation->totalBytes > (uint64_t)TERMAGE_WRITER_MAX_PACKET_BYTES)
    {
        return TERMAGE_STATUS_IO;
    }

    quiet = KittyGraphicsAnim_QuietMode();
    cellW = context->metrics.cell_width_px;
    cellH = context->metrics.cell_height_px;

    if (!context->metricsExact || cellW == 0U || cellH == 0U)
    {
        cellW = 8U;
        cellH = 16U;
    }

    memset(&placeIn, 0, sizeof placeIn);
    placeIn.imageW = animation->width;
    placeIn.imageH = animation->height;

    if (placement != NULL)
    {
        placeIn.targetCols = placement->cols;
        placeIn.targetRows = placement->rows;
        placeIn.preserveAspect = placement->preserve_aspect != 0;
        placeIn.halign = placement->halign;
        placeIn.valign = placement->valign;
    }
    else
    {
        placeIn.preserveAspect = true;
    }

    placeIn.metrics.cell_width_px = cellW;
    placeIn.metrics.cell_height_px = cellH;
    placeIn.metrics.grid_cols = context->metrics.grid_cols;
    placeIn.metrics.grid_rows = context->metrics.grid_rows;

    status = Place_Compute(&placeIn, &placeOut);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    /* Pre-composited full canvases transmit at native size; placement cells
     * still size the on-screen footprint. */
    outW = animation->width;
    outH = animation->height;
    placeOut.outWpx = outW;
    placeOut.outHpx = outH;

    if (outW == 0U || outH == 0U)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (animation->kittyGraphicsImageId == 0U ||
        !Context_KittyGraphics_HasId(context,
                                     animation->kittyGraphicsImageId))
    {
        imageId = KittyGraphicsAnim_AllocId(context);
        idIsNew = true;
    }
    else
    {
        imageId = animation->kittyGraphicsImageId;
    }

    if (imageId == 0U)
    {
        return TERMAGE_STATUS_PROTOCOL;
    }

    if (!Buffer_Init(&stream, 4096U))
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    streamReady = true;

    status = KittyGraphicsAnim_TransmitChunked(
        &stream, 'T', imageId, outW, outH, 0U, true, &placeOut, placement,
        animation->frames[0].pixels, (size_t)outW * (size_t)outH * 4U, quiet);

    if (status != TERMAGE_STATUS_OK)
    {
        goto done;
    }

    for (frameIndex = 1U; frameIndex < animation->frameCount; ++frameIndex)
    {
        status = KittyGraphicsAnim_TransmitChunked(
            &stream, 'f', imageId, outW, outH,
            animation->frames[frameIndex].delayMs, false, NULL, NULL,
            animation->frames[frameIndex].pixels,
            (size_t)outW * (size_t)outH * 4U, quiet);

        if (status != TERMAGE_STATUS_OK)
        {
            goto done;
        }
    }

    length = snprintf(control, sizeof control, "a=a,i=%u,r=1,z=%u,q=%d", imageId,
                      animation->frames[0].delayMs, quiet);

    if (length < 0 || (size_t)length >= sizeof control)
    {
        status = TERMAGE_STATUS_ENCODE;
        goto done;
    }

    status = KittyGraphicsAnim_EmitControl(context, &stream, control);

    if (status != TERMAGE_STATUS_OK)
    {
        goto done;
    }

    length = snprintf(control, sizeof control, "a=a,i=%u,s=3,v=%u,q=%d", imageId,
                      KittyGraphicsAnim_KittyGraphicsLoopValue(animation->loopCount), quiet);

    if (length < 0 || (size_t)length >= sizeof control)
    {
        status = TERMAGE_STATUS_ENCODE;
        goto done;
    }

    status = KittyGraphicsAnim_EmitControl(context, &stream, control);

    if (status != TERMAGE_STATUS_OK)
    {
        goto done;
    }

    if (stream.count > (size_t)TERMAGE_WRITER_MAX_PACKET_BYTES)
    {
        status = TERMAGE_STATUS_IO;
        goto done;
    }

    if (idIsNew)
    {
        status = Context_KittyGraphics_RegisterId(context, imageId, NULL);

        if (status != TERMAGE_STATUS_OK)
        {
            animation->kittyGraphicsImageId = 0U;
            goto done;
        }
    }

    status = Context_Emit(context, stream.data, stream.count);

    if (status != TERMAGE_STATUS_OK && idIsNew)
    {
        Context_KittyGraphics_UnregisterId(context, imageId);
        animation->kittyGraphicsImageId = 0U;
    }

    if (status == TERMAGE_STATUS_OK)
    {
        animation->kittyGraphicsImageId = imageId;
        status = Writer_FlushSession(context);
    }

done:
    if (idIsNew && status != TERMAGE_STATUS_OK &&
        !Context_KittyGraphics_HasId(context, imageId))
    {
        animation->kittyGraphicsImageId = 0U;
    }

    if (streamReady)
    {
        Buffer_Destroy(&stream);
    }

    return status;
}

termage_status KittyGraphicsAnim_Stop(Context *context, Animation *animation)
{
    char control[64];
    int length;
    int quiet;

    if (context == NULL || animation == NULL || animation->kittyGraphicsImageId == 0U)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    quiet = KittyGraphicsAnim_QuietMode();
    length = snprintf(control, sizeof control, "a=a,i=%u,s=1,q=%d",
                      animation->kittyGraphicsImageId, quiet);

    if (length < 0 || (size_t)length >= sizeof control)
    {
        return TERMAGE_STATUS_ENCODE;
    }

    {
        termage_status status = KittyGraphicsAnim_EmitControl(context, NULL, control);

        if (status != TERMAGE_STATUS_OK)
        {
            return status;
        }

        return Writer_FlushSession(context);
    }
}

termage_status KittyGraphicsAnim_Destroy(Context *context, Animation *animation)
{
    char control[64];
    int length;
    int quiet;
    termage_status status;

    if (context == NULL || animation == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (animation->kittyGraphicsImageId == 0U)
    {
        return TERMAGE_STATUS_OK;
    }

    quiet = KittyGraphicsAnim_QuietMode();

    if (animation->playing && animation->terminalDriven)
    {
        (void)KittyGraphicsAnim_Stop(context, animation);
    }

    length = snprintf(control, sizeof control, "a=d,d=i,i=%u,q=%d",
                      animation->kittyGraphicsImageId, quiet);

    if (length < 0 || (size_t)length >= sizeof control)
    {
        return TERMAGE_STATUS_ENCODE;
    }

    status = KittyGraphicsAnim_EmitControl(context, NULL, control);

    if (status == TERMAGE_STATUS_OK)
    {
            status = Writer_FlushSession(context);

        if (status == TERMAGE_STATUS_OK)
        {
            Context_KittyGraphics_UnregisterId(
                context, animation->kittyGraphicsImageId);
        }
    }

    animation->kittyGraphicsImageId = 0U;
    animation->terminalDriven = false;
    animation->playing = false;
    return status;
}
