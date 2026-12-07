#include "base64.h"

/* RFC 4648 base64 encoder (no line breaks). Appends to out. */

static const char s_base64Alphabet[65] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

bool Base64_Encode(Buffer *out, const uint8_t *data, size_t size)
{
    size_t index;
    size_t fullGroups;
    size_t remainder;
    size_t encodedSize;

    if (out == NULL)
    {
        return false;
    }

    if (size > 0 && data == NULL)
    {
        return false;
    }

    if (size == 0)
    {
        return true;
    }

    /* 3 input bytes → 4 output chars; remainder padded to a full quartet. */
    fullGroups = size / 3U;
    remainder = size % 3U;
    encodedSize = fullGroups * 4U;

    if (remainder != 0U)
    {
        encodedSize += 4U;
    }

    if (!Buffer_Reserve(out, encodedSize))
    {
        return false;
    }

    for (index = 0; index + 2U < size; index += 3U)
    {
        uint32_t triple;
        char quartet[4];

        triple = ((uint32_t)data[index] << 16U) |
                 ((uint32_t)data[index + 1U] << 8U) |
                 (uint32_t)data[index + 2U];

        quartet[0] = s_base64Alphabet[(triple >> 18U) & 0x3FU];
        quartet[1] = s_base64Alphabet[(triple >> 12U) & 0x3FU];
        quartet[2] = s_base64Alphabet[(triple >> 6U) & 0x3FU];
        quartet[3] = s_base64Alphabet[triple & 0x3FU];

        if (!Buffer_Append(out, quartet, 4U))
        {
            return false;
        }
    }

    if (remainder == 1U)
    {
        uint32_t triple;
        char quartet[4];

        triple = (uint32_t)data[index] << 16U;

        quartet[0] = s_base64Alphabet[(triple >> 18U) & 0x3FU];
        quartet[1] = s_base64Alphabet[(triple >> 12U) & 0x3FU];
        quartet[2] = '=';
        quartet[3] = '=';

        if (!Buffer_Append(out, quartet, 4U))
        {
            return false;
        }
    }
    else if (remainder == 2U)
    {
        uint32_t triple;
        char quartet[4];

        triple = ((uint32_t)data[index] << 16U) |
                 ((uint32_t)data[index + 1U] << 8U);

        quartet[0] = s_base64Alphabet[(triple >> 18U) & 0x3FU];
        quartet[1] = s_base64Alphabet[(triple >> 12U) & 0x3FU];
        quartet[2] = s_base64Alphabet[(triple >> 6U) & 0x3FU];
        quartet[3] = '=';

        if (!Buffer_Append(out, quartet, 4U))
        {
            return false;
        }
    }

    return true;
}
