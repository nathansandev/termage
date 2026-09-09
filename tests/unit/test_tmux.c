#include "core/core.h"
#include "passthrough/tmux.h"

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

static int CheckWrapped(const uint8_t *input, size_t inputSize,
                        const uint8_t *expected, size_t expectedSize)
{
    Buffer raw;
    Buffer output;

    CHECK(Buffer_Init(&raw, 0));
    CHECK(Buffer_Init(&output, 0));
    CHECK(Buffer_Append(&raw, input, inputSize));
    CHECK(Tmux_Wrap(&output, &raw) == TERMAGE_STATUS_OK);
    CHECK(output.count == expectedSize);
    CHECK(memcmp(output.data, expected, expectedSize) == 0);
    Buffer_Destroy(&output);
    Buffer_Destroy(&raw);
    return 0;
}

int main(void)
{
    static const uint8_t clear[] = "\x1b[2J";
    static const uint8_t clearExpected[] = "\x1bPtmux;\x1b\x1b[2J\x1b\\";
    static const uint8_t hello[] = "hello";
    static const uint8_t kitty[] = "\x1b_Gi=31;OK\x1b\\";
    static const uint8_t kittyExpected[] =
        "\x1bPtmux;\x1b\x1b_Gi=31;OK\x1b\x1b\\\x1b\\";
    static const uint8_t partial[] = "\x1b[";
    char *tmuxEnv[] = {(char *)"TMUX=/tmp/tmux", NULL};
    char *emptyEnv[] = {NULL};
    Buffer raw;
    Buffer output;

    CHECK(CheckWrapped(clear, sizeof clear - 1u, clearExpected,
                       sizeof clearExpected - 1u) == 0);
    CHECK(CheckWrapped(hello, sizeof hello - 1u, hello, sizeof hello - 1u) ==
          0);
    CHECK(CheckWrapped(kitty, sizeof kitty - 1u, kittyExpected,
                       sizeof kittyExpected - 1u) == 0);
    CHECK(Tmux_Detect(tmuxEnv) == 1);
    CHECK(Tmux_Detect(emptyEnv) == 0);

    CHECK(Buffer_Init(&raw, 0));
    CHECK(Buffer_Init(&output, 0));
    CHECK(Buffer_Append(&raw, partial, sizeof partial - 1u));
    CHECK(Tmux_Wrap(&output, &raw) == TERMAGE_STATUS_OK);
    CHECK(output.count == sizeof partial - 1u);
    CHECK(memcmp(output.data, partial, output.count) == 0);
    Buffer_Destroy(&output);
    Buffer_Destroy(&raw);
    return 0;
}
