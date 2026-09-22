#include "codec.h"

#include <stdlib.h>
#include <string.h>

/* GIF87a / GIF89a decoder.
 *
 * Public Gif_Decode returns the first frame composited onto a full-canvas
 * RGBA8 Image. Multi-frame disposal, delays, and the animation ABI are
 * owned by the animation layer; this file leaves the
 * parse/LZW path structured so that layer can walk every image descriptor
 * without rewriting the container or LZW core.
 *
 * Limits match the rest of the codec set: canvas ≤ TERMAGE_MAX_IMAGE_DIMENSION,
 * pixel budget ≤ TERMAGE_MAX_IMAGE_PIXELS, file size via the load path,
 * frame count capped at GIF_MAX_FRAMES (4096). */

#define GIF_MAX_FRAMES 4096u
#define GIF_MAX_LZW_BITS 12u
#define GIF_MAX_LZW_CODES (1u << GIF_MAX_LZW_BITS)
#define GIF_MAX_CODE_SIZE 12u

/* Graphic Control Extension disposal methods (GIF89a). */
enum
{
    GifDisposal_None = 0,       /* no disposal specified */
    GifDisposal_DoNotDispose = 1, /* leave in place */
    GifDisposal_Background = 2, /* restore to background */
    GifDisposal_Previous = 3    /* restore to previous */
};

typedef struct GifReader
{
    const uint8_t *data;
    size_t size;
    size_t position;
} GifReader;

typedef struct GifColor
{
    uint8_t red;
    uint8_t green;
    uint8_t blue;
} GifColor;

typedef struct GifGce
{
    uint16_t delayCs;
    uint8_t disposal;
    int transparentIndex; /* -1 = none */
    bool userInput;
    bool present;
} GifGce;

/* Per-frame metadata retained for animation playback. Gif_Decode only
 * materialises frame 0 onto the canvas; later frames stay unparsed once
 * the first image is done, but the fields document the contract. */
typedef struct GifFrameMeta
{
    uint16_t left;
    uint16_t top;
    uint16_t width;
    uint16_t height;
    uint16_t delayCs;
    uint8_t disposal;
    int transparentIndex;
    bool interlace;
} GifFrameMeta;

typedef struct GifLzw
{
    uint16_t prefix[GIF_MAX_LZW_CODES];
    uint8_t suffix[GIF_MAX_LZW_CODES];
    uint8_t length[GIF_MAX_LZW_CODES];
    uint8_t stack[GIF_MAX_LZW_CODES];
    uint32_t clearCode;
    uint32_t endCode;
    uint32_t nextCode;
    uint32_t codeSize;
    uint32_t maxCodePlusOne;
    uint32_t minCodeSize;
    uint32_t bitBuffer;
    uint32_t bitCount;
    const uint8_t *blockData;
    size_t blockSize;
    size_t blockPos;
    bool ended;
} GifLzw;

static termage_status Gif_LzwDrain(GifLzw *lzw, GifReader *reader);

static uint16_t Gif_ReadU16(const uint8_t *data)
{
    return (uint16_t)((uint16_t)data[0] | ((uint16_t)data[1] << 8U));
}

static bool Gif_Remaining(const GifReader *reader, size_t need)
{
    return need <= reader->size && reader->position <= reader->size - need;
}

static termage_status Gif_SkipSubBlocks(GifReader *reader)
{
    while (Gif_Remaining(reader, 1u))
    {
        uint8_t blockSize = reader->data[reader->position];

        reader->position += 1u;

        if (blockSize == 0u)
        {
            return TERMAGE_STATUS_OK;
        }

        if (!Gif_Remaining(reader, (size_t)blockSize))
        {
            return TERMAGE_STATUS_DECODE;
        }

        reader->position += (size_t)blockSize;
    }

    return TERMAGE_STATUS_DECODE;
}

static termage_status Gif_ReadColorTable(GifReader *reader, uint32_t entryCount,
                                         GifColor *table)
{
    size_t bytes;

    if (entryCount == 0u || entryCount > 256u)
    {
        return TERMAGE_STATUS_DECODE;
    }

    bytes = (size_t)entryCount * 3u;

    if (!Gif_Remaining(reader, bytes))
    {
        return TERMAGE_STATUS_DECODE;
    }

    {
        size_t index;

        for (index = 0; index < (size_t)entryCount; ++index)
        {
            table[index].red = reader->data[reader->position];
            table[index].green = reader->data[reader->position + 1u];
            table[index].blue = reader->data[reader->position + 2u];
            reader->position += 3u;
        }
    }

    return TERMAGE_STATUS_OK;
}

static void Gif_GceReset(GifGce *gce)
{
    gce->delayCs = 0u;
    gce->disposal = (uint8_t)GifDisposal_None;
    gce->transparentIndex = -1;
    gce->userInput = false;
    gce->present = false;
}

static termage_status Gif_ParseGraphicControl(GifReader *reader, GifGce *gce)
{
    uint8_t blockSize;
    uint8_t packed;
    uint8_t transparentFlag;

    if (!Gif_Remaining(reader, 1u))
    {
        return TERMAGE_STATUS_DECODE;
    }

    blockSize = reader->data[reader->position];
    reader->position += 1u;

    /* GIF89a GCE data sub-block is always 4 bytes. */
    if (blockSize != 4u || !Gif_Remaining(reader, 4u))
    {
        return TERMAGE_STATUS_DECODE;
    }

    packed = reader->data[reader->position];
    gce->disposal = (uint8_t)((packed >> 2U) & 0x07u);
    gce->userInput = (packed & 0x02u) != 0u;
    transparentFlag = (uint8_t)(packed & 0x01u);
    gce->delayCs = Gif_ReadU16(reader->data + reader->position + 1u);

    if (transparentFlag != 0u)
    {
        gce->transparentIndex = (int)reader->data[reader->position + 3u];
    }
    else
    {
        gce->transparentIndex = -1;
    }

    reader->position += 4u;
    gce->present = true;

    /* Terminator. */
    if (!Gif_Remaining(reader, 1u) || reader->data[reader->position] != 0u)
    {
        return TERMAGE_STATUS_DECODE;
    }

    reader->position += 1u;

    return TERMAGE_STATUS_OK;
}

static termage_status Gif_SkipExtension(GifReader *reader, uint8_t label)
{
    /* Graphic control is handled by the caller. Everything else is skipped
     * via data sub-blocks (comment, plain text, application, unknown). */
    (void)label;
    return Gif_SkipSubBlocks(reader);
}

static void Gif_LzwResetTable(GifLzw *lzw)
{
    uint32_t code;

    lzw->nextCode = lzw->endCode + 1u;
    lzw->codeSize = lzw->minCodeSize + 1u;
    lzw->maxCodePlusOne = 1u << lzw->codeSize;

    for (code = 0u; code < lzw->clearCode; ++code)
    {
        lzw->prefix[code] = 0u;
        lzw->suffix[code] = (uint8_t)code;
        lzw->length[code] = 1u;
    }
}

static termage_status Gif_LzwInit(GifLzw *lzw, uint32_t minCodeSize)
{
    if (minCodeSize < 2u || minCodeSize > 8u)
    {
        return TERMAGE_STATUS_DECODE;
    }

    memset(lzw, 0, sizeof *lzw);
    lzw->minCodeSize = minCodeSize;
    lzw->clearCode = 1u << minCodeSize;
    lzw->endCode = lzw->clearCode + 1u;

    if (lzw->endCode >= GIF_MAX_LZW_CODES)
    {
        return TERMAGE_STATUS_DECODE;
    }

    Gif_LzwResetTable(lzw);
    return TERMAGE_STATUS_OK;
}

static termage_status Gif_LzwRefill(GifLzw *lzw, GifReader *reader)
{
    uint8_t blockSize;

    if (lzw->ended)
    {
        return TERMAGE_STATUS_DECODE;
    }

    if (!Gif_Remaining(reader, 1u))
    {
        return TERMAGE_STATUS_DECODE;
    }

    blockSize = reader->data[reader->position];
    reader->position += 1u;

    if (blockSize == 0u)
    {
        lzw->ended = true;
        lzw->blockData = NULL;
        lzw->blockSize = 0u;
        lzw->blockPos = 0u;
        return TERMAGE_STATUS_OK;
    }

    if (!Gif_Remaining(reader, (size_t)blockSize))
    {
        return TERMAGE_STATUS_DECODE;
    }

    lzw->blockData = reader->data + reader->position;
    lzw->blockSize = (size_t)blockSize;
    lzw->blockPos = 0u;
    reader->position += (size_t)blockSize;

    return TERMAGE_STATUS_OK;
}

static termage_status Gif_LzwReadBits(GifLzw *lzw, GifReader *reader,
                                      uint32_t bitCount, uint32_t *outCode)
{
    if (bitCount == 0u || bitCount > GIF_MAX_CODE_SIZE)
    {
        return TERMAGE_STATUS_DECODE;
    }

    while (lzw->bitCount < bitCount)
    {
        if (lzw->blockPos >= lzw->blockSize)
        {
            termage_status status = Gif_LzwRefill(lzw, reader);

            if (status != TERMAGE_STATUS_OK)
            {
                return status;
            }

            if (lzw->blockSize == 0u)
            {
                return TERMAGE_STATUS_DECODE;
            }
        }

        lzw->bitBuffer |= (uint32_t)lzw->blockData[lzw->blockPos] << lzw->bitCount;
        lzw->bitCount += 8u;
        lzw->blockPos += 1u;
    }

    *outCode = lzw->bitBuffer & ((1u << bitCount) - 1u);
    lzw->bitBuffer >>= bitCount;
    lzw->bitCount -= bitCount;

    return TERMAGE_STATUS_OK;
}

static termage_status Gif_LzwOutputCode(GifLzw *lzw, uint32_t code,
                                        uint8_t *output, size_t outputCap,
                                        size_t *outputCount)
{
    uint32_t stackTop = 0u;
    uint32_t walk = code;
    uint8_t first;

    if (code >= lzw->nextCode)
    {
        return TERMAGE_STATUS_DECODE;
    }

    /* Expand code onto the stack (reverse order). length[] is maintained so
     * we can bound the walk; still walk via prefix for correctness. */
    while (walk >= lzw->clearCode)
    {
        if (stackTop >= GIF_MAX_LZW_CODES || walk >= GIF_MAX_LZW_CODES)
        {
            return TERMAGE_STATUS_DECODE;
        }

        lzw->stack[stackTop] = lzw->suffix[walk];
        stackTop += 1u;
        walk = lzw->prefix[walk];
    }

    if (walk >= lzw->clearCode || stackTop >= GIF_MAX_LZW_CODES)
    {
        return TERMAGE_STATUS_DECODE;
    }

    first = lzw->suffix[walk];
    lzw->stack[stackTop] = first;
    stackTop += 1u;

    if (*outputCount > outputCap || stackTop > outputCap - *outputCount)
    {
        return TERMAGE_STATUS_DECODE;
    }

    while (stackTop > 0u)
    {
        stackTop -= 1u;
        output[*outputCount] = lzw->stack[stackTop];
        *outputCount += 1u;
    }

    (void)first;
    return TERMAGE_STATUS_OK;
}

static termage_status Gif_LzwDecode(GifReader *reader, uint32_t minCodeSize,
                                    uint8_t *output, size_t outputCap)
{
    GifLzw lzw;
    termage_status status;
    size_t outputCount = 0u;
    uint32_t previous = GIF_MAX_LZW_CODES; /* invalid sentinel */
    bool firstCode = true;

    status = Gif_LzwInit(&lzw, minCodeSize);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    /* Prime the first data sub-block. */
    status = Gif_LzwRefill(&lzw, reader);

    if (status != TERMAGE_STATUS_OK || lzw.blockSize == 0u)
    {
        return TERMAGE_STATUS_DECODE;
    }

    for (;;)
    {
        uint32_t code;

        status = Gif_LzwReadBits(&lzw, reader, lzw.codeSize, &code);

        if (status != TERMAGE_STATUS_OK)
        {
            return status;
        }

        if (code == lzw.clearCode)
        {
            Gif_LzwResetTable(&lzw);
            previous = GIF_MAX_LZW_CODES;
            firstCode = true;
            continue;
        }

        if (code == lzw.endCode)
        {
            status = Gif_LzwDrain(&lzw, reader);

            if (status != TERMAGE_STATUS_OK)
            {
                return status;
            }

            if (outputCount != outputCap)
            {
                return TERMAGE_STATUS_DECODE;
            }

            return TERMAGE_STATUS_OK;
        }

        if (code > lzw.nextCode || code >= GIF_MAX_LZW_CODES)
        {
            return TERMAGE_STATUS_DECODE;
        }

        if (firstCode)
        {
            if (code >= lzw.clearCode)
            {
                return TERMAGE_STATUS_DECODE;
            }

            status = Gif_LzwOutputCode(&lzw, code, output, outputCap,
                                       &outputCount);

            if (status != TERMAGE_STATUS_OK)
            {
                return status;
            }

            previous = code;
            firstCode = false;

            if (outputCount == outputCap)
            {
                status = Gif_LzwDrain(&lzw, reader);

                if (status != TERMAGE_STATUS_OK)
                {
                    return status;
                }

                return TERMAGE_STATUS_OK;
            }

            continue;
        }

        {
            uint32_t emitCode = code;
            uint8_t firstByte;

            if (code == lzw.nextCode)
            {
                /* KwKwK special case: code not yet in table. */
                if (previous >= lzw.nextCode)
                {
                    return TERMAGE_STATUS_DECODE;
                }

                emitCode = previous;
            }
            else if (code > lzw.nextCode)
            {
                return TERMAGE_STATUS_DECODE;
            }

            status = Gif_LzwOutputCode(&lzw, emitCode, output, outputCap,
                                       &outputCount);

            if (status != TERMAGE_STATUS_OK)
            {
                return status;
            }

            /* First byte of the emitted sequence. */
            {
                uint32_t walk = emitCode;

                while (walk >= lzw.clearCode)
                {
                    walk = lzw.prefix[walk];
                }

                firstByte = lzw.suffix[walk];
            }

            if (code == lzw.nextCode)
            {
                if (outputCount >= outputCap)
                {
                    return TERMAGE_STATUS_DECODE;
                }

                output[outputCount] = firstByte;
                outputCount += 1u;
            }

            if (lzw.nextCode < GIF_MAX_LZW_CODES && previous < lzw.nextCode)
            {
                uint32_t newCode = lzw.nextCode;
                uint16_t newLength;

                lzw.prefix[newCode] = (uint16_t)previous;
                lzw.suffix[newCode] = firstByte;
                newLength = (uint16_t)lzw.length[previous] + 1u;

                if (newLength > 0xFFu)
                {
                    return TERMAGE_STATUS_DECODE;
                }

                lzw.length[newCode] = (uint8_t)newLength;
                lzw.nextCode += 1u;

                /* Early-change: grow code size when nextCode reaches the
                 * current max, before reading the next code (except at 12). */
                if (lzw.nextCode == lzw.maxCodePlusOne &&
                    lzw.codeSize < GIF_MAX_CODE_SIZE)
                {
                    lzw.codeSize += 1u;
                    lzw.maxCodePlusOne = 1u << lzw.codeSize;
                }
            }

            previous = code;

            if (outputCount == outputCap)
            {
                status = Gif_LzwDrain(&lzw, reader);

                if (status != TERMAGE_STATUS_OK)
                {
                    return status;
                }

                return TERMAGE_STATUS_OK;
            }
        }
    }
}

static termage_status Gif_Deinterlace(uint8_t *indices, uint32_t width,
                                      uint32_t height)
{
    uint8_t *temp;
    size_t rowBytes;
    size_t total;
    uint32_t destRow;
    uint32_t sourceRow;

    if (height <= 1u)
    {
        return TERMAGE_STATUS_OK;
    }

    rowBytes = (size_t)width;

    if (!Termage_SizeMul(rowBytes, (size_t)height, &total) ||
        total > (size_t)TERMAGE_MAX_IMAGE_PIXELS)
    {
        return TERMAGE_STATUS_DECODE;
    }
    temp = malloc(total);

    if (temp == NULL)
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    memcpy(temp, indices, total);

    /* GIF interlace passes: 0/8, 4/8, 2/4, 1/2. */
    sourceRow = 0u;

    for (destRow = 0u; destRow < height; destRow += 8u)
    {
        memcpy(indices + (size_t)destRow * rowBytes,
               temp + (size_t)sourceRow * rowBytes, rowBytes);
        sourceRow += 1u;
    }

    for (destRow = 4u; destRow < height; destRow += 8u)
    {
        memcpy(indices + (size_t)destRow * rowBytes,
               temp + (size_t)sourceRow * rowBytes, rowBytes);
        sourceRow += 1u;
    }

    for (destRow = 2u; destRow < height; destRow += 4u)
    {
        memcpy(indices + (size_t)destRow * rowBytes,
               temp + (size_t)sourceRow * rowBytes, rowBytes);
        sourceRow += 1u;
    }

    for (destRow = 1u; destRow < height; destRow += 2u)
    {
        memcpy(indices + (size_t)destRow * rowBytes,
               temp + (size_t)sourceRow * rowBytes, rowBytes);
        sourceRow += 1u;
    }

    free(temp);
    return TERMAGE_STATUS_OK;
}

static termage_status Gif_LzwDrain(GifLzw *lzw, GifReader *reader)
{
    termage_status status;

    if (lzw->blockPos < lzw->blockSize)
    {
        lzw->blockPos = lzw->blockSize;
    }

    while (!lzw->ended)
    {
        status = Gif_LzwRefill(lzw, reader);

        if (status != TERMAGE_STATUS_OK)
        {
            return status;
        }
    }

    return TERMAGE_STATUS_OK;
}

static void Gif_BlitFrame(uint8_t *canvas, uint32_t canvasWidth,
                          uint32_t canvasHeight, const uint8_t *indices,
                          uint16_t left, uint16_t top, uint16_t frameWidth,
                          uint16_t frameHeight, const GifColor *palette,
                          uint32_t paletteEntries, int transparentIndex)
{
    uint32_t y;

    for (y = 0u; y < (uint32_t)frameHeight; ++y)
    {
        uint32_t canvasY = (uint32_t)top + y;
        uint32_t x;

        if (canvasY >= canvasHeight)
        {
            break;
        }

        for (x = 0u; x < (uint32_t)frameWidth; ++x)
        {
            uint32_t canvasX = (uint32_t)left + x;
            uint8_t index;
            uint8_t *pixel;

            if (canvasX >= canvasWidth)
            {
                break;
            }

            index = indices[(size_t)y * (size_t)frameWidth + (size_t)x];

            if (transparentIndex >= 0 && (int)index == transparentIndex)
            {
                continue;
            }

            if ((uint32_t)index >= paletteEntries)
            {
                /* Out-of-range palette index: treat as transparent. */
                continue;
            }

            pixel = canvas + ((size_t)canvasY * (size_t)canvasWidth +
                              (size_t)canvasX) *
                                 4u;
            pixel[0] = palette[index].red;
            pixel[1] = palette[index].green;
            pixel[2] = palette[index].blue;
            pixel[3] = 255u;
        }
    }
}

static void Gif_FillRect(uint8_t *canvas, uint32_t canvasWidth,
                         uint32_t canvasHeight, uint16_t left, uint16_t top,
                         uint16_t frameWidth, uint16_t frameHeight,
                         uint8_t red, uint8_t green, uint8_t blue,
                         uint8_t alpha)
{
    uint32_t y;

    for (y = 0u; y < (uint32_t)frameHeight; ++y)
    {
        uint32_t canvasY = (uint32_t)top + y;
        uint32_t x;

        if (canvasY >= canvasHeight)
        {
            break;
        }

        for (x = 0u; x < (uint32_t)frameWidth; ++x)
        {
            uint32_t canvasX = (uint32_t)left + x;
            uint8_t *pixel;

            if (canvasX >= canvasWidth)
            {
                break;
            }

            pixel = canvas + ((size_t)canvasY * (size_t)canvasWidth +
                              (size_t)canvasX) *
                                 4u;
            pixel[0] = red;
            pixel[1] = green;
            pixel[2] = blue;
            pixel[3] = alpha;
        }
    }
}

static uint32_t Gif_DelayMsFromCs(uint16_t delayCs)
{
    /* Browser-compatible: 0 cs → 100 ms so host loops always progress. */
    if (delayCs == 0u)
    {
        return 100u;
    }

    return (uint32_t)delayCs * 10u;
}

static termage_status Gif_ParseNetscapeLoop(GifReader *reader,
                                            uint32_t *loopCount)
{
    /* After label 0xFF: application name block then data sub-blocks.
     * NETSCAPE2.0: 0x0B "NETSCAPE2.0" 0x03 0x01 lo hi 0x00 */
    uint8_t blockSize;
    const uint8_t *name;

    if (!Gif_Remaining(reader, 1u))
    {
        return TERMAGE_STATUS_DECODE;
    }

    blockSize = reader->data[reader->position];
    reader->position += 1u;

    if (blockSize != 11u || !Gif_Remaining(reader, 11u))
    {
        /* Not a fixed 11-byte app name — skip remainder as sub-blocks. */
        if (blockSize > 0u)
        {
            if (!Gif_Remaining(reader, (size_t)blockSize))
            {
                return TERMAGE_STATUS_DECODE;
            }

            reader->position += (size_t)blockSize;
        }

        return Gif_SkipSubBlocks(reader);
    }

    name = reader->data + reader->position;
    reader->position += 11u;

    if (memcmp(name, "NETSCAPE2.0", 11) == 0 ||
        memcmp(name, "ANIMEXTS1.0", 11) == 0)
    {
        if (!Gif_Remaining(reader, 1u))
        {
            return TERMAGE_STATUS_DECODE;
        }

        blockSize = reader->data[reader->position];
        reader->position += 1u;

        if (blockSize >= 3u && Gif_Remaining(reader, (size_t)blockSize))
        {
            if (reader->data[reader->position] == 0x01u)
            {
                *loopCount = (uint32_t)reader->data[reader->position + 1u] |
                             ((uint32_t)reader->data[reader->position + 2u]
                              << 8u);
            }

            reader->position += (size_t)blockSize;
        }
        else if (blockSize > 0u)
        {
            return TERMAGE_STATUS_DECODE;
        }

        return Gif_SkipSubBlocks(reader);
    }

    return Gif_SkipSubBlocks(reader);
}

static termage_status Gif_DecodeImageData(GifReader *reader, uint16_t frameWidth,
                                          uint16_t frameHeight, bool interlace,
                                          uint8_t **outIndices)
{
    uint8_t minCodeSize;
    uint8_t *indices;
    size_t pixelCount;
    uint64_t pixelCount64;
    termage_status status;

    if (!Gif_Remaining(reader, 1u))
    {
        return TERMAGE_STATUS_DECODE;
    }

    minCodeSize = reader->data[reader->position];
    reader->position += 1u;

    pixelCount64 = (uint64_t)frameWidth * (uint64_t)frameHeight;

    if (pixelCount64 == 0u || pixelCount64 > TERMAGE_MAX_IMAGE_PIXELS ||
        pixelCount64 > SIZE_MAX)
    {
        return TERMAGE_STATUS_DECODE;
    }

    pixelCount = (size_t)pixelCount64;
    indices = malloc(pixelCount);

    if (indices == NULL)
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    status = Gif_LzwDecode(reader, (uint32_t)minCodeSize, indices, pixelCount);

    if (status != TERMAGE_STATUS_OK)
    {
        free(indices);
        return status;
    }

    if (interlace)
    {
        status = Gif_Deinterlace(indices, (uint32_t)frameWidth,
                                 (uint32_t)frameHeight);

        if (status != TERMAGE_STATUS_OK)
        {
            free(indices);
            return status;
        }
    }

    *outIndices = indices;
    return TERMAGE_STATUS_OK;
}

/* Shared GIF walk. When outAnimation != NULL, composites every frame with
 * disposal 0–3 into a full-canvas Animation. When outImage != NULL, returns
 * only the first composited frame as a static Image (existing ABI). Exactly
 * one of outImage/outAnimation must be non-NULL. */
static termage_status Gif_DecodeInternal(Context *context, const uint8_t *data,
                                         size_t size, Image **outImage,
                                         Animation **outAnimation)
{
    static const uint8_t k_gif87[] = {'G', 'I', 'F', '8', '7', 'a'};
    static const uint8_t k_gif89[] = {'G', 'I', 'F', '8', '9', 'a'};
    GifReader reader;
    GifColor globalPalette[256];
    GifColor localPalette[256];
    GifGce gce;
    uint8_t *canvas = NULL;
    uint8_t *previous = NULL;
    uint8_t *savedPrevious = NULL;
    Image *image = NULL;
    Animation *animation = NULL;
    uint32_t canvasWidth;
    uint32_t canvasHeight;
    uint32_t globalEntries = 0u;
    uint8_t backgroundIndex = 0u;
    uint8_t bgRed = 0u;
    uint8_t bgGreen = 0u;
    uint8_t bgBlue = 0u;
    uint8_t bgAlpha = 0u; /* disposal-2 default: transparent */
    uint8_t packed;
    bool hasGlobal;
    uint32_t frameCount = 0u;
    bool firstFrameDone = false;
    bool wantAll;
    termage_status status;
    uint64_t canvasPixels;
    size_t canvasBytes;
    uint32_t loopCount = 0u; /* NETSCAPE: 0 = infinite */
    uint8_t prevDisposal = (uint8_t)GifDisposal_None;
    uint16_t prevLeft = 0u;
    uint16_t prevTop = 0u;
    uint16_t prevWidth = 0u;
    uint16_t prevHeight = 0u;
    bool havePrev = false;

    (void)context;

    if ((outImage == NULL && outAnimation == NULL) ||
        (outImage != NULL && outAnimation != NULL))
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    wantAll = outAnimation != NULL;

    if (size == 0u)
    {
        return TERMAGE_STATUS_DECODE;
    }

    if (data == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (size > TERMAGE_MAX_FILE_BYTES)
    {
        return TERMAGE_STATUS_DECODE;
    }

    if (size < 13u)
    {
        return TERMAGE_STATUS_DECODE;
    }

    if (memcmp(data, k_gif87, sizeof k_gif87) != 0 &&
        memcmp(data, k_gif89, sizeof k_gif89) != 0)
    {
        return TERMAGE_STATUS_DECODE;
    }

    reader.data = data;
    reader.size = size;
    reader.position = 6u;

    canvasWidth = Gif_ReadU16(data + 6u);
    canvasHeight = Gif_ReadU16(data + 8u);
    packed = data[10];
    backgroundIndex = data[11];
    reader.position = 13u;

    if (canvasWidth == 0u || canvasHeight == 0u ||
        canvasWidth > (uint32_t)TERMAGE_MAX_IMAGE_DIMENSION ||
        canvasHeight > (uint32_t)TERMAGE_MAX_IMAGE_DIMENSION)
    {
        return TERMAGE_STATUS_DECODE;
    }

    canvasPixels = (uint64_t)canvasWidth * (uint64_t)canvasHeight;

    if (canvasPixels > TERMAGE_MAX_IMAGE_PIXELS || canvasPixels > SIZE_MAX / 4u)
    {
        return TERMAGE_STATUS_DECODE;
    }

    hasGlobal = (packed & 0x80u) != 0u;

    if (hasGlobal)
    {
        globalEntries = 1u << ((packed & 0x07u) + 1u);
        status = Gif_ReadColorTable(&reader, globalEntries, globalPalette);

        if (status != TERMAGE_STATUS_OK)
        {
            return status;
        }

        if ((uint32_t)backgroundIndex < globalEntries)
        {
            bgRed = globalPalette[backgroundIndex].red;
            bgGreen = globalPalette[backgroundIndex].green;
            bgBlue = globalPalette[backgroundIndex].blue;
            bgAlpha = 255u;
        }
    }

    canvasBytes = (size_t)canvasPixels * 4u;
    canvas = malloc(canvasBytes);

    if (canvas == NULL)
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    memset(canvas, 0, canvasBytes);
    Gif_GceReset(&gce);

    if (wantAll)
    {
        status = Animation_Create(context, &animation);

        if (status != TERMAGE_STATUS_OK)
        {
            free(canvas);
            return status;
        }
    }

    while (Gif_Remaining(&reader, 1u))
    {
        uint8_t introducer = reader.data[reader.position];

        reader.position += 1u;

        if (introducer == 0x3Bu)
        {
            break;
        }

        if (introducer == 0x21u)
        {
            uint8_t label;

            if (!Gif_Remaining(&reader, 1u))
            {
                status = TERMAGE_STATUS_DECODE;
                goto fail;
            }

            label = reader.data[reader.position];
            reader.position += 1u;

            if (label == 0xF9u)
            {
                Gif_GceReset(&gce);
                status = Gif_ParseGraphicControl(&reader, &gce);

                if (status != TERMAGE_STATUS_OK)
                {
                    goto fail;
                }
            }
            else if (label == 0xFFu && wantAll)
            {
                status = Gif_ParseNetscapeLoop(&reader, &loopCount);

                if (status != TERMAGE_STATUS_OK)
                {
                    goto fail;
                }
            }
            else
            {
                status = Gif_SkipExtension(&reader, label);

                if (status != TERMAGE_STATUS_OK)
                {
                    goto fail;
                }
            }

            continue;
        }

        if (introducer == 0x2Cu)
        {
            uint16_t left;
            uint16_t top;
            uint16_t frameWidth;
            uint16_t frameHeight;
            uint8_t imagePacked;
            bool hasLocal;
            bool interlace;
            uint32_t localEntries = 0u;
            const GifColor *palette;
            uint32_t paletteEntries;
            uint8_t *indices = NULL;
            GifFrameMeta meta;
            uint8_t disposal;

            if (frameCount >= GIF_MAX_FRAMES)
            {
                status = TERMAGE_STATUS_DECODE;
                goto fail;
            }

            if (!Gif_Remaining(&reader, 9u))
            {
                status = TERMAGE_STATUS_DECODE;
                goto fail;
            }

            left = Gif_ReadU16(reader.data + reader.position);
            top = Gif_ReadU16(reader.data + reader.position + 2u);
            frameWidth = Gif_ReadU16(reader.data + reader.position + 4u);
            frameHeight = Gif_ReadU16(reader.data + reader.position + 6u);
            imagePacked = reader.data[reader.position + 8u];
            reader.position += 9u;

            if (frameWidth == 0u || frameHeight == 0u)
            {
                status = TERMAGE_STATUS_DECODE;
                goto fail;
            }

            if ((uint32_t)left + (uint32_t)frameWidth > canvasWidth ||
                (uint32_t)top + (uint32_t)frameHeight > canvasHeight)
            {
                status = TERMAGE_STATUS_DECODE;
                goto fail;
            }

            {
                uint64_t framePixels =
                    (uint64_t)frameWidth * (uint64_t)frameHeight;

                if (framePixels > TERMAGE_MAX_IMAGE_PIXELS)
                {
                    status = TERMAGE_STATUS_DECODE;
                    goto fail;
                }
            }

            hasLocal = (imagePacked & 0x80u) != 0u;
            interlace = (imagePacked & 0x40u) != 0u;

            if (hasLocal)
            {
                localEntries = 1u << ((imagePacked & 0x07u) + 1u);
                status =
                    Gif_ReadColorTable(&reader, localEntries, localPalette);

                if (status != TERMAGE_STATUS_OK)
                {
                    goto fail;
                }

                palette = localPalette;
                paletteEntries = localEntries;
            }
            else
            {
                if (!hasGlobal || globalEntries == 0u)
                {
                    status = TERMAGE_STATUS_DECODE;
                    goto fail;
                }

                palette = globalPalette;
                paletteEntries = globalEntries;
            }

            meta.left = left;
            meta.top = top;
            meta.width = frameWidth;
            meta.height = frameHeight;
            meta.delayCs = gce.present ? gce.delayCs : 0u;
            meta.disposal =
                gce.present ? gce.disposal : (uint8_t)GifDisposal_None;
            meta.transparentIndex = gce.present ? gce.transparentIndex : -1;
            meta.interlace = interlace;
            disposal = meta.disposal;

            /* GIF disposal values > 3 are reserved; treat as none. */
            if (disposal > (uint8_t)GifDisposal_Previous)
            {
                disposal = (uint8_t)GifDisposal_None;
            }

            status = Gif_DecodeImageData(&reader, frameWidth, frameHeight,
                                         interlace, &indices);

            if (status != TERMAGE_STATUS_OK)
            {
                goto fail;
            }

            /* Apply previous frame's disposal before composing this one. */
            if (havePrev && wantAll)
            {
                if (prevDisposal == (uint8_t)GifDisposal_Background)
                {
                    Gif_FillRect(canvas, canvasWidth, canvasHeight, prevLeft,
                                 prevTop, prevWidth, prevHeight, bgRed, bgGreen,
                                 bgBlue, bgAlpha);
                }
                else if (prevDisposal == (uint8_t)GifDisposal_Previous &&
                         savedPrevious != NULL)
                {
                    memcpy(canvas, savedPrevious, canvasBytes);
                }
            }

            /* Save canvas before blit when this frame uses disposal 3. */
            if (wantAll && disposal == (uint8_t)GifDisposal_Previous)
            {
                if (savedPrevious == NULL)
                {
                    savedPrevious = malloc(canvasBytes);

                    if (savedPrevious == NULL)
                    {
                        free(indices);
                        status = TERMAGE_STATUS_OUT_OF_MEMORY;
                        goto fail;
                    }
                }

                memcpy(savedPrevious, canvas, canvasBytes);
            }

            Gif_BlitFrame(canvas, canvasWidth, canvasHeight, indices, left, top,
                          frameWidth, frameHeight, palette, paletteEntries,
                          meta.transparentIndex);
            free(indices);
            indices = NULL;

            if (!firstFrameDone)
            {
                firstFrameDone = true;

                if (!wantAll)
                {
                    /* Static path: first frame only. */
                    free(previous);
                    free(savedPrevious);
                    status = Image_CreateOwned(&image, canvas, canvasWidth,
                                               canvasHeight, canvasWidth * 4u,
                                               false);

                    if (status != TERMAGE_STATUS_OK)
                    {
                        free(canvas);
                        return status;
                    }

                    image->frameCount = 1u;
                    image->delayMs = Gif_DelayMsFromCs(meta.delayCs);
                    *outImage = image;
                    return TERMAGE_STATUS_OK;
                }
            }

            if (wantAll)
            {
                status = Animation_FeedFrame(animation, canvas, canvasWidth,
                                             canvasHeight, canvasWidth * 4u,
                                             Gif_DelayMsFromCs(meta.delayCs));

                if (status != TERMAGE_STATUS_OK)
                {
                    goto fail;
                }

                status = Animation_SetLastFrameSource(
                    animation, (uint32_t)left, (uint32_t)top,
                    (uint32_t)frameWidth, (uint32_t)frameHeight, disposal, 0u);

                if (status != TERMAGE_STATUS_OK)
                {
                    goto fail;
                }
            }

            prevDisposal = disposal;
            prevLeft = left;
            prevTop = top;
            prevWidth = frameWidth;
            prevHeight = frameHeight;
            havePrev = true;
            frameCount += 1u;
            Gif_GceReset(&gce);
            continue;
        }

        status = TERMAGE_STATUS_DECODE;
        goto fail;
    }

    if (!firstFrameDone)
    {
        status = TERMAGE_STATUS_DECODE;
        goto fail;
    }

    free(canvas);
    canvas = NULL;
    free(previous);
    previous = NULL;
    free(savedPrevious);
    savedPrevious = NULL;

    if (wantAll)
    {
        (void)Animation_SetLoop(animation, loopCount);
        *outAnimation = animation;
        return TERMAGE_STATUS_OK;
    }

    status = TERMAGE_STATUS_DECODE;
    goto fail;

fail:
    free(canvas);
    free(previous);
    free(savedPrevious);

    if (animation != NULL)
    {
        Animation_Destroy(animation);
    }

    if (image != NULL)
    {
        Image_Destroy(image);
    }

    return status;
}

termage_status Gif_Decode(Context *context, const uint8_t *data, size_t size,
                          Image **out)
{
    Image *image = NULL;
    termage_status status;

    if (out == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    /* On failure leave *out unchanged (ABI contract). */
    status = Gif_DecodeInternal(context, data, size, &image, NULL);

    if (status == TERMAGE_STATUS_OK)
    {
        *out = image;
    }

    return status;
}

termage_status Gif_DecodeAnimation(Context *context, const uint8_t *data,
                                   size_t size, Animation **out)
{
    Animation *animation = NULL;
    termage_status status;

    if (out == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    status = Gif_DecodeInternal(context, data, size, NULL, &animation);

    if (status == TERMAGE_STATUS_OK)
    {
        *out = animation;
    }

    return status;
}
