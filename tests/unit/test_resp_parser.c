#include "detect/resp_parser.h"

#include <stdio.h>
#include <string.h>

#define CHECK(cond)                                                            \
    do                                                                         \
    {                                                                          \
        if (!(cond))                                                           \
        {                                                                      \
            fprintf(stderr, "FAIL: %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            return 1;                                                          \
        }                                                                      \
    } while (0)

static int FeedAndGet(const uint8_t *data, size_t size, RespEvent *event)
{
    RespParser parser;

    CHECK(RespParser_Init(&parser));

    for (size_t index = 0; index < size; ++index)
    {
        RespParser_Feed(&parser, data[index]);
    }

    CHECK(RespParser_Poll(&parser, event));
    RespParser_Destroy(&parser);
    return 0;
}

static int TestStructuredEvents(void)
{
    static const uint8_t da1[] = "\x1b[?62;4;9;15c";
    static const uint8_t kitty[] = "\x1b_Gi=31;OK\x1b\\";
    static const uint8_t cell[] = "\x1b[6;28;14t";
    static const uint8_t grid[] = "\x1b[8;45;140t";
    static const uint8_t window[] = "\x1b[4;600;800t";
    static const uint8_t cursor[] = "\x1b[12;34R";
    static const uint8_t xtgettcap[] =
        "\x1bP1+r544E=787465726D\x1b\\";
    static const uint8_t kittyError[] = "\x1b_Gi=31;ENOENT\x1b\\";
    RespEvent event;

    CHECK(FeedAndGet(da1, sizeof da1 - 1u, &event) == 0);
    CHECK(event.kind == RespEvent_Da1);
    CHECK(event.sixel == 1);
    CHECK(event.a == 62u);
    CHECK((event.b & (1u << 4)) != 0u);

    CHECK(FeedAndGet(kitty, sizeof kitty - 1u, &event) == 0);
    CHECK(event.kind == RespEvent_KittyGraphics);

    CHECK(FeedAndGet(cell, sizeof cell - 1u, &event) == 0);
    CHECK(event.kind == RespEvent_CellSize);
    CHECK(event.a == 28u);
    CHECK(event.b == 14u);

    CHECK(FeedAndGet(grid, sizeof grid - 1u, &event) == 0);
    CHECK(event.kind == RespEvent_GridSize);
    CHECK(event.a == 45u);
    CHECK(event.b == 140u);

    CHECK(FeedAndGet(window, sizeof window - 1u, &event) == 0);
    CHECK(event.kind == RespEvent_WindowPx);
    CHECK(event.a == 600u);
    CHECK(event.b == 800u);

    CHECK(FeedAndGet(cursor, sizeof cursor - 1u, &event) == 0);
    CHECK(event.kind == RespEvent_CursorReport);
    CHECK(event.a == 12u);
    CHECK(event.b == 34u);

    CHECK(FeedAndGet(xtgettcap, sizeof xtgettcap - 1u, &event) == 0);
    CHECK(event.kind == RespEvent_Xtgettcap);
    CHECK(event.a == 2u);
    CHECK(event.b == 5u);

    CHECK(FeedAndGet(kittyError, sizeof kittyError - 1u, &event) == 0);
    CHECK(event.kind == RespEvent_KittyGraphicsError);
    return 0;
}

static int TestMalformedReportsRemainPassthrough(void)
{
    static const uint8_t malformed[] = "\x1b[0;34R";
    static const uint8_t malformedXtgettcap[] =
        "\x1bP1+r544E=7874657\x1b\\";
    static const uint8_t malformedKitty[] = "\x1b_Gi=31;E?\x1b\\";
    static const uint8_t malformedPrivateCursor[] = "\x1b[?12;34R";
    static const uint8_t malformedIntermediateCursor[] = "\x1b[12;34 R";
    const uint8_t *cases[] = {malformed, malformedXtgettcap, malformedKitty,
                              malformedPrivateCursor,
                              malformedIntermediateCursor};
    const size_t sizes[] = {sizeof malformed - 1u,
                            sizeof malformedXtgettcap - 1u,
                            sizeof malformedKitty - 1u,
                            sizeof malformedPrivateCursor - 1u,
                            sizeof malformedIntermediateCursor - 1u};
    RespParser parser;
    RespEvent event;
    size_t caseIndex;

    CHECK(RespParser_Init(&parser));

    for (caseIndex = 0u; caseIndex < sizeof cases / sizeof cases[0];
         ++caseIndex)
    {
        size_t index;

        for (index = 0u; index < sizes[caseIndex]; ++index)
        {
            RespParser_Feed(&parser, cases[caseIndex][index]);
        }

        for (index = 0u; index < sizes[caseIndex]; ++index)
        {
            CHECK(RespParser_Poll(&parser, &event));
            CHECK(event.kind == RespEvent_Passthrough);
            CHECK(event.byte == cases[caseIndex][index]);
        }
        CHECK(!RespParser_Poll(&parser, &event));
    }

    RespParser_Destroy(&parser);
    return 0;
}

static int TestFinishPreservesPartialInput(void)
{
    static const uint8_t partial[] = "\x1bP1+r544E=787465";
    RespParser parser;
    RespEvent event;
    size_t index;

    CHECK(RespParser_Init(&parser));
    for (index = 0u; index < sizeof partial - 1u; ++index)
    {
        RespParser_Feed(&parser, partial[index]);
    }
    CHECK(!RespParser_Poll(&parser, &event));

    RespParser_Finish(&parser);
    for (index = 0u; index < sizeof partial - 1u; ++index)
    {
        CHECK(RespParser_Poll(&parser, &event));
        CHECK(event.kind == RespEvent_Passthrough);
        CHECK(event.byte == partial[index]);
    }
    CHECK(!RespParser_Poll(&parser, &event));
    RespParser_Destroy(&parser);
    return 0;
}

static int TestChunkingAndPassthrough(void)
{
    static const uint8_t da1[] = "\x1b[?4;62c";
    static const uint8_t nonDa1[] = "\x1b[xc";
    static const uint8_t withBel[] = "\x1b_Gi=31;OK\x07";
    static const uint8_t st[] = "\x1b\\";
    static const uint8_t keystrokes[] = {'a', '\n', 'x'};
    RespParser parser;
    RespEvent event;
    size_t index;
    int kittyGraphicsEvents;

    CHECK(RespParser_Init(&parser));

    for (index = 0; index < sizeof da1 - 1u; ++index)
    {
        RespParser_Feed(&parser, da1[index]);
        if (index + 1u < sizeof da1 - 1u)
        {
            CHECK(!RespParser_Poll(&parser, &event));
        }
    }

    CHECK(RespParser_Poll(&parser, &event));
    CHECK(event.kind == RespEvent_Da1);
    CHECK(event.sixel == 1);
    CHECK(event.a == 62u);
    CHECK(RespParser_Da1Seen(&parser));
    CHECK(strcmp(RespParser_Da1Text(&parser), "?4;62") == 0);

    for (index = 0; index < sizeof nonDa1 - 1u; ++index)
    {
        RespParser_Feed(&parser, nonDa1[index]);
    }

    for (index = 0; index < sizeof nonDa1 - 1u; ++index)
    {
        CHECK(RespParser_Poll(&parser, &event));
        CHECK(event.kind == RespEvent_Passthrough);
        CHECK(event.byte == nonDa1[index]);
    }
    CHECK(!RespParser_Poll(&parser, &event));

    for (index = 0; index < sizeof withBel - 1u; ++index)
    {
        RespParser_Feed(&parser, withBel[index]);
    }
    CHECK(!RespParser_Poll(&parser, &event));

    for (index = 0; index < sizeof st - 1u; ++index)
    {
        RespParser_Feed(&parser, st[index]);
    }

    kittyGraphicsEvents = 0;
    while (RespParser_Poll(&parser, &event))
    {
        if (event.kind == RespEvent_KittyGraphics)
        {
            kittyGraphicsEvents += 1;
        }
    }
    CHECK(kittyGraphicsEvents == 0);

    RespParser_Destroy(&parser);

    CHECK(RespParser_Init(&parser));
    for (index = 0; index < 3u; ++index)
    {
        RespParser_Feed(&parser, keystrokes[index]);
    }
    for (index = 0; index < 3u; ++index)
    {
        CHECK(RespParser_Poll(&parser, &event));
        CHECK(event.kind == RespEvent_Passthrough);
        CHECK(event.byte == keystrokes[index]);
    }
    CHECK(!RespParser_Poll(&parser, &event));
    RespParser_Destroy(&parser);
    return 0;
}

static int TestSequenceCap(void)
{
    static uint8_t oversized[RESP_PARSER_SEQUENCE_CAPACITY + 1u];
    RespParser parser;
    RespEvent event;
    size_t index;

    oversized[0] = 0x1Bu;
    oversized[1] = (uint8_t)'_';
    for (index = 2u; index < sizeof oversized; ++index)
    {
        oversized[index] = (uint8_t)'A';
    }

    CHECK(RespParser_Init(&parser));
    for (index = 0; index < RESP_PARSER_SEQUENCE_CAPACITY; ++index)
    {
        RespParser_Feed(&parser, oversized[index]);
    }
    CHECK(!RespParser_Poll(&parser, &event));

    RespParser_Feed(&parser, oversized[RESP_PARSER_SEQUENCE_CAPACITY]);

    for (index = 0; index < sizeof oversized; ++index)
    {
        CHECK(RespParser_Poll(&parser, &event));
        CHECK(event.kind == RespEvent_Passthrough);
        CHECK(event.byte == oversized[index]);
    }
    CHECK(!RespParser_Poll(&parser, &event));
    RespParser_Destroy(&parser);
    return 0;
}

int main(void)
{
    CHECK(TestStructuredEvents() == 0);
    CHECK(TestMalformedReportsRemainPassthrough() == 0);
    CHECK(TestFinishPreservesPartialInput() == 0);
    CHECK(TestChunkingAndPassthrough() == 0);
    CHECK(TestSequenceCap() == 0);
    return 0;
}
