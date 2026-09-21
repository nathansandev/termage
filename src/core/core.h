#ifndef TERMAGE_INTERNAL_H
#define TERMAGE_INTERNAL_H

/* Internal shared definitions for libtermage. DStyle-C naming:
 * PascalCase types, Module_Function functions, camelCase locals/fields,
 * s_/k_ prefixes. Only used by src/ (never installed, never public). */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "termage.h"

#ifdef __cplusplus
extern "C"
{
#endif

/* ----------------------------- byte buffer ----------------------------- */

typedef struct Buffer
{
    uint8_t *data;
    size_t capacity;
    size_t count;
} Buffer;

bool Buffer_Init(Buffer *buffer, size_t capacity);
void Buffer_Destroy(Buffer *buffer);
bool Buffer_Reserve(Buffer *buffer, size_t additional);
bool Buffer_Append(Buffer *buffer, const void *data, size_t size);
bool Buffer_AppendByte(Buffer *buffer, uint8_t byte);
bool Buffer_AppendCString(Buffer *buffer, const char *text);
bool Buffer_AppendU32(Buffer *buffer, uint32_t value);
void Buffer_Clear(Buffer *buffer);

/* ------------------------------- image -------------------------------- */

/* Internal source format metadata.  This is deliberately not part of the
 * public ABI: it lets protocol backends choose a lossless transport without
 * exposing decoder details to callers. */
typedef enum ImageFormat
{
    ImageFormat_Unknown = 0,
    ImageFormat_Png,
    ImageFormat_Jpeg,
    ImageFormat_Webp,
    ImageFormat_Gif,
    ImageFormat_Qoi,
    ImageFormat_Svg
} ImageFormat;

typedef struct KittyGraphicsLiveId KittyGraphicsLiveId;
typedef struct SvgRuntime SvgRuntime;

typedef struct Image
{
    uint8_t *pixels; /* owned: RGBA8, width*4 rows of stride bytes */
    uint32_t width;
    uint32_t height;
    uint32_t stride;
    uint32_t kittyGraphicsId; /* most recently used Kitty id; 0 = none */
    uint8_t *sourceBytes; /* owned encoded input; NULL for pixel-created images */
    size_t sourceSize;
    ImageFormat sourceFormat;
    char *sourcePath; /* owned duplicate for file-loaded images; nullable */
    char *sourceAbsolutePath; /* canonical load-time path; nullable */
    struct stat sourceFileStat; /* metadata for the bytes loaded from sourcePath */
    bool sourceFileStatValid;
    /* Entries remain owned by their Context.  Image destruction detaches the
     * back-links but deliberately leaves the terminal id live until that
     * Context performs its per-id cleanup. */
    KittyGraphicsLiveId *kittyGraphicsBindings;
    bool isOpaque;    /* every alpha byte == 255 (allows RGB fast paths) */
    /* Additive animation metadata. Static images keep
     * frameCount == 1 and delayMs == 0. Multi-frame payloads live on
     * Animation; these fields mirror the first-frame view only. */
    uint32_t frameCount;
    uint32_t delayMs;
} Image;

termage_status Image_CheckLimits(uint32_t width, uint32_t height,
                                 uint32_t stride);
/* Copies caller pixels. */
termage_status Image_CreateRgba(Image **out, const uint8_t *pixels,
                                uint32_t width, uint32_t height,
                                uint32_t stride);
/* Takes ownership of pixels (decoder path). */
termage_status Image_CreateOwned(Image **out, uint8_t *pixels,
                                 uint32_t width, uint32_t height,
                                 uint32_t stride, bool isOpaque);
termage_status Image_AttachSourceCopy(Image *image, const uint8_t *bytes,
                                      size_t size, ImageFormat format);
void Image_AttachSourceOwned(Image *image, uint8_t *bytes, size_t size,
                             ImageFormat format, char *pathOwned);
void Image_AttachSourceFileMetadata(Image *image, char *absolutePathOwned,
                                    const struct stat *fileStat);
char *Image_DuplicatePath(const char *path);
void Image_Destroy(Image *image);

/* ---------------------------- backend vtable --------------------------- */

struct Context; /* defined below */

typedef struct BackendCapabilities
{
    bool kittyGraphicsBasic;
    bool kittyGraphicsAnimation;
    bool kittyGraphicsPartialFrames;
    bool kittyGraphicsFileTransport;
    bool sixel;
    bool iterm2Inline;
    bool iterm2Multipart;
    bool truecolor;
    bool synchronizedOutput;
} BackendCapabilities;

typedef struct BackendVTable
{
    termage_protocol protocol;
    termage_status (*Draw)(struct Context *context, const Image *image,
                           const termage_placement *placement);
    termage_status (*ClearScreen)(struct Context *context);
    termage_status (*ClearRegion)(struct Context *context, uint32_t col,
                                  uint32_t row, uint32_t cols, uint32_t rows);
    termage_status (*DeleteAll)(struct Context *context);
    BackendCapabilities capabilities;
    /* Optional preparation hook for state which must be captured before the
     * first frame. It is deliberately backend-owned; the scheduler does not
     * identify protocols to implement cursor-sensitive preparation. */
    termage_status (*PrepareSession)(struct Context *context);
    void (*StopSession)(struct Context *context);
} BackendVTable;

#define TERMAGE_WRITER_MAX_PACKET_BYTES (8U * 1024U * 1024U)
#define TERMAGE_WRITER_PENDING_PACKET_BYTES 0U

/* ------------------------------- context ------------------------------- */

typedef struct Context
{
    /* configuration (copied from termage_config at create) */
    int writeFd;
    termage_write_fn writeFn;
    void *writeUserData;
    int probeTimeoutMs;
    int protocolOverride; /* termage_protocol or 0 */
    int colorDepthHint;   /* 0 auto, 24, 256, 16 */
    uint32_t backgroundRgba;
    int sixelDither;

    /* resolved state */
    termage_protocol protocol; /* TERMAGE_PROTOCOL_NONE until resolved */
    bool protocolResolved;
    termage_cell_metrics metrics;
    bool metricsExact;
    BackendCapabilities capabilities;

    const BackendVTable *backend;

    /* emit scratch; flushed by termage_flush / draw */
    Buffer emitBuffer;

    /* Bytes read while probing that were not recognized as probe replies.
     * Keeping this separate from emitBuffer lets host-driven probing consume
     * a mixed tty stream without losing keystrokes or malformed replies. */
    Buffer probePassthrough;

    /* Kitty graphics image-id registry.  Entries are owned by this Context;
     * teardown deletes only these ids, never the terminal's global image set.
     * nextKittyGraphicsId is the next value to hand out; ids are monotonically
     * increasing from 1 and never reused within this context. */
    uint32_t nextKittyGraphicsId;
    KittyGraphicsLiveId *kittyGraphicsLiveIds;
    size_t kittyGraphicsLiveCount;

    /* probe state (filled by detection) */
    struct RespParser *probeParser;
    /* Reused by the SIXEL cursor query.  Keep it separate from probeParser:
     * probing and drawing can have independent parser streams. */
    struct RespParser *sixelParser;
    int probeActive;
    int probeResolvedMask;
    bool tmuxWrap;

    /* Optional SVG runtime. The slot is opaque here so the core/context ABI
     * never depends on librsvg, cairo, or GLib layouts. It is loaded lazily
     * by the SVG decoder. Context destruction releases its snapshot; the
     * process-pinned runtime libraries remain loaded for safe reuse. */
    SvgRuntime *svgRuntime;

    /* Probe policy for the next Probe_Begin/Run (set by detect; not cleared
     * by Probe_Discard). probeQueryMask 0 = send every query; otherwise a
     * PROBE_QUERY_* bitmask (Tier A: CELL; Tier B: KITTY_GRAPHICS|DA1|CELL).
     * probeSkipKittyGraphicsWait allows completion on DA1+cell, or on a DA1 sixel
     * capability bit, when the environment rules out Kitty graphics
     * (adaptive full-probe exit). */
    int probeQueryMask;
    int probeSkipKittyGraphicsWait;

    /* Session-only cursor state. One-shot drawing never consults these
     * fields, which keeps its byte stream and conservative cursor policy
     * unchanged. */
    bool rendererSessionActive;
    bool rendererSubmitting;
    bool rendererTargetValid;
    uint32_t rendererTargetPixelWidth;
    uint32_t rendererTargetPixelHeight;
    uint32_t rendererTargetCellCol;
    uint32_t rendererTargetCellRow;
    uint32_t rendererTargetCellCols;
    uint32_t rendererTargetCellRows;
    bool sixelCursorValid;
    uint32_t sixelCursorRow;
    uint32_t sixelCursorCol;
    uint32_t sixelGridRows;
    bool sixelCompensationApplied;

    /* Synchronous writer metrics. pendingPacketBytes is intentionally zero:
     * the initial writer has no asynchronous queue. */
    uint64_t writerBytesWritten;
    uint64_t writerWriteDurationNs;
    size_t writerPacketCount;
    size_t writerPendingPacketBytes;
    bool writerSynchronizedOpen;
} Context;

struct KittyGraphicsLiveId
{
    uint32_t id;
    Context *context;
    Image *image; /* nullable for Kitty animation ids */
    KittyGraphicsLiveId *nextContext;
    KittyGraphicsLiveId *nextImage;
};

termage_status Context_Init(Context *context, const termage_config *config);
void Context_Deinit(Context *context);
termage_status Context_Emit(Context *context, const void *data, size_t size);
termage_status Context_Flush(Context *context);
termage_status Context_ResolveBackend(Context *context);
const BackendVTable *Backend_Get(termage_protocol protocol);
uint32_t Context_KittyGraphics_AllocateId(Context *context);
bool Context_KittyGraphics_HasId(const Context *context, uint32_t id);
uint32_t Context_KittyGraphics_FindImageId(const Context *context,
                                           const Image *image);
termage_status Context_KittyGraphics_RegisterId(Context *context, uint32_t id,
                                                 Image *image);
void Context_KittyGraphics_UnregisterId(Context *context, uint32_t id);
void Context_KittyGraphics_DetachImage(Image *image);
void Context_KittyGraphics_ClearIds(Context *context);
termage_status KittyGraphics_DestroyImage(Context *context, Image *image);

/* Private serialized writer. The public write callback remains an
 * all-or-nothing operation; session packets are never retried after an
 * ambiguous callback error. */
termage_status Writer_Flush(Context *context);
termage_status Writer_FlushSession(Context *context);
termage_status Writer_BeginPacket(Context *context, size_t estimate);
termage_status Writer_EndPacket(Context *context, size_t start);
termage_status Writer_EmitCursorSave(Context *context);
termage_status Writer_EmitCursorRestore(Context *context);
termage_status Writer_BeginSynchronized(Context *context);
termage_status Writer_EndSynchronized(Context *context);

/* ---------------------------- animation ------------------------------- */

/* Cumulative animation byte budget. Every frame is a full-canvas RGBA copy,
 * so the product of the 4096-frame cap and a 64 MP canvas would reach ~1 TiB
 * unchecked — an OOM-kill vector reachable from a small untrusted GIF/WebP
 * under memory overcommit. Both decoders feed through Animation_FeedFrame, so
 * this single bound covers them. Matches TERMAGE_MAX_FILE_BYTES (512 MiB). */
#define TERMAGE_ANIMATION_MAX_TOTAL_BYTES (512u * 1024u * 1024u)

typedef struct AnimFrame
{
    uint8_t *pixels; /* owned: tightly packed RGBA8, width * 4 stride */
    uint32_t delayMs;
    uint64_t ptsNs;
    uint64_t durationNs;
} AnimFrame;

typedef struct AnimationFrameRef AnimationFrameRef;

struct AnimationFrameRef
{
    uint32_t refCount;
    termage_frame_view view;
    termage_frame_release_fn release;
    void *releaseUserData;
    uint8_t *ownedPlanes[4];
    uint64_t accountedBytes;
    struct Animation *owner;
    bool releaseCalled;
};

typedef struct Animation
{
    Context *context; /* non-owning borrow of the bound context */
    uint32_t width;
    uint32_t height;
    AnimFrame *frames;
    uint32_t frameCount;
    uint32_t frameCapacity;
    uint32_t loopCount; /* 0 = infinite */

    /* Cumulative bytes of frame pixel storage (every frame is a full-canvas
     * RGBA copy). Tracked so Animation_FeedFrame can reject a hostile
     * multi-frame payload once the total would exceed
     * TERMAGE_ANIMATION_MAX_TOTAL_BYTES (see anim.c). */
    uint64_t totalBytes;

    /* Playback state (host-driven or Kitty graphics protocol terminal-driven). */
    bool playing;
    bool terminalDriven;
    uint32_t currentIndex;
    uint64_t nextDueMs;
    uint32_t loopsCompleted;
    uint32_t redrawCount; /* host-path redraws (tests / diagnostics) */
    uint32_t kittyGraphicsImageId;
    termage_placement placement;
    bool hasPlacement;
    struct AnimationRenderer *renderer;

    /* Streaming state. The queue owns one reference per entry; the current
     * prepared frame owns one reference until the renderer is done reading. */
    bool streaming;
    bool streamEnded;
    bool streamCancelled;
    bool streamError;
    bool streamHavePts;
    uint64_t streamLastPtsNs;
    uint64_t streamLastDurationNs;
    uint64_t streamOriginPtsNs;
    uint64_t streamOriginNowNs;
    uint64_t streamNextDueNs;
    uint64_t streamLastNowNs;
    uint64_t streamWorkingBytes;
    uint64_t streamPeakWorkingBytes;
    AnimationFrameRef **streamQueue;
    uint32_t streamQueueDepth;
    uint32_t streamQueueCount;
    uint32_t streamQueueHead;
    AnimationFrameRef *streamCurrent;
    uint8_t *streamRenderPixels;
    size_t streamRenderBytes;
    termage_animation_options streamOptions;
    termage_frame_source_ops sourceOps;
    void *sourceUserData;
    bool sourceConfigured;
    bool sourceClosed;
} Animation;

typedef struct AnimationRenderer
{
    Context *context; /* borrowed */
    const BackendVTable *backend; /* borrowed */
    termage_placement placement;
    uint32_t targetPixelWidth;
    uint32_t targetPixelHeight;
    uint32_t targetCellCol;
    uint32_t targetCellRow;
    uint32_t targetCellCols;
    uint32_t targetCellRows;
    Buffer scratch; /* reused for session control and backend preparation */
    Image *sessionImage; /* heap-owned; stable while a backend session draws */
    bool prepared;
    bool originCaptured;
    bool terminalDriven;
} AnimationRenderer;

termage_status AnimationRenderer_Prepare(Animation *animation);
termage_status AnimationRenderer_Submit(Animation *animation);
termage_status AnimationRenderer_Stop(Animation *animation);
void AnimationRenderer_Destroy(Animation *animation);
termage_status AnimationRenderer_ReprepareResize(Animation *animation);

termage_status Animation_Create(Context *context, Animation **out);
void Animation_Destroy(Animation *animation);
termage_status Animation_FeedFrame(Animation *animation, const uint8_t *rgba,
                                   uint32_t width, uint32_t height,
                                   uint32_t stride, uint32_t delayMs);
termage_status Animation_PushFrameCopy(Animation *animation,
                                       const termage_frame_view *view,
                                       uint64_t ptsNs, uint64_t durationNs);
termage_status Animation_PushFrameRef(Animation *animation,
                                      termage_frame_ref *ownedRef);
termage_status Animation_SetSource(Animation *animation,
                                   const termage_frame_source_ops *ops,
                                   void *userData);
termage_status Animation_EndStream(Animation *animation);
termage_status Animation_SetOptions(Animation *animation,
                                    const termage_animation_options *options);
termage_status Animation_StreamPump(Animation *animation);
termage_status Animation_StreamPlay(Animation *animation, uint64_t nowMs,
                                    uint64_t *nextDueMs);
termage_status Animation_StreamTick(Animation *animation, uint64_t nowMs,
                                    uint64_t *nextDueMs);
termage_status Animation_StreamStop(Animation *animation);
termage_status Animation_StreamPrepareImage(Animation *animation,
                                            Image *image);
void Animation_StreamReleaseCurrent(Animation *animation);
void Animation_StreamDestroy(Animation *animation);
bool Animation_HasStreamingFrames(const Animation *animation);
termage_status Animation_SetLoop(Animation *animation, uint32_t loopCount);
termage_status Animation_Play(Animation *animation,
                              const termage_placement *placement,
                              uint64_t nowMs, uint64_t *nextDueMs);
termage_status Animation_Tick(Animation *animation, uint64_t nowMs,
                              uint64_t *nextDueMs);
termage_status Animation_Stop(Animation *animation);

/* Kitty graphics protocol animation transmit + control
 * (src/backends/kitty_graphics_anim.c). */
termage_status KittyGraphicsAnim_Play(Context *context, Animation *animation,
                              const termage_placement *placement);
termage_status KittyGraphicsAnim_Stop(Context *context, Animation *animation);
termage_status KittyGraphicsAnim_Destroy(Context *context, Animation *animation);

/* ------------------------------ helpers -------------------------------- */

const char *StatusString(termage_status status);

/* ------------------ backend registration (one per backend) --------------
 * Each backend module implements its own GetVTable; the registry in
 * src/backends/registry.c wires it up once the module exists. */
const BackendVTable *Halfblock_GetVTable(void);
const BackendVTable *Sixel_GetVTable(void);
termage_status Sixel_PrepareSession(Context *context);
void Sixel_StopSession(Context *context);
const BackendVTable *Iterm2_GetVTable(void);
const BackendVTable *KittyGraphics_GetVTable(void);

#ifdef __cplusplus
}
#endif

#endif /* TERMAGE_INTERNAL_H */
