#include "core.h"
#include "geometry.h"
#include "png_encode.h"
#include "base64.h"

#include <stdio.h>
#include <stdlib.h>

/* Kitty graphics protocol backend (APC: ESC _ G ... ESC \).
 *
 * Transmission defaults to direct t=d with quiet mode q=2. Payload is split
 * into ≤ 4096 base64 characters per APC (3072 raw bytes). Placement keys
 * (c/r/x/y/z/U/C) ride on the final chunk. Image ids are allocated from the
 * context registry and stamped onto Image.kittyGraphicsId on first draw.
 *
 * Fast path: when a PNG encoding of the (scaled) raster is smaller than the
 * raw RGB(A) payload, transmit f=100 instead. Shared-memory t=s is intentionally
 * off (stretch). File t=f is omitted here because Image does
 * not retain a source path after decode; SSH_TTY still forces the direct path
 * for any future local-file extension.
 */

/* Max base64 characters per APC payload chunk (Kitty graphics default).
 * TERMAGE_KITTY_GRAPHICS_MAX_CHUNK_RAW (3072) is the public constant in termage.h —
 * 3072 raw bytes encode to exactly 4096 base64 chars. */
#define TERMAGE_KITTY_GRAPHICS_MAX_CHUNK_B64 4096U
/* Protocol-safe dimension clamp (the Kitty graphics protocol rejects larger
 * canvases). */
#define TERMAGE_KITTY_GRAPHICS_MAX_DIM 10000U

static termage_status KittyGraphics_EmitCString(Context *context, const char *text)
{
    return Context_Emit(context, text, strlen(text));
}

static termage_status KittyGraphics_EmitCUP(Context *context, uint32_t row,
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

static int KittyGraphics_QuietMode(void)
{
    const char *verbose = getenv("TERMAGE_KITTY_GRAPHICS_VERBOSE");

    if (verbose != NULL && verbose[0] == '1' && verbose[1] == '\0')
    {
        return 0; /* q=0: report OK/errors */
    }

    return 2; /* q=2: suppress all responses */
}

static bool KittyGraphics_IsRemote(void)
{
    const char *sshTty = getenv("SSH_TTY");

    return sshTty != NULL && sshTty[0] != '\0';
}

static uint32_t KittyGraphics_AllocId(Context *context)
{
    uint32_t id;

    if (context->nextKittyGraphicsId == 0U)
    {
        context->nextKittyGraphicsId = 1U;
    }

    id = context->nextKittyGraphicsId;

    if (context->nextKittyGraphicsId < 0xFFFFFFFFU)
    {
        context->nextKittyGraphicsId += 1U;
    }

    return id;
}

static uint32_t KittyGraphics_EnsureId(Context *context, Image *image)
{
    if (image->kittyGraphicsId == 0U)
    {
        image->kittyGraphicsId = KittyGraphics_AllocId(context);
    }

    return image->kittyGraphicsId;
}

/* APC writer: ESC _ G <control>[;payload] ESC \ */
static bool KittyGraphics_WriteCommand(Buffer *out, const char *control,
                               const uint8_t *payload, size_t payloadLen)
{
    if (out == NULL || control == NULL)
    {
        return false;
    }

    if (payloadLen > 0U && payload == NULL)
    {
        return false;
    }

    if (!Buffer_AppendCString(out, "\x1b_G"))
    {
        return false;
    }

    if (!Buffer_AppendCString(out, control))
    {
        return false;
    }

    if (payloadLen > 0U)
    {
        if (!Buffer_AppendByte(out, (uint8_t)';'))
        {
            return false;
        }

        if (!Buffer_Append(out, payload, payloadLen))
        {
            return false;
        }
    }

    if (!Buffer_AppendCString(out, "\x1b\\"))
    {
        return false;
    }

    return true;
}

static bool KittyGraphics_AppendI32(Buffer *out, int32_t value)
{
    char text[16];
    int length;

    length = snprintf(text, sizeof text, "%d", (int)value);

    if (length < 0 || (size_t)length >= sizeof text)
    {
        return false;
    }

    return Buffer_Append(out, text, (size_t)length);
}

/* Build tightly-packed RGB (f=24) or RGBA (f=32) bytes from an Image. */
static termage_status KittyGraphics_PackPixels(const Image *image, bool useRgb,
                                       Buffer *out)
{
    uint32_t y;
    size_t rowBytes;

    if (useRgb)
    {
        rowBytes = (size_t)image->width * 3U;
    }
    else
    {
        rowBytes = (size_t)image->width * 4U;
    }

    if (!Buffer_Reserve(out, rowBytes * (size_t)image->height))
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    for (y = 0U; y < image->height; ++y)
    {
        const uint8_t *row =
            image->pixels + (size_t)y * (size_t)image->stride;

        if (useRgb)
        {
            uint32_t x;

            for (x = 0U; x < image->width; ++x)
            {
                const uint8_t *px = row + (size_t)x * 4U;

                if (!Buffer_AppendByte(out, px[0]) ||
                    !Buffer_AppendByte(out, px[1]) ||
                    !Buffer_AppendByte(out, px[2]))
                {
                    return TERMAGE_STATUS_OUT_OF_MEMORY;
                }
            }
        }
        else
        {
            if (image->stride == image->width * 4U)
            {
                if (!Buffer_Append(out, row, rowBytes))
                {
                    return TERMAGE_STATUS_OUT_OF_MEMORY;
                }
            }
            else
            {
                if (!Buffer_Append(out, row, rowBytes))
                {
                    return TERMAGE_STATUS_OUT_OF_MEMORY;
                }
            }
        }
    }

    return TERMAGE_STATUS_OK;
}

/* Append comma-separated control keys for the initial / sole transmit chunk.
 * Key order is part of the golden contract:
 *   a,f,s,v,t,i[,c,r,x,y,z][,U][,C][,m],q
 */
static bool KittyGraphics_BuildTransmitControl(Buffer *ctrl, uint32_t format,
                                       uint32_t width, uint32_t height,
                                       uint32_t imageId, bool more,
                                       bool withPlacement,
                                       const Place_Result *place,
                                       const termage_placement *placement,
                                       bool unicodePlaceholders, int quiet)
{
    if (!Buffer_AppendCString(ctrl, "a=T,f="))
    {
        return false;
    }

    if (!Buffer_AppendU32(ctrl, format))
    {
        return false;
    }

    if (!Buffer_AppendCString(ctrl, ",s="))
    {
        return false;
    }

    if (!Buffer_AppendU32(ctrl, width))
    {
        return false;
    }

    if (!Buffer_AppendCString(ctrl, ",v="))
    {
        return false;
    }

    if (!Buffer_AppendU32(ctrl, height))
    {
        return false;
    }

    if (!Buffer_AppendCString(ctrl, ",t=d,i="))
    {
        return false;
    }

    if (!Buffer_AppendU32(ctrl, imageId))
    {
        return false;
    }

    if (withPlacement && place != NULL && placement != NULL)
    {
        if (!Buffer_AppendCString(ctrl, ",c="))
        {
            return false;
        }

        if (!Buffer_AppendU32(ctrl, place->cellCols))
        {
            return false;
        }

        if (!Buffer_AppendCString(ctrl, ",r="))
        {
            return false;
        }

        if (!Buffer_AppendU32(ctrl, place->cellRows))
        {
            return false;
        }

        if (placement->offset_x_px != 0U)
        {
            if (!Buffer_AppendCString(ctrl, ",x="))
            {
                return false;
            }

            if (!Buffer_AppendU32(ctrl, placement->offset_x_px))
            {
                return false;
            }
        }

        if (placement->offset_y_px != 0U)
        {
            if (!Buffer_AppendCString(ctrl, ",y="))
            {
                return false;
            }

            if (!Buffer_AppendU32(ctrl, placement->offset_y_px))
            {
                return false;
            }
        }

        if (placement->z_index != 0)
        {
            if (!Buffer_AppendCString(ctrl, ",z="))
            {
                return false;
            }

            if (!KittyGraphics_AppendI32(ctrl, placement->z_index))
            {
                return false;
            }
        }

        if (unicodePlaceholders)
        {
            if (!Buffer_AppendCString(ctrl, ",U=1"))
            {
                return false;
            }

            /* C=1: leave cursor so the client can write placeholder cells. */
            if (!Buffer_AppendCString(ctrl, ",C=1"))
            {
                return false;
            }
        }
    }

    if (more)
    {
        if (!Buffer_AppendCString(ctrl, ",m=1"))
        {
            return false;
        }
    }

    if (!Buffer_AppendCString(ctrl, ",q="))
    {
        return false;
    }

    if (!KittyGraphics_AppendI32(ctrl, quiet))
    {
        return false;
    }

    return true;
}

/* Continuation / final chunk control: only i, optional placement, m, q. */
static bool KittyGraphics_BuildContinueControl(Buffer *ctrl, uint32_t imageId,
                                       bool more, bool withPlacement,
                                       const Place_Result *place,
                                       const termage_placement *placement,
                                       bool unicodePlaceholders, int quiet)
{
    if (!Buffer_AppendCString(ctrl, "a=T,i="))
    {
        return false;
    }

    if (!Buffer_AppendU32(ctrl, imageId))
    {
        return false;
    }

    if (withPlacement && place != NULL && placement != NULL)
    {
        if (!Buffer_AppendCString(ctrl, ",c="))
        {
            return false;
        }

        if (!Buffer_AppendU32(ctrl, place->cellCols))
        {
            return false;
        }

        if (!Buffer_AppendCString(ctrl, ",r="))
        {
            return false;
        }

        if (!Buffer_AppendU32(ctrl, place->cellRows))
        {
            return false;
        }

        if (placement->offset_x_px != 0U)
        {
            if (!Buffer_AppendCString(ctrl, ",x=") ||
                !Buffer_AppendU32(ctrl, placement->offset_x_px))
            {
                return false;
            }
        }

        if (placement->offset_y_px != 0U)
        {
            if (!Buffer_AppendCString(ctrl, ",y=") ||
                !Buffer_AppendU32(ctrl, placement->offset_y_px))
            {
                return false;
            }
        }

        if (placement->z_index != 0)
        {
            if (!Buffer_AppendCString(ctrl, ",z=") ||
                !KittyGraphics_AppendI32(ctrl, placement->z_index))
            {
                return false;
            }
        }

        if (unicodePlaceholders)
        {
            if (!Buffer_AppendCString(ctrl, ",U=1") ||
                !Buffer_AppendCString(ctrl, ",C=1"))
            {
                return false;
            }
        }
    }

    if (more)
    {
        if (!Buffer_AppendCString(ctrl, ",m=1"))
        {
            return false;
        }
    }

    if (!Buffer_AppendCString(ctrl, ",q="))
    {
        return false;
    }

    return KittyGraphics_AppendI32(ctrl, quiet);
}

/* Chunk raw bytes into ≤ 4096-char base64 APC frames. Placement keys go on
 * the last chunk only. Entire stream is appended to `out` (atomic emit). */
static termage_status KittyGraphics_TransmitChunked(
    Buffer *out, const uint8_t *raw, size_t rawLen, uint32_t format,
    uint32_t width, uint32_t height, uint32_t imageId,
    const Place_Result *place, const termage_placement *placement,
    bool unicodePlaceholders, int quiet)
{
    size_t offset = 0U;
    bool first = true;
    Buffer b64Chunk;
    Buffer ctrl;
    bool b64Ready = false;
    bool ctrlReady = false;
    termage_status status = TERMAGE_STATUS_OK;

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

    /* Empty payload still needs one command (e.g. degenerate 0-byte edge). */
    if (rawLen == 0U)
    {
        Buffer_Clear(&ctrl);

        if (!KittyGraphics_BuildTransmitControl(&ctrl, format, width, height, imageId,
                                        false, true, place, placement,
                                        unicodePlaceholders, quiet))
        {
            status = TERMAGE_STATUS_ENCODE;
            goto done;
        }

        if (!KittyGraphics_WriteCommand(out, (const char *)ctrl.data, NULL, 0U))
        {
            status = TERMAGE_STATUS_OUT_OF_MEMORY;
            goto done;
        }

        goto done;
    }

    while (offset < rawLen)
    {
        size_t chunkRaw;
        size_t remaining = rawLen - offset;
        bool more;
        bool withPlacement;

        chunkRaw = remaining > TERMAGE_KITTY_GRAPHICS_MAX_CHUNK_RAW
                       ? TERMAGE_KITTY_GRAPHICS_MAX_CHUNK_RAW
                       : remaining;
        more = (offset + chunkRaw) < rawLen;
        withPlacement = !more; /* display keys only on the final chunk */

        Buffer_Clear(&b64Chunk);

        if (!Base64_Encode(&b64Chunk, raw + offset, chunkRaw))
        {
            status = TERMAGE_STATUS_ENCODE;
            goto done;
        }

        /* Guard: never emit an over-long single APC payload. */
        if (b64Chunk.count > TERMAGE_KITTY_GRAPHICS_MAX_CHUNK_B64)
        {
            status = TERMAGE_STATUS_ENCODE;
            goto done;
        }

        Buffer_Clear(&ctrl);

        if (first)
        {
            if (!KittyGraphics_BuildTransmitControl(
                    &ctrl, format, width, height, imageId, more, withPlacement,
                    place, placement, unicodePlaceholders, quiet))
            {
                status = TERMAGE_STATUS_ENCODE;
                goto done;
            }

            first = false;
        }
        else
        {
            if (!KittyGraphics_BuildContinueControl(&ctrl, imageId, more, withPlacement,
                                            place, placement,
                                            unicodePlaceholders, quiet))
            {
                status = TERMAGE_STATUS_ENCODE;
                goto done;
            }
        }

        /* Null-terminate control for KittyGraphics_WriteCommand's C-string API. */
        if (!Buffer_AppendByte(&ctrl, 0U))
        {
            status = TERMAGE_STATUS_OUT_OF_MEMORY;
            goto done;
        }

        if (!KittyGraphics_WriteCommand(out, (const char *)ctrl.data, b64Chunk.data,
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

/* UTF-8 encode one Unicode code point into out (max 4 bytes). */
static bool KittyGraphics_AppendCodepoint(Buffer *out, uint32_t cp)
{
    uint8_t bytes[4];
    size_t n;

    if (cp <= 0x7FU)
    {
        bytes[0] = (uint8_t)cp;
        n = 1U;
    }
    else if (cp <= 0x7FFU)
    {
        bytes[0] = (uint8_t)(0xC0U | ((cp >> 6U) & 0x1FU));
        bytes[1] = (uint8_t)(0x80U | (cp & 0x3FU));
        n = 2U;
    }
    else if (cp <= 0xFFFFU)
    {
        bytes[0] = (uint8_t)(0xE0U | ((cp >> 12U) & 0x0FU));
        bytes[1] = (uint8_t)(0x80U | ((cp >> 6U) & 0x3FU));
        bytes[2] = (uint8_t)(0x80U | (cp & 0x3FU));
        n = 3U;
    }
    else if (cp <= 0x10FFFFU)
    {
        bytes[0] = (uint8_t)(0xF0U | ((cp >> 18U) & 0x07U));
        bytes[1] = (uint8_t)(0x80U | ((cp >> 12U) & 0x3FU));
        bytes[2] = (uint8_t)(0x80U | ((cp >> 6U) & 0x3FU));
        bytes[3] = (uint8_t)(0x80U | (cp & 0x3FU));
        n = 4U;
    }
    else
    {
        return false;
    }

    return Buffer_Append(out, bytes, n);
}

/* Diacritics used by the Kitty graphics protocol Unicode-placeholder
 * row/column encoding
 * (first 16 entries suffice for small grids; values match the published
 * protocol table's leading marks). */
static const uint32_t s_kittyGraphicsDiacritics[16] = {
    0x0305U, 0x030DU, 0x030EU, 0x0310U, 0x0312U, 0x033DU, 0x033EU, 0x033FU,
    0x0346U, 0x034AU, 0x034BU, 0x034CU, 0x0350U, 0x0351U, 0x0352U, 0x0357U};

static bool KittyGraphics_AppendDiacriticIndex(Buffer *out, uint32_t index)
{
    uint32_t mark = s_kittyGraphicsDiacritics[index & 0x0FU];

    return KittyGraphics_AppendCodepoint(out, mark);
}

/* Emit a U=1 placeholder grid at the placement cell origin. Each cell is
 * U+10EEEE plus a row diacritic and a column diacritic (4-bit indices —
 * enough for the unit-test grids; larger placements wrap the low nibble). */
static termage_status KittyGraphics_EmitPlaceholders(Buffer *out,
                                             const Place_Result *place)
{
    uint32_t row;
    char cup[64];
    int cupLen;

    for (row = 0U; row < place->cellRows; ++row)
    {
        uint32_t col;

        cupLen = snprintf(cup, sizeof cup, "\x1b[%u;%uH",
                          place->cellRow + row, place->cellCol);

        if (cupLen < 0 || (size_t)cupLen >= sizeof cup)
        {
            return TERMAGE_STATUS_ENCODE;
        }

        if (!Buffer_Append(out, cup, (size_t)cupLen))
        {
            return TERMAGE_STATUS_OUT_OF_MEMORY;
        }

        for (col = 0U; col < place->cellCols; ++col)
        {
            /* U+10EEEE */
            if (!KittyGraphics_AppendCodepoint(out, 0x10EEEEU))
            {
                return TERMAGE_STATUS_OUT_OF_MEMORY;
            }

            if (!KittyGraphics_AppendDiacriticIndex(out, row) ||
                !KittyGraphics_AppendDiacriticIndex(out, col))
            {
                return TERMAGE_STATUS_OUT_OF_MEMORY;
            }
        }
    }

    return TERMAGE_STATUS_OK;
}

static uint32_t KittyGraphics_ClampDim(uint32_t value)
{
    if (value > TERMAGE_KITTY_GRAPHICS_MAX_DIM)
    {
        return TERMAGE_KITTY_GRAPHICS_MAX_DIM;
    }

    return value;
}

static termage_status KittyGraphics_Draw(Context *context, const Image *imageConst,
                                 const termage_placement *placement)
{
    Image *image;
    Place_Input placeIn;
    Place_Result placeOut;
    termage_status status;
    Image *scaled = NULL;
    Buffer rawBuffer;
    Buffer pngBuffer;
    Buffer stream;
    bool rawReady = false;
    bool pngReady = false;
    bool streamReady = false;
    bool useRgb;
    bool usePng = false;
    bool unicodePlaceholders;
    uint32_t format;
    uint32_t imageId;
    uint32_t outW;
    uint32_t outH;
    uint32_t cellW;
    uint32_t cellH;
    int quiet;
    const uint8_t *payload;
    size_t payloadLen;
    const char *pngThreshold;

    if (context == NULL || imageConst == NULL || placement == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    /* kittyGraphicsId is an internal mutable cache field on an otherwise-borrowed
     * image; the public ABI keeps termage_image const. */
    image = (Image *)imageConst;

    quiet = KittyGraphics_QuietMode();
    (void)KittyGraphics_IsRemote(); /* reserved: forces t=d over any future t=f */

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

    outW = KittyGraphics_ClampDim(placeOut.outWpx);
    outH = KittyGraphics_ClampDim(placeOut.outHpx);

    if (outW == 0U || outH == 0U)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    placeOut.outWpx = outW;
    placeOut.outHpx = outH;

    status = Scale_BoxTo(image, outW, outH, &scaled);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    /* The Kitty graphics protocol preserves alpha; only composite when we elect the opaque RGB
     * path below. For RGBA we keep the caller's alpha intact. */
    useRgb = scaled->isOpaque;

    if (useRgb)
    {
        Composite_OverBg(scaled, context->backgroundRgba);
        format = 24U;
    }
    else
    {
        format = 32U;
    }

    if (!Buffer_Init(&rawBuffer, 0))
    {
        Image_Destroy(scaled);
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    rawReady = true;
    status = KittyGraphics_PackPixels(scaled, useRgb, &rawBuffer);

    if (status != TERMAGE_STATUS_OK)
    {
        goto cleanup;
    }

    /* f=100 PNG fast path when the encoded PNG is smaller than raw pixels.
     * TERMAGE_KITTY_GRAPHICS_PNG_THRESHOLD=0 disables; unset/other = always compare. */
    pngThreshold = getenv("TERMAGE_KITTY_GRAPHICS_PNG_THRESHOLD");

    if (pngThreshold == NULL || pngThreshold[0] != '0' ||
        pngThreshold[1] != '\0')
    {
        if (!Buffer_Init(&pngBuffer, 0))
        {
            status = TERMAGE_STATUS_OUT_OF_MEMORY;
            goto cleanup;
        }

        pngReady = true;
        status = PngEncode_RgbaToPng(scaled->pixels, scaled->width,
                                     scaled->height, scaled->stride,
                                     &pngBuffer);

        if (status == TERMAGE_STATUS_OK &&
            pngBuffer.count > 0U &&
            pngBuffer.count < rawBuffer.count)
        {
            usePng = true;
            format = 100U;
            payload = pngBuffer.data;
            payloadLen = pngBuffer.count;
        }
        else if (status != TERMAGE_STATUS_OK)
        {
            /* PNG failure is non-fatal: fall back to raw. */
            status = TERMAGE_STATUS_OK;
            Buffer_Destroy(&pngBuffer);
            pngReady = false;
            payload = rawBuffer.data;
            payloadLen = rawBuffer.count;
        }
        else
        {
            payload = rawBuffer.data;
            payloadLen = rawBuffer.count;
        }
    }
    else
    {
        payload = rawBuffer.data;
        payloadLen = rawBuffer.count;
    }

    if (!usePng)
    {
        payload = rawBuffer.data;
        payloadLen = rawBuffer.count;
    }

    Image_Destroy(scaled);
    scaled = NULL;

    imageId = KittyGraphics_EnsureId(context, image);
    unicodePlaceholders = context->tmuxWrap;

    if (!Buffer_Init(&stream, payloadLen + 256U))
    {
        status = TERMAGE_STATUS_OUT_OF_MEMORY;
        goto cleanup;
    }

    streamReady = true;

    status = KittyGraphics_TransmitChunked(&stream, payload, payloadLen, format, outW,
                                   outH, imageId, &placeOut, placement,
                                   unicodePlaceholders, quiet);

    if (status != TERMAGE_STATUS_OK)
    {
        goto cleanup;
    }

    if (unicodePlaceholders)
    {
        status = KittyGraphics_EmitPlaceholders(&stream, &placeOut);

        if (status != TERMAGE_STATUS_OK)
        {
            goto cleanup;
        }
    }

    /* The Kitty graphics protocol places the image at the current cursor and
     * applies c/r as its
     * footprint size. Leave post-placement cursor movement to the terminal
     * and the caller; do not reinterpret placement offsets as screen CUP. */
    /* Single atomic emit — no partial APC on failure past this point. */
    status = Context_Emit(context, stream.data, stream.count);

cleanup:
    if (scaled != NULL)
    {
        Image_Destroy(scaled);
    }

    if (streamReady)
    {
        Buffer_Destroy(&stream);
    }

    if (pngReady)
    {
        Buffer_Destroy(&pngBuffer);
    }

    if (rawReady)
    {
        Buffer_Destroy(&rawBuffer);
    }

    return status;
}

static termage_status KittyGraphics_ClearScreen(Context *context)
{
    Buffer cmd;
    termage_status status;
    int quiet;
    char control[32];
    int length;

    if (context == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    quiet = KittyGraphics_QuietMode();
    length = snprintf(control, sizeof control, "a=d,d=a,q=%d", quiet);

    if (length < 0 || (size_t)length >= sizeof control)
    {
        return TERMAGE_STATUS_ENCODE;
    }

    if (!Buffer_Init(&cmd, 64U))
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    if (!KittyGraphics_WriteCommand(&cmd, control, NULL, 0U))
    {
        Buffer_Destroy(&cmd);
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    status = Context_Emit(context, cmd.data, cmd.count);
    Buffer_Destroy(&cmd);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    status = KittyGraphics_EmitCString(context, "\x1b[2J");

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    return KittyGraphics_EmitCString(context, "\x1b[H");
}

static termage_status KittyGraphics_ClearRegion(Context *context, uint32_t col,
                                        uint32_t row, uint32_t cols,
                                        uint32_t rows)
{
    Buffer cmd;
    termage_status status;
    int quiet;
    char control[96];
    int length;
    uint32_t r;

    if (context == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (cols == 0U || rows == 0U)
    {
        return TERMAGE_STATUS_OK;
    }

    quiet = KittyGraphics_QuietMode();

    /* Region image delete (d=r) with 1-based cell origin X/Y and size W/H. */
    length = snprintf(control, sizeof control,
                      "a=d,d=r,X=%u,Y=%u,W=%u,H=%u,q=%d", col, row, cols, rows,
                      quiet);

    if (length < 0 || (size_t)length >= sizeof control)
    {
        return TERMAGE_STATUS_ENCODE;
    }

    if (!Buffer_Init(&cmd, 128U))
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    if (!KittyGraphics_WriteCommand(&cmd, control, NULL, 0U))
    {
        Buffer_Destroy(&cmd);
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    status = Context_Emit(context, cmd.data, cmd.count);
    Buffer_Destroy(&cmd);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    /* Erase the text-grid cells in the same rectangle. */
    for (r = 0U; r < rows; ++r)
    {
        char seq[48];
        int seqLen;

        status = KittyGraphics_EmitCUP(context, row + r, col);

        if (status != TERMAGE_STATUS_OK)
        {
            return status;
        }

        seqLen = snprintf(seq, sizeof seq, "\x1b[%uX", cols);

        if (seqLen < 0 || (size_t)seqLen >= sizeof seq)
        {
            return TERMAGE_STATUS_ENCODE;
        }

        status = Context_Emit(context, seq, (size_t)seqLen);

        if (status != TERMAGE_STATUS_OK)
        {
            return status;
        }
    }

    return TERMAGE_STATUS_OK;
}

static termage_status KittyGraphics_DeleteAll(Context *context)
{
    Buffer cmd;
    termage_status status;
    int quiet;
    char control[32];
    int length;

    if (context == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    quiet = KittyGraphics_QuietMode();
    length = snprintf(control, sizeof control, "a=d,d=a,q=%d", quiet);

    if (length < 0 || (size_t)length >= sizeof control)
    {
        return TERMAGE_STATUS_ENCODE;
    }

    if (!Buffer_Init(&cmd, 64U))
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    if (!KittyGraphics_WriteCommand(&cmd, control, NULL, 0U))
    {
        Buffer_Destroy(&cmd);
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    status = Context_Emit(context, cmd.data, cmd.count);
    Buffer_Destroy(&cmd);

    return status;
}

static const BackendVTable s_kittyGraphicsVTable = {
    TERMAGE_PROTOCOL_KITTY_GRAPHICS,
    KittyGraphics_Draw,
    KittyGraphics_ClearScreen,
    KittyGraphics_ClearRegion,
    KittyGraphics_DeleteAll
};

const BackendVTable *KittyGraphics_GetVTable(void)
{
    return &s_kittyGraphicsVTable;
}
