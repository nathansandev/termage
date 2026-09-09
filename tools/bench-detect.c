#define _GNU_SOURCE
#define _POSIX_C_SOURCE 200809L

/* bench-detect — wall-time harness for termage_detect fast paths.
 *
 * Measures:
 *   1. Tier A cell-only path (PROBE_QUERY_CELL, answered).
 *   2. Full-probe worst case on a pty: DA1 + cell answered, Kitty graphics silent,
 *      probeSkipKittyGraphicsWait=0 → holds until the ~200 ms deadline.
 *   3. Adaptive early-exit: same answers with probeSkipKittyGraphicsWait=1.
 *   4. Tier B Kitty graphics|DA1|cell miss: 50 ms deadline, no reply.
 *   5. Late-Kitty-graphics drain regression: FULL + skipKittyWait, DA1+cell
 *      immediate, Kitty graphics reply delayed ~30 ms — must resolve the
 *      protocol and leave the pty empty.
 *   6. Real xterm DA1 sixel: FULL + skipKittyWait, real Debian xterm DA1
 *      (attr 4 = sixel) + cell immediate — must resolve sixel, pty empty.
 *
 * Build via CMake target bench_detect, or:
 *   cc -std=c17 -Iinclude -Isrc -Isrc/core -Isrc/detect \
 *      tools/bench-detect.c build/libtermage.a -lm -o bench-detect
 */

#include "core/core.h"
#include "detect/detect.h"
#include "detect/probe.h"
#include "detect/termios_util.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static double Bench_NowMs(void)
{
    struct timespec ts;

    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
    {
        return 0.0;
    }

    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1000000.0;
}

static void Bench_SleepMs(long milliseconds)
{
    struct timespec duration;

    duration.tv_sec = (time_t)(milliseconds / 1000L);
    duration.tv_nsec = (milliseconds % 1000L) * 1000000L;
    (void)nanosleep(&duration, NULL);
}

static int Bench_OpenPty(int *masterOut, int *slaveOut)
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

    *masterOut = master;
    *slaveOut = slave;
    return 0;
}

/* Responder child writes canned replies on master after a short delay. */
static double Bench_ProbeOnce(int skipKittyWait, int queryMask, int timeoutMs,
                              int answerDa1Cell, int answerKittyGraphics)
{
    static const char da1Cell[] = "\x1b[?62c"
                                  "\x1b[6;16;8t";
    static const char cellOnly[] = "\x1b[6;16;8t";
    static const char kittyGraphicsOk[] = "\x1b_Gi=31;OK\x1b\\";
    int master = -1;
    int slave = -1;
    pid_t child;
    Context context;
    termage_config config;
    TermiosSaved saved;
    double t0;
    double t1;

    if (Bench_OpenPty(&master, &slave) != 0)
    {
        fputs("bench: SKIP pty unavailable\n", stderr);
        return -1.0;
    }

    child = fork();
    if (child < 0)
    {
        (void)close(master);
        (void)close(slave);
        return -1.0;
    }

    if (child == 0)
    {
        (void)close(slave);
        Bench_SleepMs(30L);
        if (answerDa1Cell)
        {
            if (queryMask == PROBE_QUERY_CELL)
            {
                (void)write(master, cellOnly, sizeof cellOnly - 1u);
            }
            else
            {
                (void)write(master, da1Cell, sizeof da1Cell - 1u);
            }
        }
        if (answerKittyGraphics)
        {
            (void)write(master, kittyGraphicsOk, sizeof kittyGraphicsOk - 1u);
        }
        Bench_SleepMs(500L);
        _exit(0);
    }

    (void)close(master);

    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.probe_timeout_ms = timeoutMs;
    if (Context_Init(&context, &config) != TERMAGE_STATUS_OK)
    {
        (void)kill(child, SIGTERM);
        (void)waitpid(child, NULL, 0);
        (void)close(slave);
        return -1.0;
    }

    context.probeSkipKittyGraphicsWait = skipKittyWait;
    context.probeQueryMask = queryMask;
    context.probeTimeoutMs = timeoutMs;

    if (!Termios_SaveRaw(slave, &saved))
    {
        Context_Deinit(&context);
        (void)kill(child, SIGTERM);
        (void)waitpid(child, NULL, 0);
        (void)close(slave);
        return -1.0;
    }

    context.writeFd = slave;
    t0 = Bench_NowMs();
    (void)Probe_Run(&context, slave);
    t1 = Bench_NowMs();
    context.writeFd = -1;
    Termios_Restore(slave, &saved);
    Context_Deinit(&context);
    (void)close(slave);

    (void)kill(child, SIGTERM);
    (void)waitpid(child, NULL, 0);

    return t1 - t0;
}

static double Bench_TierAModeCheck(void)
{
    char *itermEnv[] = {(char *)"ITERM_SESSION_ID=w0t0p0:bench", NULL};
    EnvResult env;
    Context context;
    termage_config config;
    DetectProbeMode mode;
    termage_protocol protocol;

    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    if (Context_Init(&context, &config) != TERMAGE_STATUS_OK)
    {
        return -1.0;
    }

    if (Detect_EnvScan(itermEnv, &env) != TERMAGE_STATUS_OK)
    {
        Context_Deinit(&context);
        return -1.0;
    }

    mode = Detect_ProbeMode(&context, &env);
    protocol = Detect_Resolve(&context, &env, 0, 0);
    Context_Deinit(&context);

    if (mode != DETECT_PROBE_CELL || protocol != TERMAGE_PROTOCOL_ITERM2)
    {
        fprintf(stderr, "bench: Tier A path did not resolve as expected\n");
        return -1.0;
    }

    return 0.0;
}

/* Count non-blocking bytes still readable on fd (0 = drained). */
static ssize_t Bench_PendingBytes(int fd)
{
    uint8_t scratch[512];
    ssize_t total = 0;
    int flags;
    int restored = 0;

    flags = fcntl(fd, F_GETFL);
    if (flags < 0)
    {
        return -1;
    }

    if ((flags & O_NONBLOCK) == 0)
    {
        if (fcntl(fd, F_SETFL, flags | O_NONBLOCK) != 0)
        {
            return -1;
        }
        restored = 1;
    }

    for (;;)
    {
        ssize_t count = read(fd, scratch, sizeof scratch);

        if (count > 0)
        {
            if (total > (ssize_t)(SSIZE_MAX - count))
            {
                total = SSIZE_MAX;
                break;
            }
            total += count;
            continue;
        }

        if (count == 0)
        {
            break;
        }

        if (errno == EINTR)
        {
            continue;
        }

        if (errno == EAGAIN || errno == EWOULDBLOCK)
        {
            break;
        }

        total = -1;
        break;
    }

    if (restored != 0)
    {
        (void)fcntl(fd, F_SETFL, flags);
    }

    return total;
}

/*
 * Regression: TERM=xterm-256color style FULL probe with probeSkipKittyGraphicsWait
 * (the environment rules out Kitty graphics). DA1+cell arrive immediately so
 * IsComplete fires early; the Kitty graphics response is delayed ~30 ms and
 * must still be drained/parsed.
 */
static int Bench_LateKittyDrain(void)
{
    static const char da1Cell[] = "\x1b[?62c"
                                  "\x1b[6;16;8t";
    static const char kittyGraphicsOk[] = "\x1b_Gi=31;OK\x1b\\";
    static char *xtermEnv[] = {(char *)"TERM=xterm-256color", NULL};
    int master = -1;
    int slave = -1;
    pid_t child;
    Context context;
    termage_config config;
    TermiosSaved saved;
    EnvResult env;
    termage_protocol protocol;
    int kittyGraphicsProbed;
    int sixelProbed;
    ssize_t leftover;
    int protocolPass;
    int drainPass;
    double t0;
    double t1;

    if (Bench_OpenPty(&master, &slave) != 0)
    {
        fputs("bench: SKIP late-Kitty-graphics drain (pty unavailable)\n", stderr);
        return -1;
    }

    child = fork();
    if (child < 0)
    {
        (void)close(master);
        (void)close(slave);
        return -1;
    }

    if (child == 0)
    {
        (void)close(slave);
        /* DA1 + cell immediately — triggers adaptive early-exit. */
        (void)write(master, da1Cell, sizeof da1Cell - 1u);
        Bench_SleepMs(30L);
        /* Late Kitty graphics reply (tmux / slow path). */
        (void)write(master, kittyGraphicsOk, sizeof kittyGraphicsOk - 1u);
        Bench_SleepMs(500L);
        _exit(0);
    }

    (void)close(master);

    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.probe_timeout_ms = 200;
    if (Context_Init(&context, &config) != TERMAGE_STATUS_OK)
    {
        (void)kill(child, SIGTERM);
        (void)waitpid(child, NULL, 0);
        (void)close(slave);
        return -1;
    }

    if (Detect_EnvScan(xtermEnv, &env) != TERMAGE_STATUS_OK)
    {
        Context_Deinit(&context);
        (void)kill(child, SIGTERM);
        (void)waitpid(child, NULL, 0);
        (void)close(slave);
        return -1;
    }

    /* FULL mask (0 → ALL) + skip Kitty graphics wait, matching
     * TERM=xterm-256color. */
    context.probeSkipKittyGraphicsWait = 1;
    context.probeQueryMask = 0;
    context.probeTimeoutMs = 200;

    if (!Termios_SaveRaw(slave, &saved))
    {
        Context_Deinit(&context);
        (void)kill(child, SIGTERM);
        (void)waitpid(child, NULL, 0);
        (void)close(slave);
        return -1;
    }

    context.writeFd = slave;
    t0 = Bench_NowMs();
    (void)Probe_Run(&context, slave);
    t1 = Bench_NowMs();
    context.writeFd = -1;

    kittyGraphicsProbed = (context.probeResolvedMask & PROBE_RESOLVED_KITTY_GRAPHICS) != 0;
    sixelProbed = (context.probeResolvedMask & PROBE_RESOLVED_SIXEL) != 0;
    protocol = Detect_Resolve(&context, &env, kittyGraphicsProbed, sixelProbed);

    leftover = Bench_PendingBytes(slave);

    Termios_Restore(slave, &saved);
    Context_Deinit(&context);
    (void)close(slave);

    (void)kill(child, SIGTERM);
    (void)waitpid(child, NULL, 0);

    protocolPass = protocol == TERMAGE_PROTOCOL_KITTY_GRAPHICS ? 1 : 0;
    drainPass = leftover == 0 ? 1 : 0;

    printf("Late-Kitty-graphics drain (skipWait, +30ms): %8.3f ms\n", t1 - t0);
    printf("  resolved protocol == Kitty graphics: %s\n",
           protocolPass != 0 ? "PASS" : "FAIL");
    if (protocolPass == 0)
    {
        printf("  (got protocol=%d kittyGraphicsProbed=%d)\n", (int)protocol,
               kittyGraphicsProbed);
    }
    printf("  pty leftover bytes == 0:            %s\n",
           drainPass != 0 ? "PASS" : "FAIL");
    if (drainPass == 0)
    {
        printf("  (leftover=%zd)\n", leftover);
    }

    return protocolPass != 0 && drainPass != 0 ? 0 : 1;
}

static int Bench_SetXtermEnvironment(void)
{
    static const char *const names[] = {
        "TERMAGE_PROTOCOL",    "TERMAGE_CELL",       "TERM_PROGRAM",
        "KITTY_WINDOW_ID",     "GHOSTTY_RESOURCES_PATH",
        "WEZTERM_EXECUTABLE",  "ITERM_SESSION_ID",   "ALACRITTY_WINDOW_ID",
        "KONSOLE_VERSION",     "TMUX",               "STY",
        "COLORTERM"};
    size_t index;

    for (index = 0; index < sizeof names / sizeof names[0]; ++index)
    {
        if (unsetenv(names[index]) != 0)
        {
            return -1;
        }
    }

    return setenv("TERM", "xterm-256color", 1);
}

/*
 * Regression: real Debian xterm (398-1, sixel compiled in, decTerminalID
 * default 420) DA1 response includes attribute 4 (sixel). Exercise the full
 * termage_detect path with probeSkipKittyGraphicsWait=1, TERM=xterm-256color, and
 * DA1+cell replies. Must resolve SIXEL as a detected protocol, not an env
 * candidate, and leave the pty input queue empty.
 */
static int Bench_RealXtermDa1Sixel(void)
{
    /* Real xterm DA1: ESC[?63;1;2;4;6;9;15;22;28;29c  (4 = sixel). */
    static const char da1Cell[] = "\x1b[?63;1;2;4;6;9;15;22;28;29c"
                                  "\x1b[6;16;8t";
    int master = -1;
    int slave = -1;
    pid_t child;
    Context context;
    termage_config config;
    termage_status detectStatus;
    termage_protocol protocol;
    int kittyGraphicsProbed;
    int sixelProbed;
    ssize_t leftover;
    int protocolPass;
    int drainPass;
    double t0;
    double t1;

    if (Bench_SetXtermEnvironment() != 0)
    {
        fputs("bench: could not establish xterm environment\n", stderr);
        return -1;
    }

    if (Bench_OpenPty(&master, &slave) != 0)
    {
        fputs("bench: SKIP real-xterm DA1 sixel (pty unavailable)\n", stderr);
        return -1;
    }

    child = fork();
    if (child < 0)
    {
        (void)close(master);
        (void)close(slave);
        return -1;
    }

    if (child == 0)
    {
        (void)close(slave);
        /* DA1 (with sixel attr 4) + cell immediately. */
        (void)write(master, da1Cell, sizeof da1Cell - 1u);
        Bench_SleepMs(500L);
        _exit(0);
    }

    (void)close(master);

    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.probe_timeout_ms = 200;
    if (Context_Init(&context, &config) != TERMAGE_STATUS_OK)
    {
        (void)kill(child, SIGTERM);
        (void)waitpid(child, NULL, 0);
        (void)close(slave);
        return -1;
    }

    t0 = Bench_NowMs();
    detectStatus = termage_detect((termage_context *)&context, slave);
    t1 = Bench_NowMs();
    protocol = context.protocol;
    kittyGraphicsProbed = (context.probeResolvedMask & PROBE_RESOLVED_KITTY_GRAPHICS) != 0;
    sixelProbed = (context.probeResolvedMask & PROBE_RESOLVED_SIXEL) != 0;

    leftover = Bench_PendingBytes(slave);

    protocolPass = detectStatus == TERMAGE_STATUS_OK &&
                           context.protocolResolved &&
                           protocol == TERMAGE_PROTOCOL_SIXEL && sixelProbed
                       ? 1
                       : 0;

    Context_Deinit(&context);
    (void)close(slave);

    (void)kill(child, SIGTERM);
    (void)waitpid(child, NULL, 0);

    drainPass = leftover == 0 ? 1 : 0;

    printf("Real xterm DA1 sixel (skipWait):      %8.3f ms\n", t1 - t0);
    printf("  termage_detect protocol == sixel:   %s\n",
           protocolPass != 0 ? "PASS" : "FAIL");
    if (protocolPass == 0)
    {
        printf("  (status=%d protocol=%d sixelProbed=%d kittyGraphicsProbed=%d)\n",
               (int)detectStatus, (int)protocol, sixelProbed, kittyGraphicsProbed);
    }
    printf("  pty leftover bytes == 0:            %s\n",
           drainPass != 0 ? "PASS" : "FAIL");
    if (drainPass == 0)
    {
        printf("  (leftover=%zd)\n", leftover);
    }

    return protocolPass != 0 && drainPass != 0 ? 0 : 1;
}

int main(void)
{
    double tierACellMs;
    double fullWorstMs;
    double earlyExitMs;
    double tierBMissMs;
    int lateKittyStatus;
    int realXtermStatus;
    const int tierBMask =
        PROBE_QUERY_KITTY_GRAPHICS | PROBE_QUERY_DA1 | PROBE_QUERY_CELL;

    printf("termage bench-detect\n");
    printf("--------------------\n");

    if (Bench_TierAModeCheck() < 0.0)
    {
        fputs("FAIL: Tier A mode check\n", stderr);
        return 1;
    }

    tierACellMs = Bench_ProbeOnce(0, PROBE_QUERY_CELL, 200, 1, 0);
    if (tierACellMs < 0.0)
    {
        fputs("FAIL: Tier A cell-only measurement\n", stderr);
        return 1;
    }
    printf("Tier A cell-only (answered):          %8.3f ms\n", tierACellMs);

    fullWorstMs = Bench_ProbeOnce(0, 0, 200, 1, 0);
    if (fullWorstMs < 0.0)
    {
        fputs("FAIL: full-probe worst-case measurement\n", stderr);
        return 1;
    }
    printf("Full probe worst case (no Kitty graphics): %8.3f ms\n", fullWorstMs);

    earlyExitMs = Bench_ProbeOnce(1, 0, 200, 1, 0);
    if (earlyExitMs < 0.0)
    {
        fputs("FAIL: early-exit measurement\n", stderr);
        return 1;
    }
    printf("Adaptive early-exit (DA1+cell):       %8.3f ms\n", earlyExitMs);

    tierBMissMs = Bench_ProbeOnce(0, tierBMask, 50, 0, 0);
    if (tierBMissMs < 0.0)
    {
        fputs("FAIL: Tier B miss measurement\n", stderr);
        return 1;
    }
    printf("Tier B Kitty graphics|DA1|cell miss (50ms): %8.3f ms\n", tierBMissMs);

    lateKittyStatus = Bench_LateKittyDrain();
    if (lateKittyStatus < 0)
    {
        fputs("FAIL: late-Kitty-graphics drain setup\n", stderr);
        return 1;
    }
    if (lateKittyStatus != 0)
    {
        fputs("FAIL: late-Kitty-graphics drain regression\n", stderr);
        return 1;
    }

    realXtermStatus = Bench_RealXtermDa1Sixel();
    if (realXtermStatus < 0)
    {
        fputs("FAIL: real-xterm DA1 sixel setup\n", stderr);
        return 1;
    }
    if (realXtermStatus != 0)
    {
        fputs("FAIL: real-xterm DA1 sixel regression\n", stderr);
        return 1;
    }

    printf("--------------------\n");
    printf("Notes:\n");
    printf("  - \"Full probe worst case\" approximates pre-Phase-1 cost when a\n");
    printf("    terminal answered DA1/cell but not Kitty graphics (~probe_timeout_ms).\n");
    printf("  - Tier A now sends a cell query so metricsExact is true.\n");
    printf("  - Tier B sends Kitty graphics+DA1+cell under the 50 ms deadline.\n");
    printf("  - Late-Kitty-graphics drain catches a delayed response after DA1+cell\n");
    printf("    early-exit and asserts the pty input queue is empty.\n");
    printf("  - Real xterm DA1 sixel uses the Debian xterm-398 DA1 string\n");
    printf("    (attr 4 = sixel) and asserts resolved protocol == sixel.\n");

    return 0;
}
