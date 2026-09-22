#include "core.h"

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
    Buffer buffer;
    size_t i;
    const char *hello = "hello";
    uint8_t one = 0xAB;

    /* destroy-after-failed-init safety */
    CHECK(Buffer_Init(NULL, 16) == false);
    Buffer_Destroy(NULL);

    memset(&buffer, 0x5A, sizeof buffer);
    CHECK(Buffer_Init(&buffer, 0) == true);
    CHECK(buffer.data == NULL);
    CHECK(buffer.capacity == 0);
    CHECK(buffer.count == 0);
    Buffer_Destroy(&buffer);
    CHECK(buffer.data == NULL);

    /* append growth: 1 MiB in 1-byte chunks */
    CHECK(Buffer_Init(&buffer, 0) == true);
    for (i = 0; i < (1024u * 1024u); ++i)
    {
        CHECK(Buffer_AppendByte(&buffer, (uint8_t)(i & 0xFFu)) == true);
    }
    CHECK(buffer.count == 1024u * 1024u);
    CHECK(buffer.data[0] == 0);
    CHECK(buffer.data[255] == 255);
    CHECK(buffer.data[256] == 0);
    CHECK(buffer.data[(1024u * 1024u) - 1u] == 0xFF);
    Buffer_Destroy(&buffer);

    /* reserve overflow guard */
    CHECK(Buffer_Init(&buffer, 8) == true);
    CHECK(Buffer_AppendByte(&buffer, one) == true);
    CHECK(Buffer_Reserve(&buffer, SIZE_MAX) == false);
    CHECK(buffer.count == 1);
    Buffer_Destroy(&buffer);

    CHECK(Buffer_InitLimited(&buffer, 4U, 8U) == true);
    CHECK(Buffer_Append(&buffer, "12345678", 8U) == true);
    CHECK(Buffer_AppendByte(&buffer, one) == false);
    CHECK(buffer.count == 8U);
    CHECK(Buffer_SetLimit(&buffer, 4U) == false);
    Buffer_Destroy(&buffer);

    /* AppendU32 / AppendCString */
    CHECK(Buffer_Init(&buffer, 0) == true);
    CHECK(Buffer_AppendCString(&buffer, hello) == true);
    CHECK(Buffer_AppendU32(&buffer, 42u) == true);
    CHECK(buffer.count == 5u + 2u);
    CHECK(memcmp(buffer.data, "hello42", 7) == 0);
    CHECK(Buffer_AppendCString(&buffer, NULL) == false);
    Buffer_Clear(&buffer);
    CHECK(buffer.count == 0);
    Buffer_Destroy(&buffer);

    return 0;
}
