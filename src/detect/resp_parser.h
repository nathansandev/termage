#ifndef TERMAGE_RESP_PARSER_H
#define TERMAGE_RESP_PARSER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

#define RESP_PARSER_SEQUENCE_CAPACITY 4096u
#define RESP_PARSER_EVENT_CAPACITY 16384u
#define RESP_PARSER_XTGETTCAP_SCRATCH_CAPACITY 256u

typedef enum RespEventKind
{
    RespEvent_None = 0,
    RespEvent_Da1,
    RespEvent_KittyGraphics,
    RespEvent_CellSize,
    RespEvent_GridSize,
    RespEvent_WindowPx,
    RespEvent_Passthrough,
    RespEvent_Xtgettcap,
    RespEvent_CursorReport,
    RespEvent_KittyGraphicsError
} RespEventKind;

typedef struct RespEvent
{
    RespEventKind kind;
    int sixel;
    uint32_t a;
    uint32_t b;
    uint8_t byte;
} RespEvent;

typedef enum RespParserState
{
    RespParserState_Ground = 0,
    RespParserState_Escape,
    RespParserState_Csi,
    RespParserState_Osc,
    RespParserState_String,
    RespParserState_StringEscape
} RespParserState;

typedef enum RespParserStringKind
{
    RespParserString_None = 0,
    RespParserString_Osc,
    RespParserString_Dcs,
    RespParserString_Apc
} RespParserStringKind;

typedef struct RespParser
{
    RespParserState state;
    RespParserStringKind stringKind;
    uint8_t sequence[RESP_PARSER_SEQUENCE_CAPACITY];
    size_t sequenceLength;
    RespEvent events[RESP_PARSER_EVENT_CAPACITY];
    size_t eventHead;
    size_t eventCount;
    bool da1Seen;
    char da1Text[RESP_PARSER_SEQUENCE_CAPACITY + 1u];
    size_t da1TextLength;
} RespParser;

bool RespParser_Init(RespParser *parser);
void RespParser_Destroy(RespParser *parser);
void RespParser_Feed(RespParser *parser, uint8_t byte);
/* Finish the current input stream.  A partial escape/string is not a
 * capability reply and is emitted as passthrough bytes.  This is required
 * when a host-owned event loop stops feeding at a deadline. */
void RespParser_Finish(RespParser *parser);
bool RespParser_Poll(RespParser *parser, RespEvent *out);

bool RespParser_Da1Seen(const RespParser *parser);
const char *RespParser_Da1Text(const RespParser *parser);

#ifdef __cplusplus
}
#endif

#endif /* TERMAGE_RESP_PARSER_H */
