#if !defined(_POSIX_C_SOURCE) && !defined(_GNU_SOURCE) && \
    !defined(_DEFAULT_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif
#if !defined(_XOPEN_SOURCE) && !defined(_GNU_SOURCE)
#define _XOPEN_SOURCE 700
#endif

#include "core.h"

#include <stdlib.h>

#include "codec/codec.h"
#include "codec/codec_svg.h"

termage_status termage_context_create(termage_context **context,
                                      const termage_config *config)
{
    Context *ctx;
    termage_status status;

    if (context == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    *context = NULL;

    if (config != NULL && (config->write_fn != NULL && config->write_fd >= 0))
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    ctx = malloc(sizeof *ctx);

    if (ctx == NULL)
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    status = Context_Init(ctx, config);

    if (status != TERMAGE_STATUS_OK)
    {
        free(ctx);
        return status;
    }

    *context = (termage_context *)ctx;

    return TERMAGE_STATUS_OK;
}

void termage_context_destroy(termage_context *context)
{
    Context *ctx = (Context *)context;

    if (ctx == NULL)
    {
        return;
    }

    Context_Deinit(ctx);
    free(ctx);
}

termage_status termage_context_get_protocol(const termage_context *context,
                                            termage_protocol *protocol)
{
    const Context *ctx = (const Context *)context;

    if (ctx == NULL || protocol == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    *protocol = ctx->protocol;

    return TERMAGE_STATUS_OK;
}

termage_status termage_context_get_cell_metrics(
    const termage_context *context, termage_cell_metrics *metrics)
{
    const Context *ctx = (const Context *)context;

    if (ctx == NULL || metrics == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    *metrics = ctx->metrics;

    return TERMAGE_STATUS_OK;
}

static termage_status Termage_DecodeImage(Context *context,
                                          const uint8_t *data, size_t size,
                                          ImageFormat format, Image **out)
{
    switch (format)
    {
    case ImageFormat_Png:
        return Png_Decode(context, data, size, out);
    case ImageFormat_Qoi:
        return Qoi_Decode(context, data, size, out);
    case ImageFormat_Jpeg:
        return Jpeg_Decode(context, data, size, out);
    case ImageFormat_Webp:
        return Webp_Decode(context, data, size, out);
    case ImageFormat_Gif:
        return Gif_Decode(context, data, size, out);
    case ImageFormat_Svg:
        return Svg_Decode(context, data, size, out);
    default:
        return TERMAGE_STATUS_DECODE;
    }
}

static termage_status Termage_LoadImageBytes(Context *context,
                                             const uint8_t *data, size_t size,
                                             ImageFormat format, Image **out)
{
    Image *decoded = NULL;
    termage_status status;

    if (out == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    status = Termage_DecodeImage(context, data, size, format, &decoded);

    if (status != TERMAGE_STATUS_OK)
    {
        Image_Destroy(decoded);
        return status;
    }

    status = Image_AttachSourceCopy(decoded, data, size, format);

    if (status != TERMAGE_STATUS_OK)
    {
        Image_Destroy(decoded);
        return status;
    }

    *out = decoded;
    return TERMAGE_STATUS_OK;
}

static void Termage_AttachFileSource(Image *image, uint8_t *data, size_t size,
                                     ImageFormat format, char *pathCopy,
                                     const char *path,
                                     const struct stat *fileStat)
{
    char *absolutePath = NULL;

    if (path != NULL)
    {
        absolutePath = realpath(path, NULL);
    }

    Image_AttachSourceOwned(image, data, size, format, pathCopy);
    Image_AttachSourceFileMetadata(image, absolutePath, fileStat);
}

termage_status termage_image_load(termage_context *context, const void *data,
                                  size_t size, termage_image **image)
{
    ImageFormat format;

    if (image == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    format = Codec_Sniff((const uint8_t *)data, size);

    if (format == ImageFormat_Unknown)
    {
        /* A sniffing miss is malformed/unknown image input, not an absent
         * optional feature. Keep UNSUPPORTED for recognized formats whose
         * implementation is intentionally unavailable. */
        return TERMAGE_STATUS_DECODE;
    }

    return Termage_LoadImageBytes((Context *)context, (const uint8_t *)data,
                                  size, format, (Image **)image);
}

termage_status termage_image_load_file(termage_context *context,
                                       const char *path,
                                       termage_image **image)
{
    uint8_t *data = NULL;
    size_t size = 0;
    ImageFormat format;
    Image *decoded = NULL;
    char *pathCopy = NULL;
    struct stat fileStat;
    termage_status status;

    if (image == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    status = File_ReadWithMetadata(path, &data, &size, &fileStat);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    format = Codec_Sniff(data, size);

    if (format == ImageFormat_Unknown)
    {
        free(data);
        return TERMAGE_STATUS_DECODE;
    }

    status = Termage_DecodeImage((Context *)context, data, size, format,
                                 &decoded);

    if (status != TERMAGE_STATUS_OK)
    {
        Image_Destroy(decoded);
        free(data);
        return status;
    }

    pathCopy = Image_DuplicatePath(path);

    if (pathCopy == NULL)
    {
        Image_Destroy(decoded);
        free(data);
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    Termage_AttachFileSource(decoded, data, size, format, pathCopy, path,
                             &fileStat);
    *image = (termage_image *)decoded;
    return status;
}

termage_status termage_image_load_png(termage_context *context,
                                      const void *data, size_t size,
                                      termage_image **image)
{
    if (image == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    return Termage_LoadImageBytes((Context *)context, (const uint8_t *)data,
                                  size, ImageFormat_Png, (Image **)image);
}

termage_status termage_image_load_png_file(termage_context *context,
                                           const char *path,
                                           termage_image **image)
{
    uint8_t *data = NULL;
    size_t size = 0;
    Image *decoded = NULL;
    char *pathCopy = NULL;
    struct stat fileStat;
    termage_status status;

    if (image == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    status = File_ReadWithMetadata(path, &data, &size, &fileStat);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    status = Termage_DecodeImage((Context *)context, data, size,
                                 ImageFormat_Png, &decoded);

    if (status != TERMAGE_STATUS_OK)
    {
        Image_Destroy(decoded);
        free(data);
        return status;
    }

    pathCopy = Image_DuplicatePath(path);

    if (pathCopy == NULL)
    {
        Image_Destroy(decoded);
        free(data);
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    Termage_AttachFileSource(decoded, data, size, ImageFormat_Png, pathCopy,
                             path, &fileStat);
    *image = (termage_image *)decoded;
    return status;
}

termage_status termage_image_load_jpeg(termage_context *context,
                                       const void *data, size_t size,
                                       termage_image **image)
{
    if (image == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    return Termage_LoadImageBytes((Context *)context, (const uint8_t *)data,
                                  size, ImageFormat_Jpeg, (Image **)image);
}

termage_status termage_image_load_webp(termage_context *context,
                                       const void *data, size_t size,
                                       termage_image **image)
{
    if (image == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    return Termage_LoadImageBytes((Context *)context, (const uint8_t *)data,
                                  size, ImageFormat_Webp, (Image **)image);
}

termage_status termage_image_load_gif(termage_context *context,
                                      const void *data, size_t size,
                                      termage_image **image)
{
    if (image == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    return Termage_LoadImageBytes((Context *)context, (const uint8_t *)data,
                                  size, ImageFormat_Gif, (Image **)image);
}

termage_status termage_image_create_rgba(termage_context *context,
                                         const uint8_t *rgba,
                                         uint32_t width, uint32_t height,
                                         uint32_t stride,
                                         termage_image **image)
{
    (void)context;
    return Image_CreateRgba((Image **)image, rgba, width, height, stride);
}

termage_status termage_image_get_size(const termage_image *image,
                                      uint32_t *width, uint32_t *height)
{
    const Image *img = (const Image *)image;

    if (img == NULL || width == NULL || height == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    *width = img->width;
    *height = img->height;

    return TERMAGE_STATUS_OK;
}

void termage_image_destroy(termage_image *image)
{
    Image_Destroy((Image *)image);
}

termage_status termage_draw(termage_context *context,
                            const termage_image *image,
                            const termage_placement *placement)
{
    Context *ctx = (Context *)context;
    const Image *img = (const Image *)image;
    const BackendVTable *backend;
    termage_placement defaultPlacement;
    termage_status status;

    if (ctx == NULL || img == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (placement == NULL)
    {
        memset(&defaultPlacement, 0, sizeof defaultPlacement);
        defaultPlacement.preserve_aspect = 1;
        placement = &defaultPlacement;
    }

    status = Context_ResolveBackend(ctx);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    backend = ctx->backend;

    if (backend == NULL || backend->Draw == NULL)
    {
        return TERMAGE_STATUS_UNSUPPORTED;
    }

    return backend->Draw(ctx, img, placement);
}

termage_status termage_clear_screen(termage_context *context)
{
    Context *ctx = (Context *)context;
    termage_status status;

    if (ctx == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    status = Context_ResolveBackend(ctx);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    if (ctx->backend == NULL || ctx->backend->ClearScreen == NULL)
    {
        return TERMAGE_STATUS_UNSUPPORTED;
    }

    return ctx->backend->ClearScreen(ctx);
}

termage_status termage_clear_region(termage_context *context, uint32_t col,
                                    uint32_t row, uint32_t cols,
                                    uint32_t rows)
{
    Context *ctx = (Context *)context;
    termage_status status;

    if (ctx == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    status = Context_ResolveBackend(ctx);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    if (ctx->backend == NULL || ctx->backend->ClearRegion == NULL)
    {
        return TERMAGE_STATUS_UNSUPPORTED;
    }

    return ctx->backend->ClearRegion(ctx, col, row, cols, rows);
}

termage_status termage_flush(termage_context *context)
{
    return Context_Flush((Context *)context);
}

termage_status termage_animation_create(termage_context *context,
                                        termage_animation **animation)
{
    return Animation_Create((Context *)context, (Animation **)animation);
}

void termage_animation_destroy(termage_animation *animation)
{
    Animation_Destroy((Animation *)animation);
}

termage_status termage_animation_feed_frame(termage_animation *animation,
                                            const uint8_t *rgba,
                                            uint32_t width, uint32_t height,
                                            uint32_t stride, uint32_t delay_ms)
{
    return Animation_FeedFrame((Animation *)animation, rgba, width, height,
                               stride, delay_ms);
}

termage_status termage_animation_push_frame_copy(
    termage_animation *animation, const termage_frame_view *view,
    uint64_t pts_ns, uint64_t duration_ns)
{
    return Animation_PushFrameCopy((Animation *)animation, view, pts_ns,
                                   duration_ns);
}

termage_status termage_animation_push_frame_ref(termage_animation *animation,
                                                termage_frame_ref *owned_ref)
{
    return Animation_PushFrameRef((Animation *)animation, owned_ref);
}

termage_status termage_animation_set_source(
    termage_animation *animation, const termage_frame_source_ops *ops,
    void *userdata)
{
    return Animation_SetSource((Animation *)animation, ops, userdata);
}

termage_status termage_animation_end_stream(termage_animation *animation)
{
    return Animation_EndStream((Animation *)animation);
}

termage_status termage_animation_set_options(
    termage_animation *animation, const termage_animation_options *options)
{
    return Animation_SetOptions((Animation *)animation, options);
}

termage_status termage_animation_set_loop(termage_animation *animation,
                                          uint32_t loop_count)
{
    return Animation_SetLoop((Animation *)animation, loop_count);
}

termage_status termage_animation_load_gif(termage_context *context,
                                          const void *data, size_t size,
                                          termage_animation **animation)
{
    Animation *decoded = NULL;
    termage_status status;

    if (animation == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    status = Gif_DecodeAnimation((Context *)context, (const uint8_t *)data,
                                 size, &decoded);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    status = Animation_AttachSourceCopy(decoded, (const uint8_t *)data, size,
                                        ImageFormat_Gif);

    if (status != TERMAGE_STATUS_OK)
    {
        Animation_Destroy(decoded);
        return status;
    }

    *animation = (termage_animation *)decoded;
    return TERMAGE_STATUS_OK;
}

termage_status termage_animation_load_webp(termage_context *context,
                                           const void *data, size_t size,
                                           termage_animation **animation)
{
    return Webp_DecodeAnimation((Context *)context, (const uint8_t *)data, size,
                                (Animation **)animation);
}

termage_status termage_animation_get_frame_count(
    const termage_animation *animation, uint32_t *count)
{
    const Animation *anim = (const Animation *)animation;

    if (anim == NULL || count == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    *count = anim->frameCount;
    return TERMAGE_STATUS_OK;
}

termage_status termage_animation_get_size(const termage_animation *animation,
                                          uint32_t *width, uint32_t *height)
{
    const Animation *anim = (const Animation *)animation;

    if (anim == NULL || width == NULL || height == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    *width = anim->width;
    *height = anim->height;
    return TERMAGE_STATUS_OK;
}

termage_status termage_animation_get_frame_delay(
    const termage_animation *animation, uint32_t index, uint32_t *delay_ms)
{
    const Animation *anim = (const Animation *)animation;

    if (anim == NULL || delay_ms == NULL || index >= anim->frameCount)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    *delay_ms = anim->frames[index].delayMs;
    return TERMAGE_STATUS_OK;
}

termage_status termage_animation_get_frame_pixels(
    const termage_animation *animation, uint32_t index, const uint8_t **rgba,
    uint32_t *stride)
{
    const Animation *anim = (const Animation *)animation;

    if (anim == NULL || rgba == NULL || stride == NULL ||
        index >= anim->frameCount)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    *rgba = anim->frames[index].pixels;
    *stride = anim->width * 4U;
    return TERMAGE_STATUS_OK;
}

termage_status termage_animation_play(termage_animation *animation,
                                      const termage_placement *placement,
                                      uint64_t now_ms, uint64_t *next_due_ms)
{
    return Animation_Play((Animation *)animation, placement, now_ms,
                          next_due_ms);
}

termage_status termage_animation_tick(termage_animation *animation,
                                      uint64_t now_ms, uint64_t *next_due_ms)
{
    return Animation_Tick((Animation *)animation, now_ms, next_due_ms);
}

termage_status termage_animation_stop(termage_animation *animation)
{
    return Animation_Stop((Animation *)animation);
}
