#include "core.h"
#include "geometry.h"
#include "quantize.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* SIXEL graphics backend.
 *
 * DCS opener uses plain defaults: ESC P q
 * (no explicit P1/P2/P3 — terminals apply their own defaults for aspect,
 * background mode, and horizontal grid size; this matches common practice
 * and keeps the stream short.)
 *
 * Full sixel payload is assembled in a local Buffer and emitted only once
 * complete, so a mid-encode failure never leaves a partial DCS on the wire.
 */

static uint32_t Sixel_RgbToPercent(uint8_t value)
{
    /* Round-nearest: 0..255 → 0..100. */
    return ((uint32_t)value * 100U + 127U) / 255U;
}

static termage_status Sixel_AppendRun(Buffer *buffer, uint8_t ch, uint32_t count)
{
    while (count > 0U)
    {
        uint32_t n = count > 255U ? 255U : count;

        if (n >= 4U)
        {
            if (!Buffer_AppendByte(buffer, (uint8_t)'!') ||
                !Buffer_AppendU32(buffer, n) ||
                !Buffer_AppendByte(buffer, ch))
            {
                return TERMAGE_STATUS_OUT_OF_MEMORY;
            }
        }
        else
        {
            uint32_t i;

            for (i = 0U; i < n; ++i)
            {
                if (!Buffer_AppendByte(buffer, ch))
                {
                    return TERMAGE_STATUS_OUT_OF_MEMORY;
                }
            }
        }

        count -= n;
    }

    return TERMAGE_STATUS_OK;
}

static termage_status Sixel_AppendSixelLine(Buffer *buffer, const uint8_t *codes,
                                            uint32_t width)
{
    uint32_t x = 0U;

    while (x < width)
    {
        uint8_t ch = codes[x];
        uint32_t run = 1U;

        while (x + run < width && codes[x + run] == ch)
        {
            run += 1U;
        }

        {
            termage_status status = Sixel_AppendRun(buffer, ch, run);

            if (status != TERMAGE_STATUS_OK)
            {
                return status;
            }
        }

        x += run;
    }

    return TERMAGE_STATUS_OK;
}

static termage_status Sixel_EncodeGraphics(Buffer *buffer,
                                           const QuantizeResult *q,
                                           uint32_t width, uint32_t height)
{
    termage_status status;
    int i;
    uint32_t bandY;
    uint8_t *line = NULL;

    /* DCS opener: ESC P q (plain defaults — see file comment). */
    if (!Buffer_AppendCString(buffer, "\x1bPq"))
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    /* Raster attributes: " 1 ; 1 ; W ; H  (spaces as required by tests). */
    if (!Buffer_AppendCString(buffer, "\" 1 ; 1 ; ") ||
        !Buffer_AppendU32(buffer, width) ||
        !Buffer_AppendCString(buffer, " ; ") ||
        !Buffer_AppendU32(buffer, height))
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    /* Palette registration: #i;2;R;G;B with R/G/B in 0..100 percent. */
    for (i = 0; i < q->paletteCount; ++i)
    {
        if (!Buffer_AppendByte(buffer, (uint8_t)'#') ||
            !Buffer_AppendU32(buffer, (uint32_t)i) ||
            !Buffer_AppendCString(buffer, ";2;") ||
            !Buffer_AppendU32(buffer, Sixel_RgbToPercent(q->palette[i][0])) ||
            !Buffer_AppendByte(buffer, (uint8_t)';') ||
            !Buffer_AppendU32(buffer, Sixel_RgbToPercent(q->palette[i][1])) ||
            !Buffer_AppendByte(buffer, (uint8_t)';') ||
            !Buffer_AppendU32(buffer, Sixel_RgbToPercent(q->palette[i][2])))
        {
            return TERMAGE_STATUS_OUT_OF_MEMORY;
        }
    }

    line = malloc((size_t)width);

    if (line == NULL)
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    for (bandY = 0U; bandY < height; bandY += 6U)
    {
        uint32_t rowsInBand = height - bandY;
        bool emittedColor = false;

        if (rowsInBand > 6U)
        {
            rowsInBand = 6U;
        }

        for (i = 0; i < q->paletteCount; ++i)
        {
            bool anySet = false;
            uint32_t x;
            uint32_t bit;

            for (x = 0U; x < width; ++x)
            {
                uint8_t mask = 0;

                for (bit = 0U; bit < rowsInBand; ++bit)
                {
                    size_t idx =
                        ((size_t)(bandY + bit) * (size_t)width) + (size_t)x;

                    if (q->indices[idx] == (uint8_t)i)
                    {
                        mask = (uint8_t)(mask | (uint8_t)(1U << bit));
                    }
                }

                line[x] = (uint8_t)(0x3FU + mask);

                if (mask != 0U)
                {
                    anySet = true;
                }
            }

            if (!anySet)
            {
                continue;
            }

            if (emittedColor)
            {
                /* CR: return to start of band for the next color. */
                if (!Buffer_AppendByte(buffer, (uint8_t)'$'))
                {
                    free(line);
                    return TERMAGE_STATUS_OUT_OF_MEMORY;
                }
            }

            emittedColor = true;

            if (!Buffer_AppendByte(buffer, (uint8_t)'#') ||
                !Buffer_AppendU32(buffer, (uint32_t)i))
            {
                free(line);
                return TERMAGE_STATUS_OUT_OF_MEMORY;
            }

            status = Sixel_AppendSixelLine(buffer, line, width);

            if (status != TERMAGE_STATUS_OK)
            {
                free(line);
                return status;
            }
        }

        (void)emittedColor;

        /* LF only between bands — not after the final band. A trailing '-'
         * advances an empty 6px band and shows as a gray bar on Konsole. */
        if (bandY + 6U < height)
        {
            if (!Buffer_AppendByte(buffer, (uint8_t)'-'))
            {
                free(line);
                return TERMAGE_STATUS_OUT_OF_MEMORY;
            }
        }
    }

    free(line);

    /* ST: ESC \ */
    if (!Buffer_AppendCString(buffer, "\x1b\\"))
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    return TERMAGE_STATUS_OK;
}

static termage_status Sixel_Draw(Context *context, const Image *image,
                                 const termage_placement *placement)
{
    Place_Input placeIn;
    Place_Result placeOut;
    termage_status status;
    Image *scaled = NULL;
    QuantizeResult quant;
    uint8_t *indices = NULL;
    Buffer payload;
    bool payloadInited = false;
    uint32_t cellW;
    uint32_t cellH;
    size_t pixelCount;

    memset(&quant, 0, sizeof quant);
    memset(&payload, 0, sizeof payload);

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

    status = Place_Compute(&placeIn, &placeOut);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    if (placeOut.outWpx == 0U || placeOut.outHpx == 0U)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    status = Scale_BoxTo(image, placeOut.outWpx, placeOut.outHpx, &scaled);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    Composite_OverBg(scaled, context->backgroundRgba);

    pixelCount = (size_t)scaled->width * (size_t)scaled->height;
    indices = malloc(pixelCount);

    if (indices == NULL)
    {
        Image_Destroy(scaled);
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    quant.indices = indices;
    status = Quantize_Rgba(scaled->pixels, scaled->width, scaled->height,
                           scaled->stride, context->sixelDither != 0, &quant);

    if (status != TERMAGE_STATUS_OK)
    {
        free(indices);
        Image_Destroy(scaled);
        return status;
    }

    if (!Buffer_Init(&payload, 4096))
    {
        free(indices);
        Image_Destroy(scaled);
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    payloadInited = true;

    /* SIXEL starts at the terminal's current cursor. Placement coordinates
     * are a sizing/alignment result, not screen coordinates; an absolute CUP
     * here would overwrite the caller's existing text or scrollback. */
    status = Sixel_EncodeGraphics(&payload, &quant, scaled->width,
                                  scaled->height);

    if (status != TERMAGE_STATUS_OK)
    {
        goto fail;
    }

    /* Single emit of the complete payload — no partial sixel on failure. */
    status = Context_Emit(context, payload.data, payload.count);

    Buffer_Destroy(&payload);
    free(indices);
    Image_Destroy(scaled);
    return status;

fail:
    if (payloadInited)
    {
        Buffer_Destroy(&payload);
    }

    free(indices);
    Image_Destroy(scaled);
    return status;
}

static termage_status Sixel_EmitCString(Context *context, const char *text)
{
    return Context_Emit(context, text, strlen(text));
}

static termage_status Sixel_EmitCUP(Context *context, uint32_t row,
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

static termage_status Sixel_ClearScreen(Context *context)
{
    termage_status status;

    if (context == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    status = Sixel_EmitCString(context, "\x1b[2J");

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    return Sixel_EmitCString(context, "\x1b[H");
}

static termage_status Sixel_ClearRegion(Context *context, uint32_t col,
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

        status = Sixel_EmitCUP(context, row + r, col);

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

static termage_status Sixel_DeleteAll(Context *context)
{
    (void)context;
    /* SIXEL has no server-side image store to delete. */
    return TERMAGE_STATUS_OK;
}

static const BackendVTable s_sixelVTable = {
    TERMAGE_PROTOCOL_SIXEL,
    Sixel_Draw,
    Sixel_ClearScreen,
    Sixel_ClearRegion,
    Sixel_DeleteAll
};

const BackendVTable *Sixel_GetVTable(void)
{
    return &s_sixelVTable;
}
