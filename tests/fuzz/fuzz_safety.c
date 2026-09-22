#include "core.h"
#include "geometry.h"

#include <stdlib.h>
#include <string.h>

typedef struct FuzzReleaseState
{
    uint32_t releases;
} FuzzReleaseState;

static int Fuzz_Write(void *userData, const void *data, size_t size)
{
    (void)userData;
    (void)data;
    (void)size;
    return 0;
}

static void Fuzz_Release(void *userData)
{
    FuzzReleaseState *state = userData;

    if (state != NULL)
    {
        state->releases += 1U;
    }
}

static void Fuzz_Stream(const uint8_t *data, size_t size)
{
    static uint8_t pixels[4] = {0U, 1U, 2U, 255U};
    FuzzReleaseState releaseState = {0U};
    termage_animation_options options = TERMAGE_ANIMATION_OPTIONS_INIT;
    termage_animation *animation = NULL;
    termage_frame_ref first = TERMAGE_FRAME_REF_INIT;
    termage_frame_ref second = TERMAGE_FRAME_REF_INIT;
    uint64_t pts = size > 0U ? (uint64_t)data[0] : 0U;

    options.queue_depth = size > 0U ? 1U + (uint32_t)(data[0] & 3U) : 1U;
    options.working_set_bytes = 4U;
    if (size > 1U && (data[1] & 1U) != 0U)
    {
        options.drop_policy = TERMAGE_ANIMATION_BACKPRESSURE;
    }

    if (termage_animation_create(NULL, &animation) != TERMAGE_STATUS_OK)
    {
        return;
    }

    if (termage_animation_set_options(animation, &options) !=
        TERMAGE_STATUS_OK)
    {
        termage_animation_destroy(animation);
        return;
    }

    first.view.planes[0] = pixels;
    first.view.strides[0] = 4;
    first.view.width = 1U;
    first.view.height = 1U;
    first.view.plane_count = 1U;
    first.view.format = TERMAGE_PIXFMT_RGBA32;
    first.view.pts_ns = pts;
    first.view.duration_ns = size > 2U ? data[2] : 1U;
    first.release = Fuzz_Release;
    first.release_userdata = &releaseState;
    second = first;
    second.view.pts_ns = size > 3U ? (uint64_t)data[3] : pts;

    (void)termage_animation_push_frame_ref(animation, &first);
    (void)termage_animation_push_frame_ref(animation, &second);
    termage_animation_destroy(animation);
}

static void Fuzz_Arithmetic(const uint8_t *data, size_t size)
{
    Place_Input input;
    Place_Result result;
    uint32_t width = 0U;
    uint32_t height = 0U;
    uint32_t stride = 0U;

    if (size >= 12U)
    {
        width = ((uint32_t)data[0] << 24U) | ((uint32_t)data[1] << 16U) |
                ((uint32_t)data[2] << 8U) | data[3];
        height = ((uint32_t)data[4] << 24U) | ((uint32_t)data[5] << 16U) |
                 ((uint32_t)data[6] << 8U) | data[7];
        stride = ((uint32_t)data[8] << 24U) | ((uint32_t)data[9] << 16U) |
                 ((uint32_t)data[10] << 8U) | data[11];
        (void)Image_CheckLimits(width, height, stride);
    }

    memset(&input, 0, sizeof input);
    input.imageW = width;
    input.imageH = height;
    input.targetCols = size > 12U ? data[12] : 0U;
    input.targetRows = size > 13U ? data[13] : 0U;
    input.preserveAspect = size > 14U ? (data[14] & 1U) != 0U : true;
    input.metrics.cell_width_px = size > 15U ? data[15] : 8U;
    input.metrics.cell_height_px = size > 16U ? data[16] : 16U;
    (void)Place_Compute(&input, &result);
}

static void Fuzz_DirtyRect(const uint8_t *data, size_t size)
{
    uint8_t previous[64U * 64U * 4U];
    uint8_t current[64U * 64U * 4U];
    KittyAnimDirtyRect rect;
    uint32_t width = size > 0U ? 1U + (data[0] & 63U) : 1U;
    uint32_t height = size > 1U ? 1U + (data[1] & 63U) : 1U;
    size_t bytes = (size_t)width * (size_t)height * 4U;

    memset(previous, 0, sizeof previous);
    memset(current, 0, sizeof current);
    if (size > 2U && bytes > 0U)
    {
        current[(size_t)data[2] % bytes] = 1U;
    }

    KittyGraphicsAnim_AnalyzeDirtyRect(previous, current, width, height,
                                       &rect);
    (void)KittyGraphicsAnim_PartialIsCheaper(rect.changedPixels, bytes);
}

static void Fuzz_Encoders(const uint8_t *data, size_t size)
{
    static const termage_protocol protocols[] = {
        TERMAGE_PROTOCOL_KITTY_GRAPHICS,
        TERMAGE_PROTOCOL_SIXEL,
        TERMAGE_PROTOCOL_ITERM2};
    uint8_t pixels[32U * 32U * 4U];
    termage_placement placement;
    uint32_t width = size > 0U ? 1U + (data[0] & 31U) : 1U;
    uint32_t height = size > 1U ? 1U + (data[1] & 31U) : 1U;
    size_t pixelBytes = (size_t)width * (size_t)height * 4U;
    size_t index;

    for (index = 0U; index < pixelBytes; ++index)
    {
        pixels[index] = size > 2U ? data[index % size] : 0U;
    }

    memset(&placement, 0, sizeof placement);
    placement.preserve_aspect = 1;
    placement.cols = size > 2U ? data[2] & 7U : 0U;
    placement.rows = size > 3U ? data[3] & 7U : 0U;

    for (index = 0U; index < sizeof protocols / sizeof protocols[0]; ++index)
    {
        termage_config config;
        termage_context *context = NULL;
        termage_image *image = NULL;

        memset(&config, 0, sizeof config);
        config.write_fd = -1;
        config.write_fn = Fuzz_Write;
        config.protocol_override = (int)protocols[index];
        if (termage_context_create(&context, &config) == TERMAGE_STATUS_OK)
        {
            if (termage_image_create_rgba(context, pixels, width, height,
                                          width * 4U, &image) ==
                TERMAGE_STATUS_OK)
            {
                (void)termage_draw(context, image, &placement);
                (void)termage_flush(context);
                termage_image_destroy(image);
            }
            termage_context_destroy(context);
        }
    }
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    if (data == NULL && size != 0U)
    {
        return 0;
    }

    Fuzz_Arithmetic(data, size);
    Fuzz_Stream(data, size);
    Fuzz_DirtyRect(data, size);
    Fuzz_Encoders(data, size);
    return 0;
}

#if !defined(FUZZING_BUILD_MODE_UNSAFE_FOR_PRODUCTION) && !defined(__AFL_LOOP)
int main(void)
{
    return 0;
}
#endif
