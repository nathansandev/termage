#include "core.h"
#include "geometry.h"
#include "png_encode.h"
#include "base64.h"

#include <stdio.h>
#include <stdlib.h>

/* iTerm2 inline-image protocol (OSC 1337 File=). Proven source formats may be
 * forwarded when placement is unchanged; transformed or uncertain input is
 * rendered to a PNG first. There is no protocol-level image delete;
 * DeleteAll is a documented no-op. */

static termage_status Iterm2_EmitCString(Context *context, const char *text)
{
    return Context_Emit(context, text, strlen(text));
}

static termage_status Iterm2_EmitCUP(Context *context, uint32_t row,
                                     uint32_t col)
{
    char seq[64];
    int length;

    length = snprintf(seq, sizeof seq, "\x1b[%u;%uH", row, col);

    if (length < 0 || (size_t)length >= sizeof seq)
    {
        return TERMAGE_STATUS_ENCODE;
    }

    return Context_Emit(context, seq, (size_t)length);
}

static size_t Iterm2_U32Digits(uint32_t value)
{
    size_t digits = 1U;

    while (value >= 10U)
    {
        value /= 10U;
        digits += 1U;
    }

    return digits;
}

static bool Iterm2_AddSize(size_t *total, size_t amount)
{
    if (total == NULL || amount > SIZE_MAX - *total)
    {
        return false;
    }

    *total += amount;
    return true;
}

static bool Iterm2_Base64Size(size_t payloadSize, size_t *encodedSize)
{
    size_t groups;

    if (encodedSize == NULL || payloadSize > SIZE_MAX - 2U)
    {
        return false;
    }

    groups = (payloadSize + 2U) / 3U;

    if (groups > SIZE_MAX / 4U)
    {
        return false;
    }

    *encodedSize = groups * 4U;
    return true;
}

static bool Iterm2_OscFits(const Context *context,
                           const Place_Result *placeOut,
                           const termage_placement *placement,
                           size_t payloadSize)
{
    static const char kPrefix[] = "\x1b]1337;File=name=termage;size=";
    static const char kInline[] = ";inline=1;";
    static const char kAutoSize[] = "width=auto;height=auto;";
    static const char kWidth[] = "width=";
    static const char kHeight[] = ";height=";
    static const char kPreserve[] = "preserveAspectRatio=1:";
    size_t encodedSize;
    size_t total = 0U;

    if (placeOut == NULL || placement == NULL || payloadSize > UINT32_MAX ||
        !Iterm2_Base64Size(payloadSize, &encodedSize))
    {
        return false;
    }

    if (!Iterm2_AddSize(&total, sizeof kPrefix - 1U) ||
        !Iterm2_AddSize(&total, Iterm2_U32Digits((uint32_t)payloadSize)) ||
        !Iterm2_AddSize(&total, sizeof kInline - 1U))
    {
        return false;
    }

    if (placement->cols == 0U && placement->rows == 0U)
    {
        if (!Iterm2_AddSize(&total, sizeof kAutoSize - 1U))
        {
            return false;
        }
    }
    else if (!Iterm2_AddSize(&total, sizeof kWidth - 1U) ||
             !Iterm2_AddSize(&total, Iterm2_U32Digits(placeOut->cellCols)) ||
             !Iterm2_AddSize(&total, sizeof kHeight - 1U) ||
             !Iterm2_AddSize(&total, Iterm2_U32Digits(placeOut->cellRows)) ||
             !Iterm2_AddSize(&total, 1U))
    {
        return false;
    }

    if (!Iterm2_AddSize(&total, sizeof kPreserve - 1U) ||
        !Iterm2_AddSize(&total, encodedSize) || !Iterm2_AddSize(&total, 2U))
    {
        return false;
    }

    if (context != NULL && context->tmuxWrap)
    {
        /* A complete OSC has two ESC bytes; tmux adds 7-byte and 2-byte
         * framing plus one escaped byte for each of those ESC bytes. */
        if (total > SIZE_MAX - 11U)
        {
            return false;
        }

        total += 11U;
    }

    return total <= (size_t)TERMAGE_WRITER_MAX_PACKET_BYTES;
}

static bool Iterm2_TargetGateProven(const Context *context)
{
    return context != NULL && context->protocolResolved &&
           context->backend != NULL &&
           context->backend->protocol == TERMAGE_PROTOCOL_ITERM2 &&
           context->capabilities.iterm2Inline;
}

static bool Iterm2_CanPassthrough(const Context *context, const Image *image,
                                  const Place_Result *placeOut,
                                  const termage_placement *placement)
{
    if (context == NULL || image == NULL || placeOut == NULL ||
        placement == NULL || image->sourceBytes == NULL ||
        image->sourceSize == 0U || !Iterm2_TargetGateProven(context))
    {
        return false;
    }

    if (placement->offset_x_px != 0U || placement->offset_y_px != 0U ||
        placeOut->outWpx != image->width || placeOut->outHpx != image->height)
    {
        return false;
    }

    if (image->sourceFormat == ImageFormat_Png ||
        image->sourceFormat == ImageFormat_Jpeg)
    {
        return Iterm2_OscFits(context, placeOut, placement, image->sourceSize);
    }

    return false;
}

static void Iterm2_StopSession(Context *context)
{
    if (context == NULL)
    {
        return;
    }

    Buffer_Destroy(&context->iterm2Scaled);
    Buffer_Destroy(&context->iterm2Png);
    Buffer_Destroy(&context->iterm2Base64);
    Buffer_Destroy(&context->iterm2Osc);
    context->iterm2SessionPrepared = false;
    context->iterm2GifSubmitted = false;
    context->iterm2FrameCount = 0U;
    context->iterm2LastPngBytes = 0U;
    context->iterm2LastOutputBytes = 0U;
}

static termage_status Iterm2_PrepareSession(Context *context)
{
    uint64_t pixelCount;
    uint64_t scaledBytes;
    int compressionLevel;

    if (context == NULL || !context->rendererTargetValid ||
        context->rendererTargetPixelWidth == 0U ||
        context->rendererTargetPixelHeight == 0U)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    pixelCount = (uint64_t)context->rendererTargetPixelWidth *
                 (uint64_t)context->rendererTargetPixelHeight;

    if (pixelCount > UINT64_MAX / 4ULL)
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    scaledBytes = pixelCount * 4ULL;

    if (pixelCount == 0U || pixelCount > TERMAGE_MAX_IMAGE_PIXELS ||
        pixelCount > SIZE_MAX || scaledBytes > SIZE_MAX)
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    Iterm2_StopSession(context);

    if (!Buffer_InitLimited(&context->iterm2Scaled, (size_t)scaledBytes,
                            TERMAGE_MAX_PNG_UNCOMPRESSED_BYTES) ||
        !Buffer_InitLimited(&context->iterm2Png, 4096U,
                            TERMAGE_WRITER_MAX_PACKET_BYTES) ||
        !Buffer_InitLimited(&context->iterm2Base64, 4096U,
                            TERMAGE_WRITER_MAX_PACKET_BYTES) ||
        !Buffer_InitLimited(&context->iterm2Osc, 4096U,
                            TERMAGE_WRITER_MAX_PACKET_BYTES))
    {
        Iterm2_StopSession(context);
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    compressionLevel = context->iterm2PngCompressionLevel;

    if (compressionLevel < 0 || compressionLevel > 9)
    {
        compressionLevel = 1;
    }

    if (compressionLevel == 0)
    {
        compressionLevel = 1;
    }

    context->iterm2PngCompressionLevel = compressionLevel;
    context->iterm2SessionPrepared = true;
    context->iterm2GifSubmitted = false;
    context->iterm2FrameCount = 0U;
    context->iterm2LastPngBytes = 0U;
    context->iterm2LastOutputBytes = 0U;
    return TERMAGE_STATUS_OK;
}

static termage_status Iterm2_DrawSession(Context *context, const Image *image,
                                         const termage_placement *placement,
                                         const Place_Result *placeOut)
{
    const uint8_t *payload;
    size_t payloadSize;
    bool useGif;
    bool useAutoSize;
    size_t pixelCount;
    Image scaled;
    termage_status status;

    if (context == NULL || image == NULL || placement == NULL ||
        placeOut == NULL || !context->iterm2SessionPrepared)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (context->iterm2GifSubmitted)
    {
        context->iterm2FrameCount += 1U;
        context->iterm2LastPngBytes = 0U;
        context->iterm2LastOutputBytes = 0U;
        return TERMAGE_STATUS_OK;
    }

    useGif = Iterm2_TargetGateProven(context) &&
             context->iterm2GifPassthrough &&
             context->rendererSourceFinite &&
             context->rendererSourceFormat == ImageFormat_Gif &&
             context->rendererSourceBytes != NULL &&
             context->rendererSourceSize > 0U &&
             context->rendererSourceWidth == image->width &&
             context->rendererSourceHeight == image->height &&
             placeOut->outWpx == image->width &&
             placeOut->outHpx == image->height &&
             placement->offset_x_px == 0U && placement->offset_y_px == 0U &&
             Iterm2_OscFits(context, placeOut, placement,
                            context->rendererSourceSize);

    if (useGif)
    {
        payload = context->rendererSourceBytes;
        payloadSize = context->rendererSourceSize;
        context->iterm2GifSubmitted = true;
        context->iterm2LastPngBytes = 0U;
    }
    else
    {
        if (!Termage_SizeMul((size_t)placeOut->outWpx,
                             (size_t)placeOut->outHpx, &pixelCount))
        {
            return TERMAGE_STATUS_OUT_OF_MEMORY;
        }

        if (pixelCount == 0U || pixelCount > TERMAGE_MAX_IMAGE_PIXELS ||
            pixelCount > SIZE_MAX / 4U)
        {
            return TERMAGE_STATUS_OUT_OF_MEMORY;
        }

        context->iterm2Scaled.count = pixelCount * 4U;
        status = Scale_BoxToBuffer(image, placeOut->outWpx, placeOut->outHpx,
                                   context->iterm2Scaled.data,
                                   context->iterm2Scaled.capacity);

        if (status != TERMAGE_STATUS_OK)
        {
            context->iterm2Scaled.count = 0U;
            return status;
        }

        memset(&scaled, 0, sizeof scaled);
        scaled.pixels = context->iterm2Scaled.data;
        scaled.width = placeOut->outWpx;
        scaled.height = placeOut->outHpx;
        if (placeOut->outWpx > UINT32_MAX / 4U)
        {
            context->iterm2Scaled.count = 0U;
            return TERMAGE_STATUS_OUT_OF_MEMORY;
        }

        scaled.stride = placeOut->outWpx * 4U;
        Composite_OverBg(&scaled, context->backgroundRgba);

        Buffer_Clear(&context->iterm2Png);
        status = PngEncode_RgbaToPngLevel(
            scaled.pixels, scaled.width, scaled.height, scaled.stride,
            context->iterm2PngCompressionLevel, &context->iterm2Png);

        if (status != TERMAGE_STATUS_OK)
        {
            return status;
        }

        payload = context->iterm2Png.data;
        payloadSize = context->iterm2Png.count;
        context->iterm2LastPngBytes = payloadSize;
    }

    Buffer_Clear(&context->iterm2Base64);

    if (!Base64_Encode(&context->iterm2Base64, payload, payloadSize))
    {
        return TERMAGE_STATUS_ENCODE;
    }

    Buffer_Clear(&context->iterm2Osc);

    if (!Buffer_AppendCString(&context->iterm2Osc,
                              "\x1b]1337;File=name=termage;size=") ||
        payloadSize > UINT32_MAX ||
        !Buffer_AppendU32(&context->iterm2Osc, (uint32_t)payloadSize) ||
        !Buffer_AppendCString(&context->iterm2Osc, ";inline=1;"))
    {
        return TERMAGE_STATUS_ENCODE;
    }

    useAutoSize = placement->cols == 0U && placement->rows == 0U;

    if (useAutoSize)
    {
        if (!Buffer_AppendCString(&context->iterm2Osc,
                                  "width=auto;height=auto;"))
        {
            return TERMAGE_STATUS_ENCODE;
        }
    }
    else if (!Buffer_AppendCString(&context->iterm2Osc, "width=") ||
            !Buffer_AppendU32(&context->iterm2Osc, placeOut->cellCols) ||
            !Buffer_AppendCString(&context->iterm2Osc, ";height=") ||
            !Buffer_AppendU32(&context->iterm2Osc, placeOut->cellRows) ||
            !Buffer_AppendByte(&context->iterm2Osc, (uint8_t)';'))
    {
        return TERMAGE_STATUS_ENCODE;
    }

    if (!Buffer_AppendCString(&context->iterm2Osc,
                              "preserveAspectRatio=1:") ||
        !Buffer_Append(&context->iterm2Osc, context->iterm2Base64.data,
                       context->iterm2Base64.count) ||
        !Buffer_AppendCString(&context->iterm2Osc, "\x1b\\"))
    {
        return TERMAGE_STATUS_ENCODE;
    }

    status = Context_Emit(context, context->iterm2Osc.data,
                          context->iterm2Osc.count);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    context->iterm2FrameCount += 1U;
    context->iterm2LastOutputBytes = context->iterm2Osc.count;
    return TERMAGE_STATUS_OK;
}

static termage_status Iterm2_Draw(Context *context, const Image *image,
                                  const termage_placement *placement)
{
    Place_Input placeIn;
    Place_Result placeOut;
    termage_status status;
    Image *scaled = NULL;
    Buffer pngBuffer;
    Buffer b64Buffer;
    Buffer oscBuffer;
    uint32_t cellW;
    uint32_t cellH;
    bool pngReady = false;
    bool b64Ready = false;
    bool oscReady = false;
    bool useAutoSize;
    bool useOriginal;
    const uint8_t *payload = NULL;
    size_t payloadSize = 0U;

    if (context == NULL || image == NULL || placement == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    (void)placement->z_index;
    (void)placement->offset_x_px;
    (void)placement->offset_y_px;

    cellW = context->metrics.cell_width_px;
    cellH = context->metrics.cell_height_px;

    if (!context->metricsExact || cellW == 0U || cellH == 0U)
    {
        cellW = 8U;
        cellH = 16U;
    }

    memset(&placeIn, 0, sizeof placeIn);
    placeIn.imageW = image->width;
    placeIn.imageH = image->height;
    placeIn.targetCols = placement->cols;
    placeIn.targetRows = placement->rows;
    placeIn.preserveAspect = placement->preserve_aspect != 0;
    placeIn.halign = placement->halign;
    placeIn.valign = placement->valign;
    placeIn.metrics.cell_width_px = cellW;
    placeIn.metrics.cell_height_px = cellH;
    placeIn.metrics.grid_cols = context->metrics.grid_cols;
    placeIn.metrics.grid_rows = context->metrics.grid_rows;

    if (context->rendererSubmitting && context->rendererTargetValid)
    {
        placeOut.outWpx = context->rendererTargetPixelWidth;
        placeOut.outHpx = context->rendererTargetPixelHeight;
        placeOut.cellCol = context->rendererTargetCellCol;
        placeOut.cellRow = context->rendererTargetCellRow;
        placeOut.cellCols = context->rendererTargetCellCols;
        placeOut.cellRows = context->rendererTargetCellRows;
        status = TERMAGE_STATUS_OK;
    }
    else
    {
        status = Place_Compute(&placeIn, &placeOut);
    }

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    if (placeOut.outWpx == 0U || placeOut.outHpx == 0U)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (context->rendererSubmitting && context->iterm2SessionPrepared)
    {
        return Iterm2_DrawSession(context, image, placement, &placeOut);
    }

    useOriginal = Iterm2_CanPassthrough(context, image, &placeOut, placement);

    if (useOriginal)
    {
        payload = image->sourceBytes;
        payloadSize = image->sourceSize;
    }
    else
    {
        status = Scale_BoxTo(image, placeOut.outWpx, placeOut.outHpx, &scaled);

        if (status != TERMAGE_STATUS_OK)
        {
            return status;
        }

        Composite_OverBg(scaled, context->backgroundRgba);

        if (!Buffer_InitLimited(&pngBuffer, 0U,
                                TERMAGE_WRITER_MAX_PACKET_BYTES))
        {
            Image_Destroy(scaled);
            return TERMAGE_STATUS_ENCODE;
        }

        pngReady = true;
        status = PngEncode_RgbaToPng(scaled->pixels, scaled->width,
                                     scaled->height, scaled->stride,
                                     &pngBuffer);
        Image_Destroy(scaled);
        scaled = NULL;

        if (status != TERMAGE_STATUS_OK)
        {
            goto cleanup;
        }

        payload = pngBuffer.data;
        payloadSize = pngBuffer.count;
    }

    if (!Buffer_InitLimited(&b64Buffer, 0U,
                            TERMAGE_WRITER_MAX_PACKET_BYTES))
    {
        status = TERMAGE_STATUS_ENCODE;
        goto cleanup;
    }

    b64Ready = true;

    if (!Base64_Encode(&b64Buffer, payload, payloadSize))
    {
        status = TERMAGE_STATUS_ENCODE;
        goto cleanup;
    }

    if (!Buffer_InitLimited(&oscBuffer, 0U,
                            TERMAGE_WRITER_MAX_PACKET_BYTES))
    {
        status = TERMAGE_STATUS_ENCODE;
        goto cleanup;
    }

    oscReady = true;

    /* Build the full OSC payload before any emit (no partial output).
     * Format: ESC ] 1337 ; File = name=...;size=...;inline=1;width=...;...
     *         : <base64> ESC \   (ST terminator, never BEL) */
    if (!Buffer_AppendCString(&oscBuffer, "\x1b]1337;File=name=termage;size="))
    {
        status = TERMAGE_STATUS_ENCODE;
        goto cleanup;
    }

    /* size= is the original encoded byte count or the generated PNG byte
     * count; reject if it cannot fit the iTerm2 field. */
    if (payloadSize > 0xFFFFFFFFU)
    {
        status = TERMAGE_STATUS_ENCODE;
        goto cleanup;
    }

    if (!Buffer_AppendU32(&oscBuffer, (uint32_t)payloadSize))
    {
        status = TERMAGE_STATUS_ENCODE;
        goto cleanup;
    }

    if (!Buffer_AppendCString(&oscBuffer, ";inline=1;"))
    {
        status = TERMAGE_STATUS_ENCODE;
        goto cleanup;
    }

    /* Natural placement (cols==0 and rows==0) → auto cell sizing. */
    useAutoSize = (placement->cols == 0U && placement->rows == 0U);

    if (useAutoSize)
    {
        if (!Buffer_AppendCString(&oscBuffer, "width=auto;height=auto;"))
        {
            status = TERMAGE_STATUS_ENCODE;
            goto cleanup;
        }
    }
    else
    {
        if (!Buffer_AppendCString(&oscBuffer, "width="))
        {
            status = TERMAGE_STATUS_ENCODE;
            goto cleanup;
        }

        if (!Buffer_AppendU32(&oscBuffer, placeOut.cellCols))
        {
            status = TERMAGE_STATUS_ENCODE;
            goto cleanup;
        }

        if (!Buffer_AppendCString(&oscBuffer, ";height="))
        {
            status = TERMAGE_STATUS_ENCODE;
            goto cleanup;
        }

        if (!Buffer_AppendU32(&oscBuffer, placeOut.cellRows))
        {
            status = TERMAGE_STATUS_ENCODE;
            goto cleanup;
        }

        if (!Buffer_AppendByte(&oscBuffer, (uint8_t)';'))
        {
            status = TERMAGE_STATUS_ENCODE;
            goto cleanup;
        }
    }

    /* Keep the generated-PNG serializer stable.  Pixel sizing already
     * reflects placement->preserve_aspect; this field remains the historical
     * iTerm2 transport contract for generated output. */
    if (!Buffer_AppendCString(&oscBuffer, "preserveAspectRatio=1:"))
    {
        status = TERMAGE_STATUS_ENCODE;
        goto cleanup;
    }

    if (!Buffer_Append(&oscBuffer, b64Buffer.data, b64Buffer.count))
    {
        status = TERMAGE_STATUS_ENCODE;
        goto cleanup;
    }

    /* ST = ESC \ */
    if (!Buffer_AppendCString(&oscBuffer, "\x1b\\"))
    {
        status = TERMAGE_STATUS_ENCODE;
        goto cleanup;
    }

    status = Context_Emit(context, oscBuffer.data, oscBuffer.count);

    /* Leave the cursor where the terminal places it after an inline image
     * (typically bottom-right of the image). Callers move it if needed
     * (e.g. a trailing newline). Do not emit absolute CUP here: placeOut
     * cellRow/cellCol are placement-rectangle offsets, not screen coords. */

cleanup:
    if (oscReady)
    {
        Buffer_Destroy(&oscBuffer);
    }

    if (b64Ready)
    {
        Buffer_Destroy(&b64Buffer);
    }

    if (pngReady)
    {
        Buffer_Destroy(&pngBuffer);
    }

    return status;
}

static termage_status Iterm2_ClearScreen(Context *context)
{
    termage_status status;

    if (context == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    status = Iterm2_EmitCString(context, "\x1b[2J");

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    return Iterm2_EmitCString(context, "\x1b[H");
}

static termage_status Iterm2_ClearRegion(Context *context, uint32_t col,
                                         uint32_t row, uint32_t cols,
                                         uint32_t rows)
{
    uint32_t r;
    termage_status status;

    if (context == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (cols == 0U || rows == 0U)
    {
        return TERMAGE_STATUS_OK;
    }

    for (r = 0U; r < rows; ++r)
    {
        char seq[48];
        int length;

        status = Iterm2_EmitCUP(context, row + r, col);

        if (status != TERMAGE_STATUS_OK)
        {
            return status;
        }

        length = snprintf(seq, sizeof seq, "\x1b[%uX", cols);

        if (length < 0 || (size_t)length >= sizeof seq)
        {
            return TERMAGE_STATUS_ENCODE;
        }

        status = Context_Emit(context, seq, (size_t)length);

        if (status != TERMAGE_STATUS_OK)
        {
            return status;
        }
    }

    return TERMAGE_STATUS_OK;
}

static termage_status Iterm2_DeleteAll(Context *context)
{
    (void)context;
    /* iTerm2 File= has no image-delete / clear-images sequence. */
    return TERMAGE_STATUS_OK;
}

static const BackendVTable s_iterm2VTable = {
    TERMAGE_PROTOCOL_ITERM2,
    Iterm2_Draw,
    Iterm2_ClearScreen,
    Iterm2_ClearRegion,
    Iterm2_DeleteAll,
    {false, false, false, false, false, true, false, false, false, false,
     false, false, false},
    Iterm2_PrepareSession,
    Iterm2_StopSession
};

const BackendVTable *Iterm2_GetVTable(void)
{
    return &s_iterm2VTable;
}
