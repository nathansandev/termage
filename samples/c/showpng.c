#include "termage.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* showpng <file.png> [cols] [rows]
 *
 * Renders a PNG using the terminal graphics protocol chosen by auto-detection
 * (TERMAGE_PROTOCOL env var, probe, or environment scan), falling back to
 * halfblock when detection fails, the resolved protocol is NONE, or stdout
 * is not a tty. Prints errors and the chosen protocol to stderr only; image
 * bytes go to stdout.
 *
 * Viewer layout: writes a fresh newline before drawing so the image starts
 * below existing content, then another newline after a successful flush so
 * the shell prompt lands below the image (not on top of it). */

static const char *protocol_name(termage_protocol protocol)
{
    switch (protocol)
    {
    case TERMAGE_PROTOCOL_KITTY_GRAPHICS:
        return "kitty-graphics";
    case TERMAGE_PROTOCOL_ITERM2:
        return "iterm2";
    case TERMAGE_PROTOCOL_SIXEL:
        return "sixel";
    case TERMAGE_PROTOCOL_HALFBLOCK:
        return "halfblock";
    case TERMAGE_PROTOCOL_NONE:
        return "none";
    }

    return "none";
}

int main(int argc, char **argv)
{
    termage_config config;
    termage_context *context = NULL;
    termage_image *image = NULL;
    termage_placement placement;
    termage_status status;
    termage_protocol protocol = TERMAGE_PROTOCOL_NONE;
    const char *env_protocol;
    const char *source;
    uint32_t cols = 40U;
    uint32_t rows = 0U;
    const char *path;

    if (argc < 2)
    {
        fprintf(stderr, "usage: showpng <file.png> [cols] [rows]\n");
        return 1;
    }

    path = argv[1];

    if (argc >= 3)
    {
        long value = strtol(argv[2], NULL, 10);

        if (value < 0)
        {
            fprintf(stderr, "showpng: cols must be non-negative\n");
            return 1;
        }

        cols = (uint32_t)value;
    }

    if (argc >= 4)
    {
        long value = strtol(argv[3], NULL, 10);

        if (value < 0)
        {
            fprintf(stderr, "showpng: rows must be non-negative\n");
            return 1;
        }

        rows = (uint32_t)value;
    }

    memset(&config, 0, sizeof config);
    config.write_fd = STDOUT_FILENO;
    /* protocol_override = 0: auto-detect (TERMAGE_PROTOCOL env var, probe,
     * or environment scan). */

    status = termage_context_create(&context, &config);

    if (status != TERMAGE_STATUS_OK)
    {
        fprintf(stderr, "showpng: context create failed: %s\n",
                termage_status_string(status));
        return 1;
    }

    /* Presence check: empty TERMAGE_PROTOCOL="" still counts as set. */
    env_protocol = getenv("TERMAGE_PROTOCOL");

    status = termage_detect(context, STDOUT_FILENO);
    (void)termage_context_get_protocol(context, &protocol);

    /* Unified fallback/source rule (C/C++/Rust/Go):
     * - env set: honor resolved protocol; NONE → halfblock fallback.
     * - env unset: detect; fallback if detect failed, resolved NONE, or
     *   stdout is not a tty. Keep halfblock when it was genuinely detected. */
    if (protocol == TERMAGE_PROTOCOL_NONE ||
        (env_protocol == NULL &&
         (status != TERMAGE_STATUS_OK || !isatty(STDOUT_FILENO))))
    {
        termage_context_destroy(context);
        context = NULL;
        config.protocol_override = (int)TERMAGE_PROTOCOL_HALFBLOCK;

        status = termage_context_create(&context, &config);

        if (status != TERMAGE_STATUS_OK)
        {
            fprintf(stderr, "showpng: context create failed: %s\n",
                    termage_status_string(status));
            return 1;
        }

        protocol = TERMAGE_PROTOCOL_HALFBLOCK;
        source = "fallback";
    }
    else if (env_protocol != NULL)
    {
        source = "TERMAGE_PROTOCOL";
    }
    else
    {
        source = "detected";
    }

    fprintf(stderr, "showpng: protocol: %s (%s)\n",
            protocol_name(protocol), source);

    status = termage_image_load_png_file(context, path, &image);

    if (status != TERMAGE_STATUS_OK)
    {
        fprintf(stderr, "showpng: load failed: %s\n",
                termage_status_string(status));
        termage_context_destroy(context);
        return 1;
    }

    memset(&placement, 0, sizeof placement);
    placement.cols = cols;
    placement.rows = rows;
    placement.preserve_aspect = 1;

    /* Fresh line below existing content before the image. */
    printf("\n");
    fflush(stdout);

    status = termage_draw(context, image, &placement);

    if (status != TERMAGE_STATUS_OK)
    {
        fprintf(stderr, "showpng: draw failed: %s\n",
                termage_status_string(status));
        termage_image_destroy(image);
        termage_context_destroy(context);
        return 1;
    }

    status = termage_flush(context);

    if (status != TERMAGE_STATUS_OK)
    {
        fprintf(stderr, "showpng: flush failed: %s\n",
                termage_status_string(status));
        termage_image_destroy(image);
        termage_context_destroy(context);
        return 1;
    }

    /* Leave the cursor below the image for the shell prompt. */
    printf("\n");
    fflush(stdout);

    termage_image_destroy(image);

    /* Viewer semantics: do NOT destroy the context on the success path.
     * Context teardown emits the backend's DeleteAll (a=d,d=a for the Kitty
     * graphics protocol) and
     * flushes it to the terminal, which would erase the image we just drew.
     * Like `kitty +kitten icat`, the image must persist after we exit; the OS
     * reclaims the context at process exit. The error paths above still
     * destroy the context — nothing was drawn yet, so the DeleteAll is
     * harmless there. */
    return 0;
}
