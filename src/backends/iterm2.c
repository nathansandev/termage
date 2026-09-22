#include "core.h"
#include "geometry.h"
#include "png_encode.h"
#include "base64.h"

#include <stdio.h>
#include <stdlib.h>

/* iTerm2 inline-image protocol (OSC 1337 File=). Encoded PNG/GIF/JPEG/WebP
 * inputs are forwarded byte-for-byte; images created from pixels (and formats
 * iTerm2 cannot consume directly) are rendered to a PNG first. There is no
 * protocol-level image delete; DeleteAll is a documented no-op. */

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

static bool Iterm2_CanPassthrough(const Image *image)
{
    if (image == NULL || image->sourceBytes == NULL || image->sourceSize == 0U)
    {
        return false;
    }

    return image->sourceFormat == ImageFormat_Png ||
           image->sourceFormat == ImageFormat_Gif ||
           image->sourceFormat == ImageFormat_Jpeg ||
           image->sourceFormat == ImageFormat_Webp;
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

    useOriginal = Iterm2_CanPassthrough(image);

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

        if (!Buffer_Init(&pngBuffer, 0))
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

    if (!Buffer_Init(&b64Buffer, 0))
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

    if (!Buffer_Init(&oscBuffer, 0))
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
    NULL,
    NULL
};

const BackendVTable *Iterm2_GetVTable(void)
{
    return &s_iterm2VTable;
}
