#define _GNU_SOURCE
#define _POSIX_C_SOURCE 200809L

#include "termage.h"
#include "core/core.h"
#include "detect/probe.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define CHECK(cond)                                                                                \
    do                                                                                             \
    {                                                                                              \
        if (!(cond))                                                                               \
        {                                                                                          \
            fprintf(stderr, "FAIL: %s:%d: %s\n", __FILE__, __LINE__, #cond);                       \
            return 1;                                                                              \
        }                                                                                          \
    } while (0)

static void SleepMilliseconds(long milliseconds)
{
    struct timespec duration;

    duration.tv_sec = (time_t)(milliseconds / 1000L);
    duration.tv_nsec = (milliseconds % 1000L) * 1000000L;
    (void)nanosleep(&duration, NULL);
}

static int DiscardWrite(void *userData, const void *data, size_t size)
{
    (void)userData;
    (void)data;
    (void)size;
    return 0;
}

static int TestNonTty(void)
{
    termage_context *context = NULL;
    int fd;

    fd = open("/dev/null", O_RDONLY);
    if (fd < 0)
    {
        return 0;
    }

    CHECK(termage_context_create(&context, NULL) == TERMAGE_STATUS_OK);
    CHECK(termage_detect(context, fd) == TERMAGE_STATUS_OK);
    termage_context_destroy(context);
    (void)close(fd);
    return 0;
}

static int TestPty(void)
{
    /* Still-image OK then a second Gi=31;OK for the animation (a=f) step.
     * Both can ride in one write: the probe consumes the first OK, emits the
     * a=T/a=f queries, then treats the next Gi=31 reply as animation. */
    static const char responses[] = "\x1b_Gi=31;OK\x1b\\"
                                    "\x1b[?62;4c"
                                    "\x1b[6;28;14t"
                                    "\x1b[8;45;140t"
                                    "\x1b_Gi=31;OK\x1b\\";
    char *slaveName;
    pid_t child;
    int master;
    int slave;
    int childStatus;
    int waitIndex;
    ssize_t written;

    master = posix_openpt(O_RDWR | O_NOCTTY);
    if (master < 0 || grantpt(master) != 0 || unlockpt(master) != 0)
    {
        if (master >= 0)
        {
            (void)close(master);
        }
        fputs("SKIP: no usable pty\n", stdout);
        return 0;
    }

    slaveName = ptsname(master);
    if (slaveName == NULL)
    {
        (void)close(master);
        fputs("SKIP: pty has no slave name\n", stdout);
        return 0;
    }

    slave = open(slaveName, O_RDWR | O_NOCTTY);
    if (slave < 0)
    {
        (void)close(master);
        fputs("SKIP: pty slave could not be opened\n", stdout);
        return 0;
    }

    child = fork();
    if (child < 0)
    {
        (void)close(slave);
        (void)close(master);
        fputs("SKIP: fork failed\n", stdout);
        return 0;
    }

    if (child == 0)
    {
        termage_config config;
        termage_cell_metrics metrics;
        termage_context *childContext = NULL;
        termage_protocol protocol;
        termage_status status;

        (void)close(master);
        config.write_fd = -1;
        config.write_fn = NULL;
        config.write_user_data = NULL;
        config.probe_timeout_ms = 500;
        config.protocol_override = 0;
        config.color_depth_hint = 0;
        config.background_rgba = 0;
        config.sixel_dither = 0;
        status = termage_context_create(&childContext, &config);
        if (status != TERMAGE_STATUS_OK)
        {
            _exit(10);
        }

        status = termage_detect(childContext, slave);
        if (status != TERMAGE_STATUS_OK ||
            termage_context_get_protocol(childContext, &protocol) != TERMAGE_STATUS_OK ||
            termage_context_get_cell_metrics(childContext, &metrics) != TERMAGE_STATUS_OK ||
            protocol != TERMAGE_PROTOCOL_KITTY_GRAPHICS || metrics.cell_width_px != 14u ||
            metrics.cell_height_px != 28u || metrics.grid_cols != 140u || metrics.grid_rows != 45u)
        {
            termage_context_destroy(childContext);
            _exit(11);
        }

        termage_context_destroy(childContext);
        _exit(0);
    }

    (void)close(slave);
    SleepMilliseconds(50L);
    written = write(master, responses, sizeof responses - 1u);
    if (written != (ssize_t)(sizeof responses - 1u))
    {
        (void)kill(child, SIGTERM);
        (void)waitpid(child, NULL, 0);
        (void)close(master);
        return 1;
    }

    childStatus = 0;
    for (waitIndex = 0; waitIndex < 200; ++waitIndex)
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

        SleepMilliseconds(10L);
    }

    if (waitIndex == 200)
    {
        (void)kill(child, SIGTERM);
        (void)waitpid(child, &childStatus, 0);
        (void)close(master);
        fprintf(stderr, "FAIL: probe child exceeded timeout\n");
        return 1;
    }

    (void)close(master);
    CHECK(WIFEXITED(childStatus));
    CHECK(WEXITSTATUS(childStatus) == 0);
    return 0;
}

static int TestPassthroughRetrieval(void)
{
    static const uint8_t input[] = {'a', '\n', 'x'};
    termage_config config;
    termage_context *context = NULL;
    uint8_t first[2];
    uint8_t rest[4];
    size_t count = 0u;

    config.write_fd = -1;
    config.write_fn = DiscardWrite;
    config.write_user_data = NULL;
    config.probe_timeout_ms = 200;
    config.protocol_override = 0;
    config.color_depth_hint = 0;
    config.background_rgba = 0;
    config.sixel_dither = 0;

    CHECK(termage_context_create(&context, &config) == TERMAGE_STATUS_OK);
    CHECK(termage_probe_begin(context) == TERMAGE_STATUS_OK);
    CHECK(termage_probe_feed(context, input, sizeof input) == TERMAGE_STATUS_OK);

    CHECK(termage_probe_read_passthrough(context, first, sizeof first, &count) ==
          TERMAGE_STATUS_OK);
    CHECK(count == sizeof first);
    CHECK(memcmp(first, input, sizeof first) == 0);
    CHECK(termage_probe_read_passthrough(context, rest, sizeof rest, &count) == TERMAGE_STATUS_OK);
    CHECK(count == 1u);
    CHECK(rest[0] == input[2]);
    CHECK(termage_probe_read_passthrough(context, rest, sizeof rest, &count) == TERMAGE_STATUS_OK);
    CHECK(count == 0u);
    CHECK(termage_probe_end(context, NULL) == TERMAGE_STATUS_OK);
    termage_context_destroy(context);
    return 0;
}

static int TestPassthroughFinishesPartialEscape(void)
{
    static const uint8_t input[] = {'q', 0x1Bu};
    termage_config config;
    termage_context *context = NULL;
    uint8_t output[sizeof input];
    size_t count = 0u;

    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.write_fn = DiscardWrite;
    CHECK(termage_context_create(&context, &config) == TERMAGE_STATUS_OK);
    CHECK(termage_probe_begin(context) == TERMAGE_STATUS_OK);
    CHECK(termage_probe_feed(context, input, sizeof input) == TERMAGE_STATUS_OK);
    CHECK(termage_probe_end(context, NULL) == TERMAGE_STATUS_OK);
    CHECK(termage_probe_read_passthrough(context, output, sizeof output, &count) ==
          TERMAGE_STATUS_OK);
    CHECK(count == sizeof input);
    CHECK(memcmp(output, input, sizeof input) == 0);
    termage_context_destroy(context);
    return 0;
}

static int TestFractionalWindowGeometry(void)
{
    static const char cellReply[] = "\x1b[6;10;10t";
    static const char geometryReply[] = "\x1b[8;10;10t\x1b[4;101;101t";
    termage_config config;
    Context context;

    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.write_fn = DiscardWrite;
    CHECK(Context_Init(&context, &config) == TERMAGE_STATUS_OK);
    context.probeQueryMask = PROBE_QUERY_CELL | PROBE_QUERY_GRID | PROBE_QUERY_WINDOW;
    CHECK(Probe_Begin(&context) == TERMAGE_STATUS_OK);
    CHECK(Probe_Feed(&context, cellReply, sizeof cellReply - 1U) == TERMAGE_STATUS_OK);
    CHECK((context.probeResolvedMask & PROBE_RESOLVED_CELL) != 0);
    CHECK(!Probe_IsComplete(&context));
    CHECK(Probe_Feed(&context, geometryReply, sizeof geometryReply - 1U) == TERMAGE_STATUS_OK);
    CHECK(Probe_IsComplete(&context));
    CHECK(context.windowPixelWidth == 101U);
    CHECK(context.windowPixelHeight == 101U);
    CHECK(context.windowGridCols == 10U);
    CHECK(context.windowGridRows == 10U);
    CHECK(Probe_End(&context) == TERMAGE_STATUS_OK);
    Context_Deinit(&context);
    return 0;
}

int main(void)
{
    CHECK(TestNonTty() == 0);
    CHECK(TestPty() == 0);
    CHECK(TestPassthroughRetrieval() == 0);
    CHECK(TestPassthroughFinishesPartialEscape() == 0);
    CHECK(TestFractionalWindowGeometry() == 0);
    return 0;
}
