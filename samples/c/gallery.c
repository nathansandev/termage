#define _POSIX_C_SOURCE 200809L

#include "termage.h"

#include <ctype.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define GALLERY_IMAGE_COUNT 6u
#define GALLERY_TOP_ROW_COUNT 4u
#define GALLERY_BOTTOM_ROW_COUNT 2u
#define GALLERY_DEFAULT_MARGIN 1u
#define GALLERY_DEFAULT_GAP 2u
#define GALLERY_DEFAULT_TILE_ROWS 8u
#define GALLERY_DEFAULT_LARGE_ROWS 14u
#define GALLERY_MIN_LARGE_ROWS 6u
#define GALLERY_MIN_TILE_COLS 8u
#define GALLERY_MIN_TILE_ROWS 4u
#define GALLERY_FALLBACK_COLS 80u
#define GALLERY_FALLBACK_ROWS 24u

/* gallery [--margin N] [--gap N] <top1> <top2> <top3> <top4>
 *            <feature1> <feature2> [cols] [rows]
 *
 * Renders four compact images above two larger feature images, with outer
 * margins and evenly distributed inter-tile gaps. Every image in a row is
 * resized to that row's exact cell dimensions.
 * Absolute cell origins use CUP because the public API places each draw at the
 * current cursor.
 *
 * Protocol selection matches the other C samples: TERMAGE_PROTOCOL, probe, or
 * environment detection, with halfblock fallback when required. Diagnostics go
 * to stderr; image bytes go to stdout. */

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

static int parse_u32(const char *text, uint32_t *value)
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

static int equals_ignore_case(const char *left, const char *right)
{
    while (*left != '\0' && *right != '\0')
    {
        if (tolower((unsigned char)*left) != tolower((unsigned char)*right))
        {
            return 0;
        }

        ++left;
        ++right;
    }

    return *left == '\0' && *right == '\0';
}

/* Checked uint32 arithmetic so margin/gap/tile layout cannot wrap. */
static int u32_add(uint32_t a, uint32_t b, uint32_t *out)
{
    if (out == NULL || a > UINT32_MAX - b)
    {
        return 0;
    }

    *out = a + b;
    return 1;
}

static int u32_mul(uint32_t a, uint32_t b, uint32_t *out)
{
    if (out == NULL || (a != 0u && b > UINT32_MAX / a))
    {
        return 0;
    }

    *out = a * b;
    return 1;
}

/* Place equal-size tiles across the entire row. All gaps between adjacent
 * tiles differ by at most one cell, and the last tile reaches the row's end. */
static int gallery_item_col(uint32_t origin_col, uint32_t span_cols,
                            uint32_t tile_cols, uint32_t count,
                            uint32_t index, uint32_t *out)
{
    uint64_t tile_span = (uint64_t)tile_cols * count;
    uint32_t free_cols;
    uint32_t gap_cols;
    uint32_t extra_gaps;
    uint64_t offset;
    uint64_t column;

    if (out == NULL || count < 2u || index >= count || tile_span > span_cols)
    {
        return 0;
    }

    free_cols = span_cols - (uint32_t)tile_span;
    gap_cols = free_cols / (count - 1u);
    extra_gaps = free_cols % (count - 1u);
    offset = (uint64_t)index * tile_cols + (uint64_t)index * gap_cols +
             (index < extra_gaps ? index : extra_gaps);
    column = (uint64_t)origin_col + offset;
    if (column > UINT32_MAX)
    {
        return 0;
    }

    *out = (uint32_t)column;
    return 1;
}

static void terminal_grid_size(const termage_context *context, uint32_t *cols,
                               uint32_t *rows)
{
    termage_cell_metrics metrics;
    struct winsize window;

    *cols = GALLERY_FALLBACK_COLS;
    *rows = GALLERY_FALLBACK_ROWS;

    if (context != NULL &&
        termage_context_get_cell_metrics(context, &metrics) ==
            TERMAGE_STATUS_OK &&
        metrics.grid_cols > 0u && metrics.grid_rows > 0u)
    {
        *cols = metrics.grid_cols;
        *rows = metrics.grid_rows;
    }

    if (isatty(STDOUT_FILENO) != 0 &&
        ioctl(STDOUT_FILENO, TIOCGWINSZ, &window) == 0 && window.ws_col > 0 &&
        window.ws_row > 0)
    {
        /* Prefer the live tty size when available; metrics may be defaults. */
        *cols = (uint32_t)window.ws_col;
        *rows = (uint32_t)window.ws_row;
    }
}

static termage_status emit_cup(uint32_t row, uint32_t col)
{
    char sequence[64];
    int length;
    size_t offset = 0u;

    if (row == 0u || col == 0u)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    length = snprintf(sequence, sizeof sequence, "\x1b[%u;%uH", row, col);

    if (length < 0 || (size_t)length >= sizeof sequence)
    {
        return TERMAGE_STATUS_IO;
    }

    while (offset < (size_t)length)
    {
        ssize_t written =
            write(STDOUT_FILENO, sequence + offset, (size_t)length - offset);

        if (written < 0 && errno == EINTR)
        {
            continue;
        }

        if (written <= 0)
        {
            return TERMAGE_STATUS_IO;
        }

        offset += (size_t)written;
    }

    return TERMAGE_STATUS_OK;
}

static termage_status write_stdout(const void *data, size_t size)
{
    const uint8_t *bytes = data;
    size_t offset = 0u;

    while (offset < size)
    {
        ssize_t written = write(STDOUT_FILENO, bytes + offset, size - offset);

        if (written < 0 && errno == EINTR)
        {
            continue;
        }

        if (written <= 0)
        {
            return TERMAGE_STATUS_IO;
        }

        offset += (size_t)written;
    }

    return TERMAGE_STATUS_OK;
}

static termage_status emit_text_at(uint32_t row, uint32_t col,
                                    const char *style, const char *text,
                                    uint32_t max_cells)
{
    static const char reset[] = "\x1b[0m";
    size_t length;
    termage_status status;

    if (text == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    length = strlen(text);
    if (length > max_cells)
    {
        length = max_cells;
    }

    status = emit_cup(row, col);
    if (status == TERMAGE_STATUS_OK && style != NULL)
    {
        status = write_stdout(style, strlen(style));
    }
    if (status == TERMAGE_STATUS_OK)
    {
        status = write_stdout(text, length);
    }
    if (style != NULL)
    {
        termage_status reset_status = write_stdout(reset, sizeof reset - 1u);
        if (status == TERMAGE_STATUS_OK)
        {
            status = reset_status;
        }
    }

    return status;
}

static termage_status emit_fill(uint32_t row, uint32_t col, uint32_t count,
                                int vertical)
{
    static const char background[] = "\x1b[48;5;236m";
    static const char reset[] = "\x1b[0m";
    uint32_t index;
    termage_status status;

    status = emit_cup(row, col);

    if (status != TERMAGE_STATUS_OK)
    {
        goto cleanup;
    }

    status = write_stdout(background, sizeof background - 1u);

    if (status != TERMAGE_STATUS_OK)
    {
        goto cleanup;
    }

    for (index = 0u; index < count; ++index)
    {
        status = write_stdout(" ", 1u);

        if (status != TERMAGE_STATUS_OK)
        {
            goto cleanup;
        }

        if (vertical != 0 && index + 1u < count)
        {
            status = emit_cup(row + index + 1u, col);

            if (status != TERMAGE_STATUS_OK)
            {
                goto cleanup;
            }

            status = write_stdout(background, sizeof background - 1u);

            if (status != TERMAGE_STATUS_OK)
            {
                goto cleanup;
            }
        }
    }

    return write_stdout(reset, sizeof reset - 1u);

cleanup:
    (void)write_stdout(reset, sizeof reset - 1u);
    return status;
}

static termage_status emit_gallery_decorations(uint32_t origin_row,
                                               uint32_t origin_col,
                                               uint32_t span_cols,
                                               uint32_t tile_rows,
                                               uint32_t large_rows,
                                               uint32_t margin,
                                               const uint32_t *top_cols,
                                               const uint32_t *top_positions,
                                               const uint32_t *bottom_cols,
                                               const uint32_t *bottom_positions)
{
    uint32_t first_card_rows;
    uint32_t second_row;
    uint32_t second_card_rows;
    uint32_t grid_height;
    uint32_t edge_col;
    uint32_t edge_row;
    uint32_t framed_width;
    uint32_t framed_height;
    uint32_t layer;
    uint32_t index;
    termage_status status = TERMAGE_STATUS_OK;

    if (!u32_add(tile_rows, 1u, &first_card_rows) ||
        !u32_add(origin_row, first_card_rows + 1u, &second_row) ||
        !u32_add(large_rows, 1u, &second_card_rows) ||
        !u32_add(first_card_rows + 1u, second_card_rows, &grid_height) ||
        !u32_mul(2u, margin, &framed_width) ||
        !u32_add(span_cols, framed_width, &framed_width) ||
        !u32_mul(2u, margin, &framed_height) ||
        !u32_add(grid_height, framed_height, &framed_height) ||
        !u32_add(origin_col, span_cols, &edge_col) ||
        !u32_add(origin_row, grid_height, &edge_row))
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    for (index = 1u; status == TERMAGE_STATUS_OK &&
                     index < GALLERY_TOP_ROW_COUNT; ++index)
    {
        uint32_t divider_col;
        uint32_t divider_width;

        if (!u32_add(top_positions[index - 1u], top_cols[index - 1u],
                     &divider_col) || top_positions[index] < divider_col)
        {
            return TERMAGE_STATUS_INVALID_ARGUMENT;
        }
        divider_width = top_positions[index] - divider_col;
        for (layer = 0u; status == TERMAGE_STATUS_OK &&
                         layer < divider_width; ++layer)
        {
            status = emit_fill(origin_row, divider_col + layer,
                               first_card_rows, 1);
        }
    }

    if (status == TERMAGE_STATUS_OK)
    {
        status = emit_fill(origin_row + first_card_rows, origin_col, span_cols,
                           0);
    }
    if (status == TERMAGE_STATUS_OK)
    {
        uint32_t divider_col;
        uint32_t divider_width;

        if (!u32_add(bottom_positions[0], bottom_cols[0], &divider_col) ||
            bottom_positions[1] < divider_col)
        {
            return TERMAGE_STATUS_INVALID_ARGUMENT;
        }
        divider_width = bottom_positions[1] - divider_col;
        for (layer = 0u; status == TERMAGE_STATUS_OK &&
                         layer < divider_width; ++layer)
        {
            status = emit_fill(second_row, divider_col + layer,
                               second_card_rows, 1);
        }
    }

    for (layer = 0u; status == TERMAGE_STATUS_OK && layer < margin; ++layer)
    {
        status = emit_fill(origin_row - margin + layer,
                           origin_col - margin, framed_width, 0);
        if (status == TERMAGE_STATUS_OK)
        {
            status = emit_fill(edge_row + layer, origin_col - margin,
                               framed_width, 0);
        }
    }
    for (layer = 0u; status == TERMAGE_STATUS_OK && layer < margin; ++layer)
    {
        status = emit_fill(origin_row - margin, origin_col - margin + layer,
                           framed_height, 1);
        if (status == TERMAGE_STATUS_OK)
        {
            status = emit_fill(origin_row - margin, edge_col + layer,
                               framed_height, 1);
        }
    }

    return status;
}

static termage_status emit_gallery_underlay(uint32_t origin_row,
                                            uint32_t tile_rows,
                                            uint32_t large_rows,
                                            const uint32_t *top_cols,
                                            const uint32_t *top_positions,
                                            const uint32_t *bottom_cols,
                                            const uint32_t *bottom_positions)
{
    uint32_t index;
    uint32_t second_row = origin_row + tile_rows + 2u;
    uint32_t card_rows;
    termage_status status = TERMAGE_STATUS_OK;

    if (!u32_add(tile_rows, 1u, &card_rows))
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }
    for (index = 0u; status == TERMAGE_STATUS_OK &&
                     index < GALLERY_TOP_ROW_COUNT; ++index)
    {
        uint32_t offset;
        for (offset = 0u; status == TERMAGE_STATUS_OK && offset < card_rows;
             ++offset)
        {
            status = emit_fill(origin_row + offset, top_positions[index],
                               top_cols[index], 0);
        }
    }

    if (!u32_add(large_rows, 1u, &card_rows))
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }
    for (index = 0u; status == TERMAGE_STATUS_OK &&
                     index < GALLERY_BOTTOM_ROW_COUNT; ++index)
    {
        uint32_t offset;
        for (offset = 0u; status == TERMAGE_STATUS_OK && offset < card_rows;
             ++offset)
        {
            status = emit_fill(second_row + offset, bottom_positions[index],
                               bottom_cols[index], 0);
        }
    }

    return status;
}

static void destroy_images(termage_image **images, size_t count)
{
    size_t index;

    if (images == NULL)
    {
        return;
    }

    for (index = 0u; index < count; ++index)
    {
        if (images[index] != NULL)
        {
            termage_image_destroy(images[index]);
            images[index] = NULL;
        }
    }
}

static void print_usage(FILE *stream)
{
    fprintf(stream,
            "usage: gallery [--margin N] [--gap N] [--sixel-dither] "
            "<top1> <top2> <top3> <top4> <feature1> <feature2> [cols] [rows]\n"
            "\n"
            "Draw four compact images above two larger feature images. cols/rows "
            "set the exact size of each top image in terminal cells;\n"
            "omit them to fit the current terminal with margins and evenly "
            "distributed gaps. Images resize to equal dimensions in each row.\n"
            "SIXEL uses the fast palette by default; --sixel-dither improves "
            "photo quality at additional cost.\n"
            "Set TERMAGE_PROTOCOL=kitty|iterm2|sixel|halfblock|auto|none to "
            "select or test a renderer; none falls back to halfblock.\n"
            "Cell size is detected from the terminal when available.\n"
            "Example: TERMAGE_PROTOCOL=sixel make "
            "c-gallery-run\n"
            "Example: TERMAGE_PROTOCOL=halfblock make c-gallery-run\n"
            "Without an explicit protocol, non-tty output uses halfblock.\n"
            "tmux is not supported by this cursor-positioned gallery.\n");
}

int main(int argc, char **argv)
{
    termage_config config;
    termage_context *context = NULL;
    termage_image *images[GALLERY_IMAGE_COUNT];
    termage_placement placement;
    termage_status status;
    termage_protocol protocol = TERMAGE_PROTOCOL_NONE;
    const char *env_protocol;
    const char *env_tmux;
    const char *source;
    const char *paths[GALLERY_IMAGE_COUNT];
    uint32_t path_count = 0u;
    uint32_t margin = GALLERY_DEFAULT_MARGIN;
    uint32_t gap = GALLERY_DEFAULT_GAP;
    uint32_t tile_cols = 0u;
    uint32_t tile_rows = 0u;
    uint32_t large_cols = 0u;
    uint32_t large_rows = 0u;
    uint32_t dimension_count = 0u;
    uint32_t term_cols = GALLERY_FALLBACK_COLS;
    uint32_t term_rows = GALLERY_FALLBACK_ROWS;
    uint32_t span_cols = 0u;
    int none_requested = 0;
    int sixel_dither = 0;
    uint32_t origin_row;
    uint32_t origin_col;
    uint32_t bottom_row;
    uint32_t image_cols[GALLERY_IMAGE_COUNT] = {0u};
    uint32_t image_rows[GALLERY_IMAGE_COUNT] = {0u};
    uint32_t top_positions[GALLERY_TOP_ROW_COUNT] = {0u};
    uint32_t bottom_positions[GALLERY_BOTTOM_ROW_COUNT] = {0u};
    uint32_t index;
    int arg;

    memset(images, 0, sizeof images);
    memset(paths, 0, sizeof paths);

    for (arg = 1; arg < argc; ++arg)
    {
        const char *argument = argv[arg];

        if (strcmp(argument, "--help") == 0 || strcmp(argument, "-h") == 0)
        {
            print_usage(stdout);
            return 0;
        }

        if (strcmp(argument, "--sixel-dither") == 0)
        {
            sixel_dither = 1;
            continue;
        }

        if (strcmp(argument, "--margin") == 0)
        {
            if (arg + 1 >= argc || !parse_u32(argv[++arg], &margin))
            {
                fprintf(stderr, "gallery: --margin requires a non-negative "
                                "integer\n");
                return 1;
            }

            continue;
        }

        if (strncmp(argument, "--margin=", 9u) == 0)
        {
            if (!parse_u32(argument + 9u, &margin))
            {
                fprintf(stderr, "gallery: --margin requires a non-negative "
                                "integer\n");
                return 1;
            }

            continue;
        }

        if (strcmp(argument, "--gap") == 0)
        {
            if (arg + 1 >= argc || !parse_u32(argv[++arg], &gap))
            {
                fprintf(stderr,
                        "gallery: --gap requires a non-negative integer\n");
                return 1;
            }

            continue;
        }

        if (strncmp(argument, "--gap=", 6u) == 0)
        {
            if (!parse_u32(argument + 6u, &gap))
            {
                fprintf(stderr,
                        "gallery: --gap requires a non-negative integer\n");
                return 1;
            }

            continue;
        }

        if (argument[0] == '-' && argument[1] != '\0')
        {
            fprintf(stderr, "gallery: unknown option: %s\n", argument);
            return 1;
        }

        if (path_count < GALLERY_IMAGE_COUNT)
        {
            paths[path_count++] = argument;
            continue;
        }

        if (dimension_count == 0u)
        {
            if (!parse_u32(argument, &tile_cols))
            {
                fprintf(stderr, "gallery: cols must be a non-negative "
                                "integer\n");
                return 1;
            }

            dimension_count = 1u;
            continue;
        }

        if (dimension_count == 1u)
        {
            if (!parse_u32(argument, &tile_rows))
            {
                fprintf(stderr, "gallery: rows must be a non-negative "
                                "integer\n");
                return 1;
            }

            dimension_count = 2u;
            continue;
        }

        fprintf(stderr, "gallery: unexpected argument: %s\n", argument);
        return 1;
    }

    if (path_count != GALLERY_IMAGE_COUNT)
    {
        print_usage(stderr);
        return 1;
    }

    env_protocol = getenv("TERMAGE_PROTOCOL");
    if (env_protocol != NULL && equals_ignore_case(env_protocol, "none"))
    {
        none_requested = 1;
        if (setenv("TERMAGE_PROTOCOL", "halfblock", 1) != 0)
        {
            fprintf(stderr,
                    "gallery: unable to select halfblock for protocol none\n");
            return 1;
        }
    }

    memset(&config, 0, sizeof config);
    config.write_fd = STDOUT_FILENO;
    config.sixel_dither = sixel_dither;

    status = termage_context_create(&context, &config);

    if (status != TERMAGE_STATUS_OK)
    {
        fprintf(stderr, "gallery: context create failed: %s\n",
                termage_status_string(status));
        return 1;
    }

    env_protocol = getenv("TERMAGE_PROTOCOL");
    env_tmux = getenv("TMUX");

    if (env_tmux != NULL && env_tmux[0] != '\0')
    {
        fprintf(stderr,
                "gallery: tmux is unsupported because graphics passthrough "
                "and cursor positioning use different screen layers\n");
        termage_context_destroy(context);
        return 1;
    }

    status = termage_detect(context, isatty(STDIN_FILENO) != 0
                                        ? STDIN_FILENO : STDOUT_FILENO);
    (void)termage_context_get_protocol(context, &protocol);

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
            fprintf(stderr, "gallery: context create failed: %s\n",
                    termage_status_string(status));
            return 1;
        }

        protocol = TERMAGE_PROTOCOL_HALFBLOCK;
        source = "fallback";
    }
    else if (none_requested)
    {
        source = "none fallback";
    }
    else if (env_protocol != NULL)
    {
        source = "TERMAGE_PROTOCOL";
    }
    else
    {
        source = "detected";
    }

    fprintf(stderr, "gallery: protocol: %s (%s)\n", protocol_name(protocol),
            source);

    terminal_grid_size(context, &term_cols, &term_rows);
    fprintf(stderr, "gallery: terminal grid: %ux%u\n", term_cols, term_rows);

    if ((uint64_t)term_cols <= (uint64_t)margin * 2ull)
    {
        fprintf(stderr, "gallery: margin leaves no room for images\n");
        termage_context_destroy(context);
        return 1;
    }
    span_cols = (uint32_t)((uint64_t)term_cols - (uint64_t)margin * 2ull);

    if (tile_cols == 0u || tile_rows == 0u)
    {
        uint32_t inner_cols;
        uint32_t inner_rows;
        uint64_t margin_cost = (uint64_t)margin * 2ull;
        uint64_t gap_cost = (uint64_t)gap * (GALLERY_TOP_ROW_COUNT - 1u);
        uint64_t row_overhead = (uint64_t)margin * 2ull + 6ull;
        uint64_t bottom_margin_overhead = (uint64_t)margin * 3ull + 4ull;
        uint64_t col_overhead = margin_cost + gap_cost;

        if (bottom_margin_overhead > row_overhead)
        {
            row_overhead = bottom_margin_overhead;
        }

        if ((uint64_t)term_cols > col_overhead)
        {
            inner_cols = (uint32_t)((uint64_t)term_cols - col_overhead);
        }
        else
        {
            inner_cols = 0u;
        }
        if ((uint64_t)term_rows > row_overhead)
        {
            inner_rows = (uint32_t)((uint64_t)term_rows - row_overhead);
        }
        else
        {
            inner_rows = 0u;
        }

        if (tile_cols == 0u)
        {
            tile_cols = inner_cols / GALLERY_TOP_ROW_COUNT;
            if (tile_cols > 2u)
            {
                tile_cols -= 2u;
            }
        }
        if (tile_rows == 0u)
        {
            if (inner_rows >= GALLERY_MIN_TILE_ROWS + GALLERY_MIN_LARGE_ROWS)
            {
                uint32_t minimum_large_tile =
                    inner_rows - GALLERY_MIN_LARGE_ROWS;
                tile_rows = (uint32_t)(
                    (uint64_t)inner_rows * GALLERY_DEFAULT_TILE_ROWS /
                    (GALLERY_DEFAULT_TILE_ROWS + GALLERY_DEFAULT_LARGE_ROWS));
                if (tile_rows < GALLERY_MIN_TILE_ROWS)
                {
                    tile_rows = GALLERY_MIN_TILE_ROWS;
                }
                if (tile_rows > minimum_large_tile)
                {
                    tile_rows = minimum_large_tile;
                }
                large_rows = inner_rows - tile_rows;
            }
        }
    }

    if (tile_rows != 0u && large_rows == 0u)
    {
        if (!u32_mul(2u, tile_rows, &large_rows) ||
            !u32_add(large_rows, 2u, &large_rows))
        {
            fprintf(stderr, "gallery: row size too large\n");
            termage_context_destroy(context);
            return 1;
        }
    }

    if (span_cols <= gap ||
        (uint64_t)GALLERY_TOP_ROW_COUNT * tile_cols +
                (uint64_t)(GALLERY_TOP_ROW_COUNT - 1u) * gap > span_cols)
    {
        fprintf(stderr, "gallery: images and minimum gaps do not fit terminal width\n");
        termage_context_destroy(context);
        return 1;
    }
    large_cols = (span_cols - gap) / GALLERY_BOTTOM_ROW_COUNT;
    if (large_cols > 2u)
    {
        large_cols -= 2u;
    }

    if (tile_cols < GALLERY_MIN_TILE_COLS ||
        tile_rows < GALLERY_MIN_TILE_ROWS || large_rows < GALLERY_MIN_LARGE_ROWS)
    {
        fprintf(stderr,
                "gallery: terminal is too small for the requested tile size; "
                "resize it or specify smaller tile dimensions\n");
        termage_context_destroy(context);
        return 1;
    }

    fprintf(stderr, "gallery: layout: 4 images above 2 feature images\n");

    fprintf(stderr,
            "gallery: image sizes: %ux%u and %ux%u cells (margin %u, minimum gap %u)\n",
            tile_cols, tile_rows, large_cols, large_rows, margin, gap);

    /* Span the terminal between equal side margins. */
    if (!u32_mul(2u, margin, &origin_row) ||
        !u32_add(origin_row, 2u, &origin_row))
    {
        fprintf(stderr, "gallery: margin too large for layout\n");
        termage_context_destroy(context);
        return 1;
    }

    {
        uint32_t first_card_rows;
        uint32_t row_offset;
        uint32_t second_origin;
        uint32_t second_card_rows;
        uint32_t grid_height;
        uint32_t row_end;
        uint32_t prompt_offset = 1u;
        uint32_t prompt_row;
        uint32_t grid_width = span_cols;
        uint32_t right_edge;
        uint32_t right_margin_edge;
        uint32_t bottom_margin_edge;

        if (!u32_add(tile_rows, 1u, &first_card_rows) ||
            !u32_add(tile_rows, 2u, &row_offset) ||
            !u32_add(origin_row, row_offset, &second_origin) ||
            !u32_add(large_rows, 1u, &second_card_rows) ||
            !u32_add(first_card_rows + 1u, second_card_rows, &grid_height))
        {
            fprintf(stderr, "gallery: layout extent overflows\n");
            termage_context_destroy(context);
            return 1;
        }

        if (!u32_add(margin, 1u, &origin_col) ||
            !u32_add(origin_col, grid_width, &right_edge) ||
            !u32_add(right_edge, margin == 0u ? 0u : margin - 1u,
                     &right_margin_edge) ||
            !u32_add(origin_row, grid_height, &row_end) ||
            !u32_add(row_end, margin == 0u ? 0u : margin - 1u,
                     &bottom_margin_edge) ||
            !u32_add(row_end, prompt_offset, &prompt_row))
        {
            fprintf(stderr, "gallery: layout extent overflows\n");
            termage_context_destroy(context);
            return 1;
        }

        if (bottom_margin_edge > term_rows || right_margin_edge > term_cols ||
            prompt_row > term_rows)
        {
            fprintf(stderr,
                    "gallery: layout does not fit terminal grid %ux%u "
                    "including margins and cursor row\n",
                    term_cols, term_rows);
            termage_context_destroy(context);
            return 1;
        }

        for (index = 0u; index < GALLERY_TOP_ROW_COUNT; ++index)
        {
            uint32_t cell_col;
            if (!gallery_item_col(origin_col, span_cols, tile_cols,
                                  GALLERY_TOP_ROW_COUNT, index, &cell_col))
            {
                fprintf(stderr, "gallery: top row position overflows\n");
                termage_context_destroy(context);
                return 1;
            }
        }
        for (index = 0u; index < GALLERY_BOTTOM_ROW_COUNT; ++index)
        {
            uint32_t cell_col;
            if (!gallery_item_col(origin_col, span_cols, large_cols,
                                  GALLERY_BOTTOM_ROW_COUNT, index, &cell_col))
            {
                fprintf(stderr, "gallery: feature row position overflows\n");
                termage_context_destroy(context);
                return 1;
            }
        }
        bottom_row = prompt_row;
    }

    for (index = 0u; index < GALLERY_IMAGE_COUNT; ++index)
    {
        status = termage_image_load_file(context, paths[index], &images[index]);

        if (status != TERMAGE_STATUS_OK)
        {
            fprintf(stderr, "gallery: load failed (%s): %s\n", paths[index],
                    termage_status_string(status));
            destroy_images(images, GALLERY_IMAGE_COUNT);
            termage_context_destroy(context);
            return 1;
        }

        fprintf(stderr, "gallery: loaded %s\n", paths[index]);
    }

    {
        uint32_t image_index;

        for (image_index = 0u; image_index < GALLERY_TOP_ROW_COUNT;
             ++image_index)
        {
            image_cols[image_index] = tile_cols;
            image_rows[image_index] = tile_rows;
            if (!gallery_item_col(origin_col, span_cols, tile_cols,
                                  GALLERY_TOP_ROW_COUNT, image_index,
                                  &top_positions[image_index]))
            {
                fprintf(stderr, "gallery: top row position overflows\n");
                destroy_images(images, GALLERY_IMAGE_COUNT);
                termage_context_destroy(context);
                return 1;
            }
        }
        for (image_index = 0u; image_index < GALLERY_BOTTOM_ROW_COUNT;
             ++image_index)
        {
            uint32_t image_slot = GALLERY_TOP_ROW_COUNT + image_index;
            image_cols[image_slot] = large_cols;
            image_rows[image_slot] = large_rows;
            if (!gallery_item_col(origin_col, span_cols, large_cols,
                                  GALLERY_BOTTOM_ROW_COUNT, image_index,
                                  &bottom_positions[image_index]))
            {
                fprintf(stderr, "gallery: feature row position overflows\n");
                destroy_images(images, GALLERY_IMAGE_COUNT);
                termage_context_destroy(context);
                return 1;
            }
        }
    }

    status = termage_clear_screen(context);

    if (status != TERMAGE_STATUS_OK)
    {
        fprintf(stderr, "gallery: clear failed: %s\n",
                termage_status_string(status));
        destroy_images(images, GALLERY_IMAGE_COUNT);
        termage_context_destroy(context);
        return 1;
    }

    status = termage_flush(context);

    if (status != TERMAGE_STATUS_OK)
    {
        fprintf(stderr, "gallery: flush failed: %s\n",
                termage_status_string(status));
        destroy_images(images, GALLERY_IMAGE_COUNT);
        termage_context_destroy(context);
        return 1;
    }

    status = emit_gallery_underlay(origin_row, tile_rows, large_rows,
                                   image_cols, top_positions,
                                   image_cols + GALLERY_TOP_ROW_COUNT,
                                   bottom_positions);
    if (status != TERMAGE_STATUS_OK)
    {
        fprintf(stderr, "gallery: tile underlay draw failed: %s\n",
                termage_status_string(status));
        destroy_images(images, GALLERY_IMAGE_COUNT);
        termage_context_destroy(context);
        return 1;
    }

    status = emit_gallery_decorations(origin_row, origin_col, span_cols,
                                      tile_rows, large_rows, margin,
                                      image_cols, top_positions,
                                      image_cols + GALLERY_TOP_ROW_COUNT,
                                      bottom_positions);
    if (status != TERMAGE_STATUS_OK)
    {
        fprintf(stderr, "gallery: divider draw failed: %s\n",
                termage_status_string(status));
        destroy_images(images, GALLERY_IMAGE_COUNT);
        termage_context_destroy(context);
        return 1;
    }

    {
        char heading[160];
        uint32_t header_row = margin + 1u;
        uint32_t content_cols = span_cols;
        size_t heading_width;
        uint32_t heading_col;

        (void)snprintf(heading, sizeof heading,
                       "TERMAGE / IMAGE GALLERY | 6 FRAMES | 4 + 2 | %s",
                       protocol_name(protocol));
        heading_width = strlen(heading);
        if (heading_width > content_cols)
        {
            heading_width = content_cols;
        }
        heading_col = origin_col +
                      (content_cols - (uint32_t)heading_width) / 2u;
        status = emit_text_at(header_row, heading_col, "\x1b[1;38;5;114m",
                              heading, content_cols);
        if (status != TERMAGE_STATUS_OK)
        {
            fprintf(stderr, "gallery: heading draw failed: %s\n",
                    termage_status_string(status));
            destroy_images(images, GALLERY_IMAGE_COUNT);
            termage_context_destroy(context);
            return 1;
        }
    }

    memset(&placement, 0, sizeof placement);
    placement.preserve_aspect = 0;
    placement.halign = -1;
    placement.valign = -1;

    for (index = 0u; index < GALLERY_IMAGE_COUNT; ++index)
    {
        uint32_t cell_row;
        uint32_t cell_col;

        if (index < GALLERY_TOP_ROW_COUNT)
        {
            placement.cols = tile_cols;
            placement.rows = tile_rows;
            cell_row = origin_row + (tile_rows - image_rows[index]) / 2u;
            cell_col = top_positions[index];
        }
        else
        {
            uint32_t feature_index = index - GALLERY_TOP_ROW_COUNT;
            placement.cols = large_cols;
            placement.rows = large_rows;
            cell_row = origin_row + tile_rows + 2u +
                       (large_rows - image_rows[index]) / 2u;
            cell_col = bottom_positions[feature_index];
        }

        status = emit_cup(cell_row, cell_col);
        if (status != TERMAGE_STATUS_OK)
        {
            fprintf(stderr, "gallery: cursor move failed: %s\n",
                    termage_status_string(status));
            destroy_images(images, GALLERY_IMAGE_COUNT);
            termage_context_destroy(context);
            return 1;
        }

        status = termage_draw(context, images[index], &placement);
        if (status != TERMAGE_STATUS_OK)
        {
            fprintf(stderr, "gallery: draw failed (%s): %s\n", paths[index],
                    termage_status_string(status));
            destroy_images(images, GALLERY_IMAGE_COUNT);
            termage_context_destroy(context);
            return 1;
        }

        status = termage_flush(context);
        if (status != TERMAGE_STATUS_OK)
        {
            fprintf(stderr, "gallery: flush failed: %s\n",
                    termage_status_string(status));
            destroy_images(images, GALLERY_IMAGE_COUNT);
            termage_context_destroy(context);
            return 1;
        }

        /* SIXEL may paint into the shared gaps; restore the card gutters. */
        status = emit_gallery_decorations(origin_row, origin_col, span_cols,
                                          tile_rows, large_rows, margin,
                                          image_cols, top_positions,
                                          image_cols + GALLERY_TOP_ROW_COUNT,
                                          bottom_positions);
        if (status != TERMAGE_STATUS_OK)
        {
            fprintf(stderr, "gallery: separator restore failed: %s\n",
                    termage_status_string(status));
            destroy_images(images, GALLERY_IMAGE_COUNT);
            termage_context_destroy(context);
            return 1;
        }
    }

    {
        static const char *const labels[GALLERY_IMAGE_COUNT] = {
            "[01] BUILDING", "[02] FRUITS", "[03] CHICKY", "[04] HOME",
            "[05] BUTTERFLY", "[06] LENA"};
        for (index = 0u; index < GALLERY_IMAGE_COUNT; ++index)
        {
            uint32_t label_row;
            uint32_t col;
            uint32_t card_col;
            uint32_t label_width;
            size_t text_width = strlen(labels[index]);

            if (index < GALLERY_TOP_ROW_COUNT)
            {
                label_row = origin_row + tile_rows;
                col = top_positions[index];
                card_col = top_positions[index];
                label_width = image_cols[index];
            }
            else
            {
                uint32_t feature_index = index - GALLERY_TOP_ROW_COUNT;
                label_row = origin_row + tile_rows + 2u + large_rows;
                col = bottom_positions[feature_index];
                card_col = bottom_positions[feature_index];
                label_width = image_cols[index];
            }
            if (text_width > label_width)
            {
                text_width = label_width;
            }
            /* SIXEL band completion can overwrite cells below the image.
             * Repaint the full caption strip before writing its label so its
             * background matches the other graphics protocols. */
            status = emit_fill(label_row, card_col, label_width, 0);
            if (status != TERMAGE_STATUS_OK)
            {
                fprintf(stderr, "gallery: caption background draw failed: %s\n",
                        termage_status_string(status));
                destroy_images(images, GALLERY_IMAGE_COUNT);
                termage_context_destroy(context);
                return 1;
            }
            col += (label_width - (uint32_t)text_width) / 2u;
            status = emit_text_at(label_row, col,
                                  "\x1b[1;38;5;114;48;5;236m",
                                  labels[index], label_width);
            if (status != TERMAGE_STATUS_OK)
            {
                fprintf(stderr, "gallery: caption draw failed: %s\n",
                        termage_status_string(status));
                destroy_images(images, GALLERY_IMAGE_COUNT);
                termage_context_destroy(context);
                return 1;
            }
        }

    }

    /* The prompt row was validated against the terminal grid before drawing. */

    status = emit_cup(bottom_row, 1u);

    if (status != TERMAGE_STATUS_OK)
    {
        fprintf(stderr, "gallery: cursor park failed: %s\n",
                termage_status_string(status));
        destroy_images(images, GALLERY_IMAGE_COUNT);
        termage_context_destroy(context);
        return 1;
    }

    destroy_images(images, GALLERY_IMAGE_COUNT);

    /* Viewer semantics: do not destroy the context on the success path.
     * Context teardown removes Kitty IDs owned by this context and would erase
     * the images just drawn. Process exit reclaims the context. */
    return 0;
}
