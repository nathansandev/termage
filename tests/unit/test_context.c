#include "core.h"
#include "termage.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CHECK(cond)                                                            \
    do                                                                         \
    {                                                                          \
        if (!(cond))                                                           \
        {                                                                      \
            fprintf(stderr, "FAIL: %s:%d: %s\n", __FILE__, __LINE__, #cond);   \
            return 1;                                                          \
        }                                                                      \
    } while (0)

static int CaptureWrite(void *userData, const void *data, size_t size)
{
    (void)userData;
    (void)data;
    (void)size;
    return 0;
}

static int ExpectInvalid(const termage_config *config)
{
    termage_context *context = (termage_context *)0x1;
    termage_status status;

    status = termage_context_create(&context, config);
    if (status != TERMAGE_STATUS_INVALID_ARGUMENT)
    {
        fprintf(stderr, "FAIL: expected INVALID_ARGUMENT, got %s\n",
                termage_status_string(status));
        if (context != NULL && context != (termage_context *)0x1)
        {
            termage_context_destroy(context);
        }
        return 1;
    }
    if (context != NULL)
    {
        fprintf(stderr, "FAIL: context not left NULL on invalid config\n");
        if (context != (termage_context *)0x1)
        {
            termage_context_destroy(context);
        }
        return 1;
    }
    return 0;
}

static int TestFlushRetainsOnlyUnwrittenBytes(void)
{
    int pipeFds[2];
    int flags;
    termage_config config;
    termage_context *publicContext = NULL;
    Context *context;
    uint8_t *payload;
    size_t payloadSize = 128U * 1024U;
    uint8_t drain[4096];
    size_t drained = 0U;
    termage_status status;

    CHECK(pipe(pipeFds) == 0);
    flags = fcntl(pipeFds[1], F_GETFL, 0);
    CHECK(flags >= 0);
    CHECK(fcntl(pipeFds[1], F_SETFL, flags | O_NONBLOCK) == 0);

    memset(&config, 0, sizeof config);
    config.write_fd = pipeFds[1];
    CHECK(termage_context_create(&publicContext, &config) == TERMAGE_STATUS_OK);
    context = (Context *)publicContext;
    payload = malloc(payloadSize);
    CHECK(payload != NULL);
    memset(payload, 0xA5, payloadSize);
    CHECK(Context_Emit(context, payload, payloadSize) == TERMAGE_STATUS_OK);

    status = Context_Flush(context);
    CHECK(status == TERMAGE_STATUS_IO);
    CHECK(context->emitBuffer.count > 0U);
    CHECK(context->emitBuffer.count < payloadSize);
    CHECK(memcmp(context->emitBuffer.data, payload +
                 (payloadSize - context->emitBuffer.count),
                 context->emitBuffer.count) == 0);

    flags = fcntl(pipeFds[0], F_GETFL, 0);
    CHECK(flags >= 0);
    CHECK(fcntl(pipeFds[0], F_SETFL, flags | O_NONBLOCK) == 0);
    while (read(pipeFds[0], drain, sizeof drain) > 0)
    {
        /* Make room for the preserved suffix on the retry. */
    }

    /* The nonblocking pipe is empty now; the second flush must send only the
     * suffix which the first write did not accept. */
    CHECK(Context_Flush(context) == TERMAGE_STATUS_OK);
    CHECK(context->emitBuffer.count == 0U);

    while (read(pipeFds[0], drain, sizeof drain) > 0)
    {
        drained += sizeof drain;
    }
    CHECK(drained > 0U);

    free(payload);
    termage_context_destroy(publicContext);
    close(pipeFds[0]);
    close(pipeFds[1]);
    return 0;
}

int main(void)
{
    termage_context *context = NULL;
    termage_config config;
    termage_protocol protocol = TERMAGE_PROTOCOL_KITTY_GRAPHICS;
    termage_status status;

    /* create/destroy cycle with defaults */
    status = termage_context_create(&context, NULL);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(context != NULL);
    CHECK(termage_context_get_protocol(context, &protocol) ==
          TERMAGE_STATUS_OK);
    CHECK(protocol == TERMAGE_PROTOCOL_NONE);
    CHECK(((Context *)context)->probeTimeoutMs ==
          TERMAGE_DEFAULT_PROBE_TIMEOUT_MS);
    CHECK(((Context *)context)->probeTimeoutMs == 200);
    CHECK(((Context *)context)->backgroundRgba == TERMAGE_DEFAULT_BG_RGBA);
    CHECK(((Context *)context)->backgroundRgba == 0xFF000000u);
    termage_context_destroy(context);
    context = NULL;
    termage_context_destroy(NULL);

    /* defaults applied via empty config (0 timeout -> 200, 0 bg -> black) */
    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    status = termage_context_create(&context, &config);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(context != NULL);
    CHECK(termage_context_get_protocol(context, &protocol) ==
          TERMAGE_STATUS_OK);
    CHECK(protocol == TERMAGE_PROTOCOL_NONE);
    CHECK(((Context *)context)->probeTimeoutMs == 200);
    CHECK(((Context *)context)->backgroundRgba == 0xFF000000u);
    termage_context_destroy(context);
    context = NULL;

    CHECK(TestFlushRetainsOnlyUnwrittenBytes() == 0);

    /* invalid: protocol_override=99 */
    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.protocol_override = 99;
    CHECK(ExpectInvalid(&config) == 0);

    /* invalid: color_depth_hint=13 */
    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.color_depth_hint = 13;
    CHECK(ExpectInvalid(&config) == 0);

    /* invalid: probe_timeout_ms=-1 */
    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.probe_timeout_ms = -1;
    CHECK(ExpectInvalid(&config) == 0);

    /* invalid: probe_timeout_ms=99999 */
    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.probe_timeout_ms = 99999;
    CHECK(ExpectInvalid(&config) == 0);

    /* invalid: both write_fn and write_fd >= 0 */
    memset(&config, 0, sizeof config);
    config.write_fd = 1;
    config.write_fn = CaptureWrite;
    CHECK(ExpectInvalid(&config) == 0);

    /* explicit defaults: timeout 200 path and bg default */
    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.probe_timeout_ms = 0; /* means default 200 */
    config.background_rgba = 0;  /* means default black */
    status = termage_context_create(&context, &config);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(context != NULL);
    termage_context_destroy(context);

    return 0;
}
