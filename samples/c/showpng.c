#include "termage.h"

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define SHOWPNG_MAX_FILE_BYTES (512u * 1024u * 1024u)

/* showpng [--dither] [--format=auto|png|jpeg|webp|gif|qoi] <file> [cols] [rows]
 *
 * Plan 020 first vertical-slice consumer. Lives at samples/c/showpng.c
 * (canonical tree is samples/, not examples/ — see README path note).
 *
 * With the default --format=auto, the sniffing loader selects a decoder from
 * the input bytes. A pinned format uses the corresponding explicit decoder so
 * a mislabeled or wrong-format file cannot be silently accepted by another
 * codec. Protocol selection and terminal output are unchanged from the
 * original PNG-only sample.
 *
 * Renders using the terminal graphics protocol chosen by auto-detection
 * (TERMAGE_PROTOCOL env var, probe, or environment scan), falling back to
 * halfblock when detection fails, the resolved protocol is NONE, or stdout
 * is not a tty. Prints errors and the chosen protocol to stderr only; image
 * bytes go to stdout. */

typedef enum show_format
{
    SHOW_FORMAT_AUTO,
    SHOW_FORMAT_PNG,
    SHOW_FORMAT_JPEG,
    SHOW_FORMAT_WEBP,
    SHOW_FORMAT_GIF,
    SHOW_FORMAT_QOI
} show_format;

typedef termage_status (*show_loader)(termage_context *context,
                                      const void *data, size_t size,
                                      termage_image **image);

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

static const char *format_name(show_format format)
{
    switch (format)
    {
    case SHOW_FORMAT_AUTO:
        return "auto";
    case SHOW_FORMAT_PNG:
        return "png";
    case SHOW_FORMAT_JPEG:
        return "jpeg";
    case SHOW_FORMAT_WEBP:
        return "webp";
    case SHOW_FORMAT_GIF:
        return "gif";
    case SHOW_FORMAT_QOI:
        return "qoi";
    }

    return "unknown";
}

static int parse_format(const char *value, show_format *format)
{
    if (value == NULL || format == NULL)
    {
        return 0;
    }

    if (strcmp(value, "auto") == 0)
    {
        *format = SHOW_FORMAT_AUTO;
    }
    else if (strcmp(value, "png") == 0)
    {
        *format = SHOW_FORMAT_PNG;
    }
    else if (strcmp(value, "jpeg") == 0 || strcmp(value, "jpg") == 0)
    {
        *format = SHOW_FORMAT_JPEG;
    }
    else if (strcmp(value, "webp") == 0)
    {
        *format = SHOW_FORMAT_WEBP;
    }
    else if (strcmp(value, "gif") == 0)
    {
        *format = SHOW_FORMAT_GIF;
    }
    else if (strcmp(value, "qoi") == 0)
    {
        *format = SHOW_FORMAT_QOI;
    }
    else
    {
        return 0;
    }

    return 1;
}

static int parse_dimension(const char *text, uint32_t *value)
{
    char *end = NULL;
    unsigned long parsed;

    if (text == NULL || value == NULL || text[0] == '\0' || text[0] == '-')
    {
        return 0;
    }

    errno = 0;
    parsed = strtoul(text, &end, 10);

    if (errno != 0 || end == text || *end != '\0' ||
        parsed > (unsigned long)UINT32_MAX)
    {
        return 0;
    }

    *value = (uint32_t)parsed;
    return 1;
}

static termage_status read_file(const char *path, uint8_t **data,
                                size_t *size)
{
    int descriptor;
    struct stat information;
    uint8_t *buffer = NULL;
    size_t requested;
    size_t offset = 0u;

    if (path == NULL || data == NULL || size == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    descriptor = open(path, O_RDONLY);

    if (descriptor < 0)
    {
        return TERMAGE_STATUS_IO;
    }

    if (fstat(descriptor, &information) < 0 || information.st_size < 0 ||
        (uintmax_t)information.st_size > (uintmax_t)SHOWPNG_MAX_FILE_BYTES ||
        (uintmax_t)information.st_size > (uintmax_t)SIZE_MAX)
    {
        (void)close(descriptor);
        return TERMAGE_STATUS_IO;
    }

    requested = (size_t)information.st_size;

    if (requested != 0u)
    {
        buffer = (uint8_t *)malloc(requested);

        if (buffer == NULL)
        {
            (void)close(descriptor);
            return TERMAGE_STATUS_OUT_OF_MEMORY;
        }
    }

    while (offset < requested)
    {
        ssize_t count = read(descriptor, buffer + offset, requested - offset);

        if (count < 0 && errno == EINTR)
        {
            continue;
        }

        if (count <= 0)
        {
            free(buffer);
            (void)close(descriptor);
            return TERMAGE_STATUS_IO;
        }

        offset += (size_t)count;
    }

    if (close(descriptor) < 0)
    {
        free(buffer);
        return TERMAGE_STATUS_IO;
    }

    *data = buffer;
    *size = requested;
    return TERMAGE_STATUS_OK;
}

static termage_status load_pinned(termage_context *context, const char *path,
                                  show_format format, termage_image **image)
{
    uint8_t *data = NULL;
    size_t size = 0u;
    show_loader loader;
    termage_status status;

    switch (format)
    {
    case SHOW_FORMAT_PNG:
        loader = termage_image_load_png;
        break;
    case SHOW_FORMAT_JPEG:
        loader = termage_image_load_jpeg;
        break;
    case SHOW_FORMAT_WEBP:
        loader = termage_image_load_webp;
        break;
    case SHOW_FORMAT_GIF:
        loader = termage_image_load_gif;
        break;
    case SHOW_FORMAT_QOI:
        /* QOI has no separate public explicit loader; its sniffed decoder is
         * still safe to use after the caller has pinned the accepted format. */
        loader = termage_image_load;
        break;
    case SHOW_FORMAT_AUTO:
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    status = read_file(path, &data, &size);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    if (format == SHOW_FORMAT_QOI && size < 4u)
    {
        free(data);
        return TERMAGE_STATUS_DECODE;
    }

    if (format == SHOW_FORMAT_QOI &&
        memcmp(data, "qoif", 4u) != 0)
    {
        free(data);
        return TERMAGE_STATUS_DECODE;
    }

    status = loader(context, data, size, image);
    free(data);
    return status;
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
    const char *path = NULL;
    show_format format = SHOW_FORMAT_AUTO;
    int dither = 0;
    uint32_t cols = 40U;
    uint32_t rows = 0U;
    int dimensionCount = 0;
    int index;

    for (index = 1; index < argc; ++index)
    {
        const char *argument = argv[index];

        if (strncmp(argument, "--format=", 9u) == 0)
        {
            if (!parse_format(argument + 9u, &format))
            {
                fprintf(stderr, "showpng: unsupported format: %s\n",
                        argument + 9u);
                return 1;
            }
        }
        else if (strcmp(argument, "--dither") == 0)
        {
            dither = 1;
        }
        else if (strcmp(argument, "--format") == 0)
        {
            if (index + 1 >= argc ||
                !parse_format(argv[++index], &format))
            {
                fprintf(stderr,
                        "showpng: --format requires auto, png, jpeg, webp, "
                        "gif, or qoi\n");
                return 1;
            }
        }
        else if (strcmp(argument, "--help") == 0 ||
                 strcmp(argument, "-h") == 0)
        {
            printf("usage: showpng [--dither] "
                   "[--format=auto|png|jpeg|webp|gif|qoi] "
                   "<file> [cols] [rows]\n");
            return 0;
        }
        else if (path == NULL)
        {
            path = argument;
        }
        else if (dimensionCount == 0)
        {
            if (!parse_dimension(argument, &cols))
            {
                fprintf(stderr, "showpng: cols must be a uint32\n");
                return 1;
            }

            dimensionCount = 1;
        }
        else if (dimensionCount == 1)
        {
            if (!parse_dimension(argument, &rows))
            {
                fprintf(stderr, "showpng: rows must be a uint32\n");
                return 1;
            }

            dimensionCount = 2;
        }
        else
        {
            fprintf(stderr, "showpng: unexpected argument: %s\n", argument);
            return 1;
        }
    }

    if (path == NULL)
    {
        fprintf(stderr,
                "usage: showpng [--dither] "
                "[--format=auto|png|jpeg|webp|gif|qoi] "
                "<file> [cols] [rows]\n");
        return 1;
    }

    memset(&config, 0, sizeof config);
    config.write_fd = STDOUT_FILENO;
    config.sixel_dither = dither;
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

    fprintf(stderr, "showpng: protocol: %s (%s)\n", protocol_name(protocol),
            source);
    if (format != SHOW_FORMAT_AUTO)
    {
        fprintf(stderr, "showpng: format: %s\n", format_name(format));
    }
    if (dither != 0)
    {
        fprintf(stderr, "showpng: sixel dither: on\n");
    }

    if (format == SHOW_FORMAT_AUTO)
    {
        status = termage_image_load_file(context, path, &image);
    }
    else
    {
        status = load_pinned(context, path, format, &image);
    }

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
     * Context teardown removes the Kitty IDs owned by this context and flushes
     * them to the terminal, which would erase the image we just drew. Like
     * `kitty +kitten icat`, the image must persist after we exit; the OS
     * reclaims the context at process exit. */
    return 0;
}
