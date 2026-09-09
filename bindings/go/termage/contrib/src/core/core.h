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

typedef struct Image
{
    uint8_t *pixels; /* owned: RGBA8, width*4 rows of stride bytes */
    uint32_t width;
    uint32_t height;
    uint32_t stride;
    uint32_t kittyGraphicsId; /* Kitty graphics image id; 0 = none */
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
void Image_Destroy(Image *image);

/* ---------------------------- backend vtable --------------------------- */

struct Context; /* defined below */

typedef struct BackendVTable
{
    termage_protocol protocol;
    termage_status (*Draw)(struct Context *context, const Image *image,
                           const termage_placement *placement);
    termage_status (*ClearScreen)(struct Context *context);
    termage_status (*ClearRegion)(struct Context *context, uint32_t col,
                                  uint32_t row, uint32_t cols, uint32_t rows);
    termage_status (*DeleteAll)(struct Context *context);
} BackendVTable;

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

    const BackendVTable *backend;

    /* emit scratch; flushed by termage_flush / draw */
    Buffer emitBuffer;

    /* Kitty graphics image-id registry. nextKittyGraphicsId is the next value to
     * hand out; ids are monotonically increasing from 1 and never reused.
     * 0 on Image.kittyGraphicsId means "unassigned". 32-bit space is treated as
     * non-wrapping in practice. */
    uint32_t nextKittyGraphicsId;

    /* probe state (filled by detection) */
    struct RespParser *probeParser;
    int probeActive;
    int probeResolvedMask;
    bool tmuxWrap;

    /* Probe policy for the next Probe_Begin/Run (set by detect; not cleared
     * by Probe_Discard). probeQueryMask 0 = send every query; otherwise a
     * PROBE_QUERY_* bitmask (Tier A: CELL; Tier B: KITTY_GRAPHICS|DA1|CELL).
     * probeSkipKittyGraphicsWait allows completion on DA1+cell, or on a DA1 sixel
     * capability bit, when the environment rules out Kitty graphics
     * (adaptive full-probe exit). */
    int probeQueryMask;
    int probeSkipKittyGraphicsWait;
} Context;

termage_status Context_Init(Context *context, const termage_config *config);
void Context_Deinit(Context *context);
termage_status Context_Emit(Context *context, const void *data, size_t size);
termage_status Context_Flush(Context *context);
termage_status Context_ResolveBackend(Context *context);
const BackendVTable *Backend_Get(termage_protocol protocol);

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
} AnimFrame;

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
} Animation;

termage_status Animation_Create(Context *context, Animation **out);
void Animation_Destroy(Animation *animation);
termage_status Animation_FeedFrame(Animation *animation, const uint8_t *rgba,
                                   uint32_t width, uint32_t height,
                                   uint32_t stride, uint32_t delayMs);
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
const BackendVTable *Iterm2_GetVTable(void);
const BackendVTable *KittyGraphics_GetVTable(void);

#ifdef __cplusplus
}
#endif

#endif /* TERMAGE_INTERNAL_H */
