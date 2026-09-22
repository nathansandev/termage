#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 600

/* A deterministic pseudo-terminal terminal emulator used by the optional
 * conformance tests.  It deliberately models only the query/reply boundary:
 * the parent runs termage_detect against the slave, while this child reads
 * the emitted queries and supplies a reusable profile's replies. */

#include "termage.h"

#include "core.h"
#include "detect/detect.h"
#include "detect/probe.h"
#include "../unit/kitty_anim_parser.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#define CHECK(cond)                                                            \
    do                                                                         \
    {                                                                          \
        if (!(cond))                                                           \
        {                                                                      \
            fprintf(stderr, "FAIL: %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            return 1;                                                          \
        }                                                                      \
    } while (0)

typedef struct FakeProfile
{
    const char *name;
    const char *term;
    const char *sty;
    const char *queries[7];
    size_t queryCount;
    const uint8_t *responses;
    size_t responseSize;
    termage_protocol protocol;
    uint32_t cellWidth;
    uint32_t cellHeight;
    uint32_t gridCols;
    uint32_t gridRows;
    const uint8_t *passthrough;
    size_t passthroughSize;
    int sixelDraw;
    uint32_t cursorRow;
    uint32_t cursorCol;
    /* After a successful still-image (a=q) reply, the probe sends a quiet
     * a=T create, then an a=f frame, and after the reply a quiet cleanup
     * (a=d,d=i,i=31). Non-NULL: consume the full sequence in order and write
     * this animation reply (typically Gi=31;OK or Gi=31;E...). NULL: no
     * animation follow-up (still-image-error profiles, non-Kitty profiles). */
    const uint8_t *kittyAnimResponse;
    size_t kittyAnimResponseSize;
    /* Non-zero: force this protocol via termage_config.protocol_override and
     * skip probing entirely (forced capability profile). */
    int protocolOverride;
} FakeProfile;

typedef struct FakeCapture
{
    uint8_t *data;
    size_t count;
    size_t capacity;
} FakeCapture;

static int Fake_CaptureWrite(void *userData, const void *data, size_t size)
{
    FakeCapture *capture = userData;
    size_t needed;
    size_t capacity;
    uint8_t *grown;

    if (capture == NULL || (size > 0u && data == NULL) ||
        size > SIZE_MAX - capture->count)
    {
        return 1;
    }

    needed = capture->count + size;
    if (needed > capture->capacity)
    {
        capacity = capture->capacity == 0u ? 256u : capture->capacity;
        while (capacity < needed)
        {
            if (capacity > SIZE_MAX / 2u)
            {
                capacity = needed;
                break;
            }
            capacity *= 2u;
        }

        grown = realloc(capture->data, capacity);
        if (grown == NULL)
        {
            return 1;
        }

        capture->data = grown;
        capture->capacity = capacity;
    }

    if (size > 0u)
    {
        memcpy(capture->data + capture->count, data, size);
    }
    capture->count = needed;
    return 0;
}

static void Fake_CaptureClear(FakeCapture *capture)
{
    if (capture != NULL)
    {
        capture->count = 0u;
    }
}

static void Fake_CaptureDestroy(FakeCapture *capture)
{
    if (capture != NULL)
    {
        free(capture->data);
        memset(capture, 0, sizeof *capture);
    }
}

static const uint8_t k_nonScrollerResponses[] =
    "\x1b[?62c"
    "\x1b[6;20;10t"
    "\x1b[8;24;80t"
    "\x1b[4;480;800t"
    "\x1b[7;9R";
static const uint8_t k_nonScrollerPassthrough[] = {'n', 'k', 0x1Bu};

static const uint8_t k_scrollerResponses[] = "\x1b[6;24;12t";
static const uint8_t k_scrollerPassthrough[] = {'s'};

static const uint8_t k_kittyErrorResponses[] =
    "\x1b[?62c"
    "\x1b[6;16;8t"
    "\x1b_Gi=31;ENOENT\x1b\\";
static const uint8_t k_kittyErrorPassthrough[] = {'e'};

static const uint8_t k_kittyOkResponses[] =
    "\x1b[?62c"
    "\x1b[6;16;8t"
    "\x1b_Gi=31;OK\x1b\\";
static const uint8_t k_kittyAnimOk[] = "\x1b_Gi=31;OK\x1b\\";
static const uint8_t k_kittyAnimError[] = "\x1b_Gi=31;ENOENT\x1b\\";
static const uint8_t k_kittyOkPassthrough[] = {'k'};
static const uint8_t k_kittyBasicOnlyPassthrough[] = {'b'};

static const FakeProfile k_profiles[] = {
    {
        "non-scroller",
        "xterm-256color",
        NULL,
        {"\x1b_Gi=31,s=1,v=1,a=q,t=d,f=24;AAAA\x1b\\", "\x1b[c",
         "\x1b[16t", "\x1b[18t", "\x1b[14t", "\x1bP+q544E\x1b\\",
         "\x1b[6n"},
        7u,
        k_nonScrollerResponses,
        sizeof k_nonScrollerResponses - 1u,
        TERMAGE_PROTOCOL_HALFBLOCK,
        10u,
        20u,
        80u,
        24u,
        k_nonScrollerPassthrough,
        sizeof k_nonScrollerPassthrough,
        1,
        24u,
        7u,
        NULL,
        0u,
        0},
    {
        "scroller",
        "screen",
        "screen-session",
        {"\x1b[16t"},
        1u,
        k_scrollerResponses,
        sizeof k_scrollerResponses - 1u,
        TERMAGE_PROTOCOL_HALFBLOCK,
        12u,
        24u,
        80u,
        24u,
        k_scrollerPassthrough,
        sizeof k_scrollerPassthrough,
        1,
        24u,
        7u,
        NULL,
        0u,
        0},
    {
        "kitty-error",
        "xterm-kitty",
        NULL,
        {"\x1b_Gi=31,s=1,v=1,a=q,t=d,f=24;AAAA\x1b\\", "\x1b[c",
         "\x1b[16t"},
        3u,
        k_kittyErrorResponses,
        sizeof k_kittyErrorResponses - 1u,
        TERMAGE_PROTOCOL_HALFBLOCK,
        8u,
        16u,
        80u,
        24u,
        k_kittyErrorPassthrough,
        sizeof k_kittyErrorPassthrough,
        0,
        0u,
        0u,
        NULL,
        0u,
        0},
    {
        /* Still-image OK + animation OK → full Kitty with animation. */
        "kitty-animation",
        "xterm-kitty",
        NULL,
        {"\x1b_Gi=31,s=1,v=1,a=q,t=d,f=24;AAAA\x1b\\", "\x1b[c",
         "\x1b[16t"},
        3u,
        k_kittyOkResponses,
        sizeof k_kittyOkResponses - 1u,
        TERMAGE_PROTOCOL_KITTY_GRAPHICS,
        8u,
        16u,
        80u,
        24u,
        k_kittyOkPassthrough,
        sizeof k_kittyOkPassthrough,
        0,
        0u,
        0u,
        k_kittyAnimOk,
        sizeof k_kittyAnimOk - 1u,
        0},
    {
        /* Still-image OK + animation E → basic Kitty, animation cleared. */
        "kitty-basic-only",
        "xterm-kitty",
        NULL,
        {"\x1b_Gi=31,s=1,v=1,a=q,t=d,f=24;AAAA\x1b\\", "\x1b[c",
         "\x1b[16t"},
        3u,
        k_kittyOkResponses,
        sizeof k_kittyOkResponses - 1u,
        TERMAGE_PROTOCOL_KITTY_GRAPHICS,
        8u,
        16u,
        80u,
        24u,
        k_kittyBasicOnlyPassthrough,
        sizeof k_kittyBasicOnlyPassthrough,
        0,
        0u,
        0u,
        k_kittyAnimError,
        sizeof k_kittyAnimError - 1u,
        0},
    {
        /* Forced capability profile: protocol_override selects Kitty graphics
         * without probing. No probe bits are present, so
         * Context_ApplyBackendCapabilities keeps the vtable default record
         * (basic + animation on) for the explicit override. */
        "kitty-forced",
        "xterm-kitty",
        NULL,
        {NULL},
        0u,
        NULL,
        0u,
        TERMAGE_PROTOCOL_KITTY_GRAPHICS,
        8u,
        16u,
        80u,
        24u,
        NULL,
        0u,
        0,
        0u,
        0u,
        NULL,
        0u,
        TERMAGE_PROTOCOL_KITTY_GRAPHICS},
};

static const FakeProfile *Fake_FindProfile(const char *name)
{
    size_t index;

    for (index = 0u; index < sizeof k_profiles / sizeof k_profiles[0];
         ++index)
    {
        if (strcmp(k_profiles[index].name, name) == 0)
        {
            return &k_profiles[index];
        }
    }

    return NULL;
}

static int Fake_ClearEnvironment(void)
{
    static const char *const names[] = {
        "TERMAGE_PROTOCOL",    "TERMAGE_CELL",       "TERM_PROGRAM",
        "KITTY_WINDOW_ID",     "GHOSTTY_RESOURCES_PATH",
        "WEZTERM_EXECUTABLE",  "ITERM_SESSION_ID",   "ALACRITTY_WINDOW_ID",
        "KONSOLE_VERSION",     "TERMAGE_KITTY_GRAPHICS_VERBOSE",
        "TERMAGE_KITTY_GRAPHICS_PNG_THRESHOLD", "TMUX", "STY",
        "COLORTERM"};
    size_t index;

    for (index = 0u; index < sizeof names / sizeof names[0]; ++index)
    {
        if (unsetenv(names[index]) != 0)
        {
            return -1;
        }
    }

    return 0;
}

static int Fake_Contains(const uint8_t *data, size_t size,
                         const char *needle)
{
    size_t needleSize;
    size_t index;

    if (data == NULL || needle == NULL)
    {
        return 0;
    }

    needleSize = strlen(needle);
    if (needleSize == 0u || needleSize > size)
    {
        return 0;
    }

    for (index = 0u; index + needleSize <= size; ++index)
    {
        if (memcmp(data + index, needle, needleSize) == 0)
        {
            return 1;
        }
    }

    return 0;
}

static int Fake_WriteAll(int fd, const uint8_t *data, size_t size)
{
    size_t offset = 0u;

    while (offset < size)
    {
        ssize_t written = write(fd, data + offset, size - offset);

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
            return -1;
        }
    }

    return 0;
}

static int Fake_ReadQueries(int fd, const FakeProfile *profile)
{
    uint8_t observed[2048];
    size_t observedSize = 0u;
    struct pollfd pollFd;
    int waitCount;

    for (waitCount = 0; waitCount < 50; ++waitCount)
    {
        size_t index;
        int complete = 1;

        for (index = 0u; index < profile->queryCount; ++index)
        {
            if (!Fake_Contains(observed, observedSize, profile->queries[index]))
            {
                complete = 0;
                break;
            }
        }

        if (complete != 0)
        {
            return 0;
        }

        pollFd.fd = fd;
        pollFd.events = POLLIN;
        pollFd.revents = 0;
        if (poll(&pollFd, 1u, 20) < 0)
        {
            if (errno == EINTR)
            {
                --waitCount;
                continue;
            }
            return -1;
        }

        if ((pollFd.revents & (POLLIN | POLLHUP | POLLERR)) == 0)
        {
            continue;
        }

        {
            ssize_t count = read(fd, observed + observedSize,
                                 sizeof observed - observedSize);
            if (count <= 0)
            {
                return -1;
            }
            observedSize += (size_t)count;
        }
    }

    return -1;
}

/* Read from fd until the observed buffer contains needle (or the wait budget
 * is exhausted). Returns 0 on success, -1 on timeout/error. */
static int Fake_ReadUntil(int fd, uint8_t *observed, size_t *observedSize,
                          size_t capacity, const char *needle)
{
    struct pollfd pollFd;
    int waitCount;

    for (waitCount = 0; waitCount < 50; ++waitCount)
    {
        if (Fake_Contains(observed, *observedSize, needle))
        {
            return 0;
        }

        pollFd.fd = fd;
        pollFd.events = POLLIN;
        pollFd.revents = 0;
        if (poll(&pollFd, 1u, 20) < 0)
        {
            if (errno == EINTR)
            {
                --waitCount;
                continue;
            }
            return -1;
        }

        if ((pollFd.revents & (POLLIN | POLLHUP | POLLERR)) == 0)
        {
            continue;
        }

        {
            ssize_t count = read(fd, observed + *observedSize,
                                 capacity - *observedSize);
            if (count <= 0)
            {
                return -1;
            }
            *observedSize += (size_t)count;
        }
    }

    return -1;
}

/* After still-image OK, the probe emits a quiet a=T create, then an a=f frame
 * that expects a Gi=31 reply, then a quiet cleanup delete once the reply is
 * consumed. Consume the whole sequence in order so no animation bytes are left
 * unread in the pty. */
static int Fake_AnswerKittyAnimation(int fd, const FakeProfile *profile)
{
    static const char k_animCreate[] =
        "\x1b_Gi=31,s=1,v=1,a=T,t=d,f=24,q=2;AAAA\x1b\\";
    static const char k_animFrame[] =
        "\x1b_Gi=31,s=1,v=1,a=f,t=d,f=24;AAAA\x1b\\";
    static const char k_animCleanup[] = "\x1b_Ga=d,d=i,i=31,q=2\x1b\\";
    uint8_t observed[2048];
    size_t observedSize = 0u;

    if (profile == NULL || profile->kittyAnimResponse == NULL ||
        profile->kittyAnimResponseSize == 0u)
    {
        return 0;
    }

    if (Fake_ReadUntil(fd, observed, &observedSize, sizeof observed,
                       k_animCreate) != 0 ||
        Fake_ReadUntil(fd, observed, &observedSize, sizeof observed,
                       k_animFrame) != 0 ||
        Fake_WriteAll(fd, profile->kittyAnimResponse,
                      profile->kittyAnimResponseSize) != 0 ||
        Fake_ReadUntil(fd, observed, &observedSize, sizeof observed,
                       k_animCleanup) != 0)
    {
        return -1;
    }

    return 0;
}

static int Fake_ReadSixel(int fd, const FakeProfile *profile)
{
    uint8_t observed[65536];
    size_t observedSize = 0u;
    int replied = 0;
    int waitCount;

    for (waitCount = 0; waitCount < 100; ++waitCount)
    {
        struct pollfd pollFd;

        pollFd.fd = fd;
        pollFd.events = POLLIN;
        pollFd.revents = 0;

        if (poll(&pollFd, 1u, 20) < 0)
        {
            if (errno == EINTR)
            {
                --waitCount;
                continue;
            }
            return -1;
        }

        if ((pollFd.revents & (POLLIN | POLLHUP | POLLERR)) == 0)
        {
            continue;
        }

        {
            ssize_t count = read(fd, observed + observedSize,
                                 sizeof observed - observedSize);

            if (count <= 0)
            {
                return -1;
            }

            observedSize += (size_t)count;
        }

        if (profile->name != NULL && strcmp(profile->name, "scroller") == 0 &&
            replied == 0 && Fake_Contains(observed, observedSize, "\x1b[6n"))
        {
            char report[64];
            int length = snprintf(report, sizeof report, "\x1b[%u;%uR",
                                  profile->cursorRow, profile->cursorCol);

            if (length < 0 || (size_t)length >= sizeof report ||
                Fake_WriteAll(fd, (const uint8_t *)report, (size_t)length) != 0)
            {
                return -1;
            }

            replied = 1;
        }

        if (Fake_Contains(observed, observedSize, "\x1b\\"))
        {
            break;
        }
    }

    if (!Fake_Contains(observed, observedSize, "\x1bP0;1q\" 1 ; 1 ; 8 ; 192"))
    {
        return -1;
    }

    if (strcmp(profile->name, "scroller") == 0)
    {
        if (replied == 0 ||
            !Fake_Contains(observed, observedSize, "\x1b[11E\x1b[11A\x1b[7G"))
        {
            return -1;
        }
    }
    else if (Fake_Contains(observed, observedSize, "\x1b[6n"))
    {
        return -1;
    }

    return 0;
}

static int Fake_ReadReady(int fd)
{
    uint8_t ready;

    for (;;)
    {
        ssize_t count = read(fd, &ready, sizeof ready);

        if (count == (ssize_t)sizeof ready && ready == 1u)
        {
            return 0;
        }

        if (count < 0 && errno == EINTR)
        {
            continue;
        }

        return -1;
    }
}

static int Fake_ReadAck(int fd)
{
    uint8_t ack;
    struct pollfd pollFd;

    pollFd.fd = fd;
    pollFd.events = POLLIN;
    pollFd.revents = 0;

    for (;;)
    {
        int result = poll(&pollFd, 1u, 5000);

        if (result < 0 && errno == EINTR)
        {
            continue;
        }

        if (result <= 0 ||
            (pollFd.revents & (POLLIN | POLLHUP | POLLERR)) == 0)
        {
            return -1;
        }

        if (read(fd, &ack, sizeof ack) == (ssize_t)sizeof ack && ack == 1u)
        {
            return 0;
        }

        return -1;
    }
}

static int Fake_FindSt(const uint8_t *data, size_t size, size_t start,
                       size_t *end)
{
    size_t index;

    if (data == NULL || end == NULL || start > size)
    {
        return -1;
    }

    for (index = start; index + 1u < size; ++index)
    {
        if (data[index] == 0x1bu && data[index + 1u] == (uint8_t)'\\')
        {
            *end = index;
            return 0;
        }
    }

    return -1;
}

static int Fake_FindTmuxSt(const uint8_t *data, size_t size, size_t start,
                           size_t *end)
{
    size_t index;

    if (data == NULL || end == NULL || start > size)
    {
        return -1;
    }

    for (index = start; index + 1u < size; ++index)
    {
        if (data[index] != 0x1bu)
        {
            continue;
        }

        if (data[index + 1u] == 0x1bu)
        {
            index += 1u;
            continue;
        }

        if (data[index + 1u] == (uint8_t)'\\')
        {
            *end = index;
            return 0;
        }
    }

    return -1;
}

static int Fake_FindCsiEnd(const uint8_t *data, size_t size, size_t start,
                           size_t *end)
{
    size_t index;

    if (data == NULL || end == NULL || start + 2u > size ||
        data[start] != 0x1bu || data[start + 1u] != (uint8_t)'[')
    {
        return -1;
    }

    for (index = start + 2u; index < size; ++index)
    {
        if (data[index] >= 0x40u && data[index] <= 0x7eu)
        {
            *end = index + 1u;
            return 0;
        }

        if (data[index] == 0x1bu)
        {
            return -1;
        }
    }

    return -1;
}

static size_t Fake_CountByte(const uint8_t *data, size_t size, uint8_t value)
{
    size_t index;
    size_t count = 0u;

    for (index = 0u; index < size; ++index)
    {
        if (data[index] == value)
        {
            count += 1u;
        }
    }

    return count;
}

static int Fake_ValidateSixelFrame(const uint8_t *data, size_t start,
                                   size_t end)
{
    size_t bodyStart = start + 6u;
    const uint8_t *body;
    size_t bodySize;

    if (end < bodyStart || memcmp(data + start, "\x1bP0;1q", 6u) != 0)
    {
        return -1;
    }

    body = data + bodyStart;
    bodySize = end - bodyStart;
    if (bodySize == 0u || Fake_CountByte(body, bodySize, (uint8_t)'#') < 2u ||
        Fake_CountByte(body, bodySize, (uint8_t)'-') == 0u ||
        body[bodySize - 1u] == (uint8_t)'-')
    {
        return -1;
    }

    if (Fake_Contains(body, bodySize, "\" 1 ; 1 ; ") == 0 ||
        Fake_Contains(body, bodySize, "#0;2;") == 0 ||
        Fake_Contains(body, bodySize, "#1;2;") == 0)
    {
        return -1;
    }

    return 0;
}

static int Fake_ValidateSixelStream(const FakeCapture *capture,
                                    size_t expectedFrames)
{
    size_t index = 0u;
    size_t frames = 0u;

    if (capture == NULL)
    {
        return -1;
    }

    while (index < capture->count)
    {
        size_t end;

        if (capture->data[index] != 0x1bu)
        {
            index += 1u;
            continue;
        }

        if (index + 2u < capture->count && capture->data[index + 1u] == 'P')
        {
            if (Fake_FindSt(capture->data, capture->count, index + 2u, &end) !=
                    0 || Fake_ValidateSixelFrame(capture->data, index, end) !=
                         0)
            {
                return -1;
            }
            frames += 1u;
            index = end + 2u;
            continue;
        }

        if (index + 1u < capture->count && capture->data[index + 1u] == '[')
        {
            if (Fake_FindCsiEnd(capture->data, capture->count, index, &end) !=
                0)
            {
                return -1;
            }
            index = end;
            continue;
        }

        if (index + 1u < capture->count &&
            (capture->data[index + 1u] == '7' ||
             capture->data[index + 1u] == '8'))
        {
            index += 2u;
            continue;
        }

        return -1;
    }

    return frames == expectedFrames ? 0 : -1;
}

static int Fake_ValidateOsc1337(const FakeCapture *capture,
                                size_t expectedFrames)
{
    size_t index = 0u;
    size_t frames = 0u;

    if (capture == NULL)
    {
        return -1;
    }

    while (index < capture->count)
    {
        size_t end;

        if (index + 2u < capture->count && capture->data[index] == 0x1bu &&
            capture->data[index + 1u] == ']' &&
            memcmp(capture->data + index, "\x1b]1337;File=", 12u) == 0)
        {
            size_t bodyStart = index + 12u;
            size_t colon;
            size_t bodySize;
            size_t cursor;

            if (Fake_FindSt(capture->data, capture->count, bodyStart, &end) !=
                0)
            {
                return -1;
            }

            bodySize = end - bodyStart;
            colon = bodyStart;
            while (colon < end && capture->data[colon] != (uint8_t)':')
            {
                colon += 1u;
            }

            if (colon == end ||
                Fake_Contains(capture->data + bodyStart, colon - bodyStart,
                              "name=termage;size=") == 0 ||
                Fake_Contains(capture->data + bodyStart, colon - bodyStart,
                              ";inline=1;") == 0 ||
                Fake_Contains(capture->data + bodyStart, colon - bodyStart,
                              "preserveAspectRatio=1") == 0)
            {
                return -1;
            }

            if (colon + 1u >= end)
            {
                return -1;
            }

            for (cursor = colon + 1u; cursor < end; ++cursor)
            {
                uint8_t value = capture->data[cursor];
                if (!((value >= 'A' && value <= 'Z') ||
                      (value >= 'a' && value <= 'z') ||
                      (value >= '0' && value <= '9') || value == '+' ||
                      value == '/' || value == '='))
                {
                    return -1;
                }
            }

            if (bodySize == 0u)
            {
                return -1;
            }

            frames += 1u;
            index = end + 2u;
            continue;
        }

        if (capture->data[index] != 0x1bu)
        {
            index += 1u;
            continue;
        }

        if (index + 1u < capture->count && capture->data[index + 1u] == '[')
        {
            if (Fake_FindCsiEnd(capture->data, capture->count, index, &end) !=
                0)
            {
                return -1;
            }
            index = end;
            continue;
        }

        return -1;
    }

    return frames == expectedFrames ? 0 : -1;
}

static int Fake_ValidateTmuxWrapped(const FakeCapture *capture)
{
    size_t end;
    size_t index;
    size_t wrappers = 0u;
    uint8_t *unwrapped = NULL;
    size_t innerSize;
    KittyAnimCommand *commands = NULL;
    size_t commandCount = 0u;
    int result = -1;

    if (capture == NULL || capture->count < 8u ||
        memcmp(capture->data, "\x1bPtmux;", 7u) != 0 ||
        Fake_FindTmuxSt(capture->data, capture->count, 7u, &end) != 0)
    {
        return -1;
    }

    for (index = 0u; index + 6u < capture->count; ++index)
    {
        if (memcmp(capture->data + index, "\x1bPtmux;", 7u) == 0)
        {
            wrappers += 1u;
        }
    }

    if (wrappers != 1u || end <= 7u)
    {
        return -1;
    }

    innerSize = end - 7u;
    unwrapped = malloc(innerSize == 0u ? 1u : innerSize);
    if (unwrapped == NULL)
    {
        return -1;
    }

    {
        size_t source;
        size_t target = 0u;

        for (source = 7u; source < end; ++source)
        {
            if (capture->data[source] == 0x1bu && source + 1u < end &&
                capture->data[source + 1u] == 0x1bu)
            {
                source += 1u;
            }
            unwrapped[target++] = capture->data[source];
        }
        innerSize = target;
    }

    if (Fake_Contains(unwrapped, innerSize, "\x1bPtmux;") != 0 ||
        Fake_Contains(unwrapped, innerSize, "\x1b_G") == 0 ||
        KittyAnimParser_Parse(unwrapped, innerSize, &commands,
                              &commandCount) != 0 ||
        commandCount != 1u || commands[0].action != KITTY_ANIM_ACTION_T ||
        commands[0].payloadSize != 3u)
    {
        goto cleanup;
    }

    result = end + 2u == capture->count ? 0 : -1;
cleanup:
    KittyAnimParser_Free(commands, commandCount);
    free(unwrapped);
    return result;
}

static int Fake_InitFixtureContext(termage_protocol protocol,
                                   FakeCapture *capture,
                                   termage_context **out)
{
    termage_config config;
    Context *raw;

    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.write_fn = Fake_CaptureWrite;
    config.write_user_data = capture;
    config.protocol_override = (int)protocol;

    if (termage_context_create(out, &config) != TERMAGE_STATUS_OK)
    {
        return -1;
    }

    raw = (Context *)*out;
    raw->metrics.cell_width_px = 8u;
    raw->metrics.cell_height_px = 6u;
    raw->metrics.grid_cols = 80u;
    raw->metrics.grid_rows = 24u;
    raw->metricsExact = true;
    return 0;
}

static termage_placement Fake_FixturePlacement(uint32_t cols, uint32_t rows)
{
    termage_placement placement;

    memset(&placement, 0, sizeof placement);
    placement.cols = cols;
    placement.rows = rows;
    placement.preserve_aspect = 0;
    placement.halign = -1;
    placement.valign = -1;
    return placement;
}

static void Fake_FillChecker(uint8_t *pixels, uint32_t width,
                            uint32_t height, uint8_t first)
{
    uint32_t y;
    uint32_t x;

    for (y = 0u; y < height; ++y)
    {
        for (x = 0u; x < width; ++x)
        {
            size_t offset = ((size_t)y * width + x) * 4u;
            bool alternate = ((x + y) & 1u) != 0u;
            pixels[offset + 0u] = alternate ? first : (uint8_t)(first + 40u);
            pixels[offset + 1u] = alternate ? 20u : 180u;
            pixels[offset + 2u] = alternate ? 220u : 30u;
            pixels[offset + 3u] = 255u;
        }
    }
}

static int Fake_DrawFixtureImage(termage_context *context,
                                 const uint8_t *pixels, uint32_t width,
                                 uint32_t height,
                                 const termage_placement *placement)
{
    termage_image *image = NULL;
    termage_status status;

    status = termage_image_create_rgba(context, pixels, width, height,
                                       width * 4u, &image);
    if (status == TERMAGE_STATUS_OK)
    {
        status = termage_draw(context, image, placement);
    }
    if (status == TERMAGE_STATUS_OK)
    {
        status = termage_flush(context);
    }

    termage_image_destroy(image);
    return status == TERMAGE_STATUS_OK ? 0 : -1;
}

static int Fake_ValidateSixelFixture(void)
{
    termage_context *context = NULL;
    termage_animation *animation = NULL;
    FakeCapture capture;
    uint8_t first[8u * 12u * 4u];
    uint8_t second[8u * 12u * 4u];
    uint64_t nextDue = 0u;

    memset(&capture, 0, sizeof capture);
    Fake_FillChecker(first, 8u, 12u, 10u);
    Fake_FillChecker(second, 8u, 12u, 90u);
    if (Fake_InitFixtureContext(TERMAGE_PROTOCOL_SIXEL, &capture, &context) !=
            0 ||
        termage_animation_create(context, &animation) != TERMAGE_STATUS_OK ||
        termage_animation_feed_frame(animation, first, 8u, 12u, 32u, 1u) !=
            TERMAGE_STATUS_OK ||
        termage_animation_feed_frame(animation, second, 8u, 12u, 32u, 1u) !=
            TERMAGE_STATUS_OK ||
        termage_animation_set_loop(animation, 0u) != TERMAGE_STATUS_OK ||
        termage_animation_play(animation, NULL, 0u, &nextDue) !=
            TERMAGE_STATUS_OK ||
        termage_animation_tick(animation, nextDue, &nextDue) !=
            TERMAGE_STATUS_OK ||
        termage_animation_stop(animation) != TERMAGE_STATUS_OK)
    {
        termage_animation_destroy(animation);
        termage_context_destroy(context);
        Fake_CaptureDestroy(&capture);
        return -1;
    }

    if (Fake_ValidateSixelStream(&capture, 2u) != 0 ||
        Fake_Contains(capture.data, capture.count, "\x1b[6n") != 0 ||
        Fake_Contains(capture.data, capture.count, "\x1b" "7") == 0 ||
        Fake_Contains(capture.data, capture.count, "\x1b" "8") == 0)
    {
        termage_animation_destroy(animation);
        termage_context_destroy(context);
        Fake_CaptureDestroy(&capture);
        return -1;
    }

    termage_animation_destroy(animation);
    termage_context_destroy(context);
    Fake_CaptureDestroy(&capture);
    return 0;
}

static int Fake_ValidateIterm2Fixture(void)
{
    termage_context *context = NULL;
    FakeCapture capture;
    termage_placement placement;
    uint8_t pixels[2u * 2u * 4u];

    memset(&capture, 0, sizeof capture);
    Fake_FillChecker(pixels, 2u, 2u, 25u);
    if (Fake_InitFixtureContext(TERMAGE_PROTOCOL_ITERM2, &capture, &context) !=
        0)
    {
        Fake_CaptureDestroy(&capture);
        return -1;
    }

    placement = Fake_FixturePlacement(1u, 1u);
    if (Fake_DrawFixtureImage(context, pixels, 2u, 2u, &placement) != 0)
    {
        termage_context_destroy(context);
        Fake_CaptureDestroy(&capture);
        return -1;
    }

    placement = Fake_FixturePlacement(0u, 0u);
    if (Fake_DrawFixtureImage(context, pixels, 2u, 2u, &placement) != 0 ||
        Fake_ValidateOsc1337(&capture, 2u) != 0)
    {
        termage_context_destroy(context);
        Fake_CaptureDestroy(&capture);
        return -1;
    }

    termage_context_destroy(context);
    Fake_CaptureDestroy(&capture);
    return 0;
}

static int Fake_ValidateKittyAnimationFixture(void)
{
    termage_context *context = NULL;
    termage_animation *animation = NULL;
    FakeCapture capture;
    KittyAnimCommand *commands = NULL;
    size_t commandCount = 0u;
    uint8_t first[64u * 64u * 4u];
    uint8_t second[64u * 64u * 4u];
    uint64_t nextDue = 0u;
    uint32_t imageId;
    size_t index;
    int result = -1;

    memset(&capture, 0, sizeof capture);
    memset(first, 0x40, sizeof first);
    memset(second, 0x80, sizeof second);

    if (Fake_InitFixtureContext(TERMAGE_PROTOCOL_KITTY_GRAPHICS, &capture,
                                &context) != 0 ||
        termage_animation_create(context, &animation) != TERMAGE_STATUS_OK ||
        termage_animation_feed_frame(animation, first, 64u, 64u, 256u, 4u) !=
            TERMAGE_STATUS_OK ||
        termage_animation_feed_frame(animation, second, 64u, 64u, 256u, 8u) !=
            TERMAGE_STATUS_OK ||
        termage_animation_feed_frame(animation, first, 64u, 64u, 256u, 4u) !=
            TERMAGE_STATUS_OK ||
        termage_animation_set_loop(animation, 2u) != TERMAGE_STATUS_OK ||
        termage_animation_play(animation, NULL, 0u, &nextDue) !=
            TERMAGE_STATUS_OK ||
        KittyAnimParser_Parse(capture.data, capture.count, &commands,
                              &commandCount) != 0)
    {
        goto cleanup;
    }

    if (commandCount == 0u || KittyAnimParser_ValidateChunking(
                                 commands, commandCount) != 0 ||
        KittyAnimParser_CountTransmissions(commands, commandCount,
                                           KITTY_ANIM_ACTION_T) != 1u ||
        KittyAnimParser_CountTransmissions(commands, commandCount,
                                           KITTY_ANIM_ACTION_F) != 2u ||
        KittyAnimParser_CountTransmissions(commands, commandCount,
                                           KITTY_ANIM_ACTION_A) != 2u)
    {
        goto cleanup;
    }

    imageId = commands[0].imageId;
    if (imageId == 0u)
    {
        goto cleanup;
    }

    for (index = 0u; index < commandCount; ++index)
    {
        if ((commands[index].action == KITTY_ANIM_ACTION_T ||
             commands[index].action == KITTY_ANIM_ACTION_F) &&
            commands[index].imageId != 0u &&
            commands[index].imageId != imageId)
        {
            goto cleanup;
        }
    }

    {
        const KittyAnimCommand *start = NULL;

        for (index = 0u; index < commandCount; ++index)
        {
            if (commands[index].action == KITTY_ANIM_ACTION_A &&
                commands[index].state == 3u)
            {
                start = &commands[index];
                break;
            }
        }

        if (start == NULL || start->loopValue != 3u)
        {
            goto cleanup;
        }
    }

    if (KittyAnimParser_CountAction(commands, commandCount,
                                   KITTY_ANIM_ACTION_T) == 0u ||
        Fake_Contains(capture.data, capture.count, ",o=z") == 0)
    {
        goto cleanup;
    }

    KittyAnimParser_Free(commands, commandCount);
    commands = NULL;
    commandCount = 0u;
    Fake_CaptureClear(&capture);
    if (termage_animation_stop(animation) != TERMAGE_STATUS_OK ||
        KittyAnimParser_Parse(capture.data, capture.count, &commands,
                              &commandCount) != 0 ||
        commandCount == 0u ||
        KittyAnimParser_CountAction(commands, commandCount,
                                   KITTY_ANIM_ACTION_A) != 1u ||
        KittyAnimParser_CountAction(commands, commandCount,
                                   KITTY_ANIM_ACTION_D) != 1u ||
        commands[commandCount - 1u].deleteImage == false ||
        commands[commandCount - 1u].imageId != imageId)
    {
        goto cleanup;
    }

    result = 0;

cleanup:
    KittyAnimParser_Free(commands, commandCount);
    termage_animation_destroy(animation);
    termage_context_destroy(context);
    Fake_CaptureDestroy(&capture);
    return result;
}

static int Fake_ValidateKittyFallbackFixture(void)
{
    termage_context *context = NULL;
    termage_animation *animation = NULL;
    FakeCapture capture;
    KittyAnimCommand *commands = NULL;
    size_t commandCount = 0u;
    uint8_t first[16];
    uint8_t second[16];
    uint64_t nextDue = 0u;
    Context *raw;
    int result = -1;

    memset(&capture, 0, sizeof capture);
    Fake_FillChecker(first, 2u, 2u, 10u);
    Fake_FillChecker(second, 2u, 2u, 80u);
    if (Fake_InitFixtureContext(TERMAGE_PROTOCOL_KITTY_GRAPHICS, &capture,
                                &context) != 0)
    {
        goto cleanup;
    }

    raw = (Context *)context;
    raw->probeResolvedMask = PROBE_RESOLVED_KITTY_GRAPHICS;
    if (termage_animation_create(context, &animation) != TERMAGE_STATUS_OK ||
        termage_animation_feed_frame(animation, first, 2u, 2u, 8u, 1u) !=
            TERMAGE_STATUS_OK ||
        termage_animation_feed_frame(animation, second, 2u, 2u, 8u, 1u) !=
            TERMAGE_STATUS_OK ||
        termage_animation_play(animation, NULL, 0u, &nextDue) !=
            TERMAGE_STATUS_OK ||
        KittyAnimParser_Parse(capture.data, capture.count, &commands,
                              &commandCount) != 0)
    {
        goto cleanup;
    }

    if (KittyAnimParser_CountAction(commands, commandCount,
                                   KITTY_ANIM_ACTION_F) != 0u ||
        KittyAnimParser_CountAction(commands, commandCount,
                                   KITTY_ANIM_ACTION_A) != 0u ||
        KittyAnimParser_CountTransmissions(commands, commandCount,
                                           KITTY_ANIM_ACTION_T) != 1u)
    {
        goto cleanup;
    }

    KittyAnimParser_Free(commands, commandCount);
    commands = NULL;
    commandCount = 0u;
    Fake_CaptureClear(&capture);
    if (termage_animation_tick(animation, nextDue, &nextDue) !=
            TERMAGE_STATUS_OK ||
        KittyAnimParser_Parse(capture.data, capture.count, &commands,
                              &commandCount) != 0 ||
        KittyAnimParser_CountAction(commands, commandCount,
                                   KITTY_ANIM_ACTION_F) != 0u ||
        KittyAnimParser_CountAction(commands, commandCount,
                                   KITTY_ANIM_ACTION_A) != 0u ||
        KittyAnimParser_CountTransmissions(commands, commandCount,
                                           KITTY_ANIM_ACTION_T) != 1u)
    {
        goto cleanup;
    }

    result = 0;

cleanup:
    KittyAnimParser_Free(commands, commandCount);
    termage_animation_destroy(animation);
    termage_context_destroy(context);
    Fake_CaptureDestroy(&capture);
    return result;
}

static int Fake_ValidateKittyLiveEditFixture(void)
{
    termage_context *context = NULL;
    termage_animation *animation = NULL;
    FakeCapture capture;
    KittyAnimCommand *commands = NULL;
    size_t commandCount = 0u;
    termage_frame_view view;
    uint8_t first[16];
    uint8_t second[16];
    uint64_t nextDue = 0u;
    uint32_t imageId;
    size_t index;
    int result = -1;

    memset(&capture, 0, sizeof capture);
    Fake_FillChecker(first, 2u, 2u, 10u);
    Fake_FillChecker(second, 2u, 2u, 90u);
    if (Fake_InitFixtureContext(TERMAGE_PROTOCOL_KITTY_GRAPHICS, &capture,
                                &context) != 0 ||
        termage_animation_create(context, &animation) != TERMAGE_STATUS_OK)
    {
        goto cleanup;
    }

    view = (termage_frame_view)TERMAGE_FRAME_VIEW_INIT;
    view.planes[0] = first;
    view.strides[0] = 8;
    view.width = 2u;
    view.height = 2u;
    view.plane_count = 1u;
    view.format = TERMAGE_PIXFMT_RGBA32;
    if (termage_animation_push_frame_copy(animation, &view, 0u, 1000000u) !=
            TERMAGE_STATUS_OK)
    {
        goto cleanup;
    }

    view.planes[0] = second;
    if (termage_animation_push_frame_copy(animation, &view, 1000000u,
                                          1000000u) != TERMAGE_STATUS_OK ||
        termage_animation_play(animation, NULL, 0u, &nextDue) !=
            TERMAGE_STATUS_OK ||
        termage_animation_tick(animation, nextDue, &nextDue) !=
            TERMAGE_STATUS_OK ||
        KittyAnimParser_Parse(capture.data, capture.count, &commands,
                              &commandCount) != 0)
    {
        goto cleanup;
    }

    imageId = 0u;
    for (index = 0u; index < commandCount; ++index)
    {
        if (commands[index].action == KITTY_ANIM_ACTION_T &&
            commands[index].imageId != 0u)
        {
            imageId = commands[index].imageId;
            break;
        }
    }

    if (imageId == 0u)
    {
        goto cleanup;
    }

    for (index = 0u; index < commandCount; ++index)
    {
        if (commands[index].action == KITTY_ANIM_ACTION_F)
        {
            if (commands[index].imageId != 0u &&
                commands[index].imageId != imageId)
            {
                goto cleanup;
            }
            if (commands[index].frameIndex != 1u)
            {
                goto cleanup;
            }
        }
    }

    if (KittyAnimParser_CountTransmissions(commands, commandCount,
                                           KITTY_ANIM_ACTION_T) != 1u ||
        KittyAnimParser_CountTransmissions(commands, commandCount,
                                           KITTY_ANIM_ACTION_F) < 1u)
    {
        goto cleanup;
    }

    result = 0;

cleanup:
    KittyAnimParser_Free(commands, commandCount);
    termage_animation_destroy(animation);
    termage_context_destroy(context);
    Fake_CaptureDestroy(&capture);
    return result;
}

static size_t Fake_FindBytes(const uint8_t *data, size_t size,
                             const char *needle)
{
    size_t needleSize = strlen(needle);
    size_t index;

    if (needleSize == 0u || needleSize > size)
    {
        return SIZE_MAX;
    }

    for (index = 0u; index + needleSize <= size; ++index)
    {
        if (memcmp(data + index, needle, needleSize) == 0)
        {
            return index;
        }
    }

    return SIZE_MAX;
}

static int Fake_ValidateKittyPlacementFixture(void)
{
    termage_context *context = NULL;
    termage_animation *animation = NULL;
    FakeCapture capture;
    KittyAnimCommand *commands = NULL;
    size_t commandCount = 0u;
    uint8_t first[16];
    uint8_t second[16];
    Context *raw;
    Animation *internal;
    size_t index;
    size_t syncBegin;
    size_t syncEnd;
    int seenPlacementOne = 0;
    int seenPlacementTwo = 0;
    int result = -1;

    memset(&capture, 0, sizeof capture);
    Fake_FillChecker(first, 2u, 2u, 10u);
    Fake_FillChecker(second, 2u, 2u, 90u);
    if (Fake_InitFixtureContext(TERMAGE_PROTOCOL_KITTY_GRAPHICS, &capture,
                                &context) != 0 ||
        termage_animation_create(context, &animation) != TERMAGE_STATUS_OK ||
        termage_animation_feed_frame(animation, first, 2u, 2u, 8u, 1u) !=
            TERMAGE_STATUS_OK ||
        termage_animation_feed_frame(animation, second, 2u, 2u, 8u, 1u) !=
            TERMAGE_STATUS_OK)
    {
        goto cleanup;
    }

    raw = (Context *)context;
    internal = (Animation *)animation;
    internal->placement = Fake_FixturePlacement(1u, 1u);
    internal->hasPlacement = true;
    internal->playing = true;
    if (Context_ResolveBackend(raw) != TERMAGE_STATUS_OK)
    {
        goto cleanup;
    }

    raw->capabilities.kittyGraphicsBasic = true;
    raw->capabilities.kittyGraphicsAnimation = false;
    raw->capabilities.kittyPlacementIds = true;
    raw->capabilities.synchronizedOutput = true;
    raw->capabilities.kittySharedMemory = false;
    raw->capabilities.kittyGraphicsFileTransport = false;

    if (AnimationRenderer_Prepare(internal) != TERMAGE_STATUS_OK ||
        KittyGraphicsAnim_DoubleBufferPrepare(internal) != TERMAGE_STATUS_OK)
    {
        goto cleanup;
    }

    Fake_CaptureClear(&capture);
    if (KittyGraphicsAnim_DoubleBufferSubmit(internal) != TERMAGE_STATUS_OK)
    {
        goto cleanup;
    }
    internal->currentIndex = 1u;
    if (KittyGraphicsAnim_DoubleBufferSubmit(internal) != TERMAGE_STATUS_OK ||
        KittyAnimParser_Parse(capture.data, capture.count, &commands,
                              &commandCount) != 0 ||
        KittyAnimParser_ValidateChunking(commands, commandCount) != 0)
    {
        goto cleanup;
    }

    for (index = 0u; index < commandCount; ++index)
    {
        if (commands[index].action == KITTY_ANIM_ACTION_T &&
            (index == 0u || !commands[index - 1u].continuation))
        {
            if (commands[index].placementId == 1u)
            {
                seenPlacementOne = 1;
            }
            else if (commands[index].placementId == 2u)
            {
                seenPlacementTwo = 1;
            }
            else
            {
                goto cleanup;
            }
        }
    }

    syncBegin = Fake_FindBytes(capture.data, capture.count, "\x1b[?2026h");
    syncEnd = Fake_FindBytes(capture.data, capture.count, "\x1b[?2026l");
    if (!seenPlacementOne || !seenPlacementTwo || syncBegin == SIZE_MAX ||
        syncEnd == SIZE_MAX || syncBegin >= syncEnd ||
        Fake_Contains(capture.data, capture.count, "\x1b[6n") != 0)
    {
        goto cleanup;
    }

    KittyAnimParser_Free(commands, commandCount);
    commands = NULL;
    commandCount = 0u;
    Fake_CaptureClear(&capture);
    if (termage_animation_stop(animation) != TERMAGE_STATUS_OK ||
        KittyAnimParser_Parse(capture.data, capture.count, &commands,
                              &commandCount) != 0 ||
        KittyAnimParser_CountAction(commands, commandCount,
                                   KITTY_ANIM_ACTION_D) != 2u)
    {
        goto cleanup;
    }

    result = 0;

cleanup:
    KittyAnimParser_Free(commands, commandCount);
    termage_animation_destroy(animation);
    termage_context_destroy(context);
    Fake_CaptureDestroy(&capture);
    return result;
}

static int Fake_ValidateTmuxAndScreenFixtures(void)
{
    termage_context *context = NULL;
    FakeCapture capture;
    Context *raw;
    EnvResult environment;
    char *screenEnvironment[] = {
        (char *)"TERM=screen", (char *)"STY=screen-fixture", NULL};
    uint8_t pixels[8u * 12u * 4u];
    termage_placement placement;
    static const uint8_t kittyCommand[] =
        "\x1b_Ga=T,f=24,s=1,v=1,t=d,i=7,q=2;AAAA\x1b\\";
    int result = -1;

    memset(&capture, 0, sizeof capture);
    if (Fake_InitFixtureContext(TERMAGE_PROTOCOL_KITTY_GRAPHICS, &capture,
                                &context) != 0)
    {
        goto cleanup;
    }

    raw = (Context *)context;
    raw->tmuxWrap = true;
    if (Context_Emit(raw, kittyCommand, sizeof kittyCommand - 1u) !=
            TERMAGE_STATUS_OK ||
        termage_flush(context) != TERMAGE_STATUS_OK ||
        Fake_ValidateTmuxWrapped(&capture) != 0)
    {
        goto cleanup;
    }

    termage_context_destroy(context);
    context = NULL;
    Fake_CaptureClear(&capture);
    if (Detect_EnvScan(screenEnvironment, &environment) != TERMAGE_STATUS_OK ||
        environment.screen == 0 || environment.tmux != 0 ||
        environment.halfblockCandidate == 0)
    {
        goto cleanup_environment;
    }
    Fake_FillChecker(pixels, 8u, 12u, 20u);
    if (Fake_InitFixtureContext(TERMAGE_PROTOCOL_SIXEL, &capture, &context) !=
            0)
    {
        goto cleanup_environment;
    }
    placement = Fake_FixturePlacement(1u, 2u);
    raw = (Context *)context;
    raw->tmuxWrap = environment.tmux != 0;
    if (Fake_DrawFixtureImage(context, pixels, 8u, 12u, &placement) != 0 ||
        Fake_ValidateSixelStream(&capture, 1u) != 0 ||
        Fake_Contains(capture.data, capture.count, "\x1bPtmux;") != 0)
    {
        goto cleanup_environment;
    }

    result = 0;

cleanup_environment:
    termage_context_destroy(context);
    context = NULL;
cleanup:
    termage_context_destroy(context);
    Fake_CaptureDestroy(&capture);
    return result;
}

static int Fake_RunProtocolFixtures(void)
{
    if (Fake_ClearEnvironment() != 0)
    {
        fprintf(stderr, "FAIL: protocol fixture environment setup\n");
        return 1;
    }

    if (Fake_ValidateKittyAnimationFixture() != 0 ||
        Fake_ValidateKittyFallbackFixture() != 0 ||
        Fake_ValidateKittyLiveEditFixture() != 0 ||
        Fake_ValidateKittyPlacementFixture() != 0 ||
        Fake_ValidateSixelFixture() != 0 ||
        Fake_ValidateIterm2Fixture() != 0 ||
        Fake_ValidateTmuxAndScreenFixtures() != 0)
    {
        fprintf(stderr, "FAIL: protocol fixture stream validation\n");
        return 1;
    }

    puts("fake-terminal protocol fixtures: PASS");
    return 0;
}

static int Fake_Responder(int master, const FakeProfile *profile, int readyFd,
                          int ackFd)
{
    static const uint8_t kReady = 1u;

    /* Fake_ReadQueries is the first synchronization barrier: do not inject
     * input until the parent has emitted the complete, expected query set.
     * Keep the exact user bytes before the capability replies, then signal the
     * parent over a separate pipe after both PTY writes have completed.  The
     * parent waits for that signal before consuming passthrough, so a fast
     * response cannot race the PTY input ordering. */
    if (Fake_ReadQueries(master, profile) != 0 ||
        (profile->passthroughSize > 0u &&
         Fake_WriteAll(master, profile->passthrough, profile->passthroughSize) !=
             0) ||
        Fake_WriteAll(master, profile->responses, profile->responseSize) != 0)
    {
        return 2;
    }

    /* Animation follow-up must run before the ready signal so the parent
     * detect() can finish the a=f step inside its probe deadline. */
    if (Fake_AnswerKittyAnimation(master, profile) != 0)
    {
        return 2;
    }

    if (Fake_WriteAll(readyFd, &kReady, sizeof kReady) != 0)
    {
        return 2;
    }

    if (profile->sixelDraw != 0 && Fake_ReadSixel(master, profile) != 0)
    {
        return 3;
    }

    /* Keep the PTY master open until the parent has drained and asserted all
     * protocol and passthrough bytes.  The timeout bounds failure paths where
     * the parent exits before it can acknowledge the completed assertions. */
    return Fake_ReadAck(ackFd) == 0 ? 0 : 4;
}

static int Fake_OpenPty(int *masterOut, int *slaveOut)
{
    char *slaveName;
    int master;
    int slave;

    master = posix_openpt(O_RDWR | O_NOCTTY);
    if (master < 0 || grantpt(master) != 0 || unlockpt(master) != 0)
    {
        if (master >= 0)
        {
            (void)close(master);
        }
        return -1;
    }

    slaveName = ptsname(master);
    if (slaveName == NULL)
    {
        (void)close(master);
        return -1;
    }

    slave = open(slaveName, O_RDWR | O_NOCTTY);
    if (slave < 0)
    {
        (void)close(master);
        return -1;
    }

    {
        struct winsize size;

        memset(&size, 0, sizeof size);
        size.ws_col = 80u;
        size.ws_row = 24u;
        (void)ioctl(slave, TIOCSWINSZ, &size);
    }

    *masterOut = master;
    *slaveOut = slave;
    return 0;
}

static int Fake_DrawSixel(int fd)
{
    static uint8_t pixels[8u * 192u * 4u];
    termage_config config;
    termage_context *context = NULL;
    termage_image *image = NULL;
    termage_placement placement;
    termage_status status;
    size_t index;

    for (index = 0u; index < sizeof pixels; index += 4u)
    {
        pixels[index + 0u] = 40u;
        pixels[index + 1u] = 120u;
        pixels[index + 2u] = 220u;
        pixels[index + 3u] = 255u;
    }

    memset(&config, 0, sizeof config);
    config.write_fd = fd;
    config.protocol_override = (int)TERMAGE_PROTOCOL_SIXEL;
    status = termage_context_create(&context, &config);

    if (status != TERMAGE_STATUS_OK)
    {
        return -1;
    }

    status = termage_image_create_rgba(context, pixels, 8u, 192u, 32u,
                                       &image);

    if (status == TERMAGE_STATUS_OK)
    {
        memset(&placement, 0, sizeof placement);
        placement.cols = 1u;
        placement.rows = 12u;
        status = termage_draw(context, image, &placement);
    }

    if (status == TERMAGE_STATUS_OK)
    {
        status = termage_flush(context);
    }

    termage_image_destroy(image);
    termage_context_destroy(context);
    return status == TERMAGE_STATUS_OK ? 0 : -1;
}

static int Fake_Run(const FakeProfile *profile)
{
    termage_config config;
    termage_context *context = NULL;
    termage_cell_metrics metrics;
    termage_protocol protocol;
    uint8_t passthrough[32];
    size_t passthroughSize = 0u;
    int master = -1;
    int slave = -1;
    int readyPipe[2] = {-1, -1};
    int ackPipe[2] = {-1, -1};
    int childStatus = 0;
    pid_t child;
    int waitIndex;
    static const uint8_t kAck = 1u;

    CHECK(Fake_ClearEnvironment() == 0);
    CHECK(setenv("TERM", profile->term, 1) == 0);
    if (profile->sty != NULL)
    {
        CHECK(setenv("STY", profile->sty, 1) == 0);
    }

    if (Fake_OpenPty(&master, &slave) != 0)
    {
        fputs("SKIP: no usable pty\n", stdout);
        return 77;
    }

    CHECK(pipe(readyPipe) == 0);
    CHECK(pipe(ackPipe) == 0);

    child = fork();
    CHECK(child >= 0);
    if (child == 0)
    {
        int status;

        (void)close(readyPipe[0]);
        (void)close(ackPipe[1]);
        status = Fake_Responder(master, profile, readyPipe[1], ackPipe[0]);
        (void)close(readyPipe[1]);
        (void)close(ackPipe[0]);
        (void)close(slave);
        (void)close(master);
        _exit(status);
    }

    (void)close(readyPipe[1]);
    (void)close(ackPipe[0]);
    (void)close(master);
    memset(&config, 0, sizeof config);
    config.write_fd = slave;
    config.probe_timeout_ms = 500;
    config.protocol_override = profile->protocolOverride;
    CHECK(termage_context_create(&context, &config) == TERMAGE_STATUS_OK);
    CHECK(termage_detect(context, slave) == TERMAGE_STATUS_OK);
    CHECK(Fake_ReadReady(readyPipe[0]) == 0);
    CHECK(termage_context_get_protocol(context, &protocol) == TERMAGE_STATUS_OK);
    CHECK(termage_context_get_cell_metrics(context, &metrics) == TERMAGE_STATUS_OK);
    CHECK(protocol == profile->protocol);
    CHECK(metrics.cell_width_px == profile->cellWidth);
    CHECK(metrics.cell_height_px == profile->cellHeight);
    CHECK(metrics.grid_cols == profile->gridCols);
    CHECK(metrics.grid_rows == profile->gridRows);
    CHECK(termage_probe_read_passthrough(context, passthrough,
                                         sizeof passthrough,
                                         &passthroughSize) == TERMAGE_STATUS_OK);
    CHECK(passthroughSize == profile->passthroughSize);
    CHECK(memcmp(passthrough, profile->passthrough, passthroughSize) == 0);

    /* kitty-error: surface the E reply the same way probecap --kitty-verbose
     * reports kitty_graphics_error after a failed graphics query. */
    if (profile->name != NULL && strcmp(profile->name, "kitty-error") == 0)
    {
        Context *raw = (Context *)context;

        CHECK((raw->probeResolvedMask & PROBE_RESOLVED_KITTY_GRAPHICS) == 0);
        CHECK((raw->probeResolvedMask & PROBE_RESOLVED_KITTY_GRAPHICS_ERROR) !=
              0);
        printf("kitty_graphics_ok: no\n");
        printf("kitty_graphics_error: yes\n");
        printf("{\"kitty_graphics_ok\":false,\"kitty_graphics_error\":true,"
               "\"profile\":\"kitty-error\"}\n");
    }

    if (profile->name != NULL && strcmp(profile->name, "kitty-animation") == 0)
    {
        Context *raw = (Context *)context;

        CHECK((raw->probeResolvedMask & PROBE_RESOLVED_KITTY_GRAPHICS) != 0);
        CHECK((raw->probeResolvedMask & PROBE_RESOLVED_KITTY_ANIMATION) != 0);
        CHECK(raw->capabilities.kittyGraphicsBasic);
        CHECK(raw->capabilities.kittyGraphicsAnimation);
    }

    if (profile->name != NULL && strcmp(profile->name, "kitty-basic-only") == 0)
    {
        Context *raw = (Context *)context;

        CHECK((raw->probeResolvedMask & PROBE_RESOLVED_KITTY_GRAPHICS) != 0);
        CHECK((raw->probeResolvedMask & PROBE_RESOLVED_KITTY_ANIMATION) == 0);
        CHECK((raw->probeResolvedMask & PROBE_RESOLVED_KITTY_ANIMATION_ERROR) !=
              0);
        CHECK(raw->capabilities.kittyGraphicsBasic);
        CHECK(!raw->capabilities.kittyGraphicsAnimation);
    }

    if (profile->name != NULL && strcmp(profile->name, "kitty-forced") == 0)
    {
        Context *raw = (Context *)context;

        /* No probe ran (protocol_override): the vtable default record is kept,
         * so the explicit override still exposes basic + animation. */
        CHECK((raw->probeResolvedMask & PROBE_RESOLVED_KITTY_GRAPHICS) == 0);
        CHECK(raw->capabilities.kittyGraphicsBasic);
        CHECK(raw->capabilities.kittyGraphicsAnimation);
    }

    if (profile->sixelDraw != 0)
    {
        CHECK(Fake_DrawSixel(slave) == 0);
    }

    CHECK(Fake_WriteAll(ackPipe[1], &kAck, sizeof kAck) == 0);

    termage_context_destroy(context);
    (void)close(slave);
    (void)close(readyPipe[0]);
    (void)close(ackPipe[1]);

    for (waitIndex = 0; waitIndex < 100; ++waitIndex)
    {
        pid_t waited = waitpid(child, &childStatus, WNOHANG);
        if (waited == child)
        {
            break;
        }
        if (waited < 0 && errno != EINTR)
        {
            break;
        }
        {
            struct timespec pauseTime = {0, 10000000L};
            (void)nanosleep(&pauseTime, NULL);
        }
    }

    CHECK(waitIndex < 100);
    CHECK(WIFEXITED(childStatus));
    CHECK(WEXITSTATUS(childStatus) == 0);
    printf("fake-terminal profile %s: PASS\n", profile->name);
    return 0;
}

int main(int argc, char **argv)
{
    const FakeProfile *profile;

    if (argc == 2 && strcmp(argv[1], "--protocol-fixtures") == 0)
    {
        return Fake_RunProtocolFixtures();
    }

    if (argc != 3 || strcmp(argv[1], "--profile") != 0)
    {
        fprintf(stderr,
                "usage: %s --protocol-fixtures | --profile "
                "non-scroller|scroller|kitty-error|kitty-animation|"
                "kitty-basic-only|kitty-forced\n",
                argv[0]);
        return 2;
    }

    profile = Fake_FindProfile(argv[2]);
    if (profile == NULL)
    {
        fprintf(stderr, "unknown fake-terminal profile: %s\n", argv[2]);
        return 2;
    }

    return Fake_Run(profile);
}
