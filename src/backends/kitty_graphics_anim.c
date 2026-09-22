#include "core.h"
#include "base64.h"
#include "geometry.h"

#include "miniz.h"

#include <stdio.h>
#include <stdlib.h>

/* Kitty graphics animation.
 *
 * Finite preload (terminal-paced), using the prepared renderer session:
 *   1. Transmit root image with a=T (base / frame 1).
 *   2. Add frames with a=f,i=<id>,z=<gap_ms> (full-canvas RGB/RGBA), or a
 *      partial rectangle when kittyGraphicsPartialFrames is set and the
 *      cost heuristic prefers it:
 *        a=f,f=<fmt>,s=<w>,v=<h>,t=d,i=<id>,c=<N>,x=<x>,y=<y>,X=1[,z=<gap>]
 *      N is the 1-based previous frame. Animation frame index i (0-based,
 *      root is 0) uses c=i (so the first a=f, animation frame 1, has c=1
 *      referring to the root a=T image). X=1 overwrites already-composited
 *      pixels. Full-frame fallback keeps the original a=f sequence.
 *   3. Set root gap via a=a,i=<id>,r=1,z=<gap_ms>.
 *   4. Start with a=a,i=<id>,s=3,v=<loops> where v=1 infinite,
 *      v=N+1 means N finite loops.
 *   5. Stop with a=a,i=<id>,s=1; delete with a=d,d=i,i=<id>.
 *
 * Live streaming (host-paced): one root a=T with placement, then per-frame
 * a=f,i=<id>,r=1 root-frame edits. Partial edits add x,y,s,v (and X=1):
 *   a=f,i=<id>,r=1,f=<fmt>,s=<w>,v=<h>,t=d,x=<x>,y=<y>,X=1
 * r=1 edits the root in place (background is the existing frame; c= is
 * omitted). Continuation chunks carry a=f. No a=a.
 *
 * Double-buffer fallback (strategy D, basic Kitty, no animation/edit):
 *   Two session image ids (optional stable p= placement ids). Each host-paced
 *   finite or streaming frame is a complete root a=T via the shared
 *   RGB/RGBA/zlib pipeline — never a=f or a=a. When synchronizedOutput is
 *   set, new-image placement and old image deletion share one ?2026 pair so
 *   the visible region swaps atomically. Without sync, place-then-delete order
 *   can briefly show both images (flicker) or add a frame of latency; that is
 *   intentional and conservative.
 *   Shared-memory (t=s) and file transport stay disabled (t=d only).
 *
 * Shared payload pipeline (finite + live + double-buffer):
 *   opaque scan → pack f=24 RGB24 or f=32 RGBA32 → optional zlib (o=z) when
 *   kittyZlib and compressed+overhead is strictly smaller → Base64 → chunk.
 * Partial rects pack only the rectangle (same format select + zlib).
 */

#define TERMAGE_KITTY_GRAPHICS_MAX_CHUNK_B64 4096U
#define TERMAGE_KITTY_GRAPHICS_MAX_DIM 10000U
/* Control-key overhead for ",o=z" when comparing compressed vs raw size. */
#define TERMAGE_KITTY_GRAPHICS_OZ_OVERHEAD 4U

static int KittyGraphicsAnim_QuietMode(void)
{
    const char *verbose = getenv("TERMAGE_KITTY_GRAPHICS_VERBOSE");

    if (verbose != NULL && verbose[0] == '1' && verbose[1] == '\0')
    {
        return 0;
    }

    return 2;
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

/* Cheap alpha scan over an RGBA8 rectangle inside a tight canvas
 * (stride = canvasW * 4). */
static bool KittyGraphicsAnim_RectIsOpaque(const uint8_t *rgba, uint32_t canvasW,
                                           uint32_t canvasH, uint32_t x,
                                           uint32_t y, uint32_t w, uint32_t h)
{
    uint32_t row;
    uint32_t col;

    if (rgba == NULL || canvasW == 0U || canvasH == 0U || w == 0U ||
        h == 0U || canvasW > TERMAGE_MAX_IMAGE_DIMENSION ||
        canvasH > TERMAGE_MAX_IMAGE_DIMENSION ||
        (uint64_t)canvasW * (uint64_t)canvasH > TERMAGE_MAX_IMAGE_PIXELS)
    {
        return false;
    }

    if (x > canvasW || w > canvasW - x || y > canvasH || h > canvasH - y)
    {
        return false;
    }

    for (row = 0U; row < h; ++row)
    {
        const uint8_t *rowPx =
            rgba + ((size_t)(y + row) * (size_t)canvasW + (size_t)x) * 4U;

        for (col = 0U; col < w; ++col)
        {
            if (rowPx[(size_t)col * 4U + 3U] != 255U)
            {
                return false;
            }
        }
    }

    return true;
}

static termage_status KittyGraphicsAnim_PackPayload(Buffer *out,
                                                    const uint8_t *rgba,
                                                    uint32_t canvasW,
                                                    uint32_t canvasH, uint32_t x,
                                                    uint32_t y, uint32_t w,
                                                    uint32_t h, bool useRgb)
{
    size_t pixelCount;
    size_t need;
    uint32_t row;
    uint32_t col;

    if (out == NULL || rgba == NULL || canvasW == 0U || canvasH == 0U ||
        w == 0U || h == 0U || canvasW > TERMAGE_MAX_IMAGE_DIMENSION ||
        canvasH > TERMAGE_MAX_IMAGE_DIMENSION ||
        (uint64_t)canvasW * (uint64_t)canvasH > TERMAGE_MAX_IMAGE_PIXELS)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (x > canvasW || w > canvasW - x || y > canvasH || h > canvasH - y)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (!Termage_SizeMul((size_t)w, (size_t)h, &pixelCount) ||
        !Termage_SizeMul(pixelCount, useRgb ? 3U : 4U, &need))
    {
        return TERMAGE_STATUS_IO;
    }

    if (need == 0U || need > (size_t)TERMAGE_WRITER_MAX_PACKET_BYTES)
    {
        return TERMAGE_STATUS_IO;
    }

    Buffer_Clear(out);

    if (!Buffer_Reserve(out, need))
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    if (!useRgb && x == 0U && w == canvasW)
    {
        const uint8_t *src =
            rgba + (size_t)y * (size_t)canvasW * 4U;

        if (!Buffer_Append(out, src, need))
        {
            return TERMAGE_STATUS_OUT_OF_MEMORY;
        }

        return TERMAGE_STATUS_OK;
    }

    for (row = 0U; row < h; ++row)
    {
        const uint8_t *rowPx =
            rgba + ((size_t)(y + row) * (size_t)canvasW + (size_t)x) * 4U;

        if (useRgb)
        {
            for (col = 0U; col < w; ++col)
            {
                const uint8_t *px = rowPx + (size_t)col * 4U;

                if (!Buffer_AppendByte(out, px[0]) ||
                    !Buffer_AppendByte(out, px[1]) ||
                    !Buffer_AppendByte(out, px[2]))
                {
                    return TERMAGE_STATUS_OUT_OF_MEMORY;
                }
            }
        }
        else if (!Buffer_Append(out, rowPx, (size_t)w * 4U))
        {
            return TERMAGE_STATUS_OUT_OF_MEMORY;
        }
    }

    return TERMAGE_STATUS_OK;
}

/* Compress payload with zlib (RFC 1950) when kittyZlib is set. Use compressed
 * bytes only when compressed size plus ",o=z" overhead is strictly smaller. */
static termage_status KittyGraphicsAnim_MaybeCompress(Context *context,
                                                      Buffer *payload,
                                                      Buffer *compressed,
                                                      bool *usedZlib)
{
    mz_ulong bound;
    mz_ulong destLen;
    int rc;

    if (usedZlib == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    *usedZlib = false;

    if (context == NULL || payload == NULL || compressed == NULL ||
        payload->data == NULL || payload->count == 0U)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (!context->capabilities.kittyZlib)
    {
        return TERMAGE_STATUS_OK;
    }

    bound = mz_compressBound((mz_ulong)payload->count);

    if (bound == 0U || bound > (mz_ulong)TERMAGE_WRITER_MAX_PACKET_BYTES)
    {
        /* Bound too large or unusable; keep raw. */
        return TERMAGE_STATUS_OK;
    }

    Buffer_Clear(compressed);

    if (!Buffer_Reserve(compressed, (size_t)bound))
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    destLen = bound;
    rc = mz_compress2(compressed->data, &destLen, payload->data,
                      (mz_ulong)payload->count, MZ_DEFAULT_COMPRESSION);

    if (rc != MZ_OK || destLen == 0U ||
        destLen > (mz_ulong)compressed->capacity)
    {
        return TERMAGE_STATUS_OK;
    }

    if ((size_t)destLen + (size_t)TERMAGE_KITTY_GRAPHICS_OZ_OVERHEAD <
        payload->count)
    {
        compressed->count = (size_t)destLen;
        *usedZlib = true;
    }

    return TERMAGE_STATUS_OK;
}

void KittyGraphicsAnim_AnalyzeDirtyRect(const uint8_t *prevRgba,
                                        const uint8_t *currRgba, uint32_t width,
                                        uint32_t height,
                                        KittyAnimDirtyRect *outRect)
{
    uint32_t minX;
    uint32_t minY;
    uint32_t maxX;
    uint32_t maxY;
    uint64_t changed;
    uint32_t row;
    uint32_t col;

    if (outRect == NULL)
    {
        return;
    }

    memset(outRect, 0, sizeof *outRect);

    if (prevRgba == NULL || currRgba == NULL || width == 0U || height == 0U ||
        width > TERMAGE_MAX_IMAGE_DIMENSION ||
        height > TERMAGE_MAX_IMAGE_DIMENSION ||
        (uint64_t)width * (uint64_t)height > TERMAGE_MAX_IMAGE_PIXELS)
    {
        return;
    }

    minX = width;
    minY = height;
    maxX = 0U;
    maxY = 0U;
    changed = 0U;

    for (row = 0U; row < height; ++row)
    {
        const uint8_t *prevRow =
            prevRgba + (size_t)row * (size_t)width * 4U;
        const uint8_t *currRow =
            currRgba + (size_t)row * (size_t)width * 4U;

        for (col = 0U; col < width; ++col)
        {
            const uint8_t *prevPx = prevRow + (size_t)col * 4U;
            const uint8_t *currPx = currRow + (size_t)col * 4U;

            if (prevPx[0] != currPx[0] || prevPx[1] != currPx[1] ||
                prevPx[2] != currPx[2] || prevPx[3] != currPx[3])
            {
                if (changed == UINT32_MAX)
                {
                    return;
                }

                changed += 1U;

                if (col < minX)
                {
                    minX = col;
                }

                if (row < minY)
                {
                    minY = row;
                }

                if (col > maxX)
                {
                    maxX = col;
                }

                if (row > maxY)
                {
                    maxY = row;
                }
            }
        }
    }

    if (changed == 0U)
    {
        return;
    }

    outRect->x = minX;
    outRect->y = minY;
    outRect->w = (maxX - minX) + 1U;
    outRect->h = (maxY - minY) + 1U;
    outRect->changedPixels = (uint32_t)changed;
}

bool KittyGraphicsAnim_PartialIsCheaper(size_t partialSize, size_t fullSize)
{
    double rhs;

    rhs = (double)fullSize * (double)TERMAGE_KITTY_PARTIAL_THRESHOLD -
          (double)TERMAGE_KITTY_PARTIAL_CPU_PENALTY;

    if (!(rhs > 0.0))
    {
        return false;
    }

    return (double)partialSize < rhs;
}

static termage_status KittyGraphicsAnim_MeasurePacked(
    AnimationRenderer *renderer, Context *context, const uint8_t *rgba,
    uint32_t canvasW, uint32_t canvasH, uint32_t x, uint32_t y, uint32_t w,
    uint32_t h, size_t *outSize)
{
    termage_status status;
    bool useRgb;
    bool useZlib = false;

    if (outSize == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    *outSize = 0U;

    if (renderer == NULL || context == NULL || rgba == NULL || canvasW == 0U ||
        canvasH == 0U || w == 0U || h == 0U)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (y > canvasH || h > canvasH - y)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    useRgb = KittyGraphicsAnim_RectIsOpaque(rgba, canvasW, canvasH, x, y, w, h);
    status = KittyGraphicsAnim_PackPayload(&renderer->payloadBuf, rgba, canvasW,
                                           canvasH, x, y, w, h, useRgb);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    status = KittyGraphicsAnim_MaybeCompress(context, &renderer->payloadBuf,
                                             &renderer->compressedBuf,
                                             &useZlib);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    *outSize = useZlib ? renderer->compressedBuf.count
                       : renderer->payloadBuf.count;
    return TERMAGE_STATUS_OK;
}

static size_t KittyGraphicsAnim_PartialOverhead(uint32_t x, uint32_t y,
                                                uint32_t canvasFrame)
{
    char keys[80];
    int len;

    if (canvasFrame != 0U)
    {
        len = snprintf(keys, sizeof keys, ",x=%u,y=%u,c=%u,X=1", x, y,
                       canvasFrame);
    }
    else
    {
        len = snprintf(keys, sizeof keys, ",x=%u,y=%u,X=1", x, y);
    }

    if (len < 0)
    {
        return 48U;
    }

    return (size_t)len;
}

/* Pick a candidate rectangle (authoritative source metadata, else dirty
 * analyzer) and keep it only when the compressed partial packet plus control
 * overhead beats the full-frame packet under PartialIsCheaper. A non-default
 * disposal/blend operation on the previous frame can change pixels outside
 * the current source rectangle, so the exact dirty analyzer is authoritative
 * in that case. Empty and full-canvas rects fall back to the full-frame path. */
static bool KittyGraphicsAnim_SelectPartialRect(
    Context *context, AnimationRenderer *renderer, const uint8_t *prevRgba,
    const uint8_t *currRgba, uint32_t width, uint32_t height, uint32_t sourceX,
    uint32_t sourceY, uint32_t sourceW, uint32_t sourceH,
    uint8_t previousDisposal, uint8_t previousBlend, uint32_t canvasFrame,
    KittyAnimDirtyRect *outRect)
{
    KittyAnimDirtyRect rect;
    size_t fullSize = 0U;
    size_t partialSize = 0U;
    size_t overhead;
    termage_status status;
    bool sourceRectSafe;

    if (outRect != NULL)
    {
        memset(outRect, 0, sizeof *outRect);
    }

    if (context == NULL || renderer == NULL || prevRgba == NULL ||
        currRgba == NULL || width == 0U || height == 0U)
    {
        return false;
    }

    if (!context->capabilities.kittyGraphicsPartialFrames)
    {
        return false;
    }

    memset(&rect, 0, sizeof rect);
    sourceRectSafe = previousDisposal == 0U && previousBlend == 0U;

    if (sourceW > 0U && sourceH > 0U && sourceRectSafe)
    {
        if (sourceX >= width || sourceY >= height)
        {
            return false;
        }

        rect.x = sourceX;
        rect.y = sourceY;
        rect.w = sourceW > width - sourceX ? width - sourceX : sourceW;
        rect.h = sourceH > height - sourceY ? height - sourceY : sourceH;
    }
    else
    {
        KittyGraphicsAnim_AnalyzeDirtyRect(prevRgba, currRgba, width, height,
                                           &rect);
    }

    if (rect.w == 0U || rect.h == 0U)
    {
        return false;
    }

    if (rect.x == 0U && rect.y == 0U && rect.w == width && rect.h == height)
    {
        return false;
    }

    status = KittyGraphicsAnim_MeasurePacked(renderer, context, currRgba, width,
                                             height, 0U, 0U, width, height,
                                             &fullSize);

    if (status != TERMAGE_STATUS_OK)
    {
        return false;
    }

    status = KittyGraphicsAnim_MeasurePacked(renderer, context, currRgba, width,
                                             height, rect.x, rect.y, rect.w,
                                             rect.h, &partialSize);

    if (status != TERMAGE_STATUS_OK)
    {
        return false;
    }

    overhead = KittyGraphicsAnim_PartialOverhead(rect.x, rect.y, canvasFrame);

    if (partialSize > SIZE_MAX - overhead)
    {
        return false;
    }

    if (!KittyGraphicsAnim_PartialIsCheaper(partialSize + overhead, fullSize))
    {
        return false;
    }

    if (outRect != NULL)
    {
        *outRect = rect;
    }

    return true;
}

static termage_status KittyGraphicsAnim_RememberFrame(
    AnimationRenderer *renderer, const uint8_t *rgba, uint32_t width,
    uint32_t height)
{
    size_t need;

    if (renderer == NULL || rgba == NULL || width == 0U || height == 0U)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (!Termage_SizeMul((size_t)width, (size_t)height, &need) ||
        !Termage_SizeMul(need, 4U, &need) ||
        need > (size_t)TERMAGE_MAX_PNG_UNCOMPRESSED_BYTES)
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }
    Buffer_Clear(&renderer->previousFrame);

    if (!Buffer_Reserve(&renderer->previousFrame, need))
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    memcpy(renderer->previousFrame.data, rgba, need);
    renderer->previousFrame.count = need;
    renderer->previousWidth = width;
    renderer->previousHeight = height;
    return TERMAGE_STATUS_OK;
}

static termage_status KittyGraphicsAnim_TransmitChunked(
    AnimationRenderer *renderer, Buffer *out, char action, uint32_t imageId,
    uint32_t width, uint32_t height, uint32_t gapMs, bool withPlace,
    const Place_Result *place, const termage_placement *placement,
    const uint8_t *raw, size_t rawLen, uint32_t format, bool useZlib,
    int quiet, bool liveMode, bool partial, uint32_t originX, uint32_t originY,
    uint32_t canvasFrame, uint32_t placementId)
{
    size_t offset = 0U;
    bool first = true;
    Buffer *b64Chunk;
    char ctrl[256];

    if (renderer == NULL || out == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    b64Chunk = &renderer->b64Buf;

    if (rawLen == 0U || raw == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (format != 24U && format != 32U)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    while (offset < rawLen)
    {
        size_t chunkRaw;
        size_t remaining = rawLen - offset;
        bool more;
        char head[192];
        int headLen;
        size_t ctrlLen = 0U;

        chunkRaw = remaining > (size_t)TERMAGE_KITTY_GRAPHICS_MAX_CHUNK_RAW
                       ? (size_t)TERMAGE_KITTY_GRAPHICS_MAX_CHUNK_RAW
                       : remaining;
        more = (offset + chunkRaw) < rawLen;

        Buffer_Clear(b64Chunk);

        if (!Base64_Encode(b64Chunk, raw + offset, chunkRaw))
        {
            return TERMAGE_STATUS_ENCODE;
        }

        if (b64Chunk->count > TERMAGE_KITTY_GRAPHICS_MAX_CHUNK_B64)
        {
            return TERMAGE_STATUS_ENCODE;
        }

        if (first)
        {
            if (liveMode && action == 'f')
            {
                headLen = snprintf(head, sizeof head,
                                   "a=f,i=%u,r=1,f=%u,s=%u,v=%u,t=d,X=1",
                                   imageId, format, width, height);
            }
            else if (liveMode && action == 'T')
            {
                headLen = snprintf(head, sizeof head,
                                   "a=T,i=%u,f=%u,s=%u,v=%u,t=d", imageId,
                                   format, width, height);
            }
            else if (action == 'f')
            {
                headLen = snprintf(head, sizeof head,
                                   "a=f,f=%u,s=%u,v=%u,t=d,i=%u", format, width,
                                   height, imageId);
            }
            else
            {
                headLen = snprintf(head, sizeof head,
                                   "a=T,f=%u,s=%u,v=%u,t=d,i=%u", format, width,
                                   height, imageId);
            }

            if (headLen < 0 || (size_t)headLen >= sizeof head)
            {
                return TERMAGE_STATUS_ENCODE;
            }

            if ((size_t)headLen >= sizeof ctrl)
            {
                return TERMAGE_STATUS_ENCODE;
            }

            memcpy(ctrl, head, (size_t)headLen);
            ctrlLen = (size_t)headLen;

            if (partial)
            {
                char rectKeys[80];
                int rectLen;

                if (liveMode && action == 'f')
                {
                    rectLen = snprintf(rectKeys, sizeof rectKeys,
                                       ",x=%u,y=%u", originX, originY);
                }
                else if (canvasFrame != 0U)
                {
                    rectLen = snprintf(rectKeys, sizeof rectKeys,
                                       ",x=%u,y=%u,c=%u,X=1", originX, originY,
                                       canvasFrame);
                }
                else
                {
                    rectLen = snprintf(rectKeys, sizeof rectKeys,
                                       ",x=%u,y=%u,X=1", originX, originY);
                }

                if (rectLen < 0 || (size_t)rectLen >= sizeof rectKeys ||
                    ctrlLen + (size_t)rectLen >= sizeof ctrl)
                {
                    return TERMAGE_STATUS_ENCODE;
                }

                memcpy(ctrl + ctrlLen, rectKeys, (size_t)rectLen);
                ctrlLen += (size_t)rectLen;
            }

            if (useZlib)
            {
                if (ctrlLen + 4U >= sizeof ctrl)
                {
                    return TERMAGE_STATUS_ENCODE;
                }

                memcpy(ctrl + ctrlLen, ",o=z", 4U);
                ctrlLen += 4U;
            }

            if (!liveMode && action == 'f' && gapMs > 0U)
            {
                char gap[32];
                int gapLen = snprintf(gap, sizeof gap, ",z=%u", gapMs);

                if (gapLen < 0 || (size_t)gapLen >= sizeof gap ||
                    ctrlLen + (size_t)gapLen >= sizeof ctrl)
                {
                    return TERMAGE_STATUS_ENCODE;
                }

                memcpy(ctrl + ctrlLen, gap, (size_t)gapLen);
                ctrlLen += (size_t)gapLen;
            }

            if (action == 'T' && withPlace && place != NULL && placement != NULL &&
                !more)
            {
                char placeKeys[112];
                int placeLen;

                if (placementId != 0U)
                {
                    placeLen = snprintf(placeKeys, sizeof placeKeys,
                                        ",p=%u,c=%u,r=%u", placementId,
                                        place->cellCols, place->cellRows);
                }
                else
                {
                    placeLen = snprintf(placeKeys, sizeof placeKeys, ",c=%u,r=%u",
                                        place->cellCols, place->cellRows);
                }

                if (placeLen < 0 || (size_t)placeLen >= sizeof placeKeys ||
                    ctrlLen + (size_t)placeLen >= sizeof ctrl)
                {
                    return TERMAGE_STATUS_ENCODE;
                }

                memcpy(ctrl + ctrlLen, placeKeys, (size_t)placeLen);
                ctrlLen += (size_t)placeLen;

                if (placement->z_index != 0)
                {
                    char zKey[32];
                    int zLen = snprintf(zKey, sizeof zKey, ",z=%d",
                                        (int)placement->z_index);

                    if (zLen < 0 || (size_t)zLen >= sizeof zKey ||
                        ctrlLen + (size_t)zLen >= sizeof ctrl)
                    {
                        return TERMAGE_STATUS_ENCODE;
                    }

                    memcpy(ctrl + ctrlLen, zKey, (size_t)zLen);
                    ctrlLen += (size_t)zLen;
                }
            }

            first = false;
        }
        else
        {
            headLen = snprintf(head, sizeof head, "a=%c,i=%u", action, imageId);

            if (headLen < 0 || (size_t)headLen >= sizeof head ||
                (size_t)headLen >= sizeof ctrl)
            {
                return TERMAGE_STATUS_ENCODE;
            }

            memcpy(ctrl, head, (size_t)headLen);
            ctrlLen = (size_t)headLen;

            if (action == 'T' && withPlace && place != NULL && !more)
            {
                char placeKeys[96];
                int placeLen;

                if (placementId != 0U)
                {
                    placeLen = snprintf(placeKeys, sizeof placeKeys,
                                        ",p=%u,c=%u,r=%u", placementId,
                                        place->cellCols, place->cellRows);
                }
                else
                {
                    placeLen = snprintf(placeKeys, sizeof placeKeys, ",c=%u,r=%u",
                                        place->cellCols, place->cellRows);
                }

                if (placeLen < 0 || (size_t)placeLen >= sizeof placeKeys ||
                    ctrlLen + (size_t)placeLen >= sizeof ctrl)
                {
                    return TERMAGE_STATUS_ENCODE;
                }

                memcpy(ctrl + ctrlLen, placeKeys, (size_t)placeLen);
                ctrlLen += (size_t)placeLen;
            }
        }

        if (more)
        {
            if (ctrlLen + 4U >= sizeof ctrl)
            {
                return TERMAGE_STATUS_ENCODE;
            }

            memcpy(ctrl + ctrlLen, ",m=1", 4U);
            ctrlLen += 4U;
        }

        {
            char qKey[16];
            int qLen = snprintf(qKey, sizeof qKey, ",q=%d", quiet);

            if (qLen < 0 || (size_t)qLen >= sizeof qKey ||
                ctrlLen + (size_t)qLen + 1U > sizeof ctrl)
            {
                return TERMAGE_STATUS_OUT_OF_MEMORY;
            }

            memcpy(ctrl + ctrlLen, qKey, (size_t)qLen);
            ctrlLen += (size_t)qLen;
            ctrl[ctrlLen] = '\0';
        }

        if (out->count > (size_t)TERMAGE_WRITER_MAX_PACKET_BYTES)
        {
            return TERMAGE_STATUS_IO;
        }

        if (!KittyGraphicsAnim_WriteCommand(out, ctrl, b64Chunk->data,
                                            b64Chunk->count))
        {
            return TERMAGE_STATUS_OUT_OF_MEMORY;
        }

        if (out->count > (size_t)TERMAGE_WRITER_MAX_PACKET_BYTES)
        {
            return TERMAGE_STATUS_IO;
        }

        offset += chunkRaw;
    }

    return TERMAGE_STATUS_OK;
}

/* Shared finite/live path: format select → optional zlib → Base64 chunk.
 * When partial is true, width/height are the rectangle size (s/v) packed from
 * origin (originX, originY) inside a canvasW-wide RGBA canvas. */
static termage_status KittyGraphicsAnim_TransmitFrame(
    AnimationRenderer *renderer, Buffer *out, char action, uint32_t imageId,
    uint32_t canvasW, uint32_t canvasH, uint32_t gapMs, bool withPlace,
    const Place_Result *place, const termage_placement *placement,
    const uint8_t *rgba, int quiet, bool liveMode, bool partial,
    uint32_t originX, uint32_t originY, uint32_t rectW, uint32_t rectH,
    uint32_t canvasFrame, uint32_t placementId)
{
    Context *context;
    termage_status status;
    bool useRgb;
    bool useZlib = false;
    uint32_t format;
    const uint8_t *transport;
    size_t transportLen;
    uint32_t packW;
    uint32_t packH;
    uint32_t packX;
    uint32_t packY;

    if (renderer == NULL || renderer->context == NULL || out == NULL ||
        rgba == NULL || canvasW == 0U || canvasH == 0U)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (partial)
    {
        packX = originX;
        packY = originY;
        packW = rectW;
        packH = rectH;
    }
    else
    {
        packX = 0U;
        packY = 0U;
        packW = canvasW;
        packH = canvasH;
        canvasFrame = 0U;
    }

    if (packW == 0U || packH == 0U || packX > canvasW ||
        packW > canvasW - packX || packY > canvasH || packH > canvasH - packY)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    context = renderer->context;
    useRgb = KittyGraphicsAnim_RectIsOpaque(rgba, canvasW, canvasH, packX, packY,
                                            packW, packH);
    format = useRgb ? 24U : 32U;

    status = KittyGraphicsAnim_PackPayload(&renderer->payloadBuf, rgba, canvasW,
                                           canvasH, packX, packY, packW, packH,
                                           useRgb);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    status = KittyGraphicsAnim_MaybeCompress(context, &renderer->payloadBuf,
                                             &renderer->compressedBuf,
                                             &useZlib);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    if (useZlib)
    {
        transport = renderer->compressedBuf.data;
        transportLen = renderer->compressedBuf.count;
    }
    else
    {
        transport = renderer->payloadBuf.data;
        transportLen = renderer->payloadBuf.count;
    }

    return KittyGraphicsAnim_TransmitChunked(
        renderer, out, action, imageId, packW, packH, gapMs, withPlace, place,
        placement, transport, transportLen, format, useZlib, quiet, liveMode,
        partial, packX, packY, canvasFrame, placementId);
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

static void KittyGraphicsAnim_PlaceFromRenderer(
    const AnimationRenderer *renderer, Place_Result *place)
{
    memset(place, 0, sizeof *place);
    place->outWpx = renderer->targetPixelWidth;
    place->outHpx = renderer->targetPixelHeight;
    place->cellCol = renderer->targetCellCol;
    place->cellRow = renderer->targetCellRow;
    place->cellCols = renderer->targetCellCols;
    place->cellRows = renderer->targetCellRows;
}

static termage_status KittyGraphicsAnim_RequireSession(const Animation *animation)
{
    if (animation == NULL || animation->context == NULL ||
        animation->renderer == NULL || !animation->renderer->prepared ||
        animation->renderer->kittyImageId == 0U)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    return TERMAGE_STATUS_OK;
}

static termage_status KittyGraphicsAnim_FlushBuilt(Context *context,
                                                   Buffer *stream)
{
    termage_status status;

    if (context == NULL || stream == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (stream->count > (size_t)TERMAGE_WRITER_MAX_PACKET_BYTES)
    {
        return TERMAGE_STATUS_IO;
    }

    status = Context_Emit(context, stream->data, stream->count);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    return Writer_FlushSession(context);
}

static termage_status KittyGraphicsAnim_FlushPacket(Context *context,
                                                    Buffer *stream)
{
    size_t start;
    termage_status status;

    if (context == NULL || stream == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (stream->count > (size_t)TERMAGE_WRITER_MAX_PACKET_BYTES)
    {
        return TERMAGE_STATUS_IO;
    }

    status = Writer_BeginPacket(context, 0U);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    start = context->emitBuffer.count;
    status = Context_Emit(context, stream->data, stream->count);

    if (status == TERMAGE_STATUS_OK)
    {
        status = Writer_EndPacket(context, start);
    }
    else if (start <= context->emitBuffer.count)
    {
        context->emitBuffer.count = start;
    }

    if (status == TERMAGE_STATUS_OK)
    {
        status = Writer_FlushSession(context);
    }

    return status;
}

termage_status KittyGraphicsAnim_Play(Animation *animation)
{
    Buffer *stream;
    Place_Result placeOut;
    AnimationRenderer *renderer;
    Context *context;
    const termage_placement *placement;
    termage_status status;
    uint32_t imageId;
    uint32_t frameIndex;
    uint32_t outW;
    uint32_t outH;
    int quiet;
    char control[96];
    int length;

    (void)TERMAGE_KITTY_GRAPHICS_MAX_DIM;

    status = KittyGraphicsAnim_RequireSession(animation);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    if (animation->frameCount == 0U)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    renderer = animation->renderer;
    context = animation->context;
    placement = &renderer->placement;
    imageId = renderer->kittyImageId;
    stream = &renderer->scratch;

    /* Kitty terminal-driven playback is one synchronous aggregate packet in
     * this phase. Reject before encoding when the bounded writer budget would
     * be exceeded rather than constructing an unbounded stream. */
    if (animation->totalBytes > (uint64_t)TERMAGE_WRITER_MAX_PACKET_BYTES)
    {
        return TERMAGE_STATUS_IO;
    }

    quiet = KittyGraphicsAnim_QuietMode();
    KittyGraphicsAnim_PlaceFromRenderer(renderer, &placeOut);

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

    Buffer_Clear(stream);

    status = KittyGraphicsAnim_TransmitFrame(
        renderer, stream, 'T', imageId, outW, outH, 0U, true, &placeOut,
        placement, animation->frames[0].pixels, quiet, false, false, 0U, 0U,
        outW, outH, 0U, 0U);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    for (frameIndex = 1U; frameIndex < animation->frameCount; ++frameIndex)
    {
        const AnimFrame *frame = &animation->frames[frameIndex];
        const AnimFrame *prev = &animation->frames[frameIndex - 1U];
        bool partial = false;
        uint32_t originX = 0U;
        uint32_t originY = 0U;
        uint32_t rectW = outW;
        uint32_t rectH = outH;
        uint32_t canvasFrame = 0U;
        KittyAnimDirtyRect rect;

        /* c=<N> is 1-based previous: animation frame i uses c=i (c=1 is root). */
        if (KittyGraphicsAnim_SelectPartialRect(
                context, renderer, prev->pixels, frame->pixels, outW, outH,
                frame->sourceX, frame->sourceY, frame->sourceW, frame->sourceH,
                prev->disposal, prev->blend, frameIndex, &rect))
        {
            partial = true;
            originX = rect.x;
            originY = rect.y;
            rectW = rect.w;
            rectH = rect.h;
            canvasFrame = frameIndex;
        }

        status = KittyGraphicsAnim_TransmitFrame(
            renderer, stream, 'f', imageId, outW, outH, frame->delayMs, false,
            NULL, NULL, frame->pixels, quiet, false, partial, originX, originY,
            rectW, rectH, canvasFrame, 0U);

        if (status != TERMAGE_STATUS_OK)
        {
            return status;
        }
    }

    length = snprintf(control, sizeof control, "a=a,i=%u,r=1,z=%u,q=%d", imageId,
                      animation->frames[0].delayMs, quiet);

    if (length < 0 || (size_t)length >= sizeof control)
    {
        return TERMAGE_STATUS_ENCODE;
    }

    status = KittyGraphicsAnim_EmitControl(context, stream, control);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    length = snprintf(control, sizeof control, "a=a,i=%u,s=3,v=%u,q=%d", imageId,
                      KittyGraphicsAnim_KittyGraphicsLoopValue(animation->loopCount), quiet);

    if (length < 0 || (size_t)length >= sizeof control)
    {
        return TERMAGE_STATUS_ENCODE;
    }

    status = KittyGraphicsAnim_EmitControl(context, stream, control);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    animation->kittyGraphicsImageId = imageId;
    return KittyGraphicsAnim_FlushBuilt(context, stream);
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

termage_status KittyGraphicsAnim_DeleteImage(Context *context, uint32_t imageId)
{
    char control[64];
    int length;
    int quiet;
    termage_status status;

    if (context == NULL || imageId == 0U)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    quiet = KittyGraphicsAnim_QuietMode();
    length = snprintf(control, sizeof control, "a=d,d=i,i=%u,q=%d", imageId,
                      quiet);

    if (length < 0 || (size_t)length >= sizeof control)
    {
        return TERMAGE_STATUS_ENCODE;
    }

    status = KittyGraphicsAnim_EmitControl(context, NULL, control);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    return Writer_FlushSession(context);
}

termage_status KittyGraphicsAnim_Destroy(Context *context, Animation *animation)
{
    uint32_t imageId;
    termage_status status = TERMAGE_STATUS_OK;

    if (context == NULL || animation == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    imageId = animation->kittyGraphicsImageId;

    if (imageId == 0U)
    {
        return TERMAGE_STATUS_OK;
    }

    if (animation->playing && animation->terminalDriven)
    {
        (void)KittyGraphicsAnim_Stop(context, animation);
    }

    status = KittyGraphicsAnim_DeleteImage(context, imageId);

    if (status == TERMAGE_STATUS_OK)
    {
        Context_KittyGraphics_UnregisterId(context, imageId);
    }

    animation->kittyGraphicsImageId = 0U;
    animation->terminalDriven = false;
    animation->playing = false;

    if (animation->renderer != NULL &&
        animation->renderer->kittyImageId == imageId)
    {
        animation->renderer->kittyImageId = 0U;
    }

    return status;
}

static termage_status KittyGraphicsAnim_LiveTransmit(Animation *animation,
                                                     char action)
{
    Buffer *stream;
    Place_Result placeOut;
    AnimationRenderer *renderer;
    Image *image;
    termage_status status;
    uint32_t imageId;
    uint32_t outW;
    uint32_t outH;
    int quiet;
    bool withPlace = action == 'T';

    status = KittyGraphicsAnim_RequireSession(animation);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    if (!animation->streaming || animation->streamCurrent == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    renderer = animation->renderer;
    image = renderer->sessionImage;

    if (image == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    status = Animation_StreamPrepareImage(animation, image);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    outW = image->width;
    outH = image->height;

    if (outW == 0U || outH == 0U || image->pixels == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    imageId = renderer->kittyImageId;
    quiet = KittyGraphicsAnim_QuietMode();
    KittyGraphicsAnim_PlaceFromRenderer(renderer, &placeOut);
    placeOut.outWpx = outW;
    placeOut.outHpx = outH;
    stream = &renderer->scratch;
    Buffer_Clear(stream);

    {
        bool partial = false;
        uint32_t originX = 0U;
        uint32_t originY = 0U;
        uint32_t rectW = outW;
        uint32_t rectH = outH;
        KittyAnimDirtyRect rect;

        if (action == 'f' && renderer->previousFrame.data != NULL &&
            renderer->previousWidth == outW && renderer->previousHeight == outH)
        {
            if (KittyGraphicsAnim_SelectPartialRect(
                    animation->context, renderer, renderer->previousFrame.data,
                    image->pixels, outW, outH, 0U, 0U, 0U, 0U, 0U, 0U, 0U,
                    &rect))
            {
                partial = true;
                originX = rect.x;
                originY = rect.y;
                rectW = rect.w;
                rectH = rect.h;
            }
        }

        status = KittyGraphicsAnim_TransmitFrame(
            renderer, stream, action, imageId, outW, outH, 0U, withPlace,
            &placeOut, &renderer->placement, image->pixels, quiet, true, partial,
            originX, originY, rectW, rectH, 0U, 0U);
    }

    if (status == TERMAGE_STATUS_OK)
    {
        animation->kittyGraphicsImageId = imageId;
        status = KittyGraphicsAnim_FlushPacket(animation->context, stream);
    }

    if (status == TERMAGE_STATUS_OK)
    {
        /* Best-effort canvas snapshot for the next dirty-rect compare. A
         * failed copy just forces the next live edit onto the full-frame
         * path; the frame itself already flushed. */
        (void)KittyGraphicsAnim_RememberFrame(renderer, image->pixels, outW,
                                              outH);
        animation->redrawCount += 1U;
    }

    return status;
}

termage_status KittyGraphicsAnim_LivePrepare(Animation *animation)
{
    return KittyGraphicsAnim_LiveTransmit(animation, 'T');
}

termage_status KittyGraphicsAnim_LiveSubmit(Animation *animation)
{
    return KittyGraphicsAnim_LiveTransmit(animation, 'f');
}

/* Test-only upload failure injection for double-buffer retain-old tests. */
static uint32_t s_kittyDbFailUploadsRemaining = 0U;

void KittyGraphicsAnim_DoubleBufferDebugFailUploads(uint32_t count)
{
    s_kittyDbFailUploadsRemaining = count;
}

static void KittyGraphicsAnim_DoubleBufferClearState(AnimationRenderer *renderer)
{
    if (renderer == NULL)
    {
        return;
    }

    renderer->kittyDbPrepared = false;
    renderer->kittyDbActive = 0xFFU;
    renderer->kittyDbImageIds[0] = 0U;
    renderer->kittyDbImageIds[1] = 0U;
    renderer->kittyDbPlacementIds[0] = 0U;
    renderer->kittyDbPlacementIds[1] = 0U;
    renderer->kittyDbSlotLive[0] = false;
    renderer->kittyDbSlotLive[1] = false;
}

termage_status KittyGraphicsAnim_DoubleBufferPrepare(Animation *animation)
{
    AnimationRenderer *renderer;
    Context *context;
    uint32_t secondId;
    termage_status status;

    if (animation == NULL || animation->context == NULL ||
        animation->renderer == NULL || !animation->renderer->prepared)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    renderer = animation->renderer;
    context = animation->context;

    if (renderer->backend == NULL ||
        renderer->backend->protocol != TERMAGE_PROTOCOL_KITTY_GRAPHICS)
    {
        return TERMAGE_STATUS_UNSUPPORTED;
    }

    /* Basic-only path for finite or streaming animations. Animation/edit
     * capable sessions stay on A/B. */
    if (!context->capabilities.kittyGraphicsBasic ||
        context->capabilities.kittyGraphicsAnimation ||
        (!animation->streaming && animation->frameCount == 0U) ||
        (animation->streaming &&
         (animation->streamCurrent == NULL || animation->width == 0U ||
          animation->height == 0U)))
    {
        return TERMAGE_STATUS_UNSUPPORTED;
    }

    if (renderer->kittyDbPrepared)
    {
        return TERMAGE_STATUS_OK;
    }

    if (renderer->kittyImageId == 0U)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    secondId = Context_KittyGraphics_AllocateId(context);

    if (secondId == 0U || secondId == renderer->kittyImageId)
    {
        /* Soft-fail: caller keeps single-image host-paced submit. */
        return TERMAGE_STATUS_PROTOCOL;
    }

    status = Context_KittyGraphics_RegisterId(context, secondId, NULL);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    renderer->kittyDbImageIds[0] = renderer->kittyImageId;
    renderer->kittyDbImageIds[1] = secondId;
    renderer->kittyDbSlotLive[0] = false;
    renderer->kittyDbSlotLive[1] = false;
    renderer->kittyDbActive = 0xFFU;

    if (context->capabilities.kittyPlacementIds)
    {
        /* Stable per-slot placement identity for the session lifetime. */
        renderer->kittyDbPlacementIds[0] = 1U;
        renderer->kittyDbPlacementIds[1] = 2U;
    }
    else
    {
        renderer->kittyDbPlacementIds[0] = 0U;
        renderer->kittyDbPlacementIds[1] = 0U;
    }

    /* Prepare may have opened a session-wide synchronized region. Per-frame
     * atomic swaps need their own begin/end pairs, so close it here. */
    if (context->writerSynchronizedOpen)
    {
        status = Writer_EndSynchronized(context);

        if (status == TERMAGE_STATUS_OK)
        {
            status = Writer_FlushSession(context);
        }

        if (status != TERMAGE_STATUS_OK)
        {
            Context_KittyGraphics_UnregisterId(context, secondId);
            KittyGraphicsAnim_DoubleBufferClearState(renderer);
            return status;
        }
    }

    renderer->kittyDbPrepared = true;
    return TERMAGE_STATUS_OK;
}

termage_status KittyGraphicsAnim_DoubleBufferSubmit(Animation *animation)
{
    AnimationRenderer *renderer;
    Context *context;
    const uint8_t *pixels;
    Place_Result placeOut;
    Buffer *stream;
    termage_status status;
    termage_status endSyncStatus = TERMAGE_STATUS_OK;
    size_t start;
    uint8_t nextSlot;
    uint8_t oldSlot;
    uint32_t imageId;
    uint32_t placementId;
    uint32_t outW;
    uint32_t outH;
    int quiet;
    bool syncOpen = false;
    bool useSync;

    if (animation == NULL || animation->context == NULL ||
        animation->renderer == NULL || !animation->renderer->kittyDbPrepared ||
        (!animation->streaming &&
         (animation->frameCount == 0U || animation->frames == NULL)))
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    renderer = animation->renderer;
    context = animation->context;

    if (!animation->streaming && animation->currentIndex >= animation->frameCount)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    pixels = NULL;

    if (animation->streaming)
    {
        if (renderer->sessionImage == NULL)
        {
            return TERMAGE_STATUS_INVALID_ARGUMENT;
        }

        status = Animation_StreamPrepareImage(animation, renderer->sessionImage);

        if (status != TERMAGE_STATUS_OK)
        {
            return status;
        }

        pixels = renderer->sessionImage->pixels;
    }
    else
    {
        pixels = animation->frames[animation->currentIndex].pixels;
    }

    if (pixels == NULL || animation->width == 0U || animation->height == 0U)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (s_kittyDbFailUploadsRemaining > 0U)
    {
        s_kittyDbFailUploadsRemaining -= 1U;
        return TERMAGE_STATUS_IO;
    }

    if (renderer->kittyDbActive == 0xFFU)
    {
        nextSlot = 0U;
        oldSlot = 0xFFU;
    }
    else if (renderer->kittyDbActive <= 1U)
    {
        oldSlot = renderer->kittyDbActive;
        nextSlot = (uint8_t)(1U - oldSlot);
    }
    else
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    imageId = renderer->kittyDbImageIds[nextSlot];
    placementId = renderer->kittyDbPlacementIds[nextSlot];

    if (imageId == 0U)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    outW = animation->width;
    outH = animation->height;
    quiet = KittyGraphicsAnim_QuietMode();
    KittyGraphicsAnim_PlaceFromRenderer(renderer, &placeOut);
    placeOut.outWpx = outW;
    placeOut.outHpx = outH;
    useSync = context->capabilities.synchronizedOutput;
    stream = &renderer->scratch;

    status = Writer_BeginPacket(context, 0U);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    start = context->emitBuffer.count;
    Buffer_Clear(stream);

    status = Writer_EmitCursorRestore(context);

    if (status == TERMAGE_STATUS_OK && useSync)
    {
        status = Writer_BeginSynchronized(context);

        if (status == TERMAGE_STATUS_OK)
        {
            syncOpen = true;
        }
    }

    if (status == TERMAGE_STATUS_OK)
    {
        /* Complete root image only — never a=f frame storage or a=a control. */
        status = KittyGraphicsAnim_TransmitFrame(
             renderer, stream, 'T', imageId, outW, outH, 0U, true, &placeOut,
             &renderer->placement, pixels, quiet, false, false, 0U, 0U,
             outW, outH, 0U, placementId);
    }

    if (status == TERMAGE_STATUS_OK)
    {
        if (stream->count > (size_t)TERMAGE_WRITER_MAX_PACKET_BYTES)
        {
            status = TERMAGE_STATUS_IO;
        }
        else
        {
            status = Context_Emit(context, stream->data, stream->count);
        }
    }

    /* After the new root is in the packet, drop the previous visible image.
     * Place-then-delete avoids a blank gap; without synchronized output the
     * terminal may briefly show both (flicker) until the delete is applied. */
    if (status == TERMAGE_STATUS_OK && oldSlot != 0xFFU &&
        renderer->kittyDbSlotLive[oldSlot] &&
        renderer->kittyDbImageIds[oldSlot] != 0U)
    {
        char control[64];
        int length;

        length = snprintf(control, sizeof control, "a=d,d=i,i=%u,q=%d",
                          renderer->kittyDbImageIds[oldSlot], quiet);

        if (length < 0 || (size_t)length >= sizeof control)
        {
            status = TERMAGE_STATUS_ENCODE;
        }
        else
        {
            status = KittyGraphicsAnim_EmitControl(context, NULL, control);
        }
    }

    if (syncOpen)
    {
        endSyncStatus = Writer_EndSynchronized(context);

        if (status == TERMAGE_STATUS_OK)
        {
            status = endSyncStatus;
        }
    }

    if (status == TERMAGE_STATUS_OK)
    {
        status = Writer_EndPacket(context, start);
    }
    else if (start <= context->emitBuffer.count)
    {
        /* Abandon the whole packet. Begin-sync was never flushed, so clear the
         * open flag without emitting a matching end (which would leak into the
         * next packet). */
        context->emitBuffer.count = start;

        if (syncOpen)
        {
            context->writerSynchronizedOpen = false;
        }
    }

    if (status == TERMAGE_STATUS_OK)
    {
        status = Writer_FlushSession(context);
    }

    if (status != TERMAGE_STATUS_OK)
    {
        /* Upload/swap failed: keep the old visible slot live and do not
         * promote the new identity. IDs stay allocated for a later retry. */
        return status;
    }

    if (oldSlot != 0xFFU)
    {
        renderer->kittyDbSlotLive[oldSlot] = false;
    }

    renderer->kittyDbSlotLive[nextSlot] = true;
    renderer->kittyDbActive = nextSlot;
    renderer->kittyImageId = imageId;
    animation->kittyGraphicsImageId = imageId;
    animation->redrawCount += 1U;
    return TERMAGE_STATUS_OK;
}

termage_status KittyGraphicsAnim_DoubleBufferStop(Animation *animation)
{
    AnimationRenderer *renderer;
    Context *context;
    termage_status status = TERMAGE_STATUS_OK;
    uint8_t slot;

    if (animation == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    renderer = animation->renderer;

    if (renderer == NULL || !renderer->kittyDbPrepared)
    {
        return TERMAGE_STATUS_OK;
    }

    context = renderer->context != NULL ? renderer->context : animation->context;

    /* Delete only the two session-owned identities — never d=a / unrelated. */
    for (slot = 0U; slot < 2U; ++slot)
    {
        uint32_t imageId = renderer->kittyDbImageIds[slot];
        termage_status deleteStatus;

        if (imageId == 0U || context == NULL)
        {
            continue;
        }

        deleteStatus = KittyGraphicsAnim_DeleteImage(context, imageId);

        if (status == TERMAGE_STATUS_OK)
        {
            status = deleteStatus;
        }

        if (Context_KittyGraphics_HasId(context, imageId))
        {
            Context_KittyGraphics_UnregisterId(context, imageId);
        }

        renderer->kittyDbImageIds[slot] = 0U;
        renderer->kittyDbSlotLive[slot] = false;
        renderer->kittyDbPlacementIds[slot] = 0U;
    }

    if (renderer->kittyImageId != 0U)
    {
        renderer->kittyImageId = 0U;
    }

    if (animation->kittyGraphicsImageId != 0U)
    {
        animation->kittyGraphicsImageId = 0U;
    }

    renderer->kittyDbActive = 0xFFU;
    renderer->kittyDbPrepared = false;
    return status;
}
