#include "termage.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

static const uint8_t k_frame0[16] = {
    255, 0,   0,   255, 0,   255, 0,   255,
    0,   0,   255, 255, 255, 255, 0,   255,
};

static const uint8_t k_frame1[16] = {
    0,   255, 255, 255, 255, 0,   255, 255,
    255, 255, 255, 255, 0,   0,   0,   255,
};

static int exercise_abi(void)
{
    termage_config config = {0};
    termage_context *context = NULL;
    termage_image *image = NULL;
    termage_animation *animation = NULL;
    const uint8_t *pixels = NULL;
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t count = 0;
    uint32_t delay = 0;
    uint32_t stride = 0;
    size_t passthrough = 99;
    int ok = 0;

    config.write_fd = -1;
    config.protocol_override = TERMAGE_PROTOCOL_HALFBLOCK;

    if (termage_context_create(&context, &config) != TERMAGE_STATUS_OK)
        goto done;
    if (termage_probe_read_passthrough(context, NULL, 0, &passthrough) !=
            TERMAGE_STATUS_OK ||
        passthrough != 0)
        goto done;
    if (termage_image_load_gif(context, "not a gif", 9, &image) !=
        TERMAGE_STATUS_DECODE)
        goto done;
    if (termage_image_create_rgba(context, k_frame0, 2, 2, 8, &image) !=
        TERMAGE_STATUS_OK)
        goto done;
    if (termage_image_get_size(image, &width, &height) != TERMAGE_STATUS_OK ||
        width != 2 || height != 2)
        goto done;
    if (termage_animation_create(context, &animation) != TERMAGE_STATUS_OK)
        goto done;
    if (termage_animation_feed_frame(animation, k_frame0, 2, 2, 8, 40) !=
            TERMAGE_STATUS_OK ||
        termage_animation_feed_frame(animation, k_frame1, 2, 2, 8, 0) !=
            TERMAGE_STATUS_OK)
        goto done;
    if (termage_animation_set_loop(animation, 2) != TERMAGE_STATUS_OK)
        goto done;
    if (termage_animation_get_frame_count(animation, &count) !=
            TERMAGE_STATUS_OK ||
        count != 2)
        goto done;
    if (termage_animation_get_size(animation, &width, &height) !=
            TERMAGE_STATUS_OK ||
        width != 2 || height != 2)
        goto done;
    if (termage_animation_get_frame_delay(animation, 0, &delay) !=
            TERMAGE_STATUS_OK ||
        delay != 40)
        goto done;
    if (termage_animation_get_frame_delay(animation, 1, &delay) !=
            TERMAGE_STATUS_OK ||
        delay != 100)
        goto done;
    if (termage_animation_get_frame_pixels(animation, 1, &pixels, &stride) !=
            TERMAGE_STATUS_OK ||
        pixels == NULL || stride != 8 || memcmp(pixels, k_frame1, 16) != 0)
        goto done;
    if (termage_animation_stop(animation) != TERMAGE_STATUS_OK)
        goto done;

    ok = 1;

done:
    termage_animation_destroy(animation);
    termage_image_destroy(image);
    termage_context_destroy(context);
    return ok;
}

int main(void)
{
    static const char token[] = "hello world";

    if (!exercise_abi())
        return 1;
    (void)fwrite(token, 1, sizeof token - 1, stdout);
    return 0;
}
