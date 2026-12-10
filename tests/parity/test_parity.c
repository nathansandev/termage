#include "codec/codec.h"
#include "codec/jpeg_backend.h"
#include "codec/webp_backend.h"
#include "core/core.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef termage_status (*ParityLoader)(termage_context *context,
                                       const void *data, size_t size,
                                       termage_image **image);

typedef struct ParityFixture
{
    const char *format;
    const char *name;
    uint32_t width;
    uint32_t height;
    ParityLoader loader;
} ParityFixture;

static const char *const k_fixturePrefixes[] = {
    "tests/fixtures/",
    "../tests/fixtures/",
    "../../tests/fixtures/",
    "../../../tests/fixtures/",
};

static const ParityFixture k_fixtures[] = {
    {"jpeg", "jpeg/baseline_gradient.jpg", 8u, 6u,
     termage_image_load_jpeg},
    {"jpeg", "jpeg/progressive.jpg", 8u, 6u, termage_image_load_jpeg},
    {"jpeg", "jpeg/grayscale_4x4.jpg", 4u, 4u, termage_image_load_jpeg},
    {"jpeg", "jpeg/one_by_one.jpg", 1u, 1u, termage_image_load_jpeg},
    {"webp", "webp/lossy_gradient.webp", 8u, 6u, termage_image_load_webp},
    {"webp", "webp/lossless_exact.webp", 8u, 6u,
     termage_image_load_webp},
    {"webp", "webp/lossy_alpha.webp", 4u, 4u, termage_image_load_webp},
    {"webp", "webp/one_pixel_lossless.webp", 1u, 1u,
     termage_image_load_webp},
};

static termage_status Parity_ReadFixture(const char *name, uint8_t **data,
                                         size_t *size)
{
    char path[256];
    size_t index;

    for (index = 0u;
         index < sizeof k_fixturePrefixes / sizeof k_fixturePrefixes[0];
         ++index)
    {
        int length = snprintf(path, sizeof path, "%s%s",
                              k_fixturePrefixes[index], name);
        termage_status status;

        if (length < 0 || (size_t)length >= sizeof path)
        {
            return TERMAGE_STATUS_IO;
        }

        status = File_Read(path, data, size);

        if (status == TERMAGE_STATUS_OK)
        {
            return status;
        }

        if (status != TERMAGE_STATUS_IO)
        {
            return status;
        }
    }

    return TERMAGE_STATUS_IO;
}

static int Parity_WriteHex(FILE *output, const uint8_t *data, size_t size)
{
    static const char k_hex[] = "0123456789abcdef";
    size_t index;

    for (index = 0u; index < size; ++index)
    {
        if (fputc(k_hex[data[index] >> 4u], output) == EOF ||
            fputc(k_hex[data[index] & 0x0Fu], output) == EOF)
        {
            return 0;
        }
    }

    return 1;
}

static int Parity_WriteFixture(FILE *output, const ParityFixture *fixture)
{
    uint8_t *data = NULL;
    size_t size = 0u;
    termage_image *image = NULL;
    const Image *internalImage;
    size_t pixelBytes;
    termage_status status;

    status = Parity_ReadFixture(fixture->name, &data, &size);

    if (status == TERMAGE_STATUS_IO)
    {
        puts("SKIP: parity fixtures are unavailable");
        return -1;
    }

    if (status != TERMAGE_STATUS_OK)
    {
        fprintf(stderr, "parity: could not read %s (%s)\n", fixture->name,
                termage_status_string(status));
        free(data);
        return 0;
    }

    status = fixture->loader(NULL, data, size, &image);

    if (status != TERMAGE_STATUS_OK || image == NULL)
    {
        fprintf(stderr, "parity: could not decode %s (%s)\n", fixture->name,
                termage_status_string(status));
        free(data);
        return 0;
    }

    internalImage = (const Image *)image;

    if (internalImage->width != fixture->width ||
        internalImage->height != fixture->height ||
        internalImage->stride != fixture->width * 4u)
    {
        fprintf(stderr,
                "parity: unexpected structure for %s: got %u x %u stride %u\n",
                fixture->name, internalImage->width, internalImage->height,
                internalImage->stride);
        termage_image_destroy(image);
        free(data);
        return 0;
    }

    pixelBytes = (size_t)internalImage->stride * (size_t)internalImage->height;

    if (fprintf(output, "%s|%s|%u|%u|%u|", fixture->format, fixture->name,
                internalImage->width, internalImage->height,
                internalImage->stride) < 0 ||
        !Parity_WriteHex(output, internalImage->pixels, pixelBytes) ||
        fputc('\n', output) == EOF)
    {
        termage_image_destroy(image);
        free(data);
        return 0;
    }

    termage_image_destroy(image);
    free(data);
    return 1;
}

static int Parity_WriteWebpAnimation(FILE *output)
{
    static const char k_fixtureName[] = "webp/animated.webp";
    uint8_t *data = NULL;
    size_t size = 0u;
    termage_animation *animation = NULL;
    uint32_t frameCount = 0u;
    uint32_t frameIndex;
    termage_status status;

    status = Parity_ReadFixture(k_fixtureName, &data, &size);

    if (status == TERMAGE_STATUS_IO)
    {
        puts("SKIP: parity fixtures are unavailable");
        return -1;
    }

    if (status != TERMAGE_STATUS_OK)
    {
        fprintf(stderr, "parity: could not read %s (%s)\n", k_fixtureName,
                termage_status_string(status));
        free(data);
        return 0;
    }

    status = termage_animation_load_webp(NULL, data, size, &animation);

    if (status != TERMAGE_STATUS_OK || animation == NULL ||
        termage_animation_get_frame_count(animation, &frameCount) !=
            TERMAGE_STATUS_OK || frameCount != 3u)
    {
        fprintf(stderr, "parity: could not decode %s (%s)\n", k_fixtureName,
                termage_status_string(status));
        termage_animation_destroy(animation);
        free(data);
        return 0;
    }

    for (frameIndex = 0u; frameIndex < frameCount; ++frameIndex)
    {
        const uint8_t *pixels = NULL;
        uint32_t width = 0u;
        uint32_t height = 0u;
        uint32_t stride = 0u;
        size_t pixelBytes;

        if (termage_animation_get_size(animation, &width, &height) !=
                TERMAGE_STATUS_OK ||
            termage_animation_get_frame_pixels(animation, frameIndex, &pixels,
                                               &stride) != TERMAGE_STATUS_OK ||
            pixels == NULL || width != 4u || height != 4u || stride != 16u)
        {
            fprintf(stderr, "parity: unexpected animation structure for %s\n",
                    k_fixtureName);
            termage_animation_destroy(animation);
            free(data);
            return 0;
        }

        pixelBytes = (size_t)stride * (size_t)height;

        if (fprintf(output, "webp-animation|%s#%u|%u|%u|%u|", k_fixtureName,
                    frameIndex, width, height, stride) < 0 ||
            !Parity_WriteHex(output, pixels, pixelBytes) ||
            fputc('\n', output) == EOF)
        {
            termage_animation_destroy(animation);
            free(data);
            return 0;
        }
    }

    termage_animation_destroy(animation);
    free(data);
    return 1;
}

int main(int argc, char **argv)
{
    FILE *output = stdout;
    const char *outputPath = NULL;
    size_t index;
    int result = 0;

    for (index = 1u; index < (size_t)argc; ++index)
    {
        if (strcmp(argv[index], "--output") == 0 && index + 1u < (size_t)argc)
        {
            outputPath = argv[++index];
        }
        else
        {
            fprintf(stderr, "usage: %s [--output path]\n", argv[0]);
            return 2;
        }
    }

    if (outputPath != NULL)
    {
        output = fopen(outputPath, "w");

        if (output == NULL)
        {
            fprintf(stderr, "parity: cannot open output %s\n", outputPath);
            return 2;
        }
    }

    if (fprintf(output, "# termage-parity-v1 jpeg_backend=%s webp_backend=%s\n",
                Jpeg_Backend_Name(), Webp_Backend_Name()) < 0)
    {
        result = 2;
    }
    else
    {
        for (index = 0u;
             index < sizeof k_fixtures / sizeof k_fixtures[0]; ++index)
        {
            int fixtureResult = Parity_WriteFixture(output, &k_fixtures[index]);

            if (fixtureResult < 0)
            {
                result = 77;
                break;
            }

            if (fixtureResult == 0)
            {
                result = 1;
                break;
            }
        }

        if (result == 0)
        {
            int animationResult = Parity_WriteWebpAnimation(output);

            if (animationResult < 0)
            {
                result = 77;
            }
            else if (animationResult == 0)
            {
                result = 1;
            }
        }
    }

    if (outputPath != NULL)
    {
        if (fclose(output) != 0 && result == 0)
        {
            result = 2;
        }
    }

    return result;
}
