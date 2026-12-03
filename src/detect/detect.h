#ifndef TERMAGE_DETECT_H
#define TERMAGE_DETECT_H

#include <stdint.h>

#include "core/core.h"

#ifdef __cplusplus
extern "C"
{
#endif

    typedef struct EnvResult
    {
        int kittyGraphicsCandidate;
        int iterm2Candidate;
        int sixelCandidate;
        int halfblockCandidate;
        int colorDepth;
        int tmux;
        int screen;

        int overrideSet;
        termage_protocol overrideProtocol;
        int cellOverrideSet;
        uint32_t cellWidthPx;
        uint32_t cellHeightPx;
        termage_cell_resolution cellResolution;
        int cellResolutionSet;
        termage_cell_dither cellDither;
        int cellDitherSet;
        int colorDepthSet;
        uint32_t blockfitGrid;
        int blockfitGridSet;
        termage_blockfit_glyphs blockfitGlyphs;
        int blockfitGlyphsSet;
    } EnvResult;

    /* How aggressively termage_detect should probe after an env scan. */
    typedef enum DetectProbeMode
    {
        DETECT_PROBE_SKIP = 0,           /* Explicit cell size / no probe needed */
        DETECT_PROBE_CELL = 1,           /* Tier A: cell metrics only (protocol from env) */
        DETECT_PROBE_KITTY_GRAPHICS = 2, /* Tier B: Kitty graphics+DA1+cell */
        DETECT_PROBE_FULL = 3            /* Full multi-query probe */
    } DetectProbeMode;

    termage_status Detect_EnvScan(char *const *envp, EnvResult *out);
    DetectProbeMode Detect_ProbeMode(const Context *ctx, const EnvResult *env);
    termage_protocol Detect_Resolve(Context *ctx, const EnvResult *env, int kittyGraphicsProbed,
                                    int sixelProbed);

#ifdef __cplusplus
}
#endif

#endif /* TERMAGE_DETECT_H */
