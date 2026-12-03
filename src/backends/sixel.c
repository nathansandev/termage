#if !defined(_POSIX_C_SOURCE) && !defined(_GNU_SOURCE) && !defined(_DEFAULT_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "core.h"
#include "detect/probe.h"
#include "detect/resp_parser.h"
#include "detect/termios_util.h"
#include "geometry.h"
#include "quantize.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

/* SIXEL graphics backend.
 *
 * DCS opener is ESC P 0 ; 1 q
 *   P1=0  default pixel aspect
 *   P2=1  retained for xterm-family compatibility (0-bits keep cell color).
 *         Konsole ignores P2; it is not a gray-bar fix.
 *
 * Band alignment (Konsole gray-line fix):
 *   SIXEL encodes pixels in 6-row bands. Konsole expands a short final band
 *   to six rows and initializes unwritten pixels to palette index 0, which
 *   often appears as a gray bar under the image. termage therefore emits
 *   only complete six-row bands. Aspect-preserving placements round content
 *   down and scale into that box. No background/black pad rows are appended.
 *
 *   Tiny placements (requested height 1..5): one full band (height 6) of
 *   scaled content is emitted so every band row is real pixels. Width stays
 *   within the placement bound (slight vertical stretch is preferred over a
 *   black strip or a gray Konsole fill).
 *
 *   For an explicit stretched box, reducing width or height exposes the
 *   terminal background. Render its full width/height, then repeat the last
 *   palette row to complete the final band. This can extend by at most five
 *   pixels below the requested box; callers placing adjacent graphics need a
 *   gutter. Near resource limits, use the historical down-aligned path.
 *   Other placements retain proportional down-alignment within their bounds.
 *
 *   Declared raster H always equals the encoded pixel buffer height and is
 *   divisible by 6; scroll/cursor compensation uses that same height.
 *
 * Full sixel payload is assembled in a local Buffer and emitted only once
 * complete, so a mid-encode failure never leaves a partial DCS on the wire.
 *
 * k_sixelBandRows is static const (not C23 constexpr) so the amalgamation and
 * cgo C17 consumers compile the same source without a C23 requirement.
 */

/* SIXEL band height in pixels. */
static const uint32_t k_sixelBandRows = 6U;

/* Final raster height: multiple of k_sixelBandRows. Round down when
 * requested >= 6; for 1..5 use one full band of scaled content. */
static uint32_t Sixel_BandAlignHeight(uint32_t requestedHeight)
{
    if (requestedHeight == 0U)
    {
        return 0U;
    }

    if (requestedHeight < k_sixelBandRows)
    {
        return k_sixelBandRows;
    }

    return requestedHeight - (requestedHeight % k_sixelBandRows);
}

/* Width paired with Sixel_BandAlignHeight. Keeps placement width on tiny
 * upscale; otherwise scales proportionally and clamps to [1, placeW]. */
static uint32_t Sixel_BandAlignWidth(uint32_t requestedWidth, uint32_t requestedHeight,
                                     uint32_t alignedHeight)
{
    uint64_t scaled;

    if (requestedWidth == 0U || requestedHeight == 0U || alignedHeight == 0U)
    {
        return 0U;
    }

    if (alignedHeight == requestedHeight)
    {
        return requestedWidth;
    }

    if (alignedHeight > requestedHeight)
    {
        /* Tiny image: height grew to one band; stay within place width. */
        return requestedWidth;
    }

    scaled = ((uint64_t)requestedWidth * (uint64_t)alignedHeight + (uint64_t)requestedHeight / 2U)
             / (uint64_t)requestedHeight;

    if (scaled == 0U)
    {
        return 1U;
    }

    if (scaled > (uint64_t)requestedWidth)
    {
        return requestedWidth;
    }

    return (uint32_t)scaled;
}

/* The absolute screen-cell origin is not part of Place_Input. For an exact
 * stretched cell span, ceil(cols * windowPixels / gridCols) covers every
 * possible phase; relative to the phase-zero span this adds at most one pixel.
 * Keep the phase-zero width if geometry is inconsistent or the safe width
 * would exceed image limits. */
static uint32_t Sixel_ConservativeGridWidth(const Context *context, uint32_t cellCols,
                                            uint32_t requestedWidth, uint32_t height)
{
    uint64_t numerator;
    uint64_t safeWidth;

    if (context == NULL || cellCols == 0U || context->windowPixelWidth == 0U
        || context->windowGridCols == 0U)
    {
        return requestedWidth;
    }

    numerator = (uint64_t)cellCols * context->windowPixelWidth;
    safeWidth =
        numerator / context->windowGridCols + (numerator % context->windowGridCols != 0U ? 1U : 0U);
    if (safeWidth <= requestedWidth || safeWidth - requestedWidth > 1U
        || safeWidth > TERMAGE_MAX_IMAGE_DIMENSION || safeWidth * height > TERMAGE_MAX_IMAGE_PIXELS)
    {
        return requestedWidth;
    }

    return (uint32_t)safeWidth;
}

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
            if (!Buffer_AppendByte(buffer, (uint8_t)'!') || !Buffer_AppendU32(buffer, n)
                || !Buffer_AppendByte(buffer, ch))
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

static termage_status Sixel_AppendSixelLine(Buffer *buffer, const uint8_t *codes, uint32_t width)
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

static termage_status Sixel_EncodeGraphics(Buffer *buffer, const QuantizeResult *q, uint32_t width,
                                           uint32_t height, uint8_t *line)
{
    termage_status status;
    int i;
    uint32_t bandY;
    if (buffer == NULL || q == NULL || q->indices == NULL || width == 0U || height == 0U
        || line == NULL || (height % k_sixelBandRows) != 0U)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    /* DCS opener: ESC P 0 ; 1 q, see file comment (P2 is not a Konsole fix). */
    if (!Buffer_AppendCString(buffer, "\x1bP0;1q"))
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    /* Raster attributes: " 1 ; 1 ; W ; H  (spaces as required by tests). */
    if (!Buffer_AppendCString(buffer, "\" 1 ; 1 ; ") || !Buffer_AppendU32(buffer, width)
        || !Buffer_AppendCString(buffer, " ; ") || !Buffer_AppendU32(buffer, height))
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    /* Palette registration: #i;2;R;G;B with R/G/B in 0..100 percent. */
    for (i = 0; i < q->paletteCount; ++i)
    {
        if (!Buffer_AppendByte(buffer, (uint8_t)'#') || !Buffer_AppendU32(buffer, (uint32_t)i)
            || !Buffer_AppendCString(buffer, ";2;")
            || !Buffer_AppendU32(buffer, Sixel_RgbToPercent(q->palette[i][0]))
            || !Buffer_AppendByte(buffer, (uint8_t)';')
            || !Buffer_AppendU32(buffer, Sixel_RgbToPercent(q->palette[i][1]))
            || !Buffer_AppendByte(buffer, (uint8_t)';')
            || !Buffer_AppendU32(buffer, Sixel_RgbToPercent(q->palette[i][2])))
        {
            return TERMAGE_STATUS_OUT_OF_MEMORY;
        }
    }

    /* Caller must pass a height divisible by k_sixelBandRows so every band
     * is fully written (no Konsole palette-0 fill of unwritten rows). */
    for (bandY = 0U; bandY < height; bandY += k_sixelBandRows)
    {
        bool emittedColor = false;

        for (i = 0; i < q->paletteCount; ++i)
        {
            bool anySet = false;
            uint32_t x;
            uint32_t bit;

            for (x = 0U; x < width; ++x)
            {
                uint8_t mask = 0;

                for (bit = 0U; bit < k_sixelBandRows; ++bit)
                {
                    size_t idx = ((size_t)(bandY + bit) * (size_t)width) + (size_t)x;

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
                    return TERMAGE_STATUS_OUT_OF_MEMORY;
                }
            }

            emittedColor = true;

            if (!Buffer_AppendByte(buffer, (uint8_t)'#') || !Buffer_AppendU32(buffer, (uint32_t)i))
            {
                return TERMAGE_STATUS_OUT_OF_MEMORY;
            }

            status = Sixel_AppendSixelLine(buffer, line, width);

            if (status != TERMAGE_STATUS_OK)
            {
                return status;
            }
        }

        (void)emittedColor;

        /* LF only between bands, not after the final band. A trailing '-'
         * advances an empty 6px band and shows as a gray bar on Konsole. */
        if (bandY + k_sixelBandRows < height)
        {
            if (!Buffer_AppendByte(buffer, (uint8_t)'-'))
            {
                return TERMAGE_STATUS_OUT_OF_MEMORY;
            }
        }
    }

    /* ST: ESC \ */
    if (!Buffer_AppendCString(buffer, "\x1b\\"))
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    return TERMAGE_STATUS_OK;
}

static termage_status Sixel_EncodeGraphicsAlloc(Buffer *buffer, const QuantizeResult *q,
                                                uint32_t width, uint32_t height)
{
    uint8_t *line;
    termage_status status;

    if (width == 0U)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    line = malloc((size_t)width);

    if (line == NULL)
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    status = Sixel_EncodeGraphics(buffer, q, width, height, line);
    free(line);
    return status;
}

/* SIXEL scrolling is terminal-specific.  In particular, a multiplexer can
 * scroll the text viewport while a non-scrolling SIXEL implementation leaves
 * the cursor at the top of the graphic.  Do not guess from TERM alone: the
 * optional adjustment is used only for a real tty, with a direct fd sink, and
 * after a successful cursor query.  A callback, pipe, file, silent context,
 * query timeout, or unknown grid therefore keeps the historical byte stream
 * unchanged. */
static bool Sixel_IsScroller(void)
{
    const char *term = getenv("TERM");
    const char *tmux = getenv("TMUX");
    const char *sty = getenv("STY");

    if ((tmux != NULL && tmux[0] != '\0') || (sty != NULL && sty[0] != '\0'))
    {
        return true;
    }

    return term != NULL && (strncmp(term, "screen", 6u) == 0 || strncmp(term, "tmux", 4u) == 0);
}

static int Sixel_RemainingMs(const struct timespec *now, const struct timespec *deadline)
{
    int64_t seconds;
    int64_t nanoseconds;
    int64_t milliseconds;

    if (now->tv_sec > deadline->tv_sec
        || (now->tv_sec == deadline->tv_sec && now->tv_nsec >= deadline->tv_nsec))
    {
        return 0;
    }

    seconds = (int64_t)(deadline->tv_sec - now->tv_sec);
    nanoseconds = (int64_t)(deadline->tv_nsec - now->tv_nsec);

    if (nanoseconds < 0)
    {
        seconds -= 1;
        nanoseconds += 1000000000LL;
    }

    milliseconds = seconds * 1000LL + nanoseconds / 1000000LL;
    return milliseconds > 50LL ? 50 : (int)milliseconds;
}

static bool Sixel_WriteQuery(int fd)
{
    static const char query[] = "\x1b[6n";
    size_t offset = 0u;

    while (offset < sizeof query - 1u)
    {
        ssize_t written = write(fd, query + offset, (sizeof query - 1u) - offset);

        if (written > 0)
        {
            offset += (size_t)written;
        }
        else if (written < 0 && errno == EINTR)
        {
            continue;
        }
        else
        {
            return false;
        }
    }

    return true;
}

static int Sixel_OpenQueryFd(const Context *context)
{
    int flags;
    int accessMode;
    int queryFd;
    char writeTty[PATH_MAX];
    char queryTty[PATH_MAX];

    if (context == NULL || context->writeFn != NULL || context->writeFd < 0
        || isatty(context->writeFd) == 0)
    {
        return -1;
    }

    flags = fcntl(context->writeFd, F_GETFL);

    if (flags < 0)
    {
        return -1;
    }

    accessMode = flags & O_ACCMODE;

    if (accessMode == O_RDWR)
    {
        /* A read/write fd is the preferred path.  This is also the only path
         * available to embedders using a pty without a controlling terminal. */
        return context->writeFd;
    }

    /* stdout is commonly O_WRONLY even when it names the controlling tty.
     * Query through /dev/tty only when it resolves to the exact same tty; a
     * different controlling terminal must never receive a cursor query. */
    queryFd = open("/dev/tty", O_RDWR | O_NOCTTY);

    if (queryFd < 0 || isatty(queryFd) == 0)
    {
        if (queryFd >= 0)
        {
            (void)close(queryFd);
        }

        return -1;
    }

    if (ttyname_r(context->writeFd, writeTty, sizeof writeTty) != 0
        || ttyname_r(queryFd, queryTty, sizeof queryTty) != 0 || strcmp(writeTty, queryTty) != 0)
    {
        (void)close(queryFd);
        return -1;
    }

    return queryFd;
}

static bool Sixel_QueryCursor(Context *context, uint32_t *rowOut, uint32_t *colOut)
{
    RespParser *parser;
    TermiosSaved saved;
    struct timespec start;
    struct timespec deadline;
    int originalFlags;
    int queryFd = -1;
    bool flagsChanged = false;
    bool closeQueryFd = false;
    bool found = false;

    if (context == NULL || rowOut == NULL || colOut == NULL || context->emitBuffer.count != 0u)
    {
        return false;
    }

    queryFd = Sixel_OpenQueryFd(context);

    if (queryFd < 0)
    {
        return false;
    }

    closeQueryFd = queryFd != context->writeFd;

    parser = context->sixelParser;

    if (parser == NULL)
    {
        parser = malloc(sizeof *parser);

        if (parser == NULL || !RespParser_Init(parser))
        {
            free(parser);

            if (closeQueryFd)
            {
                (void)close(queryFd);
            }

            return false;
        }

        context->sixelParser = parser;
    }
    else if (!RespParser_Init(parser))
    {
        if (closeQueryFd)
        {
            (void)close(queryFd);
        }
        return false;
    }

    if (!Termios_SaveRaw(queryFd, &saved))
    {
        if (closeQueryFd)
        {
            (void)close(queryFd);
        }
        return false;
    }

    originalFlags = fcntl(queryFd, F_GETFL);

    if (originalFlags < 0
        || ((originalFlags & O_NONBLOCK) == 0
            && fcntl(queryFd, F_SETFL, originalFlags | O_NONBLOCK) != 0))
    {
        Termios_Restore(queryFd, &saved);
        if (closeQueryFd)
        {
            (void)close(queryFd);
        }
        return false;
    }

    flagsChanged = (originalFlags & O_NONBLOCK) == 0;

    if (!Sixel_WriteQuery(queryFd) || clock_gettime(CLOCK_MONOTONIC, &start) != 0)
    {
        goto done;
    }

    deadline = start;
    deadline.tv_nsec += 50000000L;

    if (deadline.tv_nsec >= 1000000000L)
    {
        deadline.tv_sec += 1;
        deadline.tv_nsec -= 1000000000L;
    }

    for (;;)
    {
        struct timespec now;
        struct pollfd pollFd;
        int timeout;

        if (clock_gettime(CLOCK_MONOTONIC, &now) != 0)
        {
            break;
        }

        timeout = Sixel_RemainingMs(&now, &deadline);

        if (timeout == 0)
        {
            break;
        }

        pollFd.fd = queryFd;
        pollFd.events = POLLIN;
        pollFd.revents = 0;

        if (poll(&pollFd, 1u, timeout) < 0)
        {
            if (errno == EINTR)
            {
                continue;
            }
            break;
        }

        if ((pollFd.revents & (POLLIN | POLLHUP | POLLERR)) == 0)
        {
            continue;
        }

        for (;;)
        {
            uint8_t bytes[256];
            ssize_t count = read(queryFd, bytes, sizeof bytes);
            ssize_t index;

            if (count < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
            {
                break;
            }

            if (count <= 0)
            {
                break;
            }

            for (index = 0; index < count; ++index)
            {
                RespEvent event;

                RespParser_Feed(parser, bytes[index]);

                while (RespParser_Poll(parser, &event))
                {
                    if (event.kind == RespEvent_CursorReport)
                    {
                        *rowOut = event.a;
                        *colOut = event.b;
                        found = true;
                    }
                    else if (event.kind == RespEvent_Passthrough
                             && !Buffer_AppendByte(&context->probePassthrough, event.byte))
                    {
                        found = false;
                    }
                }
            }

            if (found)
            {
                goto done;
            }
        }

        if (found)
        {
            break;
        }
    }

done:
    RespParser_Finish(parser);

    {
        RespEvent event;

        while (RespParser_Poll(parser, &event))
        {
            if (event.kind == RespEvent_CursorReport)
            {
                *rowOut = event.a;
                *colOut = event.b;
                found = true;
            }
            else if (event.kind == RespEvent_Passthrough)
            {
                (void)Buffer_AppendByte(&context->probePassthrough, event.byte);
            }
        }
    }

    if (flagsChanged)
    {
        (void)fcntl(queryFd, F_SETFL, originalFlags);
    }

    Termios_Restore(queryFd, &saved);
    if (closeQueryFd)
    {
        (void)close(queryFd);
    }
    return found;
}

static uint32_t Sixel_QueryGridRows(const Context *context)
{
    struct winsize size;

    if (context == NULL)
    {
        return 0u;
    }

    memset(&size, 0, sizeof size);

    if (context->writeFd >= 0 && ioctl(context->writeFd, TIOCGWINSZ, &size) == 0 && size.ws_row > 0)
    {
        return (uint32_t)size.ws_row;
    }

    if ((context->probeResolvedMask & PROBE_RESOLVED_GRID) != 0 && context->metrics.grid_rows > 0u)
    {
        return context->metrics.grid_rows;
    }

    return 0u;
}

static void Sixel_SelectPolicy(const Context *context, int *paletteLimit, bool *dither)
{
    int policy;

    policy = context->sixelPolicy;

    if (policy == SixelPolicy_Auto)
    {
        policy = context->sixelDither != 0 ? SixelPolicy_Quality : SixelPolicy_Fast;
    }

    if (policy == SixelPolicy_Balanced)
    {
        *paletteLimit = 128;
        *dither = true;
    }
    else if (policy == SixelPolicy_Quality)
    {
        *paletteLimit = 256;
        *dither = true;
    }
    else
    {
        *paletteLimit = 32;
        *dither = false;
    }
}

static void Sixel_DestroyWorkspace(Context *context)
{
    if (context == NULL)
    {
        return;
    }

    Buffer_Destroy(&context->sixelScaled);
    Buffer_Destroy(&context->sixelIndices);
    Buffer_Destroy(&context->sixelPayload);
    Buffer_Destroy(&context->sixelPrefix);
    Buffer_Destroy(&context->sixelLine);
    QuantizeWorkspace_Destroy(&context->sixelQuantizer);
    memset(&context->sixelQuant, 0, sizeof context->sixelQuant);
    context->sixelTargetWidth = 0U;
    context->sixelTargetHeight = 0U;
    context->sixelContentHeight = 0U;
    context->sixelSessionPrepared = false;
}

static termage_status Sixel_InitWorkspace(Context *context)
{
    uint32_t targetHeight;
    uint32_t targetWidth;
    uint32_t contentHeight;
    uint64_t pixelCount;
    uint64_t scaledBytes;

    if (context == NULL || !context->rendererTargetValid || context->rendererTargetPixelWidth == 0U
        || context->rendererTargetPixelHeight == 0U)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    targetHeight = Sixel_BandAlignHeight(context->rendererTargetPixelHeight);
    contentHeight = targetHeight;
    targetWidth = Sixel_BandAlignWidth(context->rendererTargetPixelWidth,
                                       context->rendererTargetPixelHeight, targetHeight);
    if (context->rendererTargetExactStretch)
    {
        uint64_t roundedHeight =
            ((uint64_t)context->rendererTargetPixelHeight + k_sixelBandRows - 1U) / k_sixelBandRows
            * k_sixelBandRows;
        uint32_t safeWidth = Sixel_ConservativeGridWidth(
            context, context->rendererTargetCellCols, context->rendererTargetPixelWidth,
            (uint32_t)(roundedHeight <= UINT32_MAX ? roundedHeight : UINT32_MAX));

        if (roundedHeight <= TERMAGE_MAX_IMAGE_DIMENSION
            && (uint64_t)safeWidth * roundedHeight <= TERMAGE_MAX_IMAGE_PIXELS)
        {
            targetWidth = safeWidth;
            targetHeight = (uint32_t)roundedHeight;
            contentHeight = context->rendererTargetPixelHeight;
        }
    }
    pixelCount = (uint64_t)targetWidth * (uint64_t)targetHeight;
    if (pixelCount > UINT64_MAX / 4ULL)
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    scaledBytes = pixelCount * 4ULL;

    if (targetWidth == 0U || targetHeight == 0U || pixelCount > SIZE_MAX
        || pixelCount > TERMAGE_MAX_IMAGE_PIXELS || scaledBytes > SIZE_MAX)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    Sixel_DestroyWorkspace(context);

    if (!Buffer_InitLimited(&context->sixelScaled, (size_t)scaledBytes,
                            TERMAGE_MAX_PNG_UNCOMPRESSED_BYTES)
        || !Buffer_InitLimited(&context->sixelIndices, (size_t)pixelCount, TERMAGE_MAX_IMAGE_PIXELS)
        || !Buffer_InitLimited(&context->sixelPayload, 4096U, TERMAGE_WRITER_MAX_PACKET_BYTES)
        || !Buffer_InitLimited(&context->sixelPrefix, 64U, TERMAGE_WRITER_MAX_PACKET_BYTES)
        || !Buffer_InitLimited(&context->sixelLine, (size_t)targetWidth,
                               TERMAGE_MAX_IMAGE_DIMENSION))
    {
        Sixel_DestroyWorkspace(context);
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    context->sixelTargetWidth = targetWidth;
    context->sixelTargetHeight = targetHeight;
    context->sixelContentHeight = contentHeight;
    context->sixelSessionPrepared = true;
    context->sixelFrameCount = 0U;
    context->sixelLastOutputBytes = 0U;
    context->sixelLastPaletteCount = 0;
    return TERMAGE_STATUS_OK;
}

termage_status Sixel_PrepareSession(Context *context)
{
    if (context == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    Sixel_StopSession(context);

    {
        termage_status workspaceStatus = Sixel_InitWorkspace(context);

        if (workspaceStatus != TERMAGE_STATUS_OK)
        {
            return workspaceStatus;
        }
    }

    context->sixelCursorValid = false;
    context->sixelCursorRow = 0u;
    context->sixelCursorCol = 0u;
    context->sixelGridRows = Sixel_QueryGridRows(context);
    context->sixelCompensationApplied = false;

    /* The query is deliberately performed once, before the session's cursor
     * save marker and before any synchronized region can be opened. Frame
     * submission uses this prepared geometry and never reads the input tty. */
    if (Sixel_IsScroller() && context->sixelGridRows > 0u
        && Sixel_QueryCursor(context, &context->sixelCursorRow, &context->sixelCursorCol))
    {
        context->sixelCursorValid = true;
    }

    return TERMAGE_STATUS_OK;
}

void Sixel_StopSession(Context *context)
{
    if (context == NULL)
    {
        return;
    }

    Sixel_DestroyWorkspace(context);
    context->sixelCursorValid = false;
    context->sixelCursorRow = 0u;
    context->sixelCursorCol = 0u;
    context->sixelGridRows = 0u;
    context->sixelCompensationApplied = false;
}

static termage_status Sixel_AppendScrollCompensation(Buffer *buffer, uint32_t cursorRow,
                                                     uint32_t cursorCol, uint32_t imageHeight,
                                                     uint32_t cellHeight, uint32_t gridRows)
{
    uint32_t imageRows;
    uint32_t scrollLines;
    uint32_t upLines;
    char sequence[64];
    int length;

    if (buffer == NULL || cursorRow == 0u || cursorCol == 0u || imageHeight == 0u
        || cellHeight == 0u || gridRows == 0u)
    {
        return TERMAGE_STATUS_OK;
    }

    imageRows = imageHeight / cellHeight + (imageHeight % cellHeight != 0u ? 1u : 0u);

    /* A graphic taller than the viewport cannot be made to fit safely.  Keep
     * the historical stream in that case rather than emitting a CUU that can
     * clamp at the wrong row or scroll the whole viewport. */
    if (imageRows > gridRows)
    {
        return TERMAGE_STATUS_OK;
    }

    if (cursorRow > gridRows - imageRows + 1u)
    {
        scrollLines = cursorRow - (gridRows - imageRows + 1u);
    }
    else
    {
        return TERMAGE_STATUS_OK;
    }

    upLines = imageRows - 1u;
    length = snprintf(sequence, sizeof sequence, "\x1b[%uE", scrollLines);

    if (length < 0 || (size_t)length >= sizeof sequence
        || !Buffer_Append(buffer, sequence, (size_t)length))
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    if (upLines != 0u)
    {
        length = snprintf(sequence, sizeof sequence, "\x1b[%uA", upLines);

        if (length < 0 || (size_t)length >= sizeof sequence
            || !Buffer_Append(buffer, sequence, (size_t)length))
        {
            return TERMAGE_STATUS_OUT_OF_MEMORY;
        }
    }

    if (cursorCol != 1u)
    {
        length = snprintf(sequence, sizeof sequence, "\x1b[%uG", cursorCol);

        if (length < 0 || (size_t)length >= sizeof sequence
            || !Buffer_Append(buffer, sequence, (size_t)length))
        {
            return TERMAGE_STATUS_OUT_OF_MEMORY;
        }
    }

    return TERMAGE_STATUS_OK;
}

static termage_status Sixel_DrawSession(Context *context, const Image *image)
{
    Image scaled;
    QuantizeResult *quant;
    uint32_t cellH;
    uint32_t cursorRow = 0u;
    uint32_t cursorCol = 0u;
    uint32_t gridRows = 0u;
    int paletteLimit;
    bool dither;
    bool haveCursor = false;
    Buffer *output;
    size_t pixelCount;
    termage_status status;

    if (context == NULL || image == NULL || !context->sixelSessionPrepared)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (!Termage_SizeMul((size_t)context->sixelTargetWidth, (size_t)context->sixelTargetHeight,
                         &pixelCount))
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    if (pixelCount == 0U || pixelCount > TERMAGE_MAX_IMAGE_PIXELS
        || pixelCount > context->sixelIndices.capacity || pixelCount > SIZE_MAX / 4U)
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    context->sixelScaled.count = pixelCount * 4U;
    status = Scale_BoxToBuffer(image, context->sixelTargetWidth, context->sixelContentHeight,
                               context->sixelScaled.data, context->sixelScaled.capacity);

    if (status != TERMAGE_STATUS_OK)
    {
        context->sixelScaled.count = 0U;
        return status;
    }

    memset(&scaled, 0, sizeof scaled);
    scaled.pixels = context->sixelScaled.data;
    scaled.width = context->sixelTargetWidth;
    scaled.height = context->sixelContentHeight;
    if (context->sixelTargetWidth > UINT32_MAX / 4U)
    {
        context->sixelScaled.count = 0U;
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    scaled.stride = context->sixelTargetWidth * 4U;
    Composite_OverBg(&scaled, context->backgroundRgba);

    quant = &context->sixelQuant;
    quant->indices = context->sixelIndices.data;
    context->sixelIndices.count = pixelCount;
    Sixel_SelectPolicy(context, &paletteLimit, &dither);
    status = Quantize_RgbaWithWorkspace(scaled.pixels, scaled.width, scaled.height, scaled.stride,
                                        dither, paletteLimit, &context->sixelQuantizer, quant);

    if (status != TERMAGE_STATUS_OK)
    {
        context->sixelIndices.count = 0U;
        return status;
    }

    if (context->sixelContentHeight < context->sixelTargetHeight)
    {
        uint32_t y;
        const uint8_t *lastRow =
            quant->indices + (size_t)(context->sixelContentHeight - 1U) * context->sixelTargetWidth;

        for (y = context->sixelContentHeight; y < context->sixelTargetHeight; ++y)
        {
            memcpy(quant->indices + (size_t)y * context->sixelTargetWidth, lastRow,
                   context->sixelTargetWidth);
        }
    }

    Buffer_Clear(&context->sixelPayload);
    status = Sixel_EncodeGraphics(&context->sixelPayload, quant, context->sixelTargetWidth,
                                  context->sixelTargetHeight, context->sixelLine.data);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    Buffer_Clear(&context->sixelPrefix);

    if (!context->sixelCompensationApplied)
    {
        context->sixelCompensationApplied = true;
        gridRows = context->sixelGridRows;
        cursorRow = context->sixelCursorRow;
        cursorCol = context->sixelCursorCol;
        haveCursor = context->sixelCursorValid;
    }

    if (haveCursor && gridRows > 0u)
    {
        cellH = context->metrics.cell_height_px;

        if (!context->metricsExact || cellH == 0U)
        {
            cellH = 16U;
        }

        status = Sixel_AppendScrollCompensation(&context->sixelPrefix, cursorRow, cursorCol,
                                                context->sixelTargetHeight, cellH, gridRows);

        if (status != TERMAGE_STATUS_OK)
        {
            return status;
        }
    }

    if (context->sixelPrefix.count != 0U)
    {
        if (!Buffer_Append(&context->sixelPrefix, context->sixelPayload.data,
                           context->sixelPayload.count))
        {
            return TERMAGE_STATUS_OUT_OF_MEMORY;
        }

        output = &context->sixelPrefix;
    }
    else
    {
        output = &context->sixelPayload;
    }

    status = Context_Emit(context, output->data, output->count);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    context->sixelFrameCount += 1U;
    context->sixelLastPaletteCount = quant->paletteCount;
    context->sixelLastOutputBytes = output->count;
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
    Buffer prefix;
    bool payloadInited = false;
    bool prefixInited = false;
    uint32_t cellW;
    uint32_t cellH;
    uint32_t rasterW;
    uint32_t rasterH;
    uint32_t contentH;
    bool padLastBand = false;
    size_t pixelCount;

    memset(&quant, 0, sizeof quant);
    memset(&payload, 0, sizeof payload);
    memset(&prefix, 0, sizeof prefix);

    if (context == NULL || image == NULL || placement == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (context->rendererSubmitting && context->sixelSessionPrepared)
    {
        return Sixel_DrawSession(context, image);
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
    placeIn.windowPixelWidth = context->windowPixelWidth;
    placeIn.windowPixelHeight = context->windowPixelHeight;
    placeIn.windowGridCols = context->windowGridCols;
    placeIn.windowGridRows = context->windowGridRows;

    if (context->rendererSessionActive && context->rendererTargetValid)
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

    rasterH = Sixel_BandAlignHeight(placeOut.outHpx);
    rasterW = Sixel_BandAlignWidth(placeOut.outWpx, placeOut.outHpx, rasterH);
    contentH = rasterH;

    if (placement->cols != 0U && placement->rows != 0U && placement->preserve_aspect == 0)
    {
        uint64_t roundedH =
            ((uint64_t)placeOut.outHpx + k_sixelBandRows - 1U) / k_sixelBandRows * k_sixelBandRows;
        uint32_t safeWidth = Sixel_ConservativeGridWidth(context, placeOut.cellCols,
                                                         placeOut.outWpx, (uint32_t)roundedH);

        if (roundedH <= TERMAGE_MAX_IMAGE_DIMENSION
            && (uint64_t)safeWidth * roundedH <= TERMAGE_MAX_IMAGE_PIXELS)
        {
            rasterW = safeWidth;
            rasterH = (uint32_t)roundedH;
            contentH = placeOut.outHpx;
            padLastBand = rasterH != contentH;
        }
    }

    if (rasterW == 0U || rasterH == 0U)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    status = Scale_BoxTo(image, rasterW, contentH, &scaled);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    Composite_OverBg(scaled, context->backgroundRgba);

    if (!Termage_SizeMul((size_t)rasterW, (size_t)rasterH, &pixelCount) || pixelCount == 0U
        || pixelCount > TERMAGE_MAX_IMAGE_PIXELS)
    {
        Image_Destroy(scaled);
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }
    indices = malloc(pixelCount);

    if (indices == NULL)
    {
        Image_Destroy(scaled);
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    quant.indices = indices;
    status = Quantize_Rgba(scaled->pixels, scaled->width, scaled->height, scaled->stride,
                           context->sixelDither != 0, &quant);

    if (status != TERMAGE_STATUS_OK)
    {
        free(indices);
        Image_Destroy(scaled);
        return status;
    }

    if (padLastBand)
    {
        uint32_t y;
        const uint8_t *lastRow = indices + (size_t)(contentH - 1U) * (size_t)rasterW;

        for (y = contentH; y < rasterH; ++y)
        {
            memcpy(indices + (size_t)y * (size_t)rasterW, lastRow, (size_t)rasterW);
        }
    }

    if (!Buffer_InitLimited(&payload, 4096U, TERMAGE_WRITER_MAX_PACKET_BYTES))
    {
        free(indices);
        Image_Destroy(scaled);
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    payloadInited = true;

    /* SIXEL starts at the terminal's current cursor. Placement coordinates
     * are a sizing/alignment result, not screen coordinates; an absolute CUP
     * here would overwrite the caller's existing text or scrollback. */
    status = Sixel_EncodeGraphicsAlloc(&payload, &quant, rasterW, rasterH);

    if (status != TERMAGE_STATUS_OK)
    {
        goto fail;
    }

    {
        uint32_t cursorRow = 0u;
        uint32_t cursorCol = 0u;
        uint32_t gridRows = 0u;
        bool haveCursor = false;

        if (context->rendererSubmitting)
        {
            /* Each frame restores the same session origin. Scroll
             * compensation is therefore a session-origin operation, not a
             * per-frame operation; repeating it would move later frames. */
            if (!context->sixelCompensationApplied)
            {
                context->sixelCompensationApplied = true;
                gridRows = context->sixelGridRows;
                cursorRow = context->sixelCursorRow;
                cursorCol = context->sixelCursorCol;
                haveCursor = context->sixelCursorValid;
            }
        }
        else if (Sixel_IsScroller())
        {
            gridRows = Sixel_QueryGridRows(context);
            haveCursor = gridRows > 0u && Sixel_QueryCursor(context, &cursorRow, &cursorCol);
        }

        if (haveCursor && gridRows > 0u)
        {
            /* CNL scrolls only the excess lines, then CUU returns the cursor
             * to the top row that can contain the complete image. Build the
             * prefix separately: it must precede, not follow, the graphic. */
            if (!Buffer_InitLimited(&prefix, 64U, TERMAGE_WRITER_MAX_PACKET_BYTES))
            {
                status = TERMAGE_STATUS_OUT_OF_MEMORY;
                goto fail;
            }

            prefixInited = true;
            status = Sixel_AppendScrollCompensation(&prefix, cursorRow, cursorCol, rasterH, cellH,
                                                    gridRows);

            if (status != TERMAGE_STATUS_OK)
            {
                goto fail;
            }

            if (prefix.count != 0u)
            {
                if (!Buffer_Append(&prefix, payload.data, payload.count))
                {
                    status = TERMAGE_STATUS_OUT_OF_MEMORY;
                    goto fail;
                }

                Buffer_Destroy(&payload);
                payload = prefix;
                memset(&prefix, 0, sizeof prefix);
                prefixInited = false;
            }
            else
            {
                Buffer_Destroy(&prefix);
                prefixInited = false;
            }
        }
    }

    /* Single emit of the complete payload, no partial sixel on failure. */
    status = Context_Emit(context, payload.data, payload.count);

    Buffer_Destroy(&payload);
    free(indices);
    Image_Destroy(scaled);
    return status;

fail:
    if (prefixInited)
    {
        Buffer_Destroy(&prefix);
    }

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

static termage_status Sixel_EmitCUP(Context *context, uint32_t row, uint32_t col)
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

static termage_status Sixel_ClearRegion(Context *context, uint32_t col, uint32_t row, uint32_t cols,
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

static const BackendVTable s_sixelVTable = {TERMAGE_PROTOCOL_SIXEL,
                                            Sixel_Draw,
                                            Sixel_ClearScreen,
                                            Sixel_ClearRegion,
                                            Sixel_DeleteAll,
                                            {false, false, false, false, true, false, false, false,
                                             false, false, false, false, false, false},
                                            Sixel_PrepareSession,
                                            Sixel_StopSession};

const BackendVTable *Sixel_GetVTable(void)
{
    return &s_sixelVTable;
}
