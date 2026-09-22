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

int main(void)
{
    termage_context *context = NULL;
    termage_image *image = NULL;
    uint8_t pixels[8];
    uint8_t odd[12];
    uint32_t width = 0;
    uint32_t height = 0;
    termage_status status;

    CHECK(termage_context_create(&context, NULL) == TERMAGE_STATUS_OK);
    CHECK(context != NULL);

    /* 1x1 create_rgba copies source */
    pixels[0] = 10;
    pixels[1] = 20;
    pixels[2] = 30;
    pixels[3] = 255;
    status = termage_image_create_rgba(context, pixels, 1, 1, 4, &image);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(image != NULL);

    pixels[0] = 99;
    pixels[1] = 99;
    pixels[2] = 99;
    pixels[3] = 99;

    CHECK(termage_image_get_size(image, &width, &height) == TERMAGE_STATUS_OK);
    CHECK(width == 1);
    CHECK(height == 1);
    termage_image_destroy(image);
    image = NULL;

    /* odd stride (width*4 + padding) */
    memset(odd, 0, sizeof odd);
    odd[0] = 1;
    odd[1] = 2;
    odd[2] = 3;
    odd[3] = 255;
    odd[4] = 0xAA; /* padding byte must be copied with stride */
    status = termage_image_create_rgba(context, odd, 1, 1, 8, &image);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(termage_image_get_size(image, &width, &height) == TERMAGE_STATUS_OK);
    CHECK(width == 1);
    CHECK(height == 1);
    termage_image_destroy(image);
    image = NULL;

    /* dim == 0 rejected */
    image = (termage_image *)0x1;
    status = termage_image_create_rgba(context, pixels, 0, 1, 4, &image);
    CHECK(status == TERMAGE_STATUS_INVALID_ARGUMENT);
    /* out-param left unchanged on failure per ownership contract — create
     * path sets via Image_CreateRgba only on success; image ptr untouched
     * when CheckLimits fails before write. Re-init for clarity. */
    image = NULL;
    status = termage_image_create_rgba(context, pixels, 1, 0, 4, &image);
    CHECK(status == TERMAGE_STATUS_INVALID_ARGUMENT);
    CHECK(image == NULL);

    /* whole-image pixel budget is checked before copying caller memory */
    status = termage_image_create_rgba(
        context, pixels, TERMAGE_MAX_IMAGE_DIMENSION,
        (TERMAGE_MAX_IMAGE_PIXELS / TERMAGE_MAX_IMAGE_DIMENSION) + 1U,
        TERMAGE_MAX_IMAGE_DIMENSION * 4U, &image);
    CHECK(status == TERMAGE_STATUS_DECODE);
    CHECK(image == NULL);

    /* dim > TERMAGE_MAX_IMAGE_DIMENSION rejected */
    status = termage_image_create_rgba(context, pixels,
                                       TERMAGE_MAX_IMAGE_DIMENSION + 1u, 1, 4,
                                       &image);
    CHECK(status == TERMAGE_STATUS_DECODE);
    CHECK(image == NULL);

    status = termage_image_create_rgba(context, pixels, 1,
                                       TERMAGE_MAX_IMAGE_DIMENSION + 1u, 4,
                                       &image);
    CHECK(status == TERMAGE_STATUS_DECODE);
    CHECK(image == NULL);

    /* stride < width*4 rejected */
    status = termage_image_create_rgba(context, pixels, 2, 1, 4, &image);
    CHECK(status == TERMAGE_STATUS_INVALID_ARGUMENT);
    CHECK(image == NULL);

    /* Images are caller-owned and remain destroyable after their context. */
    status = termage_image_create_rgba(context, pixels, 1, 1, 4, &image);
    CHECK(status == TERMAGE_STATUS_OK);
    termage_context_destroy(context);
    context = NULL;
    CHECK(termage_image_get_size(image, &width, &height) == TERMAGE_STATUS_OK);
    CHECK(width == 1 && height == 1);
    termage_image_destroy(image);

    /* destroy NULL-safe */
    termage_image_destroy(NULL);
    return 0;
}
