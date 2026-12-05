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
        size_t limit;
    } Buffer;

    bool Buffer_Init(Buffer *buffer, size_t capacity);
    bool Buffer_InitLimited(Buffer *buffer, size_t capacity, size_t limit);
    void Buffer_Destroy(Buffer *buffer);
    bool Buffer_SetLimit(Buffer *buffer, size_t limit);
    bool Buffer_Reserve(Buffer *buffer, size_t additional);
    bool Buffer_Append(Buffer *buffer, const void *data, size_t size);
    bool Buffer_AppendByte(Buffer *buffer, uint8_t byte);
    bool Buffer_AppendCString(Buffer *buffer, const char *text);
    bool Buffer_AppendU32(Buffer *buffer, uint32_t value);
    void Buffer_Clear(Buffer *buffer);

    typedef struct termage_cell
    {
        uint32_t fg;
        uint32_t bg;
    } termage_cell;

    typedef struct QuantizeWorkspace
    {
        void *histogram;
        size_t histogramBytes;
        int32_t *errors;
        size_t errorCount;
    } QuantizeWorkspace;

    typedef struct QuantizeResult
    {
        uint8_t palette[256][3];
        int paletteCount;
        uint8_t *indices;
    } QuantizeResult;

    typedef enum SixelPolicy
    {
        SixelPolicy_Auto = -1,
        SixelPolicy_Fast = 0,
        SixelPolicy_Balanced = 1,
        SixelPolicy_Quality = 2
    } SixelPolicy;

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
        uint8_t *sourceBytes;     /* owned encoded input; NULL for pixel-created images */
        size_t sourceSize;
        ImageFormat sourceFormat;
        char *sourcePath;           /* owned duplicate for file-loaded images; nullable */
        char *sourceAbsolutePath;   /* canonical load-time path; nullable */
        struct stat sourceFileStat; /* metadata for the bytes loaded from sourcePath */
        bool sourceFileStatValid;
        /* Entries remain owned by their Context.  Image destruction detaches the
         * back-links but deliberately leaves the terminal id live until that
         * Context performs its per-id cleanup. */
        KittyGraphicsLiveId *kittyGraphicsBindings;
        bool isOpaque; /* every alpha byte == 255 (allows RGB fast paths) */
        /* Additive animation metadata. Static images keep
         * frameCount == 1 and delayMs == 0. Multi-frame payloads live on
         * Animation; these fields mirror the first-frame view only. */
        uint32_t frameCount;
        uint32_t delayMs;
    } Image;

    termage_status Image_CheckLimits(uint32_t width, uint32_t height, uint32_t stride);
    /* Copies caller pixels. */
    termage_status Image_CreateRgba(Image **out, const uint8_t *pixels, uint32_t width,
                                    uint32_t height, uint32_t stride);
    /* Takes ownership of pixels (decoder path). */
    termage_status Image_CreateOwned(Image **out, uint8_t *pixels, uint32_t width, uint32_t height,
                                     uint32_t stride, bool isOpaque);
    termage_status Image_AttachSourceCopy(Image *image, const uint8_t *bytes, size_t size,
                                          ImageFormat format);
    void Image_AttachSourceOwned(Image *image, uint8_t *bytes, size_t size, ImageFormat format,
                                 char *pathOwned);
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
        /* Plan 130 Kitty premium flags (internal; not public ABI). */
        bool kittyComposition;  /* frame composition a=c (0.22.0+) */
        bool kittyPlacementIds; /* placement ids p= (0.19.3+) */
        bool kittySharedMemory; /* shared-memory transport t=s (kept off) */
        bool kittyZlib;         /* zlib compression o=z */
        bool cellText;
    } BackendCapabilities;

    typedef struct BackendVTable
    {
        termage_protocol protocol;
        termage_status (*Draw)(struct Context *context, const Image *image,
                               const termage_placement *placement);
        termage_status (*ClearScreen)(struct Context *context);
        termage_status (*ClearRegion)(struct Context *context, uint32_t col, uint32_t row,
                                      uint32_t cols, uint32_t rows);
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
#define TERMAGE_MAX_SOURCE_BYTES (512U * 1024U * 1024U)

    static inline bool Termage_SizeMul(size_t left, size_t right, size_t *out)
    {
        if (out == NULL || (right != 0U && left > SIZE_MAX / right))
        {
            return false;
        }

        *out = left * right;
        return true;
    }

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
        bool colorDepthExplicit;
        uint32_t backgroundRgba;
        int sixelDither;
        termage_cell_resolution cellResolution;
        termage_cell_dither cellDither;
        uint32_t blockfitGrid;
        termage_blockfit_glyphs blockfitGlyphs;
        bool cellResolutionExplicit;
        bool cellDitherExplicit;
        bool blockfitGridExplicit;
        bool blockfitGlyphsExplicit;

        /* resolved state */
        termage_protocol protocol; /* TERMAGE_PROTOCOL_NONE until resolved */
        bool protocolResolved;
        termage_cell_metrics metrics;
        bool metricsExact;
        uint32_t windowPixelWidth;
        uint32_t windowPixelHeight;
        uint32_t windowGridCols;
        uint32_t windowGridRows;
        bool windowGeometryExact;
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
        /* 1 while waiting for the Kitty animation (a=f) probe reply after a
         * successful still-image (a=q) answer. Distinguished by probe state, not
         * by the shared Gi=31; response prefix. */
        int probeKittyAnimWaiting;
        bool tmuxWrap;

        /* Optional SVG runtime. The slot is opaque here so the core/context ABI
         * never depends on librsvg, cairo, or GLib layouts. It is loaded lazily
         * by the SVG decoder. Context destruction releases its snapshot; the
         * process-pinned runtime libraries remain loaded for safe reuse. */
        SvgRuntime *svgRuntime;

        /* Probe policy for the next Probe_Begin/Run (set by detect; not cleared
         * by Probe_Discard). probeQueryMask 0 = send every query; otherwise a
         * PROBE_QUERY_* bitmask (Tier A: CELL|GRID|WINDOW; Tier B also includes
         * KITTY_GRAPHICS|DA1).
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
        bool rendererTargetExactStretch;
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

        /* Prepared half-block session state. */
        termage_cell *halfblockCurrentCells;
        termage_cell *halfblockPreviousCells;
        size_t halfblockCellCount;
        Buffer halfblockScaled;
        Buffer halfblockFrame;
        uint32_t halfblockSampleWidth;
        uint32_t halfblockSampleHeight;
        uint8_t *halfblock256Lookup;
        bool halfblock256LookupReady;
        bool halfblockSessionPrepared;
        bool halfblockPreviousValid;
        uint64_t halfblockSparseFrames;
        uint64_t halfblockDenseFrames;
        uint64_t halfblockStableFrames;
        uint64_t halfblockChangedCells;
        size_t halfblockLastOutputBytes;

        /* Prepared SIXEL workspace and session metrics. */
        Buffer sixelScaled;
        Buffer sixelIndices;
        Buffer sixelPayload;
        Buffer sixelPrefix;
        Buffer sixelLine;
        QuantizeWorkspace sixelQuantizer;
        QuantizeResult sixelQuant;
        uint32_t sixelTargetWidth;
        uint32_t sixelTargetHeight;
        uint32_t sixelContentHeight;
        SixelPolicy sixelPolicy;
        bool sixelSessionPrepared;
        uint64_t sixelFrameCount;
        size_t sixelLastOutputBytes;
        int sixelLastPaletteCount;

        /* Prepared iTerm2 workspace and finite-source passthrough state. */
        Buffer iterm2Scaled;
        Buffer iterm2Png;
        Buffer iterm2Base64;
        Buffer iterm2Osc;
        int iterm2PngCompressionLevel;
        bool iterm2SessionPrepared;
        bool iterm2GifPassthrough;
        bool iterm2GifSubmitted;
        uint64_t iterm2FrameCount;
        size_t iterm2LastPngBytes;
        size_t iterm2LastOutputBytes;

        termage_cell *blockfitCurrentCells;
        termage_cell *blockfitPreviousCells;
        size_t blockfitCellCount;
        Buffer blockfitScaled;
        Buffer blockfitFrame;
        uint32_t blockfitSampleWidth;
        uint32_t blockfitSampleHeight;
        bool blockfitSessionPrepared;
        bool blockfitPreviousValid;

        /* Retained bytes associated with a finite animation session. The source
         * remains owned by Animation while the renderer is active. */
        const uint8_t *rendererSourceBytes;
        size_t rendererSourceSize;
        ImageFormat rendererSourceFormat;
        uint32_t rendererSourceWidth;
        uint32_t rendererSourceHeight;
        bool rendererSourceFinite;

        /* Synchronous writer metrics. pendingPacketBytes is intentionally zero:
         * the initial writer has no asynchronous queue. */
        uint64_t writerBytesWritten;
        uint64_t writerWriteDurationNs;
        size_t writerPacketCount;
        size_t writerPendingPacketBytes;
        /* Exact suffix of a partially written tmux packet. */
        Buffer writerWrappedPending;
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
    /* Copy backend->capabilities onto the context, then gate Kitty animation on
     * a positive PROBE_RESOLVED_KITTY_ANIMATION bit when any Kitty probe bit is
     * present. */
    void Context_ApplyBackendCapabilities(Context *context);
    const BackendVTable *Backend_Get(termage_protocol protocol);
    uint32_t Context_KittyGraphics_AllocateId(Context *context);
    bool Context_KittyGraphics_HasId(const Context *context, uint32_t id);
    uint32_t Context_KittyGraphics_FindImageId(const Context *context, const Image *image);
    termage_status Context_KittyGraphics_RegisterId(Context *context, uint32_t id, Image *image);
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
 * unchecked, an OOM-kill vector reachable from a small untrusted GIF/WebP
 * under memory overcommit. Both decoders feed through Animation_FeedFrame, so
 * this single bound covers them. Matches TERMAGE_MAX_FILE_BYTES (512 MiB). */
#define TERMAGE_ANIMATION_MAX_TOTAL_BYTES (512u * 1024u * 1024u)

/* Kitty partial-frame heuristic (strategy C). Choose a dirty/source rectangle
 * when partialSize < fullSize * THRESHOLD - CPU_PENALTY. THRESHOLD is the
 * packet-size ratio; CPU_PENALTY is a fixed byte stand-in for analyzer +
 * composition cost. Both are compile-time constants so the choice is a pure
 * function of the frame bytes (no timing or randomness). */
#define TERMAGE_KITTY_PARTIAL_THRESHOLD 0.9
#define TERMAGE_KITTY_PARTIAL_CPU_PENALTY 64U

    typedef struct AnimFrame
    {
        uint8_t *pixels; /* owned: tightly packed RGBA8, width * 4 stride */
        uint32_t delayMs;
        uint64_t ptsNs;
        uint64_t durationNs;
        /* Optional source rectangle from the container (GIF image descriptor,
         * WebP frame rect). (0,0,0,0) means unknown / full canvas. */
        uint32_t sourceX;
        uint32_t sourceY;
        uint32_t sourceW;
        uint32_t sourceH;
        uint8_t disposal; /* 0 = unknown/default */
        uint8_t blend;    /* 0 = unknown/default */
    } AnimFrame;

    typedef struct KittyAnimDirtyRect
    {
        uint32_t x;
        uint32_t y;
        uint32_t w;
        uint32_t h;
        uint32_t changedPixels;
    } KittyAnimDirtyRect;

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

        /* Optional retained finite-source bytes used only by a backend that has a
         * validated transport for the source format. */
        uint8_t *sourceBytes;
        size_t sourceSize;
        ImageFormat sourceFormat;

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
        Context *context;             /* borrowed */
        const BackendVTable *backend; /* borrowed */
        termage_placement placement;
        uint32_t targetPixelWidth;
        uint32_t targetPixelHeight;
        uint32_t targetCellCol;
        uint32_t targetCellRow;
        uint32_t targetCellCols;
        uint32_t targetCellRows;
        Buffer scratch;       /* reused packet stream for Kitty anim transmit */
        Buffer payloadBuf;    /* packed RGB24/RGBA32 frame payload */
        Buffer compressedBuf; /* optional zlib (o=z) working buffer */
        Buffer b64Buf;        /* per-chunk Base64 encode scratch */
        Buffer previousFrame; /* last live-submitted RGBA8 canvas (dirty analyzer) */
        uint32_t previousWidth;
        uint32_t previousHeight;
        Image *sessionImage;   /* heap-owned; stable while a backend session draws */
        uint32_t kittyImageId; /* 0 = unallocated; session-owned Kitty identity */
        bool prepared;
        bool originCaptured;
        bool terminalDriven;

        /* Strategy D: host-paced double-buffer fallback for basic Kitty without
         * validated animation/edit, including streaming frames. Two image
         * identities (and optional placement ids) alternate; never issues a=f /
         * a=a. Internal only, no public ABI. */
        bool kittyDbPrepared;
        uint8_t kittyDbActive; /* 0 or 1 when a slot is visible; 0xFF = none */
        uint32_t kittyDbImageIds[2];
        uint32_t kittyDbPlacementIds[2]; /* 0 when kittyPlacementIds is false */
        bool kittyDbSlotLive[2];         /* terminal still holds this slot's image */
    } AnimationRenderer;

    termage_status AnimationRenderer_Prepare(Animation *animation);
    termage_status AnimationRenderer_Submit(Animation *animation);
    termage_status AnimationRenderer_Stop(Animation *animation);
    void AnimationRenderer_Destroy(Animation *animation);
    termage_status AnimationRenderer_ReprepareResize(Animation *animation);

    termage_status Animation_Create(Context *context, Animation **out);
    void Animation_Destroy(Animation *animation);
    termage_status Animation_AttachSourceCopy(Animation *animation, const uint8_t *bytes,
                                              size_t size, ImageFormat format);
    termage_status Animation_FeedFrame(Animation *animation, const uint8_t *rgba, uint32_t width,
                                       uint32_t height, uint32_t stride, uint32_t delayMs);
    /* Internal: attach container source-rect metadata to the last fed frame.
     * (0,0,0,0) source dimensions mean unknown / full canvas. Does not change
     * the public termage_animation_feed_frame ABI. */
    termage_status Animation_SetLastFrameSource(Animation *animation, uint32_t sourceX,
                                                uint32_t sourceY, uint32_t sourceW,
                                                uint32_t sourceH, uint8_t disposal, uint8_t blend);
    termage_status Animation_PushFrameCopy(Animation *animation, const termage_frame_view *view,
                                           uint64_t ptsNs, uint64_t durationNs);
    termage_status Animation_PushFrameRef(Animation *animation, termage_frame_ref *ownedRef);
    termage_status Animation_SetSource(Animation *animation, const termage_frame_source_ops *ops,
                                       void *userData);
    termage_status Animation_EndStream(Animation *animation);
    termage_status Animation_SetOptions(Animation *animation,
                                        const termage_animation_options *options);
    termage_status Animation_StreamPump(Animation *animation);
    termage_status Animation_StreamPlay(Animation *animation, uint64_t nowMs, uint64_t *nextDueMs);
    termage_status Animation_StreamTick(Animation *animation, uint64_t nowMs, uint64_t *nextDueMs);
    termage_status Animation_StreamStop(Animation *animation);
    termage_status Animation_StreamPrepareImage(Animation *animation, Image *image);
    void Animation_StreamReleaseCurrent(Animation *animation);
    void Animation_StreamDestroy(Animation *animation);
    bool Animation_HasStreamingFrames(const Animation *animation);
    termage_status Animation_SetLoop(Animation *animation, uint32_t loopCount);
    termage_status Animation_Play(Animation *animation, const termage_placement *placement,
                                  uint64_t nowMs, uint64_t *nextDueMs);
    termage_status Animation_Tick(Animation *animation, uint64_t nowMs, uint64_t *nextDueMs);
    termage_status Animation_Stop(Animation *animation);

    /* Kitty graphics protocol animation transmit + control
     * (src/backends/kitty_graphics_anim.c). Finite preload uses the prepared
     * renderer session identity (kittyImageId + placement). Live streaming
     * edits the root frame in place without a=a control commands. */
    termage_status KittyGraphicsAnim_Play(Animation *animation);
    termage_status KittyGraphicsAnim_Stop(Context *context, Animation *animation);
    termage_status KittyGraphicsAnim_DeleteImage(Context *context, uint32_t imageId);
    termage_status KittyGraphicsAnim_Destroy(Context *context, Animation *animation);
    termage_status KittyGraphicsAnim_LivePrepare(Animation *animation);
    termage_status KittyGraphicsAnim_LiveSubmit(Animation *animation);

    /* Strategy D: synchronized (or conservative) double-buffer host-paced
     * fallback for finite and streaming basic-only Kitty sessions. Prepare may
     * soft-fail (returns non-OK) so the caller keeps the single-image
     * AnimationRenderer_Submit path. Never enables t=s or file transport. */
    termage_status KittyGraphicsAnim_DoubleBufferPrepare(Animation *animation);
    termage_status KittyGraphicsAnim_DoubleBufferSubmit(Animation *animation);
    termage_status KittyGraphicsAnim_DoubleBufferStop(Animation *animation);

    /* Test-only: next N double-buffer uploads fail before encoding so the old
     * visible slot is retained. Production callers must leave this at zero. */
    void KittyGraphicsAnim_DoubleBufferDebugFailUploads(uint32_t count);

    /* Dirty-rectangle analyzer: bounding box of RGBA8 pixels that differ between
     * two consecutive full canvases. O(width*height), no allocation. An empty
     * rect (w==0 || h==0) means the frames are identical. */
    void KittyGraphicsAnim_AnalyzeDirtyRect(const uint8_t *prevRgba, const uint8_t *currRgba,
                                            uint32_t width, uint32_t height,
                                            KittyAnimDirtyRect *outRect);

    /* Pure cost comparison used by the partial-frame heuristic:
     * partialSize < fullSize * TERMAGE_KITTY_PARTIAL_THRESHOLD
     *                - TERMAGE_KITTY_PARTIAL_CPU_PENALTY. */
    bool KittyGraphicsAnim_PartialIsCheaper(size_t partialSize, size_t fullSize);

    /* ------------------------------ helpers -------------------------------- */

    const char *StatusString(termage_status status);

    /* ------------------ backend registration (one per backend) --------------
     * Each backend module implements its own GetVTable; the registry in
     * src/backends/registry.c wires it up once the module exists. */
    const BackendVTable *Halfblock_GetVTable(void);
    const BackendVTable *Blockfit_GetVTable(void);
    const BackendVTable *Sixel_GetVTable(void);
    termage_status Sixel_PrepareSession(Context *context);
    void Sixel_StopSession(Context *context);
    const BackendVTable *Iterm2_GetVTable(void);
    const BackendVTable *KittyGraphics_GetVTable(void);

#ifdef __cplusplus
}
#endif

#endif /* TERMAGE_INTERNAL_H */
