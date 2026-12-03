#include "detect/detect.h"

#include "detect/probe.h"
#include "detect/termios_util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

extern char **environ;

static bool Detect_EnvValue(char *const *envp, const char *name, const char **value)
{
    size_t nameLength;
    size_t index;

    if (name == NULL || value == NULL)
    {
        return false;
    }

    nameLength = strlen(name);

    if (envp == NULL)
    {
        return false;
    }

    for (index = 0; envp[index] != NULL; ++index)
    {
        const char *entry = envp[index];
        const char *equals = strchr(entry, '=');
        size_t entryNameLength = equals == NULL ? strlen(entry) : (size_t)(equals - entry);

        if (entryNameLength == nameLength && memcmp(entry, name, nameLength) == 0)
        {
            *value = equals == NULL ? "" : equals + 1;
            return true;
        }
    }

    return false;
}

static bool Detect_Equals(const char *left, const char *right)
{
    return left != NULL && right != NULL && strcmp(left, right) == 0;
}

static bool Detect_StartsWith(const char *text, const char *prefix)
{
    size_t prefixLength;

    if (text == NULL || prefix == NULL)
    {
        return false;
    }

    prefixLength = strlen(prefix);
    return strncmp(text, prefix, prefixLength) == 0;
}

static bool Detect_EndsWith(const char *text, const char *suffix)
{
    size_t textLength;
    size_t suffixLength;

    if (text == NULL || suffix == NULL)
    {
        return false;
    }

    textLength = strlen(text);
    suffixLength = strlen(suffix);

    return textLength >= suffixLength && strcmp(text + textLength - suffixLength, suffix) == 0;
}

static bool Detect_Contains(const char *text, const char *needle)
{
    return text != NULL && needle != NULL && strstr(text, needle) != NULL;
}

static bool Detect_EqualsIgnoreCase(const char *left, const char *right)
{
    size_t index;

    if (left == NULL || right == NULL || strlen(left) != strlen(right))
    {
        return false;
    }

    for (index = 0; left[index] != '\0'; ++index)
    {
        unsigned char leftByte = (unsigned char)left[index];
        unsigned char rightByte = (unsigned char)right[index];

        if (leftByte >= (unsigned char)'A' && leftByte <= (unsigned char)'Z')
        {
            leftByte = (unsigned char)(leftByte + ((unsigned char)'a' - (unsigned char)'A'));
        }

        if (rightByte >= (unsigned char)'A' && rightByte <= (unsigned char)'Z')
        {
            rightByte = (unsigned char)(rightByte + ((unsigned char)'a' - (unsigned char)'A'));
        }

        if (leftByte != rightByte)
        {
            return false;
        }
    }

    return true;
}

static bool Detect_ParseU32(const char *text, size_t size, uint32_t *out)
{
    size_t index;
    uint32_t value = 0;

    if (text == NULL || out == NULL || size == 0u)
    {
        return false;
    }

    for (index = 0; index < size; ++index)
    {
        unsigned char byte = (unsigned char)text[index];
        uint32_t digit;

        if (byte < (unsigned char)'0' || byte > (unsigned char)'9')
        {
            return false;
        }

        digit = (uint32_t)(byte - (unsigned char)'0');

        if (value > (UINT32_MAX - digit) / 10u)
        {
            return false;
        }

        value = value * 10u + digit;
    }

    *out = value;
    return true;
}

static bool Detect_ParseCell(const char *text, uint32_t *width, uint32_t *height)
{
    const char *separator;
    size_t widthLength;
    size_t heightLength;
    uint32_t parsedWidth;
    uint32_t parsedHeight;

    if (text == NULL || width == NULL || height == NULL)
    {
        return false;
    }

    separator = strchr(text, 'x');

    if (separator == NULL)
    {
        separator = strchr(text, 'X');
    }

    if (separator == NULL)
    {
        return false;
    }

    widthLength = (size_t)(separator - text);
    heightLength = strlen(separator + 1);

    if (!Detect_ParseU32(text, widthLength, &parsedWidth)
        || !Detect_ParseU32(separator + 1, heightLength, &parsedHeight) || parsedWidth == 0u
        || parsedHeight == 0u)
    {
        return false;
    }

    *width = parsedWidth;
    *height = parsedHeight;
    return true;
}

static termage_protocol Detect_ParseOverride(const char *value, bool *valid)
{
    *valid = true;

    if (Detect_EqualsIgnoreCase(value, "auto"))
    {
        /* Explicit auto is valid, but detection still runs. */
        return TERMAGE_PROTOCOL_NONE;
    }

    if (Detect_EqualsIgnoreCase(value, "kitty"))
    {
        return TERMAGE_PROTOCOL_KITTY_GRAPHICS;
    }

    if (Detect_EqualsIgnoreCase(value, "iterm2"))
    {
        return TERMAGE_PROTOCOL_ITERM2;
    }

    if (Detect_EqualsIgnoreCase(value, "sixel"))
    {
        return TERMAGE_PROTOCOL_SIXEL;
    }

    if (Detect_EqualsIgnoreCase(value, "halfblock"))
    {
        return TERMAGE_PROTOCOL_HALFBLOCK;
    }

    if (Detect_EqualsIgnoreCase(value, "blockfit"))
    {
        return TERMAGE_PROTOCOL_BLOCKFIT;
    }

    if (Detect_EqualsIgnoreCase(value, "dot-cell"))
    {
        return TERMAGE_PROTOCOL_DOT_CELL;
    }

    *valid = false;
    return TERMAGE_PROTOCOL_NONE;
}

termage_status Detect_EnvScan(char *const *envp, EnvResult *out)
{
    const char *term = NULL;
    const char *termProgram = NULL;
    const char *colorTerm = NULL;
    const char *overrideValue = NULL;
    const char *cellValue = NULL;
    const char *settingValue = NULL;
    bool overrideValid;
    bool alacritty;

    if (out == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    memset(out, 0, sizeof *out);
    out->colorDepth = 16;

    if (Detect_EnvValue(envp, "TERMAGE_PROTOCOL", &overrideValue))
    {
        out->overrideProtocol = Detect_ParseOverride(overrideValue, &overrideValid);

        if (overrideValid)
        {
            /* "auto" is valid but means "no override": leave overrideSet 0
             * so env scan + probes still run. */
            if (!Detect_EqualsIgnoreCase(overrideValue, "auto"))
            {
                out->overrideSet = 1;
            }
        }
        else
        {
            fprintf(stderr, "termage: invalid TERMAGE_PROTOCOL value '%s'; ignoring\n",
                    overrideValue);
        }
    }

    if (Detect_EnvValue(envp, "TERMAGE_CELL", &cellValue))
    {
        if (Detect_ParseCell(cellValue, &out->cellWidthPx, &out->cellHeightPx))
        {
            out->cellOverrideSet = 1;
        }
        else
        {
            fprintf(stderr, "termage: invalid TERMAGE_CELL value '%s'; ignoring\n", cellValue);
        }
    }

    if (Detect_EnvValue(envp, "TERMAGE_RES", &settingValue))
    {
        if (Detect_EqualsIgnoreCase(settingValue, "low"))
        {
            out->cellResolution = TERMAGE_CELL_RESOLUTION_LOW;
            out->cellResolutionSet = 1;
        }
        else if (Detect_EqualsIgnoreCase(settingValue, "medium"))
        {
            out->cellResolution = TERMAGE_CELL_RESOLUTION_MEDIUM;
            out->cellResolutionSet = 1;
        }
        else if (Detect_EqualsIgnoreCase(settingValue, "high"))
        {
            out->cellResolution = TERMAGE_CELL_RESOLUTION_HIGH;
            out->cellResolutionSet = 1;
        }
        else if (Detect_EqualsIgnoreCase(settingValue, "extra"))
        {
            out->cellResolution = TERMAGE_CELL_RESOLUTION_EXTRA;
            out->cellResolutionSet = 1;
        }
        else
        {
            fprintf(stderr, "termage: invalid TERMAGE_RES value '%s'; ignoring\n", settingValue);
        }
    }

    if (Detect_EnvValue(envp, "TERMAGE_DITHER", &settingValue))
    {
        if (Detect_EqualsIgnoreCase(settingValue, "off"))
        {
            out->cellDither = TERMAGE_CELL_DITHER_OFF;
            out->cellDitherSet = 1;
        }
        else if (Detect_EqualsIgnoreCase(settingValue, "fs"))
        {
            out->cellDither = TERMAGE_CELL_DITHER_FS;
            out->cellDitherSet = 1;
        }
        else
        {
            fprintf(stderr, "termage: invalid TERMAGE_DITHER value '%s'; ignoring\n", settingValue);
        }
    }

    if (Detect_EnvValue(envp, "TERMAGE_DEPTH", &settingValue))
    {
        if (Detect_Equals(settingValue, "16") || Detect_Equals(settingValue, "256")
            || Detect_Equals(settingValue, "24"))
        {
            out->colorDepth = settingValue[0] == '1' ? 16 : settingValue[1] == '5' ? 256 : 24;
            out->colorDepthSet = 1;
        }
        else
        {
            fprintf(stderr, "termage: invalid TERMAGE_DEPTH value '%s'; ignoring\n", settingValue);
        }
    }

    if (Detect_EnvValue(envp, "TERMAGE_BLOCKFIT_GRID", &settingValue))
    {
        if (Detect_Equals(settingValue, "2") || Detect_Equals(settingValue, "4")
            || Detect_Equals(settingValue, "8"))
        {
            out->blockfitGrid = (uint32_t)(settingValue[0] - '0');
            out->blockfitGridSet = 1;
        }
        else
        {
            fprintf(stderr, "termage: invalid TERMAGE_BLOCKFIT_GRID value '%s'; ignoring\n",
                    settingValue);
        }
    }

    if (Detect_EnvValue(envp, "TERMAGE_BLOCKFIT_GLYPHS", &settingValue))
    {
        if (Detect_EqualsIgnoreCase(settingValue, "minimal"))
        {
            out->blockfitGlyphs = TERMAGE_BLOCKFIT_GLYPHS_MINIMAL;
            out->blockfitGlyphsSet = 1;
        }
        else if (Detect_EqualsIgnoreCase(settingValue, "standard"))
        {
            out->blockfitGlyphs = TERMAGE_BLOCKFIT_GLYPHS_STANDARD;
            out->blockfitGlyphsSet = 1;
        }
        else if (Detect_EqualsIgnoreCase(settingValue, "full"))
        {
            out->blockfitGlyphs = TERMAGE_BLOCKFIT_GLYPHS_FULL;
            out->blockfitGlyphsSet = 1;
        }
        else
        {
            fprintf(stderr, "termage: invalid TERMAGE_BLOCKFIT_GLYPHS value '%s'; ignoring\n",
                    settingValue);
        }
    }

    (void)Detect_EnvValue(envp, "TERM", &term);
    (void)Detect_EnvValue(envp, "TERM_PROGRAM", &termProgram);
    (void)Detect_EnvValue(envp, "COLORTERM", &colorTerm);

    alacritty = Detect_EnvValue(envp, "ALACRITTY_WINDOW_ID", &cellValue)
                || Detect_StartsWith(term, "alacritty");

    if (alacritty)
    {
        out->halfblockCandidate = 1;
    }
    else
    {
        if (Detect_EnvValue(envp, "KITTY_WINDOW_ID", &cellValue)
            || Detect_Equals(term, "xterm-kitty") || Detect_Contains(term, "kitty"))
        {
            out->kittyGraphicsCandidate = 1;
        }

        if (Detect_EnvValue(envp, "GHOSTTY_RESOURCES_PATH", &cellValue)
            || Detect_Equals(termProgram, "ghostty"))
        {
            out->kittyGraphicsCandidate = 1;
        }

        if (Detect_EnvValue(envp, "WEZTERM_EXECUTABLE", &cellValue)
            || Detect_Equals(termProgram, "WezTerm"))
        {
            out->kittyGraphicsCandidate = 1;
            out->iterm2Candidate = 1;
            out->sixelCandidate = 1;
        }

        if (Detect_EnvValue(envp, "ITERM_SESSION_ID", &cellValue)
            || Detect_Equals(termProgram, "iTerm.app"))
        {
            out->iterm2Candidate = 1;
        }

        /* Konsole speaks the Kitty graphics protocol (preferred), SIXEL, and
         * iTerm2. Rank Kitty graphics first. */
        if (Detect_Equals(termProgram, "konsole")
            || Detect_EnvValue(envp, "KONSOLE_VERSION", &cellValue))
        {
            out->kittyGraphicsCandidate = 1;
        }

        /* VS Code (TERM_PROGRAM=vscode): do not claim iTerm2, Kitty graphics,
         * or SIXEL.
         * Fall through like a portable terminal → halfblock. Users who want
         * a graphics protocol can set TERMAGE_PROTOCOL explicitly. */

        if (Detect_StartsWith(term, "foot"))
        {
            out->sixelCandidate = 1;
        }
    }

    if (out->colorDepthSet == 0)
    {
        if (Detect_EqualsIgnoreCase(colorTerm, "truecolor")
            || Detect_EqualsIgnoreCase(colorTerm, "24bit"))
        {
            out->colorDepth = 24;
        }
        else if (Detect_EndsWith(term, "-256color"))
        {
            out->colorDepth = 256;
        }
    }

    if (Detect_EnvValue(envp, "TMUX", &cellValue))
    {
        out->tmux = 1;
    }

    if (Detect_EnvValue(envp, "STY", &cellValue))
    {
        out->screen = 1;
        out->halfblockCandidate = 1;
        out->tmux = 0;
    }

    return TERMAGE_STATUS_OK;
}

static termage_protocol Detect_SelectProtocol(const Context *ctx, const EnvResult *env,
                                              int kittyGraphicsProbed, int sixelProbed)
{
    if (env != NULL && env->overrideSet != 0)
    {
        return env->overrideProtocol;
    }

    if (ctx != NULL && ctx->protocolOverride != 0)
    {
        return (termage_protocol)ctx->protocolOverride;
    }

    if (env != NULL && env->screen != 0)
    {
        return TERMAGE_PROTOCOL_HALFBLOCK;
    }

    if (kittyGraphicsProbed != 0)
    {
        return TERMAGE_PROTOCOL_KITTY_GRAPHICS;
    }

    if (sixelProbed != 0)
    {
        return TERMAGE_PROTOCOL_SIXEL;
    }

    if (env != NULL)
    {
        if (env->kittyGraphicsCandidate != 0)
        {
            return TERMAGE_PROTOCOL_KITTY_GRAPHICS;
        }

        if (env->iterm2Candidate != 0)
        {
            return TERMAGE_PROTOCOL_ITERM2;
        }

        if (env->sixelCandidate != 0)
        {
            return TERMAGE_PROTOCOL_SIXEL;
        }

        if (env->halfblockCandidate != 0)
        {
            return TERMAGE_PROTOCOL_HALFBLOCK;
        }
    }

    return TERMAGE_PROTOCOL_BLOCKFIT;
}

static void Detect_ApplyCellSettings(Context *ctx, const EnvResult *env)
{
    termage_cell_resolution resolution;

    if (ctx == NULL || env == NULL)
    {
        return;
    }

    if (ctx->colorDepthHint == 0 && env->colorDepthSet != 0)
    {
        ctx->colorDepthHint = env->colorDepth;
    }

    if (ctx->cellResolutionExplicit || env->cellResolutionSet == 0)
    {
        resolution = ctx->cellResolution;
    }
    else
    {
        resolution = env->cellResolution;
        ctx->cellResolution = resolution;
    }

    if (!ctx->blockfitGridExplicit && env->blockfitGridSet == 0)
    {
        if (!ctx->cellResolutionExplicit && env->cellResolutionSet != 0)
        {
            ctx->blockfitGrid = resolution == TERMAGE_CELL_RESOLUTION_LOW      ? 2U
                                : resolution == TERMAGE_CELL_RESOLUTION_MEDIUM ? 4U
                                                                               : 8U;
        }
    }
    else if (!ctx->blockfitGridExplicit && env->blockfitGridSet != 0)
    {
        ctx->blockfitGrid = env->blockfitGrid;
    }

    if (!ctx->blockfitGlyphsExplicit && env->blockfitGlyphsSet != 0)
    {
        ctx->blockfitGlyphs = env->blockfitGlyphs;
    }
    else if (!ctx->blockfitGlyphsExplicit && env->cellResolutionSet != 0)
    {
        ctx->blockfitGlyphs =
            resolution == TERMAGE_CELL_RESOLUTION_LOW      ? TERMAGE_BLOCKFIT_GLYPHS_MINIMAL
            : resolution == TERMAGE_CELL_RESOLUTION_EXTRA ? TERMAGE_BLOCKFIT_GLYPHS_FULL
                                                          : TERMAGE_BLOCKFIT_GLYPHS_STANDARD;
    }

    if (!ctx->cellDitherExplicit && env->cellDitherSet != 0)
    {
        ctx->cellDither = env->cellDither;
    }
    else if (!ctx->cellDitherExplicit && env->cellResolutionSet != 0)
    {
        ctx->cellDither = resolution == TERMAGE_CELL_RESOLUTION_EXTRA ? TERMAGE_CELL_DITHER_FS
                                                                      : TERMAGE_CELL_DITHER_OFF;
    }
}

termage_protocol Detect_Resolve(Context *ctx, const EnvResult *env, int kittyGraphicsProbed,
                                int sixelProbed)
{
    termage_protocol protocol;
    termage_cell_metrics probedMetrics;
    uint32_t probedWindowPixelWidth = 0U;
    uint32_t probedWindowPixelHeight = 0U;
    uint32_t probedWindowGridCols = 0U;
    uint32_t probedWindowGridRows = 0U;
    int hasCellMetrics = 0;
    int hasGridMetrics = 0;

    memset(&probedMetrics, 0, sizeof probedMetrics);

    if (ctx != NULL)
    {
        probedMetrics = ctx->metrics;
        probedWindowPixelWidth = ctx->windowPixelWidth;
        probedWindowPixelHeight = ctx->windowPixelHeight;
        probedWindowGridCols = ctx->windowGridCols;
        probedWindowGridRows = ctx->windowGridRows;
        hasCellMetrics = (ctx->probeResolvedMask & PROBE_RESOLVED_CELL) != 0;
        hasGridMetrics = (ctx->probeResolvedMask & PROBE_RESOLVED_GRID) != 0;
    }

    if (ctx != NULL)
    {
        ctx->metrics.cell_width_px = 8u;
        ctx->metrics.cell_height_px = 16u;
        ctx->metrics.grid_cols = 80u;
        ctx->metrics.grid_rows = 24u;
        ctx->metricsExact = false;
        ctx->windowPixelWidth = 0U;
        ctx->windowPixelHeight = 0U;
        ctx->windowGridCols = 0U;
        ctx->windowGridRows = 0U;

        if (hasCellMetrics != 0 && probedMetrics.cell_width_px > 0u
            && probedMetrics.cell_height_px > 0u)
        {
            ctx->metrics.cell_width_px = probedMetrics.cell_width_px;
            ctx->metrics.cell_height_px = probedMetrics.cell_height_px;
            ctx->metricsExact = true;
        }

        if (hasGridMetrics != 0 && probedMetrics.grid_cols > 0u && probedMetrics.grid_rows > 0u)
        {
            ctx->metrics.grid_cols = probedMetrics.grid_cols;
            ctx->metrics.grid_rows = probedMetrics.grid_rows;
        }

        if (probedWindowPixelWidth > 0U && probedWindowPixelHeight > 0U && probedWindowGridCols > 0U
            && probedWindowGridRows > 0U)
        {
            ctx->windowPixelWidth = probedWindowPixelWidth;
            ctx->windowPixelHeight = probedWindowPixelHeight;
            ctx->windowGridCols = probedWindowGridCols;
            ctx->windowGridRows = probedWindowGridRows;
        }
    }

    protocol = Detect_SelectProtocol(ctx, env, kittyGraphicsProbed, sixelProbed);

    if (ctx != NULL)
    {
        ctx->protocol = protocol;
        ctx->backend = Backend_Get(protocol);
        /* Keep basic Kitty when still-image probed OK even if animation was
         * rejected or timed out; only the animation capability is cleared. */
        Context_ApplyBackendCapabilities(ctx);
    }

    if (ctx != NULL && env != NULL && env->cellOverrideSet != 0)
    {
        ctx->metrics.cell_width_px = env->cellWidthPx;
        ctx->metrics.cell_height_px = env->cellHeightPx;
        ctx->metricsExact = true;
    }

    Detect_ApplyCellSettings(ctx, env);

    return protocol;
}

static bool Detect_HasOverride(const Context *ctx, const EnvResult *env)
{
    return (env != NULL && env->overrideSet != 0) || (ctx != NULL && ctx->protocolOverride != 0);
}

/* Short deadline for Tier B Kitty graphics verification probes. Internal only;
 * public TERMAGE_DEFAULT_PROBE_TIMEOUT_MS stays 200. */
static const int k_kittyGraphicsEnvProbeTimeoutMs = 50;

static bool Detect_IsSingleProtocolTierA(const EnvResult *env)
{
    int protocols = 0;

    if (env->kittyGraphicsCandidate != 0)
    {
        protocols++;
    }

    if (env->iterm2Candidate != 0)
    {
        protocols++;
    }

    if (env->sixelCandidate != 0)
    {
        protocols++;
    }

    if (env->halfblockCandidate != 0)
    {
        protocols++;
    }

    /* Tier A: env names a single conclusive protocol; still send a cell
     * query so Place_Compute gets real metrics (iterm2 / halfblock /
     * foot-SIXEL). Kitty graphics alone is Tier B: the environment can lie
     * via SSH SendEnv. */
    if (protocols != 1 || env->kittyGraphicsCandidate != 0)
    {
        return false;
    }

    return env->iterm2Candidate != 0 || env->halfblockCandidate != 0 || env->sixelCandidate != 0;
}

DetectProbeMode Detect_ProbeMode(const Context *ctx, const EnvResult *env)
{
    if (Detect_HasOverride(ctx, env))
    {
        /* A forced renderer still needs the terminal's cell geometry. An
         * explicit cell override already supplies it. */
        return env != NULL && env->cellOverrideSet != 0 ? DETECT_PROBE_SKIP : DETECT_PROBE_CELL;
    }

    if (env == NULL)
    {
        return DETECT_PROBE_FULL;
    }

    /* tmux scrubs outer env, so treat it as inconclusive and fully probe. */
    if (env->tmux != 0)
    {
        return DETECT_PROBE_FULL;
    }

    /* screen forces halfblock; still need cell metrics for aspect. */
    if (env->screen != 0)
    {
        return DETECT_PROBE_CELL;
    }

    if (Detect_IsSingleProtocolTierA(env))
    {
        return DETECT_PROBE_CELL;
    }

    if (env->kittyGraphicsCandidate != 0)
    {
        return DETECT_PROBE_KITTY_GRAPHICS;
    }

    return DETECT_PROBE_FULL;
}

static void Detect_ApplyEnvOverride(Context *ctx, const EnvResult *env)
{
    if (ctx != NULL && env != NULL && env->overrideSet != 0)
    {
        /* Context_ResolveBackend predates the environment override and uses
         * protocolOverride as its persistent override. Keep that cache
         * consistent, including the explicit NONE value (zero). */
        ctx->protocolOverride = (int)env->overrideProtocol;
    }
}

static void Detect_ApplyProbePolicy(Context *ctx, const EnvResult *env, DetectProbeMode mode,
                                    int *savedTimeout, int *savedMask, int *savedSkip)
{
    *savedTimeout = ctx->probeTimeoutMs;
    *savedMask = ctx->probeQueryMask;
    *savedSkip = ctx->probeSkipKittyGraphicsWait;

    if (mode == DETECT_PROBE_CELL)
    {
        /* Tier A: protocol from env; fetch cell and terminal geometry. */
        ctx->probeQueryMask = PROBE_QUERY_CELL | PROBE_QUERY_GRID | PROBE_QUERY_WINDOW;
        ctx->probeSkipKittyGraphicsWait = 0;
    }
    else if (mode == DETECT_PROBE_KITTY_GRAPHICS)
    {
        /* Tier B: verify Kitty graphics and fetch terminal geometry (and DA1
         * for SIXEL evidence). Short deadline; Kitty graphics expected so no
         * skip-wait. */
        ctx->probeQueryMask = PROBE_QUERY_KITTY_GRAPHICS | PROBE_QUERY_DA1 | PROBE_QUERY_CELL
                              | PROBE_QUERY_GRID | PROBE_QUERY_WINDOW;
        ctx->probeTimeoutMs = k_kittyGraphicsEnvProbeTimeoutMs;
        ctx->probeSkipKittyGraphicsWait = 0;
    }
    else
    {
        /* FULL: send every query. Early-exit once DA1+cell, or a DA1 sixel
         * capability bit, lands when the environment does not suggest Kitty
         * graphics (including
         * WezTerm, which sets kittyGraphicsCandidate). */
        ctx->probeQueryMask = 0;
        ctx->probeSkipKittyGraphicsWait = (env != NULL && env->kittyGraphicsCandidate == 0) ? 1 : 0;
    }
}

static void Detect_RestoreProbePolicy(Context *ctx, int savedTimeout, int savedMask, int savedSkip)
{
    ctx->probeTimeoutMs = savedTimeout;
    ctx->probeQueryMask = savedMask;
    ctx->probeSkipKittyGraphicsWait = savedSkip;
}

termage_status termage_detect(termage_context *context, int tty_fd)
{
    Context *ctx = (Context *)context;
    EnvResult env;
    TermiosSaved saved;
    termage_status status;
    bool canProbe;
    DetectProbeMode probeMode;

    if (ctx == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    status = Detect_EnvScan(environ, &env);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    ctx->tmuxWrap = env.tmux != 0;
    Probe_Discard(ctx);
    probeMode = Detect_ProbeMode(ctx, &env);
    canProbe = tty_fd >= 0 && isatty(tty_fd) != 0 && probeMode != DETECT_PROBE_SKIP;

    if (canProbe && Termios_SaveRaw(tty_fd, &saved))
    {
        int previousWriteFd = ctx->writeFd;
        bool useTtyFd = ctx->writeFn == NULL && ctx->writeFd < 0;
        int savedTimeout;
        int savedMask;
        int savedSkip;
        int waitedForKittyGraphics;

        Detect_ApplyProbePolicy(ctx, &env, probeMode, &savedTimeout, &savedMask, &savedSkip);
        waitedForKittyGraphics = ctx->probeSkipKittyGraphicsWait == 0;

        if (useTtyFd)
        {
            ctx->writeFd = tty_fd;
        }

        (void)Probe_Run(ctx, tty_fd);
        ctx->writeFd = previousWriteFd;
        Detect_RestoreProbePolicy(ctx, savedTimeout, savedMask, savedSkip);
        Termios_Restore(tty_fd, &saved);

        /* Kitty graphics verification miss: the environment can lie (SSH
         * SendEnv). Drop the candidate so resolution falls through (WezTerm
         * → iTerm2). */
        if (waitedForKittyGraphics && (ctx->probeResolvedMask & PROBE_RESOLVED_KITTY_GRAPHICS) == 0)
        {
            env.kittyGraphicsCandidate = 0;
        }
    }

    /* Some ttys provide pixel and character dimensions through winsize even
     * when they do not answer CSI 16 t. Prefer a protocol reply when present. */
    if (tty_fd >= 0)
    {
        struct winsize window;

        memset(&window, 0, sizeof window);
        if (ioctl(tty_fd, TIOCGWINSZ, &window) == 0 && window.ws_col > 0 && window.ws_row > 0
            && window.ws_xpixel >= window.ws_col && window.ws_ypixel >= window.ws_row)
        {
            if ((ctx->probeResolvedMask & PROBE_RESOLVED_CELL) == 0 && env.cellOverrideSet == 0)
            {
                ctx->metrics.cell_width_px =
                    ((uint32_t)window.ws_xpixel + window.ws_col / 2u) / window.ws_col;
                ctx->metrics.cell_height_px =
                    ((uint32_t)window.ws_ypixel + window.ws_row / 2u) / window.ws_row;
                ctx->probeResolvedMask |= PROBE_RESOLVED_CELL;
            }
            if ((ctx->probeResolvedMask & (PROBE_RESOLVED_GRID | PROBE_RESOLVED_WINDOW))
                != (PROBE_RESOLVED_GRID | PROBE_RESOLVED_WINDOW))
            {
                ctx->windowPixelWidth = (uint32_t)window.ws_xpixel;
                ctx->windowPixelHeight = (uint32_t)window.ws_ypixel;
                ctx->windowGridCols = (uint32_t)window.ws_col;
                ctx->windowGridRows = (uint32_t)window.ws_row;
                ctx->metrics.grid_cols = (uint32_t)window.ws_col;
                ctx->metrics.grid_rows = (uint32_t)window.ws_row;
                ctx->probeResolvedMask |= PROBE_RESOLVED_GRID | PROBE_RESOLVED_WINDOW;
            }
        }
    }

    {
        int kittyGraphicsProbed = (ctx->probeResolvedMask & PROBE_RESOLVED_KITTY_GRAPHICS) != 0;
        int sixelProbed = (ctx->probeResolvedMask & PROBE_RESOLVED_SIXEL) != 0;

        (void)Detect_Resolve(ctx, &env, kittyGraphicsProbed, sixelProbed);
        Detect_ApplyEnvOverride(ctx, &env);
    }

    ctx->protocolResolved = true;
    ctx->backend = Backend_Get(ctx->protocol);
    return TERMAGE_STATUS_OK;
}

termage_status termage_probe_begin(termage_context *context)
{
    Context *ctx = (Context *)context;
    EnvResult env;
    termage_status status;

    if (ctx == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    status = Detect_EnvScan(environ, &env);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    ctx->tmuxWrap = env.tmux != 0;
    return Probe_Begin(ctx);
}

termage_status termage_probe_feed(termage_context *context, const void *data, size_t size)
{
    return Probe_Feed((Context *)context, data, size);
}

termage_status termage_probe_end(termage_context *context, termage_protocol *protocol)
{
    Context *ctx = (Context *)context;
    EnvResult env;
    termage_status status;
    int kittyGraphicsProbed;
    int sixelProbed;
    termage_protocol resolved;

    if (ctx == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    status = Probe_End(ctx);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    status = Detect_EnvScan(environ, &env);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    ctx->tmuxWrap = env.tmux != 0;
    /* A negative Kitty reply is an explicit capability answer.  Do not let a
     * stale TERM/KITTY_WINDOW_ID claim Kitty graphics after the terminal has
     * rejected the query in a host-driven probe. */
    if ((ctx->probeResolvedMask & PROBE_RESOLVED_KITTY_GRAPHICS_ERROR) != 0
        && (ctx->probeResolvedMask & PROBE_RESOLVED_KITTY_GRAPHICS) == 0)
    {
        env.kittyGraphicsCandidate = 0;
    }
    kittyGraphicsProbed = (ctx->probeResolvedMask & PROBE_RESOLVED_KITTY_GRAPHICS) != 0;
    sixelProbed = (ctx->probeResolvedMask & PROBE_RESOLVED_SIXEL) != 0;
    resolved = Detect_Resolve(ctx, &env, kittyGraphicsProbed, sixelProbed);
    Detect_ApplyEnvOverride(ctx, &env);
    ctx->protocol = resolved;
    ctx->protocolResolved = true;
    ctx->backend = Backend_Get(resolved);

    if (protocol != NULL)
    {
        *protocol = resolved;
    }

    return TERMAGE_STATUS_OK;
}

termage_status termage_probe_read_passthrough(termage_context *context, void *data, size_t capacity,
                                              size_t *size)
{
    return Probe_ReadPassthrough((Context *)context, data, capacity, size);
}
