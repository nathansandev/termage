#ifndef TERMAGE_H
#define TERMAGE_H

/* termage — one image codebase for terminal applications.
 *
 * Public C ABI. Naming follows DStyle-C-ABI.md. Internal implementation
 * follows DStyle-C.md / DStyle-C-Ownership.md.
 *
 * Ownership contract for this header:
 *   - termage_context_* : create returns a caller-owned handle; destroy
 *     releases the context. The context owns no images or animations.
 *   - termage_image_*   : loaders/create_rgba return a caller-owned handle
 *     and destroy releases the image. Images are owned by the caller, not the
 *     context: destroying the context does NOT destroy its images. Destroy
 *     each image with termage_image_destroy, in any order (before or after
 *     the context). A live context is required only while drawing it.
 *   - termage_animation_* : create/load returns a caller-owned handle. An
 *     animation is bound to its context for playback and must be destroyed
 *     before that context; context teardown never destroys the handle.
 *   - All *_load* functions take borrowed data/path arguments and copy what
 *     they need; the caller keeps ownership of the input bytes/path. File
 *     loaders retain their own encoded-byte copy and path copy internally for
 *     protocol optimizations.
 *   - Out-parameters follow DStyle-C-Ownership: on failure, outputs are left
 *     unchanged unless stated otherwise.
 *
 * Threading: a context is NOT thread-safe. Use one context per thread, or
 * serialize access. There is no global mutable state in this library.
 */

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

#define TERMAGE_VERSION_MAJOR 0
#define TERMAGE_VERSION_MINOR 1
#define TERMAGE_VERSION_PATCH 0
#define TERMAGE_VERSION_STRING "0.1.0"

#define TERMAGE_DEFAULT_PROBE_TIMEOUT_MS 200
#define TERMAGE_MAX_IMAGE_DIMENSION 16384
#define TERMAGE_MAX_IMAGE_PIXELS 67108864U  /* 64 MP */
/* PNG inflate + RGBA working-set ceiling (Plan 020). Checked before any
 * large decode allocation so compressed bombs cannot force multi-hundred
 * MiB scanline buffers. Equals TERMAGE_MAX_IMAGE_PIXELS * 4. */
#define TERMAGE_MAX_PNG_UNCOMPRESSED_BYTES (256u * 1024u * 1024u)
#define TERMAGE_DEFAULT_BG_RGBA 0xFF000000u /* opaque black */
#define TERMAGE_KITTY_GRAPHICS_MAX_CHUNK_RAW 3072    /* 4096 base64 chars per APC */

typedef enum termage_status
{
    TERMAGE_STATUS_OK = 0,
    TERMAGE_STATUS_INVALID_ARGUMENT = 1,
    TERMAGE_STATUS_OUT_OF_MEMORY = 2,
    TERMAGE_STATUS_IO = 3,
    TERMAGE_STATUS_TIMEOUT = 4,
    TERMAGE_STATUS_UNSUPPORTED = 5,
    TERMAGE_STATUS_DECODE = 6,
    TERMAGE_STATUS_ENCODE = 7,
    TERMAGE_STATUS_PROTOCOL = 8
} termage_status;

typedef enum termage_protocol
{
    TERMAGE_PROTOCOL_NONE = 0,
    TERMAGE_PROTOCOL_HALFBLOCK = 1,
    TERMAGE_PROTOCOL_SIXEL = 2,
    TERMAGE_PROTOCOL_ITERM2 = 3,
    TERMAGE_PROTOCOL_KITTY_GRAPHICS = 4
} termage_protocol;

/* Write callback. Return 0 on success, nonzero on error. The library calls
 * this to deliver emitted bytes; it never writes to a file descriptor it was
 * not given. */
typedef int (*termage_write_fn)(void *user_data, const void *data, size_t size);

typedef struct termage_config
{
    int write_fd;             /* -1 = none; ignored when write_fn is set */
    termage_write_fn write_fn;
    void *write_user_data;
    int probe_timeout_ms;     /* 0 = TERMAGE_DEFAULT_PROBE_TIMEOUT_MS */
    int protocol_override;    /* termage_protocol value; 0 = auto-detect */
    int color_depth_hint;     /* 0 auto, 24, 256, 16 */
    uint32_t background_rgba; /* alpha-composite target; 0 = default black */
    int sixel_dither;         /* 0 off (default), 1 on */
} termage_config;

typedef struct termage_cell_metrics
{
    uint32_t cell_width_px;
    uint32_t cell_height_px;
    uint32_t grid_cols;
    uint32_t grid_rows;
} termage_cell_metrics;

typedef struct termage_placement
{
    uint32_t cols;          /* 0 = natural size */
    uint32_t rows;
    int preserve_aspect;    /* nonzero default; 0 = stretch */
    int32_t halign;         /* -1 left, 0 center, 1 right */
    int32_t valign;         /* -1 top, 0 middle, 1 bottom */
    int32_t z_index;        /* Kitty graphics protocol only; 0 = text layer */
    uint32_t offset_x_px;   /* Kitty graphics protocol precise placement */
    uint32_t offset_y_px;
} termage_placement;

typedef struct termage_context termage_context;
typedef struct termage_image termage_image;
typedef struct termage_animation termage_animation;

/* Version and status introspection. Returned strings are static. */
const char *termage_version(void);
const char *termage_status_string(termage_status status);

/* Context lifecycle. config may be NULL for defaults. On failure *context is
 * left NULL. termage_context_destroy is safe on NULL and on a context whose
 * create failed. */
termage_status termage_context_create(termage_context **context,
                                      const termage_config *config);
void termage_context_destroy(termage_context *context);
termage_status termage_context_get_protocol(const termage_context *context,
                                            termage_protocol *protocol);
termage_status termage_context_get_cell_metrics(const termage_context *context,
                                                termage_cell_metrics *metrics);

/* Detection. termage_detect probes the given tty fd directly (saves/restores
 * terminal state). Alternatively a host event loop that owns the tty can use
 * probe_begin / probe_feed / probe_end: begin emits the queries, feed
 * forwards terminal responses, end resolves and caches. */
termage_status termage_detect(termage_context *context, int tty_fd);
termage_status termage_probe_begin(termage_context *context);
termage_status termage_probe_feed(termage_context *context,
                                  const void *data, size_t size);
termage_status termage_probe_end(termage_context *context,
                                  termage_protocol *protocol);
/* Read bytes received during probing that were not recognized as capability
 * replies. This is the lossless hand-off for hosts that feed a mixed tty
 * stream (responses plus keystrokes) to termage_probe_feed. Bytes are copied
 * in FIFO order and consumed; *size is the number copied. A zero-capacity
 * call is a non-consuming no-op. Call after probe_end as well: bytes from a
 * partial escape/string at the end of the stream are returned here. */
termage_status termage_probe_read_passthrough(termage_context *context,
                                              void *data, size_t capacity,
                                              size_t *size);

/* Image loading. *image is caller-owned; destroy with termage_image_destroy.
 * The sniffing loaders (termage_image_load / termage_image_load_file) detect
 * the format from magic bytes. Explicit loaders return
 * TERMAGE_STATUS_DECODE on a format mismatch. */
termage_status termage_image_load(termage_context *context,
                                  const void *data, size_t size,
                                  termage_image **image);
termage_status termage_image_load_file(termage_context *context,
                                       const char *path,
                                       termage_image **image);
termage_status termage_image_load_png(termage_context *context,
                                      const void *data, size_t size,
                                      termage_image **image);
termage_status termage_image_load_png_file(termage_context *context,
                                           const char *path,
                                           termage_image **image);
termage_status termage_image_load_jpeg(termage_context *context,
                                       const void *data, size_t size,
                                       termage_image **image);
termage_status termage_image_load_webp(termage_context *context,
                                       const void *data, size_t size,
                                       termage_image **image);
termage_status termage_image_load_gif(termage_context *context,
                                      const void *data, size_t size,
                                      termage_image **image);
termage_status termage_image_create_rgba(termage_context *context,
                                         const uint8_t *rgba,
                                         uint32_t width, uint32_t height,
                                         uint32_t stride,
                                         termage_image **image);
termage_status termage_image_get_size(const termage_image *image,
                                      uint32_t *width, uint32_t *height);
void termage_image_destroy(termage_image *image);

/* Drawing. placement may be NULL for defaults (natural size, aspect
 * preserved, centered). The terminal must be detected; otherwise
 * TERMAGE_STATUS_UNSUPPORTED. termage_flush pushes buffered output to the
 * configured sink. */
termage_status termage_draw(termage_context *context,
                            const termage_image *image,
                            const termage_placement *placement);
termage_status termage_clear_screen(termage_context *context);
termage_status termage_clear_region(termage_context *context,
                                    uint32_t col, uint32_t row,
                                    uint32_t cols, uint32_t rows);
termage_status termage_flush(termage_context *context);

/* Animation (additive ABI).
 *
 * Ownership: create/load return a caller-owned handle bound to a context.
 * Destroy is safe on NULL. Frames are copied on feed/load; the caller keeps
 * input bytes. Animations must not outlive their context.
 *
 * Playback model:
 *   - Kitty graphics protocol: play transmits every frame once and starts
 *     terminal-driven animation (a=f / a=a). tick is a no-op while terminal-
 *     driven; stop
 *     halts the terminal animation; destroy deletes the image id.
 *   - SIXEL / half-block / iTerm2: host-driven. play draws frame 0 and
 *     returns the next due time (ms, same clock domain as now_ms). The host
 *     calls tick when the clock reaches next_due_ms. Late ticks skip frames
 *     (never queue unbounded) and redraw at most once per tick.
 *
 * loop_count: 0 = infinite. delay_ms of 0 on a fed frame is stored as 100 ms
 * (browser-compatible GIF default) so host loops always make progress.
 */
termage_status termage_animation_create(termage_context *context,
                                        termage_animation **animation);
void termage_animation_destroy(termage_animation *animation);

termage_status termage_animation_feed_frame(termage_animation *animation,
                                            const uint8_t *rgba,
                                            uint32_t width, uint32_t height,
                                            uint32_t stride,
                                            uint32_t delay_ms);
termage_status termage_animation_set_loop(termage_animation *animation,
                                          uint32_t loop_count);

termage_status termage_animation_load_gif(termage_context *context,
                                          const void *data, size_t size,
                                          termage_animation **animation);
termage_status termage_animation_load_webp(termage_context *context,
                                           const void *data, size_t size,
                                           termage_animation **animation);

termage_status termage_animation_get_frame_count(
    const termage_animation *animation, uint32_t *count);
termage_status termage_animation_get_size(const termage_animation *animation,
                                          uint32_t *width, uint32_t *height);
termage_status termage_animation_get_frame_delay(
    const termage_animation *animation, uint32_t index, uint32_t *delay_ms);
termage_status termage_animation_get_frame_pixels(
    const termage_animation *animation, uint32_t index, const uint8_t **rgba,
    uint32_t *stride);

termage_status termage_animation_play(termage_animation *animation,
                                      const termage_placement *placement,
                                      uint64_t now_ms, uint64_t *next_due_ms);
termage_status termage_animation_tick(termage_animation *animation,
                                      uint64_t now_ms, uint64_t *next_due_ms);
termage_status termage_animation_stop(termage_animation *animation);

#ifdef __cplusplus
}
#endif

#endif /* TERMAGE_H */
