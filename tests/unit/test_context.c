#include "core.h"
#include "termage.h"

#include <stdio.h>
#include <string.h>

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
