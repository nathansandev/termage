#define _POSIX_C_SOURCE 200809L

#include "core/core.h"
#include "codec/jpeg_backend.h"
#include "codec/webp_backend.h"
#include "detect/detect.h"
#include "detect/probe.h"
#include "detect/resp_parser.h"

#include <fcntl.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

extern char **environ;

static const char *Cli_ProtocolName(termage_protocol protocol)
{
    switch (protocol)
    {
    case TERMAGE_PROTOCOL_NONE:
        return "none";
    case TERMAGE_PROTOCOL_HALFBLOCK:
        return "halfblock";
    case TERMAGE_PROTOCOL_SIXEL:
        return "sixel";
    case TERMAGE_PROTOCOL_ITERM2:
        return "iterm2";
    case TERMAGE_PROTOCOL_KITTY_GRAPHICS:
        return "kitty-graphics";
    default:
        return "unknown";
    }
}

static bool Cli_EnvSet(const char *name)
{
    size_t nameLength;
    size_t index;

    if (name == NULL)
    {
        return false;
    }

    nameLength = strlen(name);

    for (index = 0; environ != NULL && environ[index] != NULL; ++index)
    {
        const char *entry = environ[index];
        const char *equals = strchr(entry, '=');
        size_t entryNameLength = equals == NULL
                                     ? strlen(entry)
                                     : (size_t)(equals - entry);

        if (entryNameLength == nameLength &&
            memcmp(entry, name, nameLength) == 0)
        {
            return true;
        }
    }

    return false;
}

static const char *Cli_EnvValue(const char *name)
{
    size_t nameLength;
    size_t index;

    if (name == NULL)
    {
        return NULL;
    }

    nameLength = strlen(name);

    for (index = 0; environ != NULL && environ[index] != NULL; ++index)
    {
        const char *entry = environ[index];
        const char *equals = strchr(entry, '=');
        size_t entryNameLength = equals == NULL
                                     ? strlen(entry)
                                     : (size_t)(equals - entry);

        if (entryNameLength == nameLength &&
            memcmp(entry, name, nameLength) == 0)
        {
            return equals == NULL ? "" : equals + 1;
        }
    }

    return NULL;
}

static bool Cli_Equals(const char *left, const char *right)
{
    return left != NULL && right != NULL && strcmp(left, right) == 0;
}

static bool Cli_StartsWith(const char *text, const char *prefix)
{
    return text != NULL && prefix != NULL &&
           strncmp(text, prefix, strlen(prefix)) == 0;
}

static bool Cli_EndsWith(const char *text, const char *suffix)
{
    size_t textLength;
    size_t suffixLength;

    if (text == NULL || suffix == NULL)
    {
        return false;
    }

    textLength = strlen(text);
    suffixLength = strlen(suffix);
    return textLength >= suffixLength &&
           strcmp(text + textLength - suffixLength, suffix) == 0;
}

static bool Cli_Contains(const char *text, const char *needle)
{
    return text != NULL && needle != NULL && strstr(text, needle) != NULL;
}

static void Cli_PrintUsage(const char *program)
{
    printf("usage: %s [--probe] [--dither] [--kitty-verbose] [--json]\n",
           program);
    puts("  --probe          query the attached tty instead of reporting environment only");
    puts("  --dither         enable the context's SIXEL dithering setting in the report");
    puts("  --kitty-verbose  set TERMAGE_KITTY_GRAPHICS_VERBOSE=1 (backend q=0) and");
    puts("                   emphasize Kitty graphics OK/error fields in the report");
    puts("  --json           emit one machine-readable capability record");
}

static void Cli_PrintEvidenceItem(const char *name, bool *first)
{
    const char *value = Cli_EnvValue(name);

    if (value == NULL)
    {
        return;
    }

    if (!*first)
    {
        fputs(", ", stdout);
    }

    printf("%s=%s", name, value);
    *first = false;
}

static void Cli_PrintEvidence(const EnvResult *env)
{
    const char *term = Cli_EnvValue("TERM");
    const char *termProgram = Cli_EnvValue("TERM_PROGRAM");
    const char *colorTerm = Cli_EnvValue("COLORTERM");
    bool first = true;

    (void)env;
    fputs("env evidence: ", stdout);
    Cli_PrintEvidenceItem("TERMAGE_PROTOCOL", &first);
    Cli_PrintEvidenceItem("TERMAGE_CELL", &first);

    if (Cli_EnvSet("KITTY_WINDOW_ID") || Cli_Contains(term, "kitty"))
    {
        Cli_PrintEvidenceItem("KITTY_WINDOW_ID", &first);
        if (Cli_Contains(term, "kitty"))
        {
            Cli_PrintEvidenceItem("TERM", &first);
        }
    }

    if (Cli_EnvSet("GHOSTTY_RESOURCES_PATH") ||
        Cli_Equals(termProgram, "ghostty"))
    {
        Cli_PrintEvidenceItem("GHOSTTY_RESOURCES_PATH", &first);
        if (Cli_Equals(termProgram, "ghostty"))
        {
            Cli_PrintEvidenceItem("TERM_PROGRAM", &first);
        }
    }

    if (Cli_EnvSet("WEZTERM_EXECUTABLE") ||
        Cli_Equals(termProgram, "WezTerm"))
    {
        Cli_PrintEvidenceItem("WEZTERM_EXECUTABLE", &first);
        if (Cli_Equals(termProgram, "WezTerm"))
        {
            Cli_PrintEvidenceItem("TERM_PROGRAM", &first);
        }
    }

    if (Cli_EnvSet("ITERM_SESSION_ID") ||
        Cli_Equals(termProgram, "iTerm.app"))
    {
        Cli_PrintEvidenceItem("ITERM_SESSION_ID", &first);
        if (Cli_Equals(termProgram, "iTerm.app"))
        {
            Cli_PrintEvidenceItem("TERM_PROGRAM", &first);
        }
    }

    if (Cli_StartsWith(term, "foot") || Cli_StartsWith(term, "alacritty"))
    {
        Cli_PrintEvidenceItem("TERM", &first);
    }

    if (colorTerm != NULL || Cli_EndsWith(term, "-256color"))
    {
        if (colorTerm != NULL)
        {
            Cli_PrintEvidenceItem("COLORTERM", &first);
        }
        if (Cli_EndsWith(term, "-256color"))
        {
            Cli_PrintEvidenceItem("TERM", &first);
        }
    }

    Cli_PrintEvidenceItem("TMUX", &first);
    Cli_PrintEvidenceItem("STY", &first);

    if (first)
    {
        fputs("none", stdout);
    }

    fputc('\n', stdout);
}

static int Cli_OpenProbeFd(void)
{
    int fd = open("/dev/tty", O_RDWR | O_NOCTTY);

    if (fd >= 0)
    {
        return fd;
    }

    return STDIN_FILENO;
}

static void Cli_PrintJson(const Context *ctx, const EnvResult *env,
                          bool kittyVerbose)
{
    int kittyGraphicsOk = ctx != NULL &&
                  (ctx->probeResolvedMask & PROBE_RESOLVED_KITTY_GRAPHICS) != 0;
    int kittyGraphicsError = ctx != NULL &&
                  (ctx->probeResolvedMask & PROBE_RESOLVED_KITTY_GRAPHICS_ERROR) != 0;
    int sixelOk = ctx != NULL &&
                  (ctx->probeResolvedMask & PROBE_RESOLVED_SIXEL) != 0;
    int windowOk = ctx != NULL &&
                   (ctx->probeResolvedMask & PROBE_RESOLVED_WINDOW) != 0;
    int xtgettcapOk = ctx != NULL &&
                      (ctx->probeResolvedMask & PROBE_RESOLVED_XTGETTCAP) != 0;
    int cursorOk = ctx != NULL &&
                   (ctx->probeResolvedMask & PROBE_RESOLVED_CURSOR) != 0;
    termage_protocol protocol = ctx == NULL ? TERMAGE_PROTOCOL_HALFBLOCK
                                             : ctx->protocol;
    termage_cell_metrics metrics = {8u, 16u, 80u, 24u};
    int colorDepth = env == NULL ? 16 : env->colorDepth;
    int tmux = env != NULL && env->tmux != 0;
    int screen = env != NULL && env->screen != 0;
    int overrideSet = env != NULL && env->overrideSet != 0;
    int dither = ctx != NULL && ctx->sixelDither != 0;

    if (ctx != NULL)
    {
        metrics = ctx->metrics;
        if (ctx->colorDepthHint != 0)
        {
            colorDepth = ctx->colorDepthHint;
        }
    }

    printf("{\"version\":\"%s\",\"protocol\":\"%s\","
           "\"jpeg_backend\":\"%s\",\"webp_backend\":\"%s\","
           "\"kitty_graphics_ok\":%s,\"kitty_graphics_error\":%s,"
           "\"kitty_verbose\":%s,"
           "\"sixel_ok\":%s,\"window_ok\":%s,"
           "\"xtgettcap_ok\":%s,\"cursor_ok\":%s,"
           "\"cell_width_px\":%u,\"cell_height_px\":%u,"
           "\"grid_cols\":%u,\"grid_rows\":%u,"
           "\"metrics_exact\":%s,\"color_depth\":%d,"
           "\"tmux\":%s,\"screen\":%s,\"override_set\":%s,"
           "\"sixel_dither\":%s}\n",
           termage_version(), Cli_ProtocolName(protocol), Jpeg_Backend_Name(),
           Webp_Backend_Name(),
           kittyGraphicsOk ? "true" : "false",
           kittyGraphicsError ? "true" : "false",
           kittyVerbose ? "true" : "false",
           sixelOk ? "true" : "false", windowOk ? "true" : "false",
           xtgettcapOk ? "true" : "false", cursorOk ? "true" : "false",
           metrics.cell_width_px, metrics.cell_height_px, metrics.grid_cols,
           metrics.grid_rows, ctx != NULL && ctx->metricsExact ? "true" : "false",
           colorDepth, tmux != 0 ? "true" : "false",
           screen != 0 ? "true" : "false",
           overrideSet != 0 ? "true" : "false",
           dither != 0 ? "true" : "false");
}

static void Cli_PrintHuman(const Context *ctx, const EnvResult *env,
                           bool kittyVerbose)
{
    const char *da1 = ctx == NULL || ctx->probeParser == NULL
                          ? NULL
                          : RespParser_Da1Text(ctx->probeParser);
    int kittyGraphicsOk = ctx != NULL &&
                  (ctx->probeResolvedMask & PROBE_RESOLVED_KITTY_GRAPHICS) != 0;
    int kittyGraphicsError = ctx != NULL &&
                  (ctx->probeResolvedMask & PROBE_RESOLVED_KITTY_GRAPHICS_ERROR) != 0;
    int sixelOk = ctx != NULL &&
                  (ctx->probeResolvedMask & PROBE_RESOLVED_SIXEL) != 0;
    int windowOk = ctx != NULL &&
                   (ctx->probeResolvedMask & PROBE_RESOLVED_WINDOW) != 0;
    int xtgettcapOk = ctx != NULL &&
                      (ctx->probeResolvedMask & PROBE_RESOLVED_XTGETTCAP) != 0;
    int cursorOk = ctx != NULL &&
                   (ctx->probeResolvedMask & PROBE_RESOLVED_CURSOR) != 0;
    termage_cell_metrics metrics = {8u, 16u, 80u, 24u};
    int colorDepth = env == NULL ? 16 : env->colorDepth;
    int dither = ctx != NULL && ctx->sixelDither != 0;

    if (ctx != NULL)
    {
        metrics = ctx->metrics;
        if (ctx->colorDepthHint != 0)
        {
            colorDepth = ctx->colorDepthHint;
        }
    }

    printf("version: %s\n", termage_version());
    printf("protocol: %s\n", Cli_ProtocolName(ctx == NULL
                                                    ? TERMAGE_PROTOCOL_HALFBLOCK
                                                    : ctx->protocol));
    printf("JPEG backend: %s; WebP backend: %s\n", Jpeg_Backend_Name(),
           Webp_Backend_Name());
    printf("kitty-verbose: %s\n", kittyVerbose ? "on" : "off");
    printf("kitty-graphics-ok: %s\n", kittyGraphicsOk ? "yes" : "no");
    printf("kitty-graphics-error: %s\n",
           kittyGraphicsError ? "yes" : "no");
    if (kittyVerbose != 0 && kittyGraphicsError != 0)
    {
        puts("kitty-graphics-error-detail: E reply observed (see fake "
             "profile kitty-error / terminal response)");
    }
    printf("DA1: %s\n", da1 == NULL ? "not found" : da1);
    printf("sixel: %s\n", sixelOk ? "yes" : "no");
    printf("window report: %s; XTGETTCAP: %s; cursor report: %s\n",
           windowOk ? "yes" : "no", xtgettcapOk ? "yes" : "no",
           cursorOk ? "yes" : "no");
    printf("cell metrics: %u x %u px; grid %u x %u; exact: %s\n",
           metrics.cell_width_px, metrics.cell_height_px, metrics.grid_cols,
           metrics.grid_rows,
           ctx != NULL && ctx->metricsExact ? "yes" : "no");
    printf("color depth: %d\n", colorDepth);
    printf("sixel dither: %s\n", dither != 0 ? "on" : "off");
    printf("tmux: %s; screen: %s\n", env != NULL && env->tmux != 0 ? "yes" : "no",
           env != NULL && env->screen != 0 ? "yes" : "no");
    Cli_PrintEvidence(env);
}

int main(int argc, char **argv)
{
    termage_config config;
    bool json = false;
    bool probe = false;
    bool dither = false;
    bool kittyVerbose = false;
    termage_context *publicContext = NULL;
    Context *ctx;
    EnvResult env;
    int probeFd = -1;
    int index;

    for (index = 1; index < argc; ++index)
    {
        if (strcmp(argv[index], "--json") == 0)
        {
            json = true;
        }
        else if (strcmp(argv[index], "--probe") == 0)
        {
            probe = true;
        }
        else if (strcmp(argv[index], "--dither") == 0)
        {
            dither = true;
        }
        else if (strcmp(argv[index], "--kitty-verbose") == 0)
        {
            kittyVerbose = true;
        }
        else if (strcmp(argv[index], "--help") == 0 ||
                 strcmp(argv[index], "-h") == 0)
        {
            Cli_PrintUsage(argv[0]);
            return 0;
        }
        else
        {
            fprintf(stderr, "probecap: unknown option: %s\n", argv[index]);
            Cli_PrintUsage(argv[0]);
            return 2;
        }
    }

    if (kittyVerbose)
    {
        /* Match backend QuietMode(): exact "1" enables q=0 on transmit. */
        if (setenv("TERMAGE_KITTY_GRAPHICS_VERBOSE", "1", 1) != 0)
        {
            fprintf(stderr,
                    "probecap: warning: could not set "
                    "TERMAGE_KITTY_GRAPHICS_VERBOSE\n");
        }
    }

    (void)Detect_EnvScan(environ, &env);

    memset(&config, 0, sizeof config);
    config.sixel_dither = dither ? 1 : 0;

    if (termage_context_create(&publicContext, &config) == TERMAGE_STATUS_OK)
    {
        ctx = (Context *)publicContext;

        if (probe)
        {
            probeFd = Cli_OpenProbeFd();
        }

        (void)termage_detect(publicContext, probe ? probeFd : -1);

        if (probeFd >= 0 && probeFd != STDIN_FILENO)
        {
            (void)close(probeFd);
        }

        if (json)
        {
            Cli_PrintJson(ctx, &env, kittyVerbose);
        }
        else
        {
            Cli_PrintHuman(ctx, &env, kittyVerbose);
        }

        termage_context_destroy(publicContext);
    }
    else if (json)
    {
        printf("{\"version\":\"%s\",\"protocol\":\"halfblock\","
               "\"jpeg_backend\":\"%s\",\"webp_backend\":\"%s\","
               "\"kitty_graphics_ok\":false,\"kitty_graphics_error\":false,"
               "\"kitty_verbose\":%s,"
               "\"sixel_ok\":false,\"window_ok\":false,"
               "\"xtgettcap_ok\":false,\"cursor_ok\":false,"
               "\"cell_width_px\":8,\"cell_height_px\":16,"
               "\"grid_cols\":80,\"grid_rows\":24,"
               "\"metrics_exact\":false,\"color_depth\":16,"
               "\"tmux\":false,\"screen\":false,"
               "\"override_set\":false,\"sixel_dither\":%s}\n",
                termage_version(), Jpeg_Backend_Name(), Webp_Backend_Name(),
                kittyVerbose ? "true" : "false",
                dither ? "true" : "false");
    }

    return 0;
}
