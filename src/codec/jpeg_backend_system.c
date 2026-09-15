#include "jpeg_backend.h"

#if defined(TERMAGE_CODEC_JPEG_SYSTEM)

#include <stdio.h>
#include <jpeglib.h>

#include <limits.h>
#include <setjmp.h>
#include <stdlib.h>

typedef struct Jpeg_SystemError
{
    struct jpeg_error_mgr public;
    jmp_buf jump;
} Jpeg_SystemError;

static void Jpeg_SystemErrorExit(j_common_ptr common)
{
    Jpeg_SystemError *error = (Jpeg_SystemError *)common->err;

    longjmp(error->jump, 1);
}

static void Jpeg_SystemOutputMessage(j_common_ptr common)
{
    (void)common;
}

static uint8_t Jpeg_SystemMultiply8(uint8_t color, uint8_t black)
{
    unsigned int product = (unsigned int)color * (unsigned int)black + 128u;

    /* Same rounded 8-bit product used by the vendored stb_image CMYK path. */
    return (uint8_t)((product + (product >> 8u)) >> 8u);
}

static int Jpeg_SystemBegin(struct jpeg_decompress_struct *decompress,
                            Jpeg_SystemError *error, const uint8_t *data,
                            size_t size, volatile int *initialized)
{
    int headerStatus;

    if (data == NULL || size == 0u || size > (size_t)ULONG_MAX)
    {
        return 0;
    }

    decompress->err = jpeg_std_error(&error->public);
    error->public.error_exit = Jpeg_SystemErrorExit;
    error->public.output_message = Jpeg_SystemOutputMessage;

    jpeg_create_decompress(decompress);
    *initialized = 1;
    jpeg_mem_src(decompress, data, (unsigned long)size);
    headerStatus = jpeg_read_header(decompress, TRUE);

    return headerStatus == JPEG_HEADER_OK;
}

int Jpeg_Backend_GetInfo(const uint8_t *data, size_t size, int *width,
                         int *height)
{
    struct jpeg_decompress_struct decompress = {0};
    Jpeg_SystemError error = {0};
    volatile int initialized = 0;
    int result = 0;

    if (width == NULL || height == NULL)
    {
        return 0;
    }

    if (setjmp(error.jump) != 0)
    {
        if (initialized != 0)
        {
            jpeg_destroy_decompress(&decompress);
        }
        return 0;
    }

    if (!Jpeg_SystemBegin(&decompress, &error, data, size, &initialized) ||
        decompress.image_width == 0u || decompress.image_height == 0u ||
        decompress.image_width > (JDIMENSION)INT_MAX ||
        decompress.image_height > (JDIMENSION)INT_MAX)
    {
        if (initialized != 0)
        {
            jpeg_destroy_decompress(&decompress);
        }
        return 0;
    }

    *width = (int)decompress.image_width;
    *height = (int)decompress.image_height;
    result = 1;
    jpeg_destroy_decompress(&decompress);
    return result;
}

uint8_t *Jpeg_Backend_LoadRgba(const uint8_t *data, size_t size, int *width,
                               int *height)
{
    struct jpeg_decompress_struct decompress = {0};
    Jpeg_SystemError error = {0};
    volatile int initialized = 0;
    uint8_t *pixels = NULL;
    uint8_t *row = NULL;
    size_t rowBytes;
    size_t totalBytes;
    size_t widthValue;
    size_t heightValue;
    int outputComponents;
    int isCmyk;
    int isYcck;
    JSAMPROW rowPointer;

    if (width == NULL || height == NULL)
    {
        return NULL;
    }

    if (setjmp(error.jump) != 0)
    {
        if (initialized != 0)
        {
            jpeg_destroy_decompress(&decompress);
        }
        free(row);
        free(pixels);
        return NULL;
    }

    if (!Jpeg_SystemBegin(&decompress, &error, data, size, &initialized) ||
        decompress.image_width == 0u || decompress.image_height == 0u ||
        decompress.image_width > (JDIMENSION)INT_MAX ||
        decompress.image_height > (JDIMENSION)INT_MAX)
    {
        if (initialized != 0)
        {
            jpeg_destroy_decompress(&decompress);
        }
        return NULL;
    }

    widthValue = (size_t)decompress.image_width;
    heightValue = (size_t)decompress.image_height;
    if (widthValue > SIZE_MAX / 4u ||
        heightValue > SIZE_MAX / (widthValue * 4u))
    {
        jpeg_destroy_decompress(&decompress);
        return NULL;
    }

    totalBytes = widthValue * heightValue * 4u;

    isYcck = decompress.jpeg_color_space == JCS_YCCK;
    isCmyk = isYcck || decompress.jpeg_color_space == JCS_CMYK ||
             decompress.num_components == 4;
    outputComponents = isCmyk ? 4 : 3;

    /* Plain libjpeg does not accept every CMYK/YCCK → RGB request. Decode
     * four-component input as CMYK and perform the small, documented RGB
     * conversion below; ordinary grayscale/YCbCr/RGB still use JCS_RGB. */
    decompress.out_color_space = isCmyk ? JCS_CMYK : JCS_RGB;
    if (!jpeg_start_decompress(&decompress) ||
        decompress.output_width != (JDIMENSION)widthValue ||
        decompress.output_height != (JDIMENSION)heightValue ||
        decompress.output_components != outputComponents ||
        widthValue > SIZE_MAX / (size_t)outputComponents)
    {
        jpeg_destroy_decompress(&decompress);
        return NULL;
    }

    rowBytes = widthValue * (size_t)outputComponents;
    row = (uint8_t *)malloc(rowBytes);
    pixels = (uint8_t *)malloc(totalBytes);
    if (row == NULL || pixels == NULL)
    {
        jpeg_destroy_decompress(&decompress);
        free(row);
        free(pixels);
        return NULL;
    }

    rowPointer = row;
    while (decompress.output_scanline < decompress.output_height)
    {
        JDIMENSION scanlines = jpeg_read_scanlines(&decompress, &rowPointer, 1u);
        size_t y;
        size_t x;

        if (scanlines != 1u)
        {
            jpeg_destroy_decompress(&decompress);
            free(row);
            free(pixels);
            return NULL;
        }

        y = (size_t)decompress.output_scanline - 1u;
        for (x = 0u; x < widthValue; ++x)
        {
            const uint8_t *source = row + x * (size_t)outputComponents;
            uint8_t *destination = pixels + (y * widthValue + x) * 4u;

            if (isCmyk != 0)
            {
                uint8_t black = source[3];

                if (isYcck != 0)
                {
                    destination[0] =
                        Jpeg_SystemMultiply8((uint8_t)(255u - source[0]),
                                             black);
                    destination[1] =
                        Jpeg_SystemMultiply8((uint8_t)(255u - source[1]),
                                             black);
                    destination[2] =
                        Jpeg_SystemMultiply8((uint8_t)(255u - source[2]),
                                             black);
                }
                else
                {
                    destination[0] = Jpeg_SystemMultiply8(source[0], black);
                    destination[1] = Jpeg_SystemMultiply8(source[1], black);
                    destination[2] = Jpeg_SystemMultiply8(source[2], black);
                }
            }
            else
            {
                destination[0] = source[0];
                destination[1] = source[1];
                destination[2] = source[2];
            }
            destination[3] = 255u;
        }
    }

    if (!jpeg_finish_decompress(&decompress))
    {
        jpeg_destroy_decompress(&decompress);
        free(row);
        free(pixels);
        return NULL;
    }

    jpeg_destroy_decompress(&decompress);
    free(row);
    *width = (int)widthValue;
    *height = (int)heightValue;
    return pixels;
}

void Jpeg_Backend_Free(void *pixels)
{
    free(pixels);
}

const char *Jpeg_Backend_Name(void)
{
    return "system";
}

#endif /* TERMAGE_CODEC_JPEG_SYSTEM */
