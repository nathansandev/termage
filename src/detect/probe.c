#define _POSIX_C_SOURCE 200809L

#include "detect/probe.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static const char k_kittyGraphicsQuery[] =
    "\x1b_Gi=31,s=1,v=1,a=q,t=d,f=24;AAAA\x1b\\";
/* After still-image a=q OK: quiet 1x1 base image, then a=f frame that expects
 * a Gi=31 reply. Same image id as the still-image query (31). */
static const char k_kittyAnimCreate[] =
    "\x1b_Gi=31,s=1,v=1,a=T,t=d,f=24,q=2;AAAA\x1b\\";
static const char k_kittyAnimFrame[] =
    "\x1b_Gi=31,s=1,v=1,a=f,t=d,f=24;AAAA\x1b\\";
static const char k_kittyAnimCleanup[] = "\x1b_Ga=d,d=i,i=31,q=2\x1b\\";
static const char k_da1Query[] = "\x1b[c";
static const char k_cellQuery[] = "\x1b[16t";
static const char k_gridQuery[] = "\x1b[18t";
static const char k_windowQuery[] = "\x1b[14t";
static const char k_xtgettcapQuery[] = "\x1bP+q544E\x1b\\";
static const char k_cursorQuery[] = "\x1b[6n";

/* After adaptive early-exit (DA1+cell with probeSkipKittyGraphicsWait), a short grace
 * window lets a late Kitty graphics/grid/window reply land and be consumed so it is not
 * left unread in the pty (which would echo as garbage after termios restore). */
static const int k_probeDrainGraceMs = 50;

static void Probe_SetDefaultMetrics(Context *ctx)
{
    ctx->metrics.cell_width_px = 8u;
    ctx->metrics.cell_height_px = 16u;
    ctx->metrics.grid_cols = 80u;
    ctx->metrics.grid_rows = 24u;
    ctx->metricsExact = false;
}

static bool Probe_AppendQuery(Context *ctx, const char *query);

static bool Probe_SendKittyAnimationProbe(Context *ctx)
{
    if (!Probe_AppendQuery(ctx, k_kittyAnimCreate) ||
        !Probe_AppendQuery(ctx, k_kittyAnimFrame))
    {
        return false;
    }

    return Context_Flush(ctx) == TERMAGE_STATUS_OK;
}

static void Probe_SendKittyAnimationCleanup(Context *ctx)
{
    if (Probe_AppendQuery(ctx, k_kittyAnimCleanup))
    {
        (void)Context_Flush(ctx);
    }
}

static void Probe_AbandonKittyAnimationWait(Context *ctx)
{
    if (ctx == NULL || ctx->probeKittyAnimWaiting == 0)
    {
        return;
    }

    /* Base image may already exist from a=T; delete quietly. Animation stays
     * unvalidated (conservative timeout / end-without-reply). */
    ctx->probeKittyAnimWaiting = 0;
    Probe_SendKittyAnimationCleanup(ctx);
}

static void Probe_ConsumeEvent(Context *ctx, const RespEvent *event)
{
    if (event->kind == RespEvent_KittyGraphics)
    {
        /* Same Gi=31; prefix for still-image and animation replies: the probe
         * phase (probeKittyAnimWaiting) selects which mask bit to set. */
        if (ctx->probeKittyAnimWaiting != 0)
        {
            ctx->probeResolvedMask |= PROBE_RESOLVED_KITTY_ANIMATION;
            ctx->probeKittyAnimWaiting = 0;
            Probe_SendKittyAnimationCleanup(ctx);
        }
        else if ((ctx->probeResolvedMask &
                  (PROBE_RESOLVED_KITTY_GRAPHICS |
                   PROBE_RESOLVED_KITTY_GRAPHICS_ERROR)) == 0)
        {
            ctx->probeResolvedMask |= PROBE_RESOLVED_KITTY_GRAPHICS;

            if (Probe_SendKittyAnimationProbe(ctx))
            {
                ctx->probeKittyAnimWaiting = 1;
            }
        }
    }
    else if (event->kind == RespEvent_KittyGraphicsError)
    {
        if (ctx->probeKittyAnimWaiting != 0)
        {
            ctx->probeResolvedMask |= PROBE_RESOLVED_KITTY_ANIMATION_ERROR;
            ctx->probeKittyAnimWaiting = 0;
            Probe_SendKittyAnimationCleanup(ctx);
        }
        else if ((ctx->probeResolvedMask &
                  (PROBE_RESOLVED_KITTY_GRAPHICS |
                   PROBE_RESOLVED_KITTY_GRAPHICS_ERROR)) == 0)
        {
            ctx->probeResolvedMask |= PROBE_RESOLVED_KITTY_GRAPHICS_ERROR;
        }
    }
    else if (event->kind == RespEvent_Da1)
    {
        /* No TERM pattern is treated as sixel evidence: terminals built
         * without sixel simply omit DA1 attribute 4. */
        if (event->sixel != 0)
        {
            ctx->probeResolvedMask |= PROBE_RESOLVED_SIXEL;
        }
    }
    else if (event->kind == RespEvent_CellSize)
    {
        ctx->metrics.cell_height_px = event->a;
        ctx->metrics.cell_width_px = event->b;
        ctx->metricsExact = true;
        ctx->probeResolvedMask |= PROBE_RESOLVED_CELL;
    }
    else if (event->kind == RespEvent_GridSize)
    {
        ctx->metrics.grid_rows = event->a;
        ctx->metrics.grid_cols = event->b;
        ctx->probeResolvedMask |= PROBE_RESOLVED_GRID;
    }
    else if (event->kind == RespEvent_WindowPx)
    {
        ctx->probeResolvedMask |= PROBE_RESOLVED_WINDOW;
    }
    else if (event->kind == RespEvent_Xtgettcap)
    {
        ctx->probeResolvedMask |= PROBE_RESOLVED_XTGETTCAP;
    }
    else if (event->kind == RespEvent_CursorReport)
    {
        ctx->probeResolvedMask |= PROBE_RESOLVED_CURSOR;
    }
}

static termage_status Probe_DrainParser(Context *ctx)
{
    RespEvent event;

    while (RespParser_Poll(ctx->probeParser, &event))
    {
        Probe_ConsumeEvent(ctx, &event);

        if (event.kind == RespEvent_Passthrough &&
            !Buffer_AppendByte(&ctx->probePassthrough, event.byte))
        {
            return TERMAGE_STATUS_OUT_OF_MEMORY;
        }
    }

    return TERMAGE_STATUS_OK;
}

static unsigned Probe_EffectiveQueryMask(const Context *ctx)
{
    if (ctx == NULL || ctx->probeQueryMask == 0)
    {
        return (unsigned)PROBE_QUERY_ALL;
    }

    return (unsigned)ctx->probeQueryMask;
}

bool Probe_IsComplete(const Context *ctx)
{
    bool haveKittyGraphics;
    bool haveCell;
    unsigned mask;

    if (ctx == NULL || ctx->probeParser == NULL)
    {
        return false;
    }

    /* Animation reply shares the still-image deadline; do not complete while
     * the a=f step is outstanding (timeout leaves animation unvalidated). */
    if (ctx->probeKittyAnimWaiting != 0)
    {
        return false;
    }

    mask = Probe_EffectiveQueryMask(ctx);

    /* Explicit masks are useful to host event loops and must compose.  The
     * XTGETTCAP reply is informational, however: terminals are allowed to
     * ignore it, so it must never hold a normal probe completion hostage.
     * Cursor and the protocol capability replies remain required when
     * explicitly requested. */
    if (ctx->probeQueryMask != 0)
    {
        /* When XTGETTCAP is the only requested capability, it is the
         * caller's requested result.  Alongside any normal probe event it is
         * merely an optional supplement. */
        if ((mask & ~(unsigned)PROBE_QUERY_XTGETTCAP) == 0u &&
            (ctx->probeResolvedMask & PROBE_RESOLVED_XTGETTCAP) == 0)
        {
            return false;
        }

        if ((mask & (unsigned)PROBE_QUERY_KITTY_GRAPHICS) != 0u &&
            (ctx->probeResolvedMask &
             (PROBE_RESOLVED_KITTY_GRAPHICS |
              PROBE_RESOLVED_KITTY_GRAPHICS_ERROR)) == 0)
        {
            return false;
        }

        if ((mask & (unsigned)PROBE_QUERY_DA1) != 0u &&
            !RespParser_Da1Seen(ctx->probeParser))
        {
            return false;
        }

        if ((mask & (unsigned)PROBE_QUERY_CELL) != 0u &&
            (ctx->probeResolvedMask & PROBE_RESOLVED_CELL) == 0)
        {
            return false;
        }

        if ((mask & (unsigned)PROBE_QUERY_GRID) != 0u &&
            (ctx->probeResolvedMask & PROBE_RESOLVED_GRID) == 0)
        {
            return false;
        }

        if ((mask & (unsigned)PROBE_QUERY_WINDOW) != 0u &&
            (ctx->probeResolvedMask & PROBE_RESOLVED_WINDOW) == 0)
        {
            return false;
        }

        if ((mask & (unsigned)PROBE_QUERY_CURSOR) != 0u &&
            (ctx->probeResolvedMask & PROBE_RESOLVED_CURSOR) == 0)
        {
            return false;
        }

        return true;
    }

    /* The environment rules Kitty graphics out: DA1 + cell size are enough
     * (adaptive early-exit).
     * A DA1 sixel attribute is itself positive protocol evidence, so do not
     * hold that result hostage to a terminal that does not answer the cell
     * query. The default metrics remain in force when cell data is absent. */
    if (ctx->probeSkipKittyGraphicsWait != 0)
    {
        haveCell = (ctx->probeResolvedMask & PROBE_RESOLVED_CELL) != 0;
        bool haveSixel =
            (ctx->probeResolvedMask & PROBE_RESOLVED_SIXEL) != 0;

        return RespParser_Da1Seen(ctx->probeParser) &&
               (haveCell || haveSixel);
    }

    /* Kitty graphics expected (full probe or Tier B Kitty graphics|DA1|cell):
     * need Kitty graphics +
     * cell + DA1. Do not early-exit on DA1+cell alone. */
    haveKittyGraphics =
        (ctx->probeResolvedMask &
         (PROBE_RESOLVED_KITTY_GRAPHICS |
          PROBE_RESOLVED_KITTY_GRAPHICS_ERROR)) != 0;
    haveCell = (ctx->probeResolvedMask & PROBE_RESOLVED_CELL) != 0;

    return haveKittyGraphics && haveCell &&
           RespParser_Da1Seen(ctx->probeParser);
}

static bool Probe_AppendQuery(Context *ctx, const char *query)
{
    return Context_Emit(ctx, query, strlen(query)) == TERMAGE_STATUS_OK;
}

static bool Probe_Clock(struct timespec *out)
{
    if (out == NULL)
    {
        return false;
    }

    return clock_gettime(CLOCK_MONOTONIC, out) == 0;
}

static struct timespec Probe_Deadline(const struct timespec *start,
                                      int timeoutMs)
{
    struct timespec deadline = *start;
    time_t seconds = (time_t)(timeoutMs / 1000);
    long nanoseconds = (long)(timeoutMs % 1000) * 1000000L;

    deadline.tv_sec += seconds;
    deadline.tv_nsec += nanoseconds;

    if (deadline.tv_nsec >= 1000000000L)
    {
        deadline.tv_sec += 1;
        deadline.tv_nsec -= 1000000000L;
    }

    return deadline;
}

static int Probe_RemainingMs(const struct timespec *now,
                             const struct timespec *deadline)
{
    int64_t seconds;
    int64_t nanoseconds;
    int64_t milliseconds;

    if (now->tv_sec > deadline->tv_sec ||
        (now->tv_sec == deadline->tv_sec &&
         now->tv_nsec >= deadline->tv_nsec))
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

    if (milliseconds > INT_MAX)
    {
        return INT_MAX;
    }

    return (int)milliseconds;
}

static bool Probe_BeforeDeadline(const struct timespec *now,
                                 const struct timespec *deadline)
{
    return now->tv_sec < deadline->tv_sec ||
           (now->tv_sec == deadline->tv_sec &&
            now->tv_nsec < deadline->tv_nsec);
}

static termage_status Probe_ReadAvailable(Context *ctx, int fd,
                                          const struct timespec *deadline,
                                          bool *sawEnd)
{
    uint8_t data[4096];

    *sawEnd = false;

    for (;;)
    {
        struct timespec now;

        if (!Probe_Clock(&now))
        {
            return TERMAGE_STATUS_IO;
        }

        if (!Probe_BeforeDeadline(&now, deadline))
        {
            return TERMAGE_STATUS_OK;
        }

        {
            ssize_t count = read(fd, data, sizeof data);

            if (count > 0)
            {
                size_t index;

                for (index = 0; index < (size_t)count; ++index)
                {
                    RespParser_Feed(ctx->probeParser, data[index]);

                    if (Probe_DrainParser(ctx) != TERMAGE_STATUS_OK)
                    {
                        return TERMAGE_STATUS_OUT_OF_MEMORY;
                    }
                }
                /* Keep reading while the kernel still has bytes so a completing
                 * chunk cannot leave a trailing reply unread in the same
                 * burst. The caller decides when to stop polling for more. */
                continue;
            }

            if (count == 0)
            {
                *sawEnd = true;
                return TERMAGE_STATUS_OK;
            }

            if (errno == EINTR)
            {
                continue;
            }

            if (errno == EAGAIN || errno == EWOULDBLOCK)
            {
                return TERMAGE_STATUS_OK;
            }

            return TERMAGE_STATUS_IO;
        }
    }
}

termage_status Probe_Begin(Context *ctx)
{
    RespParser *parser;
    termage_status status;

    if (ctx == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    Probe_Discard(ctx);
    Probe_SetDefaultMetrics(ctx);
    ctx->probeResolvedMask = 0;
    ctx->probeKittyAnimWaiting = 0;

    parser = malloc(sizeof *parser);

    if (parser == NULL)
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    if (!RespParser_Init(parser))
    {
        free(parser);
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    ctx->probeParser = parser;

    {
        unsigned mask = Probe_EffectiveQueryMask(ctx);

        if (((mask & (unsigned)PROBE_QUERY_KITTY_GRAPHICS) != 0u &&
             !Probe_AppendQuery(ctx, k_kittyGraphicsQuery)) ||
            ((mask & (unsigned)PROBE_QUERY_DA1) != 0u &&
             !Probe_AppendQuery(ctx, k_da1Query)) ||
            ((mask & (unsigned)PROBE_QUERY_CELL) != 0u &&
             !Probe_AppendQuery(ctx, k_cellQuery)) ||
            ((mask & (unsigned)PROBE_QUERY_GRID) != 0u &&
             !Probe_AppendQuery(ctx, k_gridQuery)) ||
            ((mask & (unsigned)PROBE_QUERY_WINDOW) != 0u &&
             !Probe_AppendQuery(ctx, k_windowQuery)) ||
            ((mask & (unsigned)PROBE_QUERY_XTGETTCAP) != 0u &&
             !Probe_AppendQuery(ctx, k_xtgettcapQuery)) ||
            ((mask & (unsigned)PROBE_QUERY_CURSOR) != 0u &&
             !Probe_AppendQuery(ctx, k_cursorQuery)))
        {
            Probe_Discard(ctx);
            return TERMAGE_STATUS_OUT_OF_MEMORY;
        }
    }

    status = Context_Flush(ctx);

    if (status != TERMAGE_STATUS_OK)
    {
        Probe_Discard(ctx);
        return status;
    }

    ctx->probeActive = 1;
    return TERMAGE_STATUS_OK;
}

termage_status Probe_Feed(Context *ctx, const void *data, size_t size)
{
    const uint8_t *bytes = data;
    size_t index;

    if (ctx == NULL || ctx->probeParser == NULL || ctx->probeActive == 0 ||
        (size > 0u && data == NULL))
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    for (index = 0; index < size; ++index)
    {
        RespParser_Feed(ctx->probeParser, bytes[index]);

        if (Probe_DrainParser(ctx) != TERMAGE_STATUS_OK)
        {
            return TERMAGE_STATUS_OUT_OF_MEMORY;
        }
    }

    return TERMAGE_STATUS_OK;
}

termage_status Probe_End(Context *ctx)
{
    if (ctx == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (ctx->probeParser == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    RespParser_Finish(ctx->probeParser);

    if (Probe_DrainParser(ctx) != TERMAGE_STATUS_OK)
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    /* Host-driven end or deadline: abandon a pending a=f wait without marking
     * animation validated. */
    Probe_AbandonKittyAnimationWait(ctx);
    ctx->probeActive = 0;
    return TERMAGE_STATUS_OK;
}

void Probe_Discard(Context *ctx)
{
    if (ctx == NULL)
    {
        return;
    }

    if (ctx->probeParser != NULL)
    {
        RespParser_Destroy(ctx->probeParser);
        free(ctx->probeParser);
        ctx->probeParser = NULL;
    }

    ctx->probeActive = 0;
    ctx->probeResolvedMask = 0;
    ctx->probeKittyAnimWaiting = 0;
}

termage_status Probe_ReadPassthrough(Context *ctx, void *data, size_t capacity,
                                     size_t *size)
{
    size_t count;

    if (ctx == NULL || size == NULL || (capacity > 0u && data == NULL))
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    count = ctx->probePassthrough.count < capacity ? ctx->probePassthrough.count
                                                    : capacity;

    if (count > 0u)
    {
        memcpy(data, ctx->probePassthrough.data, count);
        memmove(ctx->probePassthrough.data,
                ctx->probePassthrough.data + count,
                ctx->probePassthrough.count - count);
        ctx->probePassthrough.count -= count;
    }

    *size = count;
    return TERMAGE_STATUS_OK;
}

termage_status Probe_Run(Context *ctx, int fd)
{
    struct timespec start;
    struct timespec deadline;
    int originalFlags;
    int previousWriteFd;
    bool flagsChanged;
    bool useProbeFd;
    termage_status status;

    if (ctx == NULL || fd < 0)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (isatty(fd) == 0)
    {
        return TERMAGE_STATUS_UNSUPPORTED;
    }

    previousWriteFd = ctx->writeFd;
    useProbeFd = ctx->writeFn == NULL && ctx->writeFd < 0;

    if (useProbeFd)
    {
        ctx->writeFd = fd;
    }

    status = Probe_Begin(ctx);
    ctx->writeFd = previousWriteFd;

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    originalFlags = fcntl(fd, F_GETFL);

    if (originalFlags < 0)
    {
        (void)Probe_End(ctx);
        return TERMAGE_STATUS_IO;
    }

    flagsChanged = false;

    if ((originalFlags & O_NONBLOCK) == 0 &&
        fcntl(fd, F_SETFL, originalFlags | O_NONBLOCK) != 0)
    {
        (void)Probe_End(ctx);
        return TERMAGE_STATUS_IO;
    }

    if ((originalFlags & O_NONBLOCK) == 0)
    {
        flagsChanged = true;
    }

    if (!Probe_Clock(&start))
    {
        (void)Probe_End(ctx);

        if (flagsChanged)
        {
            (void)fcntl(fd, F_SETFL, originalFlags);
        }

        return TERMAGE_STATUS_IO;
    }

    deadline = Probe_Deadline(&start, ctx->probeTimeoutMs);

    {
        bool earlyComplete = false;

        for (;;)
        {
            struct timespec now;
            struct pollfd pollFd;
            int timeout;
            int pollStatus;
            bool sawEnd;

            if (!Probe_Clock(&now))
            {
                status = TERMAGE_STATUS_IO;
                break;
            }

            timeout = Probe_RemainingMs(&now, &deadline);

            if (timeout == 0 &&
                (now.tv_sec > deadline.tv_sec ||
                 (now.tv_sec == deadline.tv_sec &&
                  now.tv_nsec >= deadline.tv_nsec)))
            {
                status = TERMAGE_STATUS_OK;
                break;
            }

            pollFd.fd = fd;
            pollFd.events = POLLIN;
            pollFd.revents = 0;
            pollStatus = poll(&pollFd, 1u, timeout);

            if (pollStatus < 0)
            {
                if (errno == EINTR)
                {
                    continue;
                }

                status = TERMAGE_STATUS_IO;
                break;
            }

            if (pollStatus == 0)
            {
                status = TERMAGE_STATUS_OK;
                break;
            }

            if ((pollFd.revents & (POLLIN | POLLHUP | POLLERR | POLLNVAL)) != 0)
            {
                status = Probe_ReadAvailable(ctx, fd, &deadline, &sawEnd);

                if (status != TERMAGE_STATUS_OK || sawEnd ||
                    Probe_IsComplete(ctx))
                {
                    if (status == TERMAGE_STATUS_OK && !sawEnd &&
                        Probe_IsComplete(ctx))
                    {
                        earlyComplete = true;
                    }

                    break;
                }
            }
        }

        /* FULL / Tier B sent the Kitty graphics query; adaptive early-exit may
         * return before a delayed Kitty graphics (or grid/window) reply
         * arrives. Drain briefly
         * so late replies upgrade detection and leave the pty empty. One grace
         * window from drain start (also capped by the original deadline). */
        if (status == TERMAGE_STATUS_OK && earlyComplete &&
            ctx->probeActive != 0 &&
            (Probe_EffectiveQueryMask(ctx) & (unsigned)PROBE_QUERY_KITTY_GRAPHICS) !=
                0u)
        {
            struct timespec drainStart;
            struct timespec drainDeadline;

            if (!Probe_Clock(&drainStart))
            {
                status = TERMAGE_STATUS_IO;
            }
            else
            {
                drainDeadline =
                    Probe_Deadline(&drainStart, k_probeDrainGraceMs);

                /* Never extend past the original probe deadline. */
                if (drainDeadline.tv_sec > deadline.tv_sec ||
                    (drainDeadline.tv_sec == deadline.tv_sec &&
                     drainDeadline.tv_nsec > deadline.tv_nsec))
                {
                    drainDeadline = deadline;
                }

                for (;;)
                {
                    struct timespec now;
                    struct pollfd pollFd;
                    int timeout;
                    int pollStatus;
                    bool sawEnd;

                    if (!Probe_Clock(&now))
                    {
                        status = TERMAGE_STATUS_IO;
                        break;
                    }

                    timeout = Probe_RemainingMs(&now, &drainDeadline);

                    if (timeout == 0)
                    {
                        break;
                    }

                    pollFd.fd = fd;
                    pollFd.events = POLLIN;
                    pollFd.revents = 0;
                    pollStatus = poll(&pollFd, 1u, timeout);

                    if (pollStatus < 0)
                    {
                        if (errno == EINTR)
                        {
                            continue;
                        }

                        status = TERMAGE_STATUS_IO;
                        break;
                    }

                    if (pollStatus == 0)
                    {
                        break;
                    }

                    if ((pollFd.revents &
                         (POLLIN | POLLHUP | POLLERR | POLLNVAL)) == 0)
                    {
                        break;
                    }

                    status =
                        Probe_ReadAvailable(ctx, fd, &deadline, &sawEnd);

                    if (status != TERMAGE_STATUS_OK || sawEnd)
                    {
                        break;
                    }
                }
            }
        }
    }

    if (ctx->probeActive != 0)
    {
        termage_status endStatus = Probe_End(ctx);

        if (status == TERMAGE_STATUS_OK && endStatus != TERMAGE_STATUS_OK)
        {
            status = endStatus;
        }
    }

    if (flagsChanged)
    {
        (void)fcntl(fd, F_SETFL, originalFlags);
    }

    return status;
}
