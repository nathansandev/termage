#ifndef TERMAGE_PROBE_H
#define TERMAGE_PROBE_H

#include <stddef.h>

#include "core/core.h"
#include "detect/resp_parser.h"

#ifdef __cplusplus
extern "C"
{
#endif

#define PROBE_RESOLVED_KITTY_GRAPHICS 0x01
#define PROBE_RESOLVED_SIXEL 0x02
#define PROBE_RESOLVED_CELL 0x04
#define PROBE_RESOLVED_GRID 0x08
#define PROBE_RESOLVED_WINDOW 0x10
#define PROBE_RESOLVED_XTGETTCAP 0x20
#define PROBE_RESOLVED_CURSOR 0x40
#define PROBE_RESOLVED_KITTY_GRAPHICS_ERROR 0x80
/* Second-step Kitty animation probe (a=f after still-image a=q OK). */
#define PROBE_RESOLVED_KITTY_ANIMATION 0x100
#define PROBE_RESOLVED_KITTY_ANIMATION_ERROR 0x200

/* Which queries Probe_Begin emits. 0 on Context.probeQueryMask means ALL. */
#define PROBE_QUERY_KITTY_GRAPHICS 0x01
#define PROBE_QUERY_DA1 0x02
#define PROBE_QUERY_CELL 0x04
#define PROBE_QUERY_GRID 0x08
#define PROBE_QUERY_WINDOW 0x10
#define PROBE_QUERY_XTGETTCAP 0x20
#define PROBE_QUERY_CURSOR 0x40
#define PROBE_QUERY_ALL 0x7F

termage_status Probe_Run(Context *ctx, int fd);
termage_status Probe_Begin(Context *ctx);
termage_status Probe_Feed(Context *ctx, const void *data, size_t size);
termage_status Probe_End(Context *ctx);
void Probe_Discard(Context *ctx);
termage_status Probe_ReadPassthrough(Context *ctx, void *data, size_t capacity,
                                     size_t *size);
bool Probe_IsComplete(const Context *ctx);

#ifdef __cplusplus
}
#endif

#endif /* TERMAGE_PROBE_H */
