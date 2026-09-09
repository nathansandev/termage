#include "base64.h"

#include <stdio.h>
#include <stdlib.h>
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

/* Minimal RFC 4648 decoder for round-trip verification only. */
static int Base64_DecodeRef(const uint8_t *in, size_t inSize, uint8_t **outData,
                            size_t *outSize)
{
    static const int8_t s_decode[256] = {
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
    size_t cap;
    uint8_t *buf;
    int pad = 0;

    if (outData == NULL || outSize == NULL)
    {
        return -1;
    }

    *outData = NULL;
    *outSize = 0;

    if (inSize == 0)
    {
        return 0;
    }

    if ((inSize % 4U) != 0U)
    {
        return -1;
    }

    cap = (inSize / 4U) * 3U;
    buf = malloc(cap == 0 ? 1 : cap);

    if (buf == NULL)
    {
        return -1;
    }

    for (i = 0; i < inSize; i += 4U)
    {
        int a = s_decode[in[i]];
        int b = s_decode[in[i + 1U]];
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
            c = s_decode[in[i + 2U]];
        }

        if (in[i + 3U] == (uint8_t)'=')
        {
            d = 0;
            pad = (pad == 0) ? 1 : pad;
        }
        else
        {
            d = s_decode[in[i + 3U]];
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

static int TestVector(const char *input, const char *expected)
{
    Buffer buffer;
    size_t inputLen = strlen(input);
    size_t expectedLen = strlen(expected);

    CHECK(Buffer_Init(&buffer, 0));
    CHECK(Base64_Encode(&buffer, (const uint8_t *)input, inputLen));
    CHECK(buffer.count == expectedLen);
    CHECK(memcmp(buffer.data, expected, expectedLen) == 0);
    Buffer_Destroy(&buffer);
    return 0;
}

static int TestEmpty(void)
{
    Buffer buffer;

    CHECK(Buffer_Init(&buffer, 0));
    CHECK(Base64_Encode(&buffer, NULL, 0));
    CHECK(buffer.count == 0);
    Buffer_Destroy(&buffer);
    return 0;
}

static int TestLargeRoundTrip(void)
{
    const size_t kSize = 1024U * 1024U;
    uint8_t *src = NULL;
    uint8_t *decoded = NULL;
    size_t decodedSize = 0;
    Buffer buffer;
    size_t i;

    src = malloc(kSize);
    CHECK(src != NULL);

    for (i = 0; i < kSize; ++i)
    {
        src[i] = (uint8_t)(i & 0xFFU);
    }

    CHECK(Buffer_Init(&buffer, 0));
    CHECK(Base64_Encode(&buffer, src, kSize));
    CHECK(buffer.count == ((kSize + 2U) / 3U) * 4U);
    CHECK(Base64_DecodeRef(buffer.data, buffer.count, &decoded, &decodedSize) ==
          0);
    CHECK(decodedSize == kSize);
    CHECK(memcmp(decoded, src, kSize) == 0);

    free(decoded);
    Buffer_Destroy(&buffer);
    free(src);
    return 0;
}

static int TestNullDataNonzero(void)
{
    Buffer buffer;

    CHECK(Buffer_Init(&buffer, 0));
    CHECK(!Base64_Encode(&buffer, NULL, 4));
    Buffer_Destroy(&buffer);
    return 0;
}

int main(void)
{
    if (TestEmpty() != 0)
    {
        return 1;
    }

    if (TestVector("f", "Zg==") != 0)
    {
        return 1;
    }

    if (TestVector("fo", "Zm8=") != 0)
    {
        return 1;
    }

    if (TestVector("foo", "Zm9v") != 0)
    {
        return 1;
    }

    if (TestVector("foob", "Zm9vYg==") != 0)
    {
        return 1;
    }

    if (TestVector("fooba", "Zm9vYmE=") != 0)
    {
        return 1;
    }

    if (TestVector("foobar", "Zm9vYmFy") != 0)
    {
        return 1;
    }

    if (TestNullDataNonzero() != 0)
    {
        return 1;
    }

    if (TestLargeRoundTrip() != 0)
    {
        return 1;
    }

    return 0;
}
