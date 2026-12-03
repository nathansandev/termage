#include "termage.h"

#include <stdio.h>
#include <string.h>

#define CHECK(cond)                                                                                \
    do                                                                                             \
    {                                                                                              \
        if (!(cond))                                                                               \
        {                                                                                          \
            fprintf(stderr, "FAIL: %s:%d: %s\n", __FILE__, __LINE__, #cond);                       \
            return 1;                                                                              \
        }                                                                                          \
    } while (0)

typedef struct Capture
{
    size_t bytes;
    int calls;
} Capture;

static int CaptureWrite(void *userData, const void *data, size_t size)
{
    Capture *capture = userData;
    (void)data;
    capture->calls += 1;
    capture->bytes += size;
    return 0;
}

int main(void)
{
    termage_context *context = NULL;
    termage_image *image = NULL;
    termage_config config;
    Capture capture;
    uint8_t pixel[4] = {1, 2, 3, 255};
    termage_status status;
    const char fakePng[] = "\x89PNG\r\n\x1a\n";

    memset(&capture, 0, sizeof capture);
    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.write_fn = CaptureWrite;
    config.write_user_data = &capture;

    CHECK(termage_context_create(&context, &config) == TERMAGE_STATUS_OK);

    /* undetected context: draw returns UNSUPPORTED and emits nothing */
    status = termage_image_create_rgba(context, pixel, 1, 1, 4, &image);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(image != NULL);

    status = termage_draw(context, image, NULL);
    CHECK(status == TERMAGE_STATUS_UNSUPPORTED);
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);
    CHECK(capture.calls == 0);
    CHECK(capture.bytes == 0);

    /* clear_screen same */
    status = termage_clear_screen(context);
    CHECK(status == TERMAGE_STATUS_UNSUPPORTED);
    CHECK(termage_flush(context) == TERMAGE_STATUS_OK);
    CHECK(capture.calls == 0);
    CHECK(capture.bytes == 0);

    /* load_png is implemented: garbage bytes -> DECODE */
    status = termage_image_load_png(context, fakePng, sizeof fakePng - 1u, &image);
    CHECK(status == TERMAGE_STATUS_DECODE);

    termage_image_destroy(image);
    termage_context_destroy(context);

    memset(&capture, 0, sizeof capture);
    config.protocol_override = TERMAGE_PROTOCOL_BLOCKFIT;
    CHECK(termage_context_create(&context, &config) == TERMAGE_STATUS_OK);
    image = NULL;
    CHECK(termage_image_create_rgba(context, pixel, 1, 1, 4, &image) == TERMAGE_STATUS_OK);
    CHECK(termage_draw(context, NULL, NULL) == TERMAGE_STATUS_INVALID_ARGUMENT);
    {
        termage_placement placement;
        memset(&placement, 0, sizeof placement);
        placement.cols = 1U;
        placement.rows = 1U;
        placement.halign = -1;
        placement.valign = -1;
        CHECK(termage_draw(context, image, &placement) == TERMAGE_STATUS_OK);
        CHECK(termage_flush(context) == TERMAGE_STATUS_OK);
        CHECK(capture.calls > 0);
    }
    termage_image_destroy(image);
    termage_context_destroy(context);
    return 0;
}
