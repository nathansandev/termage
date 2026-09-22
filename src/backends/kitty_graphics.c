#if !defined(_POSIX_C_SOURCE) && !defined(_GNU_SOURCE) && \
    !defined(_DEFAULT_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif
#if !defined(_XOPEN_SOURCE) && !defined(_GNU_SOURCE)
#define _XOPEN_SOURCE 700
#endif

#include "core.h"
#include "codec/codec.h"
#include "geometry.h"
#include "png_encode.h"
#include "base64.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#ifndef TERMAGE_PATH_MAX
#ifdef PATH_MAX
#define TERMAGE_PATH_MAX PATH_MAX
#else
#define TERMAGE_PATH_MAX 4096
#endif
#endif

/* Kitty graphics protocol backend (APC: ESC _ G ... ESC \).
 *
 * Transmission defaults to direct t=d with quiet mode q=2. Payload is split
 * into ≤ 4096 base64 characters per APC (3072 raw bytes). Placement keys
 * (c/r/x/y/z/U/C) ride on the final chunk. Image ids are allocated from the
 * context registry and stamped onto Image.kittyGraphicsId on first draw.
 *
 * Fast path: retained PNG sources use t=f only when the host is known to
 * resolve local paths safely (Kitty or Ghostty), the source path still
 * resolves to the same regular file captured at load time, and the session is
 * not remote. Kitty resolves t=f paths against its own cwd, so load-time
 * absolute paths are used for the transport. The path is base64 encoded as
 * required by Kitty. Konsole, unknown terminals, SSH, path identity changes,
 * and every other validation failure fall back to direct t=d/f=100 using the
 * retained PNG bytes (with s/v taken from the PNG, not the placement raster).
 * Continuation chunks carry only m/q (and placement on the last chunk) —
 * repeating a=T would restart the image and display nothing. Images without a
 * retained PNG use the existing scaled raw/PNG selection. Shared-memory t=s is
 * intentionally off (stretch).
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
    static const char *const k_sshVariables[] = {
        "SSH_TTY", "SSH_CONNECTION", "SSH_CLIENT"};
    size_t index;

    for (index = 0U;
         index < sizeof k_sshVariables / sizeof k_sshVariables[0]; ++index)
    {
        const char *value = getenv(k_sshVariables[index]);

        if (value != NULL && value[0] != '\0')
        {
            return true;
        }
    }

    return false;
}

static bool KittyGraphics_EnvNonEmpty(const char *name)
{
    const char *value = getenv(name);

    return value != NULL && value[0] != '\0';
}

static bool KittyGraphics_EnvPresent(const char *name)
{
    return getenv(name) != NULL;
}

static bool KittyGraphics_EnvEquals(const char *name, const char *expected)
{
    const char *value = getenv(name);

    return value != NULL && expected != NULL && strcmp(value, expected) == 0;
}

static bool KittyGraphics_IsKonsole(void)
{
    /* Konsole takes precedence over any Kitty/Ghostty markers that may also
     * be present (nested shells, forwarded env, or mis-exported variables). */
    return KittyGraphics_EnvEquals("TERM_PROGRAM", "konsole") ||
           KittyGraphics_EnvPresent("KONSOLE_VERSION");
}

static bool KittyGraphics_IsKittyTerminal(void)
{
    const char *term = getenv("TERM");

    if (KittyGraphics_EnvNonEmpty("KITTY_WINDOW_ID"))
    {
        return true;
    }

    if (term == NULL || term[0] == '\0')
    {
        return false;
    }

    if (strcmp(term, "xterm-kitty") == 0)
    {
        return true;
    }

    /* Align with detect.c env scan: TERM containing "kitty". */
    return strstr(term, "kitty") != NULL;
}

static bool KittyGraphics_IsGhostty(void)
{
    return KittyGraphics_EnvNonEmpty("GHOSTTY_RESOURCES_PATH") ||
           KittyGraphics_EnvEquals("TERM_PROGRAM", "ghostty");
}

/* File transport (t=f) is a local-path optimization. Only Kitty and Ghostty
 * are treated as safe; Konsole and unknown hosts always use inline t=d.
 * Protocol selection remains separate — this only chooses the payload form
 * after the Kitty graphics backend is already selected. */
static bool KittyGraphics_AllowsFileTransport(void)
{
    if (KittyGraphics_IsKonsole())
    {
        return false;
    }

    return KittyGraphics_IsKittyTerminal() || KittyGraphics_IsGhostty();
}

static struct timespec KittyGraphics_FileModificationTime(
    const struct stat *fileStat)
{
#if defined(__APPLE__)
    return fileStat->st_mtimespec;
#else
    return fileStat->st_mtim;
#endif
}

static struct timespec KittyGraphics_FileChangeTime(const struct stat *fileStat)
{
#if defined(__APPLE__)
    return fileStat->st_ctimespec;
#else
    return fileStat->st_ctim;
#endif
}

static bool KittyGraphics_TimestampsMatch(const struct timespec *actual,
                                          const struct timespec *expected)
{
    return actual->tv_sec == expected->tv_sec &&
           actual->tv_nsec == expected->tv_nsec;
}

static bool KittyGraphics_FileStatMatches(const struct stat *actual,
                                          const struct stat *expected)
{
    struct timespec actualModificationTime;
    struct timespec expectedModificationTime;
    struct timespec actualChangeTime;
    struct timespec expectedChangeTime;

    if (actual == NULL || expected == NULL || !S_ISREG(actual->st_mode) ||
        actual->st_dev != expected->st_dev ||
        actual->st_ino != expected->st_ino ||
        actual->st_size != expected->st_size)
    {
        return false;
    }

    actualModificationTime = KittyGraphics_FileModificationTime(actual);
    expectedModificationTime = KittyGraphics_FileModificationTime(expected);
    actualChangeTime = KittyGraphics_FileChangeTime(actual);
    expectedChangeTime = KittyGraphics_FileChangeTime(expected);

    return KittyGraphics_TimestampsMatch(&actualModificationTime,
                                         &expectedModificationTime) &&
           KittyGraphics_TimestampsMatch(&actualChangeTime,
                                         &expectedChangeTime);
}

/* Kitty t=f is resolved against the terminal process cwd, not the client
 * cwd. Relative paths therefore silently fail to display. */
static bool KittyGraphics_LocalFilePath(const Image *image, char *out,
                                        size_t outSize)
{
    static const uint8_t k_pngSignature[8] = {
        0x89u, 0x50u, 0x4Eu, 0x47u, 0x0Du, 0x0Au, 0x1Au, 0x0Au};
    struct stat fileInfo;
    uint8_t signature[sizeof k_pngSignature];
    int descriptor;
    size_t offset = 0U;

    if (image == NULL || out == NULL || outSize == 0U ||
        image->sourcePath == NULL || image->sourceAbsolutePath == NULL ||
        !image->sourceFileStatValid ||
        realpath(image->sourcePath, out) == NULL ||
        strcmp(out, image->sourceAbsolutePath) != 0)
    {
        return false;
    }

    /* The payload is base64 encoded, but reject control characters anyway so
     * a future non-base64 path transport cannot turn a retained path into an
     * escape sequence. */
    for (const unsigned char *cursor = (const unsigned char *)out;
         *cursor != '\0'; ++cursor)
    {
        if (*cursor < 0x20u || *cursor == 0x7Fu)
        {
            return false;
        }
    }

    descriptor = open(out, O_RDONLY);

    if (descriptor < 0)
    {
        return false;
    }

    if (fstat(descriptor, &fileInfo) < 0 ||
        !KittyGraphics_FileStatMatches(&fileInfo, &image->sourceFileStat) ||
        fileInfo.st_size < (off_t)sizeof k_pngSignature ||
        (uintmax_t)fileInfo.st_size > (uintmax_t)TERMAGE_MAX_FILE_BYTES)
    {
        (void)close(descriptor);
        return false;
    }

    while (offset < sizeof signature)
    {
        ssize_t readCount = read(descriptor, signature + offset,
                                 sizeof signature - offset);

        if (readCount < 0)
        {
            if (errno == EINTR)
            {
                continue;
            }

            (void)close(descriptor);
            return false;
        }

        if (readCount == 0)
        {
            (void)close(descriptor);
            return false;
        }

        offset += (size_t)readCount;
    }

    if (close(descriptor) < 0 ||
        memcmp(signature, k_pngSignature, sizeof k_pngSignature) != 0)
    {
        return false;
    }

    return true;
}

static bool KittyGraphics_HasRetainedPng(const Image *image)
{
    return image != NULL && image->sourceFormat == ImageFormat_Png &&
           image->sourceBytes != NULL && image->sourceSize > 0U;
}

static uint32_t KittyGraphics_AllocId(Context *context)
{
    uint32_t id;

    id = Context_KittyGraphics_AllocateId(context);
    return id;
}

static uint32_t KittyGraphics_FindOrAllocateId(Context *context, Image *image,
                                               bool *isNew)
{
    uint32_t id;

    id = Context_KittyGraphics_FindImageId(context, image);

    if (id != 0U)
    {
        *isNew = false;
        return id;
    }

    *isNew = true;
    return KittyGraphics_AllocId(context);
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
    size_t totalBytes;

    if (image == NULL || image->width == 0U || image->height == 0U)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (!Termage_SizeMul((size_t)image->width, useRgb ? 3U : 4U,
                         &rowBytes) ||
        !Termage_SizeMul(rowBytes, (size_t)image->height, &totalBytes))
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    if (totalBytes == 0U ||
        totalBytes > (size_t)TERMAGE_WRITER_MAX_PACKET_BYTES)
    {
        return TERMAGE_STATUS_IO;
    }

    if (!Buffer_Reserve(out, totalBytes))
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

/* Continuation / final chunk control. The protocol requires subsequent
 * chunks to carry only m (and q); repeating a=T restarts the image. Placement
 * keys ride on the last chunk together with q. */
static bool KittyGraphics_BuildContinueControl(Buffer *ctrl, uint32_t imageId,
                                       bool more, bool withPlacement,
                                       const Place_Result *place,
                                       const termage_placement *placement,
                                       bool unicodePlaceholders, int quiet)
{
    (void)imageId;

    if (withPlacement && place != NULL && placement != NULL)
    {
        if (!Buffer_AppendCString(ctrl, "c="))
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
        if (ctrl->count > 0U)
        {
            if (!Buffer_AppendCString(ctrl, ",m=1"))
            {
                return false;
            }
        }
        else if (!Buffer_AppendCString(ctrl, "m=1"))
        {
            return false;
        }
    }

    if (ctrl->count > 0U)
    {
        if (!Buffer_AppendCString(ctrl, ",q="))
        {
            return false;
        }
    }
    else if (!Buffer_AppendCString(ctrl, "q="))
    {
        return false;
    }

    return KittyGraphics_AppendI32(ctrl, quiet);
}

static bool KittyGraphics_BuildFileControl(Buffer *ctrl, uint32_t imageId,
                                           bool withPlacement,
                                           const Place_Result *place,
                                           const termage_placement *placement,
                                           bool unicodePlaceholders, int quiet)
{
    if (!Buffer_AppendCString(ctrl, "a=T,f=100,t=f,i=") ||
        !Buffer_AppendU32(ctrl, imageId))
    {
        return false;
    }

    if (withPlacement && place != NULL && placement != NULL)
    {
        if (!Buffer_AppendCString(ctrl, ",c=") ||
            !Buffer_AppendU32(ctrl, place->cellCols) ||
            !Buffer_AppendCString(ctrl, ",r=") ||
            !Buffer_AppendU32(ctrl, place->cellRows))
        {
            return false;
        }

        if (placement->offset_x_px != 0U &&
            (!Buffer_AppendCString(ctrl, ",x=") ||
             !Buffer_AppendU32(ctrl, placement->offset_x_px)))
        {
            return false;
        }

        if (placement->offset_y_px != 0U &&
            (!Buffer_AppendCString(ctrl, ",y=") ||
             !Buffer_AppendU32(ctrl, placement->offset_y_px)))
        {
            return false;
        }

        if (placement->z_index != 0 &&
            (!Buffer_AppendCString(ctrl, ",z=") ||
             !KittyGraphics_AppendI32(ctrl, placement->z_index)))
        {
            return false;
        }

        if (unicodePlaceholders &&
            (!Buffer_AppendCString(ctrl, ",U=1") ||
             !Buffer_AppendCString(ctrl, ",C=1")))
        {
            return false;
        }
    }

    if (!Buffer_AppendCString(ctrl, ",q=") ||
        !KittyGraphics_AppendI32(ctrl, quiet))
    {
        return false;
    }

    return true;
}

static termage_status KittyGraphics_TransmitFile(
    Buffer *out, const char *path, uint32_t imageId,
    const Place_Result *place, const termage_placement *placement,
    bool unicodePlaceholders, int quiet)
{
    Buffer pathPayload;
    Buffer ctrl;
    bool pathReady = false;
    bool ctrlReady = false;
    termage_status status = TERMAGE_STATUS_OK;

    if (out == NULL || path == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (!Buffer_Init(&pathPayload, 0U))
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    pathReady = true;

    if (!Base64_Encode(&pathPayload, (const uint8_t *)path, strlen(path)) ||
        pathPayload.count > TERMAGE_KITTY_GRAPHICS_MAX_CHUNK_B64)
    {
        status = TERMAGE_STATUS_ENCODE;
        goto done;
    }

    if (!Buffer_Init(&ctrl, 256U))
    {
        status = TERMAGE_STATUS_OUT_OF_MEMORY;
        goto done;
    }

    ctrlReady = true;

    if (!KittyGraphics_BuildFileControl(&ctrl, imageId, true, place,
                                        placement, unicodePlaceholders, quiet) ||
        !Buffer_AppendByte(&ctrl, 0U))
    {
        status = TERMAGE_STATUS_ENCODE;
        goto done;
    }

    if (!KittyGraphics_WriteCommand(out, (const char *)ctrl.data,
                                    pathPayload.data, pathPayload.count))
    {
        status = TERMAGE_STATUS_OUT_OF_MEMORY;
        goto done;
    }

done:
    if (ctrlReady)
    {
        Buffer_Destroy(&ctrl);
    }

    if (pathReady)
    {
        Buffer_Destroy(&pathPayload);
    }

    return status;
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

    if (!Buffer_InitLimited(&b64Chunk,
                            TERMAGE_KITTY_GRAPHICS_MAX_CHUNK_B64 + 16U,
                            TERMAGE_KITTY_GRAPHICS_MAX_CHUNK_B64 + 16U))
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

/* Coordinates are hexadecimal digit strings, most-significant digit first.
 * Kitty accepts one or more diacritics for each coordinate; emitting all
 * digits is required once a placement exceeds 16 rows or columns. */
static bool KittyGraphics_AppendCoordinate(Buffer *out, uint32_t value)
{
    uint32_t divisor = 1U;

    while (value / divisor >= 16U && divisor <= UINT32_MAX / 16U)
    {
        divisor *= 16U;
    }

    do
    {
        if (!KittyGraphics_AppendDiacriticIndex(out, value / divisor))
        {
            return false;
        }

        value %= divisor;
        divisor /= 16U;
    } while (divisor != 0U);

    return true;
}

static bool KittyGraphics_AppendColor(Buffer *out, uint32_t imageId)
{
    char color[64];
    int length = snprintf(color, sizeof color, "\x1b[38;2;%u;%u;%um",
                          (imageId >> 16U) & 0xFFU,
                          (imageId >> 8U) & 0xFFU, imageId & 0xFFU);

    return length >= 0 && (size_t)length < sizeof color &&
           Buffer_Append(out, color, (size_t)length);
}

/* Emit a U=1 placeholder grid relative to the current cursor. */
static termage_status KittyGraphics_EmitPlaceholders(Buffer *out,
                                             const Place_Result *place,
                                             uint32_t imageId)
{
    uint32_t row;

    if (!KittyGraphics_AppendColor(out, imageId))
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    for (row = 0U; row < place->cellRows; ++row)
    {
        uint32_t col;

        for (col = 0U; col < place->cellCols; ++col)
        {
            /* U+10EEEE */
            if (!KittyGraphics_AppendCodepoint(out, 0x10EEEEU))
            {
                return TERMAGE_STATUS_OUT_OF_MEMORY;
            }

            if (!KittyGraphics_AppendCoordinate(out, row) ||
                !KittyGraphics_AppendCoordinate(out, col) ||
                (imageId > 0x00FFFFFFU &&
                 !KittyGraphics_AppendDiacriticIndex(out, imageId >> 24U)))
            {
                return TERMAGE_STATUS_OUT_OF_MEMORY;
            }
        }

        if (row + 1U < place->cellRows && !Buffer_Append(out, "\r\n", 2U))
        {
            return TERMAGE_STATUS_OUT_OF_MEMORY;
        }
    }

    if (!Buffer_AppendCString(out, "\x1b[39m"))
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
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

static termage_status KittyGraphics_DeleteAll(Context *context);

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
    bool useOriginalPng;
    bool useFile;
    bool idIsNew = false;
    bool unicodePlaceholders;
    uint32_t format;
    uint32_t imageId;
    uint32_t previousImageId;
    uint32_t outW;
    uint32_t outH;
    uint32_t cellW;
    uint32_t cellH;
    int quiet;
    const uint8_t *payload;
    size_t payloadLen;
    const char *pngThreshold;
    char absolutePath[TERMAGE_PATH_MAX];
    uint32_t transmitW;
    uint32_t transmitH;

    if (context == NULL || imageConst == NULL || placement == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    /* kittyGraphicsId is an internal mutable cache field on an otherwise-borrowed
     * image; the public ABI keeps termage_image const. */
    image = (Image *)imageConst;

    quiet = KittyGraphics_QuietMode();
    useOriginalPng = KittyGraphics_HasRetainedPng(image) &&
                     image->width <= TERMAGE_KITTY_GRAPHICS_MAX_DIM &&
                     image->height <= TERMAGE_KITTY_GRAPHICS_MAX_DIM;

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

    outW = KittyGraphics_ClampDim(placeOut.outWpx);
    outH = KittyGraphics_ClampDim(placeOut.outHpx);

    if (outW == 0U || outH == 0U)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    placeOut.outWpx = outW;
    placeOut.outHpx = outH;

    memset(absolutePath, 0, sizeof absolutePath);
    useFile = useOriginalPng && !KittyGraphics_IsRemote() &&
              KittyGraphics_AllowsFileTransport() &&
              KittyGraphics_LocalFilePath(image, absolutePath,
                                          sizeof absolutePath);

    transmitW = outW;
    transmitH = outH;

    if (useOriginalPng)
    {
        /* Kitty can consume a PNG file or PNG byte stream directly.  The
         * terminal performs the cell placement, so local scaling would only
         * defeat both transport optimizations. s/v must match the PNG, not
         * the placement raster — a mismatch makes Kitty drop the image. */
        payload = image->sourceBytes;
        payloadLen = image->sourceSize;
        format = 100U;
        transmitW = image->width;
        transmitH = image->height;
    }
    else
    {
        status = Scale_BoxTo(image, outW, outH, &scaled);

        if (status != TERMAGE_STATUS_OK)
        {
            return status;
        }

        /* The Kitty graphics protocol preserves alpha; only composite when we
         * elect the opaque RGB path below. For RGBA we keep alpha intact. */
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

        if (!Buffer_InitLimited(&rawBuffer, 0U,
                                TERMAGE_WRITER_MAX_PACKET_BYTES))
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

        /* f=100 PNG fast path when the encoded PNG is smaller than raw
         * pixels. TERMAGE_KITTY_GRAPHICS_PNG_THRESHOLD=0 disables; unset or
         * another value compares sizes. */
        pngThreshold = getenv("TERMAGE_KITTY_GRAPHICS_PNG_THRESHOLD");

        if (pngThreshold == NULL || pngThreshold[0] != '0' ||
            pngThreshold[1] != '\0')
        {
            if (!Buffer_InitLimited(&pngBuffer, 0U,
                                    TERMAGE_WRITER_MAX_PACKET_BYTES))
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
    }

    imageId = KittyGraphics_FindOrAllocateId(context, image, &idIsNew);
    if (imageId == 0U)
    {
        status = TERMAGE_STATUS_PROTOCOL;
        goto cleanup;
    }

    previousImageId = image->kittyGraphicsId;
    unicodePlaceholders = context->tmuxWrap;

    if (payloadLen > SIZE_MAX - 256U)
    {
        status = TERMAGE_STATUS_OUT_OF_MEMORY;
        goto cleanup;
    }

    {
        size_t initialCapacity = 256U;

        if (!useFile && payloadLen < (size_t)TERMAGE_WRITER_MAX_PACKET_BYTES -
                              256U)
        {
            initialCapacity = payloadLen + 256U;
        }

        if (!Buffer_InitLimited(&stream, initialCapacity,
                                TERMAGE_WRITER_MAX_PACKET_BYTES))
        {
            status = TERMAGE_STATUS_OUT_OF_MEMORY;
            goto cleanup;
        }
    }

    streamReady = true;

    if (useFile)
    {
        status = KittyGraphics_TransmitFile(
            &stream, absolutePath, imageId, &placeOut, placement,
            unicodePlaceholders, quiet);

        if (status != TERMAGE_STATUS_OK)
        {
            /* The file path is only an optimization.  A path race, an
             * unrepresentable path, or a terminal-specific file failure must
             * never make a valid image draw fail: send the retained PNG. */
            Buffer_Clear(&stream);
            useFile = false;
            status = KittyGraphics_TransmitChunked(
                &stream, payload, payloadLen, format, transmitW, transmitH,
                imageId, &placeOut, placement, unicodePlaceholders, quiet);
        }
    }
    else
    {
        status = KittyGraphics_TransmitChunked(
            &stream, payload, payloadLen, format, transmitW, transmitH, imageId,
            &placeOut, placement, unicodePlaceholders, quiet);
    }

    if (status != TERMAGE_STATUS_OK)
    {
        goto cleanup;
    }

    if (unicodePlaceholders)
    {
        status = KittyGraphics_EmitPlaceholders(&stream, &placeOut, imageId);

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
    /* Reserve the id only after the complete command has been built, but
     * before buffering it, so an allocation failure cannot leave an
     * untracked terminal id behind. */
    if (idIsNew)
    {
        status = Context_KittyGraphics_RegisterId(context, imageId, image);

        if (status != TERMAGE_STATUS_OK)
        {
            goto cleanup;
        }
    }

    status = Context_Emit(context, stream.data, stream.count);

    if (status == TERMAGE_STATUS_OK)
    {
        image->kittyGraphicsId = imageId;
    }
    else if (idIsNew)
    {
        Context_KittyGraphics_UnregisterId(context, imageId);
        image->kittyGraphicsId = previousImageId;
    }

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

termage_status KittyGraphics_DestroyImage(Context *context, Image *image)
{
    Buffer command;
    char control[64];
    int length;
    uint32_t imageId;
    termage_status status;

    if (context == NULL || image == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    imageId = Context_KittyGraphics_FindImageId(context, image);

    if (imageId == 0U)
    {
        image->kittyGraphicsId = 0U;
        return TERMAGE_STATUS_OK;
    }

    length = snprintf(control, sizeof control, "a=d,d=i,i=%u,q=%d", imageId,
                      KittyGraphics_QuietMode());

    if (length < 0 || (size_t)length >= sizeof control)
    {
        return TERMAGE_STATUS_ENCODE;
    }

    if (!Buffer_Init(&command, 96U))
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    if (!KittyGraphics_WriteCommand(&command, control, NULL, 0U))
    {
        Buffer_Destroy(&command);
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    status = Context_Emit(context, command.data, command.count);
    Buffer_Destroy(&command);

    if (status == TERMAGE_STATUS_OK)
    {
        status = Writer_FlushSession(context);
    }

    if (status == TERMAGE_STATUS_OK)
    {
        Context_KittyGraphics_UnregisterId(context, imageId);
        image->kittyGraphicsId = 0U;
    }

    return status;
}

static termage_status KittyGraphics_ClearScreen(Context *context)
{
    termage_status status;

    if (context == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    /* Do not use Kitty's global d=a command here: another context (or another
     * application) may have live images in the same terminal. */
    status = KittyGraphics_DeleteAll(context);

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
    const KittyGraphicsLiveId *entry;

    if (context == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (context->kittyGraphicsLiveIds == NULL)
    {
        return TERMAGE_STATUS_OK;
    }

    quiet = KittyGraphics_QuietMode();

    if (!Buffer_Init(&cmd, 64U))
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    status = TERMAGE_STATUS_OK;

    for (entry = context->kittyGraphicsLiveIds; entry != NULL;
         entry = entry->nextContext)
    {
        char control[64];
        int length = snprintf(control, sizeof control,
                              "a=d,d=i,i=%u,q=%d", entry->id, quiet);

        if (length < 0 || (size_t)length >= sizeof control)
        {
            status = TERMAGE_STATUS_ENCODE;
            break;
        }

        if (!KittyGraphics_WriteCommand(&cmd, control, NULL, 0U))
        {
            status = TERMAGE_STATUS_OUT_OF_MEMORY;
            break;
        }
    }

    if (status == TERMAGE_STATUS_OK)
    {
        status = Context_Emit(context, cmd.data, cmd.count);

        if (status == TERMAGE_STATUS_OK)
        {
            Context_KittyGraphics_ClearIds(context);
        }
    }

    Buffer_Destroy(&cmd);

    return status;
}

static const BackendVTable s_kittyGraphicsVTable = {
    TERMAGE_PROTOCOL_KITTY_GRAPHICS,
    KittyGraphics_Draw,
    KittyGraphics_ClearScreen,
    KittyGraphics_ClearRegion,
    KittyGraphics_DeleteAll,
    /* basic, anim, partial, file, sixel, iterm2, multipart, truecolor, sync,
     * composition, placementIds, sharedMemory, zlib */
    {true, true, true, true, false, false, false, true, false, true, true,
     false, true},
    NULL,
    NULL
};

const BackendVTable *KittyGraphics_GetVTable(void)
{
    return &s_kittyGraphicsVTable;
}
