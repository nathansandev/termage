#define _POSIX_C_SOURCE 200809L

#include "core/core.h"
#include "detect/detect.h"
#include "detect/probe.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(cond)                                                                                \
    do                                                                                             \
    {                                                                                              \
        if (!(cond))                                                                               \
        {                                                                                          \
            fprintf(stderr, "FAIL: %s:%d: %s\n", __FILE__, __LINE__, #cond);                       \
            return 1;                                                                              \
        }                                                                                          \
    } while (0)

static int TestEnv(void)
{
    char *kittyEnv[] = {(char *)"TERM=xterm-kitty", NULL};
    char *weztermEnv[] = {(char *)"TERM_PROGRAM=WezTerm", NULL};
    char *footEnv[] = {(char *)"TERM=foot-extra", (char *)"COLORTERM=truecolor",
                       (char *)"TMUX=/tmp/tmux", NULL};
    char *alacrittyEnv[] = {(char *)"TERM=alacritty", NULL};
    char *screenEnv[] = {(char *)"TERM=xterm-kitty", (char *)"STY=123", (char *)"TMUX=/tmp/tmux",
                         NULL};
    char *overrideEnv[] = {(char *)"TERMAGE_PROTOCOL=SiXeL", (char *)"TERMAGE_CELL=14x28", NULL};
    char *color256Env[] = {(char *)"TERM=xterm-256color", NULL};
    char *color16Env[] = {(char *)"TERM=xterm", NULL};
    char *konsoleProgramEnv[] = {(char *)"TERM_PROGRAM=konsole", NULL};
    char *konsoleVersionEnv[] = {(char *)"KONSOLE_VERSION=230400", NULL};
    char *vscodeEnv[] = {(char *)"TERM_PROGRAM=vscode", NULL};
    char *autoOverrideEnv[] = {(char *)"TERMAGE_PROTOCOL=AuTo", (char *)"TERM=xterm-kitty", NULL};
    char *cellSettingsEnv[] = {(char *)"TERMAGE_RES=extra",
                               (char *)"TERMAGE_DITHER=fs",
                               (char *)"TERMAGE_DEPTH=16",
                               (char *)"TERMAGE_BLOCKFIT_GRID=4",
                               (char *)"TERMAGE_BLOCKFIT_GLYPHS=minimal",
                               NULL};
    char *noneOverrideEnv[] = {(char *)"TERMAGE_PROTOCOL=none", NULL};
    char *blockfitOverrideEnv[] = {(char *)"TERMAGE_PROTOCOL=blockfit", NULL};
    char *dotCellOverrideEnv[] = {(char *)"TERMAGE_PROTOCOL=dot-cell", NULL};
    char *invalidSettingsEnv[] = {(char *)"TERMAGE_RES=ultra",
                                  (char *)"TERMAGE_DITHER=blue",
                                  (char *)"TERMAGE_DEPTH=8",
                                  (char *)"TERMAGE_BLOCKFIT_GRID=3",
                                  (char *)"TERMAGE_BLOCKFIT_GLYPHS=all",
                                  NULL};
    EnvResult result;

    CHECK(Detect_EnvScan(kittyEnv, &result) == TERMAGE_STATUS_OK);
    CHECK(result.kittyGraphicsCandidate == 1);
    CHECK(result.iterm2Candidate == 0);

    CHECK(Detect_EnvScan(weztermEnv, &result) == TERMAGE_STATUS_OK);
    CHECK(result.kittyGraphicsCandidate == 1);
    CHECK(result.iterm2Candidate == 1);
    CHECK(result.sixelCandidate == 1);

    CHECK(Detect_EnvScan(footEnv, &result) == TERMAGE_STATUS_OK);
    CHECK(result.sixelCandidate == 1);
    CHECK(result.colorDepth == 24);
    CHECK(result.tmux == 1);

    CHECK(Detect_EnvScan(alacrittyEnv, &result) == TERMAGE_STATUS_OK);
    CHECK(result.halfblockCandidate == 1);
    CHECK(result.kittyGraphicsCandidate == 0);
    CHECK(result.sixelCandidate == 0);

    CHECK(Detect_EnvScan(screenEnv, &result) == TERMAGE_STATUS_OK);
    CHECK(result.screen == 1);
    CHECK(result.tmux == 0);
    CHECK(result.halfblockCandidate == 1);

    CHECK(Detect_EnvScan(overrideEnv, &result) == TERMAGE_STATUS_OK);
    CHECK(result.overrideSet == 1);
    CHECK(result.overrideProtocol == TERMAGE_PROTOCOL_SIXEL);
    CHECK(result.cellOverrideSet == 1);
    CHECK(result.cellWidthPx == 14u);
    CHECK(result.cellHeightPx == 28u);

    CHECK(Detect_EnvScan(color256Env, &result) == TERMAGE_STATUS_OK);
    CHECK(result.colorDepth == 256);
    CHECK(Detect_EnvScan(color16Env, &result) == TERMAGE_STATUS_OK);
    CHECK(result.colorDepth == 16);

    CHECK(Detect_EnvScan(konsoleProgramEnv, &result) == TERMAGE_STATUS_OK);
    CHECK(result.kittyGraphicsCandidate == 1);
    CHECK(result.iterm2Candidate == 0);

    CHECK(Detect_EnvScan(konsoleVersionEnv, &result) == TERMAGE_STATUS_OK);
    CHECK(result.kittyGraphicsCandidate == 1);

    CHECK(Detect_EnvScan(vscodeEnv, &result) == TERMAGE_STATUS_OK);
    CHECK(result.iterm2Candidate == 0);
    CHECK(result.kittyGraphicsCandidate == 0);
    CHECK(result.sixelCandidate == 0);
    /* No graphics-protocol candidate is present in the environment. */
    CHECK(result.halfblockCandidate == 0);

    /* TERMAGE_PROTOCOL=auto is valid and must not lock an override. */
    CHECK(Detect_EnvScan(autoOverrideEnv, &result) == TERMAGE_STATUS_OK);
    CHECK(result.overrideSet == 0);
    CHECK(result.kittyGraphicsCandidate == 1);
    CHECK(Detect_EnvScan(cellSettingsEnv, &result) == TERMAGE_STATUS_OK);
    CHECK(result.cellResolutionSet == 1);
    CHECK(result.cellResolution == TERMAGE_CELL_RESOLUTION_EXTRA);
    CHECK(result.cellDitherSet == 1);
    CHECK(result.cellDither == TERMAGE_CELL_DITHER_FS);
    CHECK(result.colorDepthSet == 1);
    CHECK(result.colorDepth == 16);
    CHECK(result.blockfitGridSet == 1);
    CHECK(result.blockfitGrid == 4U);
    CHECK(result.blockfitGlyphsSet == 1);
    CHECK(result.blockfitGlyphs == TERMAGE_BLOCKFIT_GLYPHS_MINIMAL);
    CHECK(Detect_EnvScan(noneOverrideEnv, &result) == TERMAGE_STATUS_OK);
    CHECK(result.overrideSet == 0);
    CHECK(Detect_EnvScan(blockfitOverrideEnv, &result) == TERMAGE_STATUS_OK);
    CHECK(result.overrideSet == 1);
    CHECK(result.overrideProtocol == TERMAGE_PROTOCOL_BLOCKFIT);
    CHECK(Detect_EnvScan(dotCellOverrideEnv, &result) == TERMAGE_STATUS_OK);
    CHECK(result.overrideSet == 1);
    CHECK(result.overrideProtocol == TERMAGE_PROTOCOL_DOT_CELL);
    CHECK(Detect_EnvScan(invalidSettingsEnv, &result) == TERMAGE_STATUS_OK);
    CHECK(result.cellResolutionSet == 0);
    CHECK(result.cellDitherSet == 0);
    CHECK(result.colorDepthSet == 0);
    CHECK(result.blockfitGridSet == 0);
    CHECK(result.blockfitGlyphsSet == 0);
    return 0;
}

static int TestProbeMode(void)
{
    char *emptyEnv[] = {NULL};
    char *itermEnv[] = {(char *)"ITERM_SESSION_ID=w0t0p0:ABC", NULL};
    char *itermAppEnv[] = {(char *)"TERM_PROGRAM=iTerm.app", NULL};
    char *vscodeEnv[] = {(char *)"TERM_PROGRAM=vscode", NULL};
    char *alacrittyEnv[] = {(char *)"ALACRITTY_WINDOW_ID=1", NULL};
    char *alacrittyTermEnv[] = {(char *)"TERM=alacritty", NULL};
    char *screenEnv[] = {(char *)"STY=123.pts", NULL};
    char *footEnv[] = {(char *)"TERM=foot", NULL};
    char *kittyGraphicsIdEnv[] = {(char *)"KITTY_WINDOW_ID=1", NULL};
    char *kittyTermEnv[] = {(char *)"TERM=xterm-kitty", NULL};
    char *ghosttyEnv[] = {(char *)"TERM_PROGRAM=ghostty", NULL};
    char *weztermEnv[] = {(char *)"TERM_PROGRAM=WezTerm", NULL};
    char *konsoleEnv[] = {(char *)"KONSOLE_VERSION=230400", NULL};
    char *tmuxKittyEnv[] = {(char *)"TMUX=/tmp/tmux-1000/default", (char *)"KITTY_WINDOW_ID=1",
                            NULL};
    char *overrideEnv[] = {(char *)"TERMAGE_PROTOCOL=kitty", NULL};
    char *overrideWithCellEnv[] = {(char *)"TERMAGE_PROTOCOL=kitty", (char *)"TERMAGE_CELL=9x18",
                                   NULL};
    char *autoEnv[] = {(char *)"TERMAGE_PROTOCOL=auto", (char *)"TERM_PROGRAM=vscode", NULL};
    EnvResult env;
    Context context;
    termage_config config;

    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    CHECK(Context_Init(&context, &config) == TERMAGE_STATUS_OK);

    CHECK(Detect_EnvScan(emptyEnv, &env) == TERMAGE_STATUS_OK);
    CHECK(Detect_ProbeMode(&context, &env) == DETECT_PROBE_FULL);

    CHECK(Detect_EnvScan(itermEnv, &env) == TERMAGE_STATUS_OK);
    CHECK(Detect_ProbeMode(&context, &env) == DETECT_PROBE_CELL);

    CHECK(Detect_EnvScan(itermAppEnv, &env) == TERMAGE_STATUS_OK);
    CHECK(Detect_ProbeMode(&context, &env) == DETECT_PROBE_CELL);

    /* vscode sets no protocol candidate → full probe (not Tier A cell). */
    CHECK(Detect_EnvScan(vscodeEnv, &env) == TERMAGE_STATUS_OK);
    CHECK(env.iterm2Candidate == 0);
    CHECK(Detect_ProbeMode(&context, &env) == DETECT_PROBE_FULL);

    CHECK(Detect_EnvScan(alacrittyEnv, &env) == TERMAGE_STATUS_OK);
    CHECK(Detect_ProbeMode(&context, &env) == DETECT_PROBE_CELL);

    CHECK(Detect_EnvScan(alacrittyTermEnv, &env) == TERMAGE_STATUS_OK);
    CHECK(Detect_ProbeMode(&context, &env) == DETECT_PROBE_CELL);

    CHECK(Detect_EnvScan(screenEnv, &env) == TERMAGE_STATUS_OK);
    CHECK(Detect_ProbeMode(&context, &env) == DETECT_PROBE_CELL);

    CHECK(Detect_EnvScan(footEnv, &env) == TERMAGE_STATUS_OK);
    CHECK(Detect_ProbeMode(&context, &env) == DETECT_PROBE_CELL);

    CHECK(Detect_EnvScan(kittyGraphicsIdEnv, &env) == TERMAGE_STATUS_OK);
    CHECK(Detect_ProbeMode(&context, &env) == DETECT_PROBE_KITTY_GRAPHICS);

    CHECK(Detect_EnvScan(kittyTermEnv, &env) == TERMAGE_STATUS_OK);
    CHECK(Detect_ProbeMode(&context, &env) == DETECT_PROBE_KITTY_GRAPHICS);

    CHECK(Detect_EnvScan(ghosttyEnv, &env) == TERMAGE_STATUS_OK);
    CHECK(Detect_ProbeMode(&context, &env) == DETECT_PROBE_KITTY_GRAPHICS);

    CHECK(Detect_EnvScan(weztermEnv, &env) == TERMAGE_STATUS_OK);
    CHECK(Detect_ProbeMode(&context, &env) == DETECT_PROBE_KITTY_GRAPHICS);

    CHECK(Detect_EnvScan(konsoleEnv, &env) == TERMAGE_STATUS_OK);
    CHECK(Detect_ProbeMode(&context, &env) == DETECT_PROBE_KITTY_GRAPHICS);

    /* tmux forces full probing even when the outer Kitty graphics environment
     * is present. */
    CHECK(Detect_EnvScan(tmuxKittyEnv, &env) == TERMAGE_STATUS_OK);
    CHECK(env.tmux == 1);
    CHECK(env.kittyGraphicsCandidate == 1);
    CHECK(Detect_ProbeMode(&context, &env) == DETECT_PROBE_FULL);

    CHECK(Detect_EnvScan(overrideEnv, &env) == TERMAGE_STATUS_OK);
    CHECK(Detect_ProbeMode(&context, &env) == DETECT_PROBE_CELL);
    CHECK(Detect_EnvScan(overrideWithCellEnv, &env) == TERMAGE_STATUS_OK);
    CHECK(Detect_ProbeMode(&context, &env) == DETECT_PROBE_SKIP);

    /* auto override must not skip detection; vscode has no Tier A candidate. */
    CHECK(Detect_EnvScan(autoEnv, &env) == TERMAGE_STATUS_OK);
    CHECK(env.overrideSet == 0);
    CHECK(env.iterm2Candidate == 0);
    CHECK(Detect_ProbeMode(&context, &env) == DETECT_PROBE_FULL);

    Context_Deinit(&context);
    return 0;
}

static int DiscardWrite(void *userData, const void *data, size_t size)
{
    size_t *total = userData;

    (void)data;
    if (total != NULL)
    {
        *total += size;
    }

    return 0;
}

static int TestProbeIsComplete(void)
{
    static const char da1AndCell[] = "\x1b[?62;4c"
                                     "\x1b[6;28;14t";
    static const char realXtermDa1[] = "\x1b[?63;1;2;4;6;9;15;22;28;29c";
    static const char cellOnly[] = "\x1b[6;28;14t";
    static const char kittyGraphicsReply[] = "\x1b_Gi=31;OK\x1b\\";
    static const char kittyGraphicsErrorReply[] = "\x1b_Gi=31;ENOENT\x1b\\";
    static const char kittyAnimCreate[] = "\x1b_Gi=31,s=1,v=1,a=T,t=d,f=24,q=2;AAAA\x1b\\";
    static const char kittyAnimFrame[] = "\x1b_Gi=31,s=1,v=1,a=f,t=d,f=24;AAAA\x1b\\";
    static const size_t kittyGraphicsQueryLen =
        sizeof("\x1b_Gi=31,s=1,v=1,a=q,t=d,f=24;AAAA\x1b\\") - 1u;
    static const size_t kittyAnimCreateLen = sizeof(kittyAnimCreate) - 1u;
    static const size_t kittyAnimFrameLen = sizeof(kittyAnimFrame) - 1u;
    static const size_t da1QueryLen = sizeof("\x1b[c") - 1u;
    static const size_t cellQueryLen = sizeof("\x1b[16t") - 1u;
    static const size_t tierBQueryLen = kittyGraphicsQueryLen + da1QueryLen + cellQueryLen;
    Context context;
    termage_config config;
    size_t emitted = 0;

    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.write_fn = DiscardWrite;
    config.write_user_data = &emitted;
    CHECK(Context_Init(&context, &config) == TERMAGE_STATUS_OK);

    /* Default full probe: DA1+cell alone is not complete. Still-image OK
     * starts the animation step; completion waits for the a=f reply. */
    emitted = 0;
    CHECK(Probe_Begin(&context) == TERMAGE_STATUS_OK);
    CHECK(emitted > kittyGraphicsQueryLen);
    CHECK(Probe_Feed(&context, da1AndCell, sizeof da1AndCell - 1u) == TERMAGE_STATUS_OK);
    CHECK(!Probe_IsComplete(&context));
    emitted = 0;
    CHECK(Probe_Feed(&context, kittyGraphicsReply, sizeof kittyGraphicsReply - 1u)
          == TERMAGE_STATUS_OK);
    CHECK((context.probeResolvedMask & PROBE_RESOLVED_KITTY_GRAPHICS) != 0);
    CHECK((context.probeResolvedMask & PROBE_RESOLVED_KITTY_GRAPHICS_ERROR) == 0);
    CHECK(context.probeKittyAnimWaiting != 0);
    CHECK(!Probe_IsComplete(&context));
    CHECK(emitted == kittyAnimCreateLen + kittyAnimFrameLen);
    CHECK(Probe_Feed(&context, kittyGraphicsReply, sizeof kittyGraphicsReply - 1u)
          == TERMAGE_STATUS_OK);
    CHECK((context.probeResolvedMask & PROBE_RESOLVED_KITTY_ANIMATION) != 0);
    CHECK(context.probeKittyAnimWaiting == 0);
    CHECK(Probe_IsComplete(&context));
    CHECK(Probe_End(&context) == TERMAGE_STATUS_OK);
    Probe_Discard(&context);

    /* A Kitty E reply also completes the default/full probe: success and
     * error are alternative answers to the same query. No animation step. */
    emitted = 0;
    CHECK(Probe_Begin(&context) == TERMAGE_STATUS_OK);
    CHECK(Probe_Feed(&context, da1AndCell, sizeof da1AndCell - 1u) == TERMAGE_STATUS_OK);
    CHECK(Probe_Feed(&context, kittyGraphicsErrorReply, sizeof kittyGraphicsErrorReply - 1u)
          == TERMAGE_STATUS_OK);
    CHECK(Probe_IsComplete(&context));
    CHECK((context.probeResolvedMask & PROBE_RESOLVED_KITTY_GRAPHICS) == 0);
    CHECK((context.probeResolvedMask & PROBE_RESOLVED_KITTY_GRAPHICS_ERROR) != 0);
    CHECK((context.probeResolvedMask & PROBE_RESOLVED_KITTY_ANIMATION) == 0);
    CHECK(context.probeKittyAnimWaiting == 0);
    CHECK(Probe_End(&context) == TERMAGE_STATUS_OK);
    Probe_Discard(&context);

    /* Explicit masks compose and a Kitty error is an answer, not a timeout.
     * XTGETTCAP is optional: its absence must not delay completion when the
     * required Kitty and cursor events have arrived. */
    context.probeQueryMask =
        PROBE_QUERY_KITTY_GRAPHICS | PROBE_QUERY_XTGETTCAP | PROBE_QUERY_CURSOR;
    emitted = 0;
    CHECK(Probe_Begin(&context) == TERMAGE_STATUS_OK);
    CHECK(!Probe_IsComplete(&context));
    CHECK(Probe_Feed(&context, kittyGraphicsErrorReply, sizeof kittyGraphicsErrorReply - 1u)
          == TERMAGE_STATUS_OK);
    CHECK(!Probe_IsComplete(&context));
    {
        static const char cursor[] = "\x1b[12;34R";
        CHECK(Probe_Feed(&context, cursor, sizeof cursor - 1u) == TERMAGE_STATUS_OK);
    }
    CHECK(Probe_IsComplete(&context));
    CHECK((context.probeResolvedMask & PROBE_RESOLVED_KITTY_GRAPHICS_ERROR) != 0);
    CHECK((context.probeResolvedMask & PROBE_RESOLVED_XTGETTCAP) == 0);
    CHECK((context.probeResolvedMask & PROBE_RESOLVED_CURSOR) != 0);
    CHECK(Probe_End(&context) == TERMAGE_STATUS_OK);
    Probe_Discard(&context);
    context.probeQueryMask = 0;

    /* The environment rules Kitty graphics out: DA1+cell completes without a
     * Kitty graphics reply. */
    context.probeSkipKittyGraphicsWait = 1;
    emitted = 0;
    CHECK(Probe_Begin(&context) == TERMAGE_STATUS_OK);
    CHECK(Probe_Feed(&context, da1AndCell, sizeof da1AndCell - 1u) == TERMAGE_STATUS_OK);
    CHECK(Probe_IsComplete(&context));
    CHECK(Probe_End(&context) == TERMAGE_STATUS_OK);
    Probe_Discard(&context);
    context.probeSkipKittyGraphicsWait = 0;

    /* A real xterm's DA1 sixel attribute is sufficient positive evidence even
     * when the cell query is unanswered. Keep the sixel bit and complete the
     * adaptive probe using default cell metrics. */
    context.probeSkipKittyGraphicsWait = 1;
    emitted = 0;
    CHECK(Probe_Begin(&context) == TERMAGE_STATUS_OK);
    CHECK(Probe_Feed(&context, realXtermDa1, sizeof realXtermDa1 - 1u) == TERMAGE_STATUS_OK);
    CHECK((context.probeResolvedMask & PROBE_RESOLVED_SIXEL) != 0);
    CHECK((context.probeResolvedMask & PROBE_RESOLVED_CELL) == 0);
    CHECK(Probe_IsComplete(&context));
    CHECK(Probe_End(&context) == TERMAGE_STATUS_OK);
    Probe_Discard(&context);
    context.probeSkipKittyGraphicsWait = 0;

    /* Tier A cell-only: emit only cell query; complete on cell reply with
     * metricsExact. Protocol resolution stays env-driven (not probed). */
    context.probeQueryMask = PROBE_QUERY_CELL;
    emitted = 0;
    CHECK(Probe_Begin(&context) == TERMAGE_STATUS_OK);
    CHECK(emitted == cellQueryLen);
    CHECK(!Probe_IsComplete(&context));
    CHECK(!context.metricsExact);
    CHECK(Probe_Feed(&context, cellOnly, sizeof cellOnly - 1u) == TERMAGE_STATUS_OK);
    CHECK(Probe_IsComplete(&context));
    CHECK((context.probeResolvedMask & PROBE_RESOLVED_CELL) != 0);
    CHECK(context.metricsExact);
    CHECK(context.metrics.cell_width_px == 14u);
    CHECK(context.metrics.cell_height_px == 28u);
    CHECK(Probe_End(&context) == TERMAGE_STATUS_OK);
    Probe_Discard(&context);
    context.probeQueryMask = 0;

    /* Tier B Kitty graphics|DA1|cell: emit all three; still-image OK then
     * animation OK before complete. */
    context.probeQueryMask = PROBE_QUERY_KITTY_GRAPHICS | PROBE_QUERY_DA1 | PROBE_QUERY_CELL;
    context.probeSkipKittyGraphicsWait = 0;
    emitted = 0;
    CHECK(Probe_Begin(&context) == TERMAGE_STATUS_OK);
    CHECK(emitted == tierBQueryLen);
    CHECK(!Probe_IsComplete(&context));
    CHECK(Probe_Feed(&context, da1AndCell, sizeof da1AndCell - 1u) == TERMAGE_STATUS_OK);
    /* Kitty graphics expected: DA1+cell must not early-exit. */
    CHECK(!Probe_IsComplete(&context));
    CHECK(context.metricsExact);
    CHECK(Probe_Feed(&context, kittyGraphicsReply, sizeof kittyGraphicsReply - 1u)
          == TERMAGE_STATUS_OK);
    CHECK(!Probe_IsComplete(&context));
    CHECK(Probe_Feed(&context, kittyGraphicsReply, sizeof kittyGraphicsReply - 1u)
          == TERMAGE_STATUS_OK);
    CHECK(Probe_IsComplete(&context));
    CHECK((context.probeResolvedMask & PROBE_RESOLVED_KITTY_ANIMATION) != 0);
    CHECK(Probe_End(&context) == TERMAGE_STATUS_OK);
    Probe_Discard(&context);

    /* Tier B: Kitty graphics unanswered + DA1+cell fed → still waits (no early
     * exit). */
    context.probeQueryMask = PROBE_QUERY_KITTY_GRAPHICS | PROBE_QUERY_DA1 | PROBE_QUERY_CELL;
    context.probeSkipKittyGraphicsWait = 0;
    emitted = 0;
    CHECK(Probe_Begin(&context) == TERMAGE_STATUS_OK);
    CHECK(Probe_Feed(&context, da1AndCell, sizeof da1AndCell - 1u) == TERMAGE_STATUS_OK);
    CHECK(!Probe_IsComplete(&context));
    CHECK((context.probeResolvedMask & PROBE_RESOLVED_KITTY_GRAPHICS) == 0);
    CHECK((context.probeResolvedMask & PROBE_RESOLVED_CELL) != 0);
    CHECK(Probe_End(&context) == TERMAGE_STATUS_OK);
    Probe_Discard(&context);
    context.probeQueryMask = 0;

    /* Animation probe error: basic stays resolved; animation marked error;
     * probe may complete once a=f is answered (even negatively). */
    context.probeQueryMask = PROBE_QUERY_KITTY_GRAPHICS | PROBE_QUERY_DA1 | PROBE_QUERY_CELL;
    context.probeSkipKittyGraphicsWait = 0;
    emitted = 0;
    CHECK(Probe_Begin(&context) == TERMAGE_STATUS_OK);
    CHECK(Probe_Feed(&context, da1AndCell, sizeof da1AndCell - 1u) == TERMAGE_STATUS_OK);
    CHECK(Probe_Feed(&context, kittyGraphicsReply, sizeof kittyGraphicsReply - 1u)
          == TERMAGE_STATUS_OK);
    CHECK(context.probeKittyAnimWaiting != 0);
    CHECK(Probe_Feed(&context, kittyGraphicsErrorReply, sizeof kittyGraphicsErrorReply - 1u)
          == TERMAGE_STATUS_OK);
    CHECK(Probe_IsComplete(&context));
    CHECK((context.probeResolvedMask & PROBE_RESOLVED_KITTY_GRAPHICS) != 0);
    CHECK((context.probeResolvedMask & PROBE_RESOLVED_KITTY_ANIMATION) == 0);
    CHECK((context.probeResolvedMask & PROBE_RESOLVED_KITTY_ANIMATION_ERROR) != 0);
    CHECK(Probe_End(&context) == TERMAGE_STATUS_OK);
    Probe_Discard(&context);
    context.probeQueryMask = 0;

    Context_Deinit(&context);
    return 0;
}

static int TestKittyAnimationCapabilities(void)
{
    Context context;
    termage_config config;
    size_t emitted = 0;
    static const char da1AndCell[] = "\x1b[?62;4c"
                                     "\x1b[6;28;14t";
    static const char kittyOk[] = "\x1b_Gi=31;OK\x1b\\";
    static const char kittyErr[] = "\x1b_Gi=31;ENOENT\x1b\\";
    const BackendVTable *kittyVtable;

    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.write_fn = DiscardWrite;
    config.write_user_data = &emitted;
    CHECK(Context_Init(&context, &config) == TERMAGE_STATUS_OK);

    kittyVtable = Backend_Get(TERMAGE_PROTOCOL_KITTY_GRAPHICS);
    CHECK(kittyVtable != NULL);
    CHECK(kittyVtable->capabilities.kittyGraphicsBasic);
    CHECK(kittyVtable->capabilities.kittyGraphicsAnimation);
    CHECK(kittyVtable->capabilities.kittyComposition);
    CHECK(kittyVtable->capabilities.kittyPlacementIds);
    CHECK(!kittyVtable->capabilities.kittySharedMemory);
    CHECK(kittyVtable->capabilities.kittyZlib);

    /* Basic-only profile: still-image OK, animation E reply → animation off,
     * basic on. */
    context.probeQueryMask = PROBE_QUERY_KITTY_GRAPHICS | PROBE_QUERY_DA1 | PROBE_QUERY_CELL;
    CHECK(Probe_Begin(&context) == TERMAGE_STATUS_OK);
    CHECK(Probe_Feed(&context, da1AndCell, sizeof da1AndCell - 1u) == TERMAGE_STATUS_OK);
    CHECK(Probe_Feed(&context, kittyOk, sizeof kittyOk - 1u) == TERMAGE_STATUS_OK);
    CHECK(Probe_Feed(&context, kittyErr, sizeof kittyErr - 1u) == TERMAGE_STATUS_OK);
    CHECK(Probe_End(&context) == TERMAGE_STATUS_OK);
    context.protocol = TERMAGE_PROTOCOL_KITTY_GRAPHICS;
    context.protocolResolved = true;
    context.backend = kittyVtable;
    Context_ApplyBackendCapabilities(&context);
    CHECK(context.capabilities.kittyGraphicsBasic);
    CHECK(!context.capabilities.kittyGraphicsAnimation);
    CHECK((context.probeResolvedMask & PROBE_RESOLVED_KITTY_GRAPHICS) != 0);
    CHECK((context.probeResolvedMask & PROBE_RESOLVED_KITTY_ANIMATION_ERROR) != 0);
    Probe_Discard(&context);

    /* Animation-capable profile: both OK → animation on. */
    context.probeQueryMask = PROBE_QUERY_KITTY_GRAPHICS | PROBE_QUERY_DA1 | PROBE_QUERY_CELL;
    CHECK(Probe_Begin(&context) == TERMAGE_STATUS_OK);
    CHECK(Probe_Feed(&context, da1AndCell, sizeof da1AndCell - 1u) == TERMAGE_STATUS_OK);
    CHECK(Probe_Feed(&context, kittyOk, sizeof kittyOk - 1u) == TERMAGE_STATUS_OK);
    CHECK(Probe_Feed(&context, kittyOk, sizeof kittyOk - 1u) == TERMAGE_STATUS_OK);
    CHECK(Probe_End(&context) == TERMAGE_STATUS_OK);
    context.protocol = TERMAGE_PROTOCOL_KITTY_GRAPHICS;
    context.protocolResolved = true;
    context.backend = kittyVtable;
    Context_ApplyBackendCapabilities(&context);
    CHECK(context.capabilities.kittyGraphicsBasic);
    CHECK(context.capabilities.kittyGraphicsAnimation);
    CHECK((context.probeResolvedMask & PROBE_RESOLVED_KITTY_ANIMATION) != 0);
    Probe_Discard(&context);

    /* ResolveBackend applies the same gate. */
    context.probeResolvedMask =
        PROBE_RESOLVED_KITTY_GRAPHICS | PROBE_RESOLVED_KITTY_ANIMATION_ERROR;
    context.protocolOverride = (int)TERMAGE_PROTOCOL_KITTY_GRAPHICS;
    CHECK(Context_ResolveBackend(&context) == TERMAGE_STATUS_OK);
    CHECK(context.capabilities.kittyGraphicsBasic);
    CHECK(!context.capabilities.kittyGraphicsAnimation);

    context.probeResolvedMask = PROBE_RESOLVED_KITTY_GRAPHICS | PROBE_RESOLVED_KITTY_ANIMATION;
    CHECK(Context_ResolveBackend(&context) == TERMAGE_STATUS_OK);
    CHECK(context.capabilities.kittyGraphicsAnimation);

    Context_Deinit(&context);
    return 0;
}

static int TestResolve(void)
{
    char *emptyEnv[] = {NULL};
    char *kittyEnv[] = {(char *)"TERM=xterm-kitty", NULL};
    char *itermEnv[] = {(char *)"ITERM_SESSION_ID=abc", NULL};
    char *screenEnv[] = {(char *)"STY=screen", NULL};
    char *halfblockOverride[] = {(char *)"TERMAGE_PROTOCOL=halfblock", NULL};
    char *noneOverride[] = {(char *)"TERMAGE_PROTOCOL=none", NULL};
    char *konsoleEnv[] = {(char *)"TERM_PROGRAM=konsole", NULL};
    char *vscodeEnv[] = {(char *)"TERM_PROGRAM=vscode", NULL};
    EnvResult env;
    Context context;
    termage_config config;
    termage_protocol protocol;

    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    CHECK(Context_Init(&context, &config) == TERMAGE_STATUS_OK);

    CHECK(Detect_EnvScan(emptyEnv, &env) == TERMAGE_STATUS_OK);
    protocol = Detect_Resolve(&context, &env, 0, 0);
    CHECK(protocol == TERMAGE_PROTOCOL_BLOCKFIT);
    CHECK(context.metrics.cell_width_px == 8u);
    CHECK(context.metrics.cell_height_px == 16u);
    CHECK(context.metrics.grid_cols == 80u);
    CHECK(context.metrics.grid_rows == 24u);
    CHECK(!context.metricsExact);

    CHECK(Detect_EnvScan(kittyEnv, &env) == TERMAGE_STATUS_OK);
    CHECK(Detect_Resolve(&context, &env, 0, 0) == TERMAGE_PROTOCOL_KITTY_GRAPHICS);
    CHECK(Detect_Resolve(&context, &env, 1, 0) == TERMAGE_PROTOCOL_KITTY_GRAPHICS);

    CHECK(Detect_EnvScan(itermEnv, &env) == TERMAGE_STATUS_OK);
    CHECK(Detect_Resolve(&context, &env, 0, 1) == TERMAGE_PROTOCOL_SIXEL);
    CHECK(Detect_Resolve(&context, &env, 0, 0) == TERMAGE_PROTOCOL_ITERM2);

    CHECK(Detect_EnvScan(screenEnv, &env) == TERMAGE_STATUS_OK);
    CHECK(Detect_Resolve(&context, &env, 1, 1) == TERMAGE_PROTOCOL_HALFBLOCK);

    CHECK(Detect_EnvScan(halfblockOverride, &env) == TERMAGE_STATUS_OK);
    CHECK(Detect_Resolve(&context, &env, 0, 0) == TERMAGE_PROTOCOL_HALFBLOCK);

    CHECK(Detect_EnvScan(noneOverride, &env) == TERMAGE_STATUS_OK);
    CHECK(env.overrideSet == 0);
    CHECK(Detect_Resolve(&context, &env, 1, 1) == TERMAGE_PROTOCOL_KITTY_GRAPHICS);

    CHECK(Detect_EnvScan(konsoleEnv, &env) == TERMAGE_STATUS_OK);
    CHECK(Detect_Resolve(&context, &env, 0, 0) == TERMAGE_PROTOCOL_KITTY_GRAPHICS);

    CHECK(Detect_EnvScan(vscodeEnv, &env) == TERMAGE_STATUS_OK);
    CHECK(env.iterm2Candidate == 0);
    CHECK(Detect_Resolve(&context, &env, 0, 0) == TERMAGE_PROTOCOL_BLOCKFIT);

    /* After a Tier B kitty verification miss, kittyGraphicsCandidate is cleared and
     * WezTerm falls through to iterm2 (next env candidate). */
    {
        char *weztermEnv[] = {(char *)"TERM_PROGRAM=WezTerm", NULL};

        CHECK(Detect_EnvScan(weztermEnv, &env) == TERMAGE_STATUS_OK);
        CHECK(env.kittyGraphicsCandidate == 1);
        CHECK(env.iterm2Candidate == 1);
        env.kittyGraphicsCandidate = 0;
        CHECK(Detect_Resolve(&context, &env, 0, 0) == TERMAGE_PROTOCOL_ITERM2);
    }

    context.probeResolvedMask = PROBE_RESOLVED_CELL | PROBE_RESOLVED_GRID;
    context.metrics.cell_width_px = 14u;
    context.metrics.cell_height_px = 28u;
    context.metrics.grid_cols = 140u;
    context.metrics.grid_rows = 45u;
    CHECK(Detect_EnvScan(emptyEnv, &env) == TERMAGE_STATUS_OK);
    CHECK(Detect_Resolve(&context, &env, 0, 0) == TERMAGE_PROTOCOL_BLOCKFIT);
    CHECK(context.metrics.cell_width_px == 14u);
    CHECK(context.metrics.cell_height_px == 28u);
    CHECK(context.metrics.grid_cols == 140u);
    CHECK(context.metrics.grid_rows == 45u);
    CHECK(context.metricsExact);

    Context_Deinit(&context);
    return 0;
}

static int TestCellSettingPrecedence(void)
{
    char *highEnv[] = {(char *)"TERMAGE_RES=high", NULL};
    char *settingsEnv[] = {(char *)"TERMAGE_RES=extra",
                           (char *)"TERMAGE_DITHER=fs",
                           (char *)"TERMAGE_DEPTH=16",
                           (char *)"TERMAGE_BLOCKFIT_GRID=4",
                           (char *)"TERMAGE_BLOCKFIT_GLYPHS=minimal",
                           NULL};
    EnvResult env;
    Context context;
    termage_config config;

    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    CHECK(Context_Init(&context, &config) == TERMAGE_STATUS_OK);
    CHECK(Detect_EnvScan(highEnv, &env) == TERMAGE_STATUS_OK);
    (void)Detect_Resolve(&context, &env, 0, 0);
    CHECK(context.cellResolution == TERMAGE_CELL_RESOLUTION_HIGH);
    CHECK(context.blockfitGlyphs == TERMAGE_BLOCKFIT_GLYPHS_STANDARD);
    Context_Deinit(&context);

    memset(&config, 0, sizeof config);
    config.write_fd = -1;
    config.cell_dither = TERMAGE_CELL_DITHER_OFF;
    config.blockfit_grid = 2U;
    CHECK(Context_Init(&context, &config) == TERMAGE_STATUS_OK);
    CHECK(Detect_EnvScan(settingsEnv, &env) == TERMAGE_STATUS_OK);
    (void)Detect_Resolve(&context, &env, 0, 0);
    CHECK(context.cellResolution == TERMAGE_CELL_RESOLUTION_EXTRA);
    CHECK(context.cellDither == TERMAGE_CELL_DITHER_OFF);
    CHECK(context.colorDepthHint == 16);
    CHECK(context.blockfitGrid == 2U);
    CHECK(context.blockfitGlyphs == TERMAGE_BLOCKFIT_GLYPHS_MINIMAL);
    Context_Deinit(&context);
    return 0;
}

static int TestRedetectAfterEnvironmentChanges(void)
{
    termage_config config = {0};
    Context context;

    config.write_fd = -1;
    config.protocol_override = (int)TERMAGE_PROTOCOL_HALFBLOCK;
    CHECK(Context_Init(&context, &config) == TERMAGE_STATUS_OK);

    CHECK(setenv("TERMAGE_PROTOCOL", "dot-cell", 1) == 0);
    CHECK(setenv("TERMAGE_RES", "extra", 1) == 0);
    CHECK(setenv("TERMAGE_DEPTH", "16", 1) == 0);
    CHECK(setenv("TERMAGE_BLOCKFIT_GRID", "2", 1) == 0);
    CHECK(setenv("TERMAGE_BLOCKFIT_GLYPHS", "minimal", 1) == 0);
    CHECK(setenv("TERMAGE_DITHER", "fs", 1) == 0);
    CHECK(termage_detect((termage_context *)&context, -1) == TERMAGE_STATUS_OK);
    CHECK(Context_ResolveBackend(&context) == TERMAGE_STATUS_OK);
    CHECK(context.protocol == TERMAGE_PROTOCOL_DOT_CELL);
    CHECK(context.cellResolution == TERMAGE_CELL_RESOLUTION_EXTRA);
    CHECK(context.colorDepthHint == 16);
    CHECK(context.blockfitGrid == 2U);
    CHECK(context.blockfitGlyphs == TERMAGE_BLOCKFIT_GLYPHS_MINIMAL);
    CHECK(context.cellDither == TERMAGE_CELL_DITHER_FS);

    CHECK(setenv("TERMAGE_PROTOCOL", "auto", 1) == 0);
    CHECK(unsetenv("TERMAGE_RES") == 0);
    CHECK(setenv("TERMAGE_DEPTH", "256", 1) == 0);
    CHECK(unsetenv("TERMAGE_BLOCKFIT_GRID") == 0);
    CHECK(unsetenv("TERMAGE_BLOCKFIT_GLYPHS") == 0);
    CHECK(unsetenv("TERMAGE_DITHER") == 0);
    CHECK(termage_detect((termage_context *)&context, -1) == TERMAGE_STATUS_OK);
    CHECK(Context_ResolveBackend(&context) == TERMAGE_STATUS_OK);
    CHECK(context.protocol == TERMAGE_PROTOCOL_HALFBLOCK);
    CHECK(context.cellResolution == TERMAGE_CELL_RESOLUTION_HIGH);
    CHECK(context.colorDepthHint == 256);
    CHECK(context.blockfitGrid == 8U);
    CHECK(context.blockfitGlyphs == TERMAGE_BLOCKFIT_GLYPHS_STANDARD);
    CHECK(context.cellDither == TERMAGE_CELL_DITHER_OFF);

    Context_Deinit(&context);
    return 0;
}

int main(void)
{
    CHECK(TestEnv() == 0);
    CHECK(TestProbeMode() == 0);
    CHECK(TestProbeIsComplete() == 0);
    CHECK(TestKittyAnimationCapabilities() == 0);
    CHECK(TestResolve() == 0);
    CHECK(TestCellSettingPrecedence() == 0);
    CHECK(TestRedetectAfterEnvironmentChanges() == 0);
    return 0;
}
