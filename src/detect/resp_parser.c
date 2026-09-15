#include "detect/resp_parser.h"

#include <limits.h>
#include <string.h>

static void RespParser_ResetSequence(RespParser *parser)
{
    parser->state = RespParserState_Ground;
    parser->stringKind = RespParserString_None;
    parser->sequenceLength = 0;
}

static void RespParser_QueueEvent(RespParser *parser, const RespEvent *event)
{
    size_t index;

    if (parser->eventCount >= RESP_PARSER_EVENT_CAPACITY)
    {
        return;
    }

    index = (parser->eventHead + parser->eventCount) %
            RESP_PARSER_EVENT_CAPACITY;
    parser->events[index] = *event;
    parser->eventCount += 1u;
}

static void RespParser_QueuePassthrough(RespParser *parser, uint8_t byte)
{
    RespEvent event;

    memset(&event, 0, sizeof event);
    event.kind = RespEvent_Passthrough;
    event.byte = byte;
    RespParser_QueueEvent(parser, &event);
}

static void RespParser_FlushSequence(RespParser *parser)
{
    size_t index;

    for (index = 0; index < parser->sequenceLength; ++index)
    {
        RespParser_QueuePassthrough(parser, parser->sequence[index]);
    }
}

static bool RespParser_Append(RespParser *parser, uint8_t byte)
{
    if (parser->sequenceLength >= RESP_PARSER_SEQUENCE_CAPACITY)
    {
        RespParser_FlushSequence(parser);
        RespParser_ResetSequence(parser);
        RespParser_QueuePassthrough(parser, byte);
        return false;
    }

    parser->sequence[parser->sequenceLength] = byte;
    parser->sequenceLength += 1u;
    return true;
}

static void RespParser_StartEscape(RespParser *parser)
{
    RespParser_ResetSequence(parser);
    (void)RespParser_Append(parser, 0x1Bu);
    parser->state = RespParserState_Escape;
}

static void RespParser_RestartAtEscape(RespParser *parser)
{
    RespParser_FlushSequence(parser);
    RespParser_StartEscape(parser);
}

static bool RespParser_ParseNumbers(const uint8_t *data, size_t size,
                                    uint32_t *values, size_t maxValues,
                                    size_t *valueCount)
{
    size_t index = 0;
    size_t count = 0;
    bool haveDigit = false;
    uint32_t value = 0;

    if (data == NULL || values == NULL || valueCount == NULL || size == 0)
    {
        return false;
    }

    while (index < size)
    {
        uint8_t byte = data[index];

        if (byte >= (uint8_t)'0' && byte <= (uint8_t)'9')
        {
            uint32_t digit = (uint32_t)(byte - (uint8_t)'0');

            if (value > (UINT32_MAX - digit) / 10u)
            {
                return false;
            }

            value = value * 10u + digit;
            haveDigit = true;
        }
        else if (byte == (uint8_t)';')
        {
            if (!haveDigit || count >= maxValues)
            {
                return false;
            }

            values[count] = value;
            count += 1u;
            value = 0;
            haveDigit = false;
        }
        else
        {
            return false;
        }

        index += 1u;
    }

    if (!haveDigit || count >= maxValues)
    {
        return false;
    }

    values[count] = value;
    count += 1u;
    *valueCount = count;
    return true;
}

static bool RespParser_ParseCsi(RespParser *parser, RespEvent *event)
{
    size_t bodyLength;
    const uint8_t *body;
    uint32_t values[RESP_PARSER_SEQUENCE_CAPACITY / 2u + 1u];
    size_t valueCount = 0;
    size_t index;
    uint8_t finalByte;

    if (parser->sequenceLength < 3u)
    {
        return false;
    }

    if (parser->sequence[0] != 0x1Bu || parser->sequence[1] != (uint8_t)'[')
    {
        return false;
    }

    finalByte = parser->sequence[parser->sequenceLength - 1u];
    body = parser->sequence + 2u;
    bodyLength = parser->sequenceLength - 3u;

    memset(event, 0, sizeof *event);

    if (finalByte == (uint8_t)'c' && bodyLength > 0u && body[0] == (uint8_t)'?')
    {
        if (!RespParser_ParseNumbers(
                body + 1u, bodyLength - 1u, values,
                sizeof values / sizeof values[0], &valueCount))
        {
            return false;
        }

        event->kind = RespEvent_Da1;
        event->a = values[0];
        event->b = 0;

        for (index = 0; index < valueCount; ++index)
        {
            if (values[index] == 62u)
            {
                event->a = 62u;
            }

            if (values[index] == 4u)
            {
                event->sixel = 1;
            }

            if (values[index] < 32u)
            {
                event->b |= 1u << values[index];
            }
        }

        parser->da1Seen = true;
        parser->da1TextLength = bodyLength;

        if (parser->da1TextLength > RESP_PARSER_SEQUENCE_CAPACITY)
        {
            parser->da1TextLength = RESP_PARSER_SEQUENCE_CAPACITY;
        }

        memcpy(parser->da1Text, body, parser->da1TextLength);
        parser->da1Text[parser->da1TextLength] = '\0';
        return true;
    }

    if ((finalByte == (uint8_t)'t') &&
        RespParser_ParseNumbers(body, bodyLength, values, 3u, &valueCount) &&
        valueCount == 3u && values[1] > 0u && values[2] > 0u)
    {
        if (values[0] == 6u)
        {
            event->kind = RespEvent_CellSize;
        }
        else if (values[0] == 8u)
        {
            event->kind = RespEvent_GridSize;
        }
        else if (values[0] == 4u)
        {
            event->kind = RespEvent_WindowPx;
        }
        else
        {
            return false;
        }

        event->a = values[1];
        event->b = values[2];
        return true;
    }

    /* DSR 6 reports the cursor as CSI row ; column R.  Do not accept
     * private/intermediate parameters or zero coordinates: those are either a
     * different control or a malformed reply and must remain available to the
     * embedding application as passthrough. */
    if (finalByte == (uint8_t)'R' &&
        RespParser_ParseNumbers(body, bodyLength, values, 2u, &valueCount) &&
        valueCount == 2u && values[0] > 0u && values[1] > 0u)
    {
        event->kind = RespEvent_CursorReport;
        event->a = values[0];
        event->b = values[1];
        return true;
    }

    return false;
}

static bool RespParser_HexValue(uint8_t byte, uint8_t *value)
{
    if (value == NULL)
    {
        return false;
    }

    if (byte >= (uint8_t)'0' && byte <= (uint8_t)'9')
    {
        *value = (uint8_t)(byte - (uint8_t)'0');
        return true;
    }

    if (byte >= (uint8_t)'A' && byte <= (uint8_t)'F')
    {
        *value = (uint8_t)(byte - (uint8_t)'A' + 10u);
        return true;
    }

    if (byte >= (uint8_t)'a' && byte <= (uint8_t)'f')
    {
        *value = (uint8_t)(byte - (uint8_t)'a' + 10u);
        return true;
    }

    return false;
}

static bool RespParser_DecodeHex(const uint8_t *data, size_t size,
                                 uint8_t *out, size_t capacity,
                                 size_t *outLength)
{
    size_t index;
    size_t length;

    if (data == NULL || out == NULL || outLength == NULL || size == 0u ||
        (size % 2u) != 0u)
    {
        return false;
    }

    length = size / 2u;

    if (length > capacity)
    {
        return false;
    }

    for (index = 0u; index < length; ++index)
    {
        uint8_t high;
        uint8_t low;

        if (!RespParser_HexValue(data[index * 2u], &high) ||
            !RespParser_HexValue(data[index * 2u + 1u], &low))
        {
            return false;
        }

        out[index] = (uint8_t)((high << 4u) | low);
    }

    *outLength = length;
    return true;
}

static bool RespParser_ParseDcs(const RespParser *parser, RespEvent *event)
{
    const uint8_t *body;
    size_t bodyLength;
    size_t separator;
    size_t nameLength;
    size_t valueLength;
    size_t decodedNameLength;
    size_t decodedValueLength = 0u;
    uint8_t scratch[RESP_PARSER_XTGETTCAP_SCRATCH_CAPACITY];

    if (parser->sequenceLength < 6u)
    {
        return false;
    }

    body = parser->sequence + 2u;
    bodyLength = parser->sequenceLength - 4u;

    /* XTGETTCAP replies are DCS 1+r <hex-name>=<hex-value> ST. */
    if (bodyLength < 5u || body[0] != (uint8_t)'1' ||
        body[1] != (uint8_t)'+' || body[2] != (uint8_t)'r')
    {
        return false;
    }

    for (separator = 3u; separator < bodyLength; ++separator)
    {
        if (body[separator] == (uint8_t)'=')
        {
            break;
        }
    }

    if (separator == 3u || separator >= bodyLength)
    {
        return false;
    }

    nameLength = separator - 3u;
    valueLength = bodyLength - separator - 1u;

    memset(event, 0, sizeof *event);

    if (!RespParser_DecodeHex(body + 3u, nameLength, scratch,
                              RESP_PARSER_XTGETTCAP_SCRATCH_CAPACITY - 1u,
                              &decodedNameLength) ||
        (valueLength != 0u &&
         !RespParser_DecodeHex(body + separator + 1u, valueLength,
                                scratch + decodedNameLength + 1u,
                                RESP_PARSER_XTGETTCAP_SCRATCH_CAPACITY -
                                    decodedNameLength - 1u,
                                &decodedValueLength)) ||
        decodedNameLength + 1u + decodedValueLength >
            RESP_PARSER_XTGETTCAP_SCRATCH_CAPACITY)
    {
        return false;
    }

    event->a = (uint32_t)decodedNameLength;
    event->b = (uint32_t)decodedValueLength;
    event->kind = RespEvent_Xtgettcap;
    return true;
}

static bool RespParser_ParseApc(const RespParser *parser, RespEvent *event)
{
    const uint8_t *body;
    size_t bodyLength;
    static const uint8_t k_prefix[] = {'G', 'i', '=', '3', '1', ';'};

    if (parser->sequenceLength < 6u)
    {
        return false;
    }

    body = parser->sequence + 2u;
    bodyLength = parser->sequenceLength - 4u;

    if (bodyLength < sizeof k_prefix ||
        memcmp(body, k_prefix, sizeof k_prefix) != 0)
    {
        return false;
    }

    memset(event, 0, sizeof *event);

    if (bodyLength == sizeof k_prefix + 2u &&
        body[sizeof k_prefix] == (uint8_t)'O' &&
        body[sizeof k_prefix + 1u] == (uint8_t)'K')
    {
        event->kind = RespEvent_KittyGraphics;
        return true;
    }

    if (bodyLength - sizeof k_prefix >= 2u &&
        body[sizeof k_prefix] == (uint8_t)'E')
    {
        size_t index;

        /* Kitty errors are E<UPPERCASE/DIGIT/_>... .  Do not consume an
         * arbitrary APC beginning with E: malformed terminal data must be
         * returned byte-for-byte. */
        for (index = sizeof k_prefix + 1u; index < bodyLength; ++index)
        {
            uint8_t byte = body[index];

            if (!((byte >= (uint8_t)'A' && byte <= (uint8_t)'Z') ||
                  (byte >= (uint8_t)'0' && byte <= (uint8_t)'9') ||
                  byte == (uint8_t)'_'))
            {
                return false;
            }
        }

        event->kind = RespEvent_KittyGraphicsError;
        return true;
    }

    return false;
}

static bool RespParser_CompleteString(RespParser *parser, RespEvent *event)
{
    if (parser->stringKind == RespParserString_Apc)
    {
        return RespParser_ParseApc(parser, event);
    }

    if (parser->stringKind == RespParserString_Dcs)
    {
        return RespParser_ParseDcs(parser, event);
    }

    return false;
}

static void RespParser_CompleteCsi(RespParser *parser)
{
    RespEvent event;

    if (RespParser_ParseCsi(parser, &event))
    {
        RespParser_QueueEvent(parser, &event);
    }
    else
    {
        RespParser_FlushSequence(parser);
    }

    RespParser_ResetSequence(parser);
}

static void RespParser_CompleteStringSequence(RespParser *parser)
{
    RespEvent event;

    if (RespParser_CompleteString(parser, &event))
    {
        RespParser_QueueEvent(parser, &event);
    }
    else
    {
        RespParser_FlushSequence(parser);
    }

    RespParser_ResetSequence(parser);
}

bool RespParser_Init(RespParser *parser)
{
    if (parser == NULL)
    {
        return false;
    }

    memset(parser, 0, sizeof *parser);
    parser->state = RespParserState_Ground;
    return true;
}

void RespParser_Destroy(RespParser *parser)
{
    if (parser == NULL)
    {
        return;
    }

    memset(parser, 0, sizeof *parser);
}

void RespParser_Feed(RespParser *parser, uint8_t byte)
{
    if (parser == NULL)
    {
        return;
    }

    switch (parser->state)
    {
    case RespParserState_Ground:
        if (byte == 0x1Bu)
        {
            RespParser_StartEscape(parser);
        }
        else
        {
            RespParser_QueuePassthrough(parser, byte);
        }
        break;

    case RespParserState_Escape:
        if (byte == 0x1Bu)
        {
            RespParser_RestartAtEscape(parser);
        }
        else if (byte == (uint8_t)'[')
        {
            if (RespParser_Append(parser, byte))
            {
                parser->state = RespParserState_Csi;
            }
        }
        else if (byte == (uint8_t)']')
        {
            if (RespParser_Append(parser, byte))
            {
                parser->state = RespParserState_Osc;
                parser->stringKind = RespParserString_Osc;
            }
        }
        else if (byte == (uint8_t)'P' || byte == (uint8_t)'_' ||
                 byte == (uint8_t)'^')
        {
            if (RespParser_Append(parser, byte))
            {
                parser->state = RespParserState_String;
                parser->stringKind = byte == (uint8_t)'P'
                                         ? RespParserString_Dcs
                                         : byte == (uint8_t)'_'
                                               ? RespParserString_Apc
                                               : RespParserString_None;
            }
        }
        else
        {
            if (RespParser_Append(parser, byte))
            {
                RespParser_FlushSequence(parser);
                RespParser_ResetSequence(parser);
            }
        }
        break;

    case RespParserState_Csi:
        if (byte == 0x1Bu)
        {
            RespParser_RestartAtEscape(parser);
        }
        else if (RespParser_Append(parser, byte))
        {
            if (byte >= 0x40u && byte <= 0x7Eu)
            {
                RespParser_CompleteCsi(parser);
            }
        }
        break;

    case RespParserState_Osc:
        if (byte == 0x1Bu)
        {
            if (RespParser_Append(parser, byte))
            {
                parser->state = RespParserState_StringEscape;
            }
        }
        else if (RespParser_Append(parser, byte) && byte == 0x07u)
        {
            RespParser_CompleteStringSequence(parser);
        }
        break;

    case RespParserState_String:
        if (byte == 0x1Bu)
        {
            if (RespParser_Append(parser, byte))
            {
                parser->state = RespParserState_StringEscape;
            }
        }
        else
        {
            (void)RespParser_Append(parser, byte);
        }
        break;

    case RespParserState_StringEscape:
        if (byte == 0x1Bu)
        {
            RespParser_RestartAtEscape(parser);
        }
        else if (RespParser_Append(parser, byte))
        {
            if (byte == (uint8_t)'\\')
            {
                RespParser_CompleteStringSequence(parser);
            }
            else
            {
                parser->state = RespParserState_String;
            }
        }
        break;

    default:
        RespParser_FlushSequence(parser);
        RespParser_ResetSequence(parser);
        RespParser_QueuePassthrough(parser, byte);
        break;
    }
}

void RespParser_Finish(RespParser *parser)
{
    if (parser == NULL)
    {
        return;
    }

    /* A stream may end between ESC and its final byte, or between the start
     * of a DCS/APC/OSC and ST.  Keeping those bytes in the parser would lose
     * an ordinary ESC keypress (and malformed terminal data) when Probe_End
     * resolves the session, so conservatively hand all of them back. */
    if (parser->sequenceLength > 0u)
    {
        RespParser_FlushSequence(parser);
        RespParser_ResetSequence(parser);
    }
}

bool RespParser_Poll(RespParser *parser, RespEvent *out)
{
    if (parser == NULL || out == NULL || parser->eventCount == 0u)
    {
        return false;
    }

    *out = parser->events[parser->eventHead];
    parser->eventHead = (parser->eventHead + 1u) % RESP_PARSER_EVENT_CAPACITY;
    parser->eventCount -= 1u;

    if (parser->eventCount == 0u)
    {
        parser->eventHead = 0u;
    }

    return true;
}

bool RespParser_Da1Seen(const RespParser *parser)
{
    return parser != NULL && parser->da1Seen;
}

const char *RespParser_Da1Text(const RespParser *parser)
{
    if (parser == NULL || !parser->da1Seen)
    {
        return NULL;
    }

    return parser->da1Text;
}
