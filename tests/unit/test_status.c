#include "termage.h"

#include <stdio.h>
#include <string.h>

#define CHECK(cond)                                                            \
    do                                                                         \
    {                                                                          \
        if (!(cond))                                                           \
        {                                                                      \
            fprintf(stderr, "FAIL: %s:%d: %s\n", __FILE__, __LINE__, #cond);   \
            return 1;                                                          \
        }                                                                      \
    } while (0)

int main(void)
{
    static const termage_status statuses[] = {
        TERMAGE_STATUS_OK,
        TERMAGE_STATUS_INVALID_ARGUMENT,
        TERMAGE_STATUS_OUT_OF_MEMORY,
        TERMAGE_STATUS_IO,
        TERMAGE_STATUS_TIMEOUT,
        TERMAGE_STATUS_UNSUPPORTED,
        TERMAGE_STATUS_DECODE,
        TERMAGE_STATUS_ENCODE,
        TERMAGE_STATUS_PROTOCOL
    };
    const char *strings[sizeof statuses / sizeof statuses[0]];
    size_t i;
    size_t j;

    CHECK(strcmp(termage_version(), "0.1.0") == 0);
    CHECK(strcmp(termage_version(), TERMAGE_VERSION_STRING) == 0);

    for (i = 0; i < sizeof statuses / sizeof statuses[0]; ++i)
    {
        strings[i] = termage_status_string(statuses[i]);
        CHECK(strings[i] != NULL);
        CHECK(strings[i][0] != '\0');
    }

    for (i = 0; i < sizeof statuses / sizeof statuses[0]; ++i)
    {
        for (j = i + 1; j < sizeof statuses / sizeof statuses[0]; ++j)
        {
            CHECK(strcmp(strings[i], strings[j]) != 0);
        }
    }

    CHECK(strcmp(termage_status_string((termage_status)999), "unknown") == 0);

    return 0;
}
