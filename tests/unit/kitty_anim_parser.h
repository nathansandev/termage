#ifndef TERMAGE_TEST_KITTY_ANIM_PARSER_H
#define TERMAGE_TEST_KITTY_ANIM_PARSER_H

/* Fake Kitty animation parser (test-only helper).
 *
 * Parses the captured output of the Kitty graphics animation backend
 * (src/backends/kitty_graphics_anim.c) into a structured command stream.
 * Every APC escape (\x1b_G ... \x1b\\) becomes one KittyAnimCommand with the
 * control keys decoded and the base64 payload decoded.
 *
 * Header-only: every function is static inline so the helper needs no
 * separate translation unit and no CMake wiring (unit tests are globbed from
 * tests/unit/test_*.c).
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef enum KittyAnimAction
{
    KITTY_ANIM_ACTION_T = 'T', /* transmit + display (root) */
    KITTY_ANIM_ACTION_F = 'f', /* frame transmit / root-frame edit */
    KITTY_ANIM_ACTION_A = 'a', /* animate control */
    KITTY_ANIM_ACTION_D = 'd', /* delete */
    KITTY_ANIM_ACTION_Q = 'q', /* query */
    KITTY_ANIM_ACTION_P = 'p', /* put */
    KITTY_ANIM_ACTION_C = 'c', /* compose */
    KITTY_ANIM_ACTION_NONE = 0
} KittyAnimAction;

typedef struct KittyAnimCommand
{
    KittyAnimAction action;
    uint32_t imageId;    /* i= */
    uint32_t placementId; /* p= placement id (0 when absent) */
    uint32_t format;     /* f= (24 RGB, 32 RGBA, 100 PNG) */
    uint32_t width;      /* s= on T/f */
    uint32_t height;     /* v= on T/f */
    uint32_t cellCols;   /* c= on T */
    uint32_t cellRows;   /* r= on T */
    int32_t zIndex;      /* z= on T */
    uint32_t gapMs;      /* z= on f (finite) or a (root gap) */
    uint32_t loopValue;  /* v= on a (start) */
    uint32_t state;      /* s= on a */
    uint32_t frameIndex; /* r= on f (live edit) or a (root gap) */
    uint32_t rectX;      /* x= on f (partial-rect left) */
    uint32_t rectY;      /* y= on f (partial-rect top) */
    bool continuation;   /* m=1 */
    char compression;    /* o= value, 0 when absent */
    int quiet;           /* q=, -1 when absent */
    bool deleteImage;    /* d=i on a=d */
    uint8_t *payload;    /* decoded base64 (malloc'd) */
    size_t payloadSize;
    size_t payloadB64Len; /* raw base64 length */
} KittyAnimCommand;

/* RFC 4648 base64 decode (padding optional). Returns 0 on success and sets
 * *outData (malloc'd, caller frees) / *outSize; -1 on malformed input. */
static inline int KittyAnimParser_B64Decode(const uint8_t *in, size_t inSize,
                                            uint8_t **outData, size_t *outSize)
{
    static const int8_t s_dec[256] = {
        -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
        -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
        -1, -1, -1, -1, -1, -1, -1, 62, -1, -1, -1, 63, 52, 53, 54, 55, 56, 57,
        58, 59, 60, 61, -1, -1, -1, -1, -1, -1, -1, 0,  1,  2,  3,  4,  5,  6,
        7,  8,  9,  10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24,
        25, -1, -1, -1, -1, -1, -1, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36,
        37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, -1, -1, -1,
        -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
        -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
        -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
        -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
        -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
        -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
        -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
        -1, -1, -1, -1};
    size_t i;
    size_t o = 0;
    uint8_t *buf;
    int pad = 0;

    *outData = NULL;
    *outSize = 0;

    if (inSize == 0)
    {
        *outData = malloc(1);
        *outSize = 0;
        return *outData == NULL ? -1 : 0;
    }

    if ((inSize % 4U) != 0U)
    {
        return -1;
    }

    buf = malloc((inSize / 4U) * 3U);

    if (buf == NULL)
    {
        return -1;
    }

    for (i = 0; i < inSize; i += 4U)
    {
        int a = s_dec[in[i]];
        int b = s_dec[in[i + 1U]];
        int c;
        int d;
        uint32_t triple;

        if (in[i + 2U] == (uint8_t)'=')
        {
            c = 0;
            pad = 2;
        }
        else
        {
            c = s_dec[in[i + 2U]];
        }

        if (in[i + 3U] == (uint8_t)'=')
        {
            d = 0;
            pad = (pad == 0) ? 1 : pad;
        }
        else
        {
            d = s_dec[in[i + 3U]];
        }

        if (a < 0 || b < 0 || c < 0 || d < 0)
        {
            free(buf);
            return -1;
        }

        triple = ((uint32_t)a << 18U) | ((uint32_t)b << 12U) |
                 ((uint32_t)c << 6U) | (uint32_t)d;
        buf[o++] = (uint8_t)((triple >> 16U) & 0xFFU);

        if (pad < 2)
        {
            buf[o++] = (uint8_t)((triple >> 8U) & 0xFFU);
        }

        if (pad < 1)
        {
            buf[o++] = (uint8_t)(triple & 0xFFU);
        }
    }

    *outData = buf;
    *outSize = o;
    return 0;
}

/* Parse a captured byte stream into a sequence of Kitty APC commands.
 * Returns 0 on success and sets *outCommands (malloc'd array, free with
 * KittyAnimParser_Free) / *outCount; -1 on malformed input (unterminated APC,
 * bad base64, missing action key). Non-APC bytes (cursor save/restore, etc.)
 * are skipped. */
static inline int KittyAnimParser_Parse(const uint8_t *data, size_t size,
                                        KittyAnimCommand **outCommands,
                                        size_t *outCount)
{
    KittyAnimCommand *commands = NULL;
    size_t commandCount = 0;
    size_t commandCapacity = 0;
    size_t i = 0;
    int result = -1;
    uint8_t *decoded = NULL;
    size_t decodedSize = 0;

    *outCommands = NULL;
    *outCount = 0;

    while (i + 3U <= size)
    {
        if (data[i] == 0x1Bu && data[i + 1U] == (uint8_t)'_' &&
            data[i + 2U] == (uint8_t)'G')
        {
            size_t start = i + 3U;
            size_t end;
            size_t semi;
            size_t ctrlEnd;
            size_t payloadStart;
            size_t payloadLen;
            size_t keyStart;
            KittyAnimCommand command;

            /* Find the ST terminator ESC \. */
            end = start;

            while (end + 1U < size &&
                   !(data[end] == 0x1Bu && data[end + 1U] == (uint8_t)'\\'))
            {
                end += 1U;
            }

            if (end + 1U >= size)
            {
                goto done; /* unterminated APC */
            }

            /* Control region [start, semi); payload [semi+1, end). */
            semi = start;

            while (semi < end && data[semi] != (uint8_t)';')
            {
                semi += 1U;
            }

            ctrlEnd = (semi < end) ? semi : end;
            payloadStart = (semi < end) ? semi + 1U : end;
            payloadLen = end - payloadStart;

            memset(&command, 0, sizeof command);
            command.action = KITTY_ANIM_ACTION_NONE;
            command.quiet = -1;

            /* Parse comma-separated control keys. */
            keyStart = start;

            while (keyStart < ctrlEnd)
            {
                size_t keyEnd = keyStart;
                size_t eq;
                size_t nameLen;
                size_t valueLen;
                char name[8];
                char value[32];

                while (keyEnd < ctrlEnd && data[keyEnd] != (uint8_t)',')
                {
                    keyEnd += 1U;
                }

                eq = keyStart;

                while (eq < keyEnd && data[eq] != (uint8_t)'=')
                {
                    eq += 1U;
                }

                nameLen = eq - keyStart;

                if (nameLen == 0U || nameLen >= sizeof name)
                {
                    goto done;
                }

                memcpy(name, data + keyStart, nameLen);
                name[nameLen] = '\0';

                if (eq < keyEnd)
                {
                    valueLen = keyEnd - (eq + 1U);

                    if (valueLen >= sizeof value)
                    {
                        goto done;
                    }

                    memcpy(value, data + eq + 1U, valueLen);
                    value[valueLen] = '\0';
                }
                else
                {
                    valueLen = 0U;
                    value[0] = '\0';
                }

                if (strcmp(name, "a") == 0)
                {
                    if (valueLen != 1U)
                    {
                        goto done;
                    }

                    command.action = (KittyAnimAction)value[0];
                }
                else if (strcmp(name, "i") == 0)
                {
                    command.imageId = (uint32_t)strtoul(value, NULL, 10);
                }
                else if (strcmp(name, "p") == 0)
                {
                    command.placementId = (uint32_t)strtoul(value, NULL, 10);
                }
                else if (strcmp(name, "f") == 0)
                {
                    command.format = (uint32_t)strtoul(value, NULL, 10);
                }
                else if (strcmp(name, "s") == 0)
                {
                    command.width = (uint32_t)strtoul(value, NULL, 10);
                }
                else if (strcmp(name, "v") == 0)
                {
                    command.height = (uint32_t)strtoul(value, NULL, 10);
                }
                else if (strcmp(name, "c") == 0)
                {
                    command.cellCols = (uint32_t)strtoul(value, NULL, 10);
                }
                else if (strcmp(name, "r") == 0)
                {
                    command.cellRows = (uint32_t)strtoul(value, NULL, 10);
                }
                else if (strcmp(name, "z") == 0)
                {
                    command.zIndex = (int32_t)strtol(value, NULL, 10);
                }
                else if (strcmp(name, "m") == 0)
                {
                    command.continuation = strcmp(value, "1") == 0;
                }
                else if (strcmp(name, "o") == 0)
                {
                    command.compression = valueLen > 0U ? value[0] : (char)0;
                }
                else if (strcmp(name, "q") == 0)
                {
                    command.quiet = (int)strtol(value, NULL, 10);
                }
                else if (strcmp(name, "d") == 0)
                {
                    command.deleteImage = strcmp(value, "i") == 0;
                }
                else if (strcmp(name, "x") == 0)
                {
                    command.rectX = (uint32_t)strtoul(value, NULL, 10);
                }
                else if (strcmp(name, "y") == 0)
                {
                    command.rectY = (uint32_t)strtoul(value, NULL, 10);
                }
                /* t=, U=, C=, X= are ignored. */

                keyStart = keyEnd + 1U;
            }

            /* Interpret contextual keys by action. */
            switch (command.action)
            {
            case KITTY_ANIM_ACTION_T:
                /* s=width, v=height, c=cols, r=rows, z=zIndex already mapped. */
                break;

            case KITTY_ANIM_ACTION_F:
                command.frameIndex = command.cellRows;
                command.gapMs = (uint32_t)command.zIndex;
                command.cellRows = 0U;
                command.zIndex = 0;
                break;

            case KITTY_ANIM_ACTION_A:
                command.state = command.width;
                command.loopValue = command.height;
                command.frameIndex = command.cellRows;
                command.gapMs = (uint32_t)command.zIndex;
                command.width = 0U;
                command.height = 0U;
                command.cellRows = 0U;
                command.zIndex = 0;
                break;

            default:
                break;
            }

            /* Decode the base64 payload. */
            if (payloadLen > 0U)
            {
                if (KittyAnimParser_B64Decode(data + payloadStart, payloadLen,
                                              &decoded, &decodedSize) != 0)
                {
                    goto done;
                }
            }

            command.payload = decoded;
            command.payloadSize = decodedSize;
            command.payloadB64Len = payloadLen;
            decoded = NULL;
            decodedSize = 0;

            if (commandCount == commandCapacity)
            {
                size_t newCapacity =
                    commandCapacity == 0U ? 16U : commandCapacity * 2U;
                KittyAnimCommand *grown =
                    realloc(commands, newCapacity * sizeof *grown);

                if (grown == NULL)
                {
                    free(command.payload);
                    goto done;
                }

                commands = grown;
                commandCapacity = newCapacity;
            }

            commands[commandCount] = command;
            commandCount += 1U;

            i = end + 2U;
            continue;
        }

        i += 1U;
    }

    *outCommands = commands;
    *outCount = commandCount;
    commands = NULL;
    result = 0;

done:
    if (commands != NULL)
    {
        size_t index;

        for (index = 0U; index < commandCount; ++index)
        {
            free(commands[index].payload);
        }

        free(commands);
    }

    return result;
}

/* Free a command array returned by KittyAnimParser_Parse. */
static inline void KittyAnimParser_Free(KittyAnimCommand *commands,
                                        size_t count)
{
    size_t i;

    if (commands == NULL)
    {
        return;
    }

    for (i = 0U; i < count; ++i)
    {
        free(commands[i].payload);
    }

    free(commands);
}

/* Validate chunk ordering, m=1 continuation correctness, and no interleaving:
 *   - every m=1 chunk is followed by a chunk continuing the same transmission
 *     (same action and image id when both carry them);
 *   - a continuation chunk never repeats first-chunk-only keys (f=, s=, v=,
 *     t=, z= gap, r= edit, o=) — repeating a=T with a full header would
 *     restart the image.
 * Returns 0 when the stream is well-formed, -1 otherwise. */
static inline int KittyAnimParser_ValidateChunking(
    const KittyAnimCommand *commands, size_t count)
{
    size_t i;

    for (i = 0U; i < count; ++i)
    {
        if (commands[i].continuation)
        {
            if (i + 1U >= count)
            {
                return -1;
            }

            /* A continuation either repeats the action/id (animation backend)
             * or carries only placement keys (static path). When both chunks
             * carry an action they must agree — a continuation never switches
             * a=f to a=T or vice versa. */
            if (commands[i].action != KITTY_ANIM_ACTION_NONE &&
                commands[i + 1U].action != KITTY_ANIM_ACTION_NONE &&
                (commands[i + 1U].action != commands[i].action ||
                 commands[i + 1U].imageId != commands[i].imageId))
            {
                return -1;
            }
        }

        if (i > 0U && commands[i - 1U].continuation)
        {
            if (commands[i].format != 0U || commands[i].width != 0U ||
                commands[i].height != 0U || commands[i].gapMs != 0U ||
                commands[i].loopValue != 0U || commands[i].state != 0U ||
                commands[i].frameIndex != 0U || commands[i].compression != 0)
            {
                return -1;
            }
        }
    }

    return 0;
}

/* Count commands with the given action. */
static inline size_t KittyAnimParser_CountAction(
    const KittyAnimCommand *commands, size_t count, KittyAnimAction action)
{
    size_t i;
    size_t n = 0U;

    for (i = 0U; i < count; ++i)
    {
        if (commands[i].action == action)
        {
            n += 1U;
        }
    }

    return n;
}

/* Count logical transmissions (first chunks) with the given action. A chunk
 * is a transmission start when it is not the continuation of a previous
 * m=1 chunk, so a chunked root counts once. */
static inline size_t KittyAnimParser_CountTransmissions(
    const KittyAnimCommand *commands, size_t count, KittyAnimAction action)
{
    size_t i;
    size_t n = 0U;

    for (i = 0U; i < count; ++i)
    {
        if (commands[i].action == action &&
            (i == 0U || !commands[i - 1U].continuation))
        {
            n += 1U;
        }
    }

    return n;
}

/* First command with the given action, or NULL. */
static inline const KittyAnimCommand *KittyAnimParser_FindAction(
    const KittyAnimCommand *commands, size_t count, KittyAnimAction action)
{
    size_t i;

    for (i = 0U; i < count; ++i)
    {
        if (commands[i].action == action)
        {
            return &commands[i];
        }
    }

    return NULL;
}

#endif /* TERMAGE_TEST_KITTY_ANIM_PARSER_H */
