#include "codec.h"

/* Magic-byte sniffing for the primary load API.
 * Never reads past `size` bytes; returns ImageFormat_Unknown when the
 * buffer is empty, NULL, or matches no known signature. The public loader
 * maps that internal result to TERMAGE_STATUS_DECODE. */

static uint32_t Sniff_ReadLe32(const uint8_t *data)
{
    return (uint32_t)data[0] | ((uint32_t)data[1] << 8U) |
           ((uint32_t)data[2] << 16U) | ((uint32_t)data[3] << 24U);
}

static bool Sniff_IsXmlSpace(uint8_t byte)
{
    return byte == (uint8_t)' ' || byte == (uint8_t)'\t' ||
           byte == (uint8_t)'\r' || byte == (uint8_t)'\n';
}

static void Sniff_SkipXmlSpace(const uint8_t *data, size_t end,
                               size_t *position)
{
    while (*position < end && Sniff_IsXmlSpace(data[*position]))
    {
        *position += 1U;
    }
}

static bool Sniff_SkipXmlToken(const uint8_t *data, size_t end,
                               size_t *position, const char *terminator,
                               size_t terminatorSize)
{
    size_t index;

    if (*position >= end || end - *position < terminatorSize)
    {
        return false;
    }

    for (index = *position; index + terminatorSize <= end; ++index)
    {
        if (memcmp(data + index, terminator, terminatorSize) == 0)
        {
            *position = index + terminatorSize;
            return true;
        }
    }

    return false;
}

static bool Sniff_SkipDoctype(const uint8_t *data, size_t end,
                              size_t *position)
{
    unsigned int subsetDepth = 0U;
    uint8_t quote = 0U;

    while (*position < end)
    {
        uint8_t byte = data[*position];

        if (quote != 0U)
        {
            *position += 1U;

            if (byte == quote)
            {
                quote = 0U;
            }

            continue;
        }

        if (byte == (uint8_t)'\'' || byte == (uint8_t)'"')
        {
            quote = byte;
        }
        else if (byte == (uint8_t)'[')
        {
            subsetDepth += 1U;
        }
        else if (byte == (uint8_t)']' && subsetDepth > 0U)
        {
            subsetDepth -= 1U;
        }
        else if (byte == (uint8_t)'>' && subsetDepth == 0U)
        {
            *position += 1U;
            return true;
        }

        *position += 1U;
    }

    return false;
}

static bool Sniff_IsSvg(const uint8_t *data, size_t size)
{
    size_t end = size < 1024U ? size : 1024U;
    size_t position = 0U;

    if (data == NULL || end == 0U)
    {
        return false;
    }

    /* XML's UTF-8 signature is allowed before any whitespace or declaration. */
    if (end - position >= 3U && data[0] == 0xEFu && data[1] == 0xBBu &&
        data[2] == 0xBFu)
    {
        position = 3U;
    }

    for (;;)
    {
        Sniff_SkipXmlSpace(data, end, &position);

        if (position >= end || data[position] != (uint8_t)'<')
        {
            return false;
        }

        if (end - position >= 4U &&
            memcmp(data + position, "<!--", 4U) == 0)
        {
            position += 4U;

            if (!Sniff_SkipXmlToken(data, end, &position, "-->", 3U))
            {
                return false;
            }

            continue;
        }

        if (end - position >= 2U &&
            memcmp(data + position, "<?", 2U) == 0)
        {
            position += 2U;

            if (!Sniff_SkipXmlToken(data, end, &position, "?>", 2U))
            {
                return false;
            }

            continue;
        }

        /* A doctype is a valid XML prologue. This is deliberately only a
         * bounded sniff; librsvg remains responsible for validating the
         * complete declaration and SVG document. */
        if (end - position >= 9U &&
            memcmp(data + position, "<!DOCTYPE", 9U) == 0)
        {
            position += 9U;

            if (!Sniff_SkipDoctype(data, end, &position))
            {
                return false;
            }

            continue;
        }

        if (end - position >= 4U &&
            memcmp(data + position, "<svg", 4U) == 0)
        {
            size_t after = position + 4U;

            return after == end || Sniff_IsXmlSpace(data[after]) ||
                   data[after] == (uint8_t)'>' ||
                   data[after] == (uint8_t)'/';
        }

        return false;
    }
}

ImageFormat Codec_Sniff(const uint8_t *data, size_t size)
{
    static const uint8_t k_pngMagic[] = {0x89, 0x50, 0x4E, 0x47,
                                         0x0D, 0x0A, 0x1A, 0x0A};
    static const uint8_t k_jpegMagic[] = {0xFF, 0xD8, 0xFF};
    static const uint8_t k_qoiMagic[] = {'q', 'o', 'i', 'f'};
    static const uint8_t k_gifMagic[] = {'G', 'I', 'F', '8'};

    if (data == NULL || size == 0u)
    {
        return ImageFormat_Unknown;
    }

    if (size >= sizeof k_pngMagic &&
        memcmp(data, k_pngMagic, sizeof k_pngMagic) == 0)
    {
        return ImageFormat_Png;
    }

    if (size >= sizeof k_jpegMagic &&
        memcmp(data, k_jpegMagic, sizeof k_jpegMagic) == 0)
    {
        return ImageFormat_Jpeg;
    }

    /* RIFF container: "RIFF" + little-endian size + "WEBP". The RIFF
     * size includes the four-byte form type at offset 8. Do not classify a
     * buffer whose declared container extends beyond the supplied bytes: it
     * is a truncated/invalid container, not a WebP candidate. Trailing bytes
     * after the declared RIFF container are tolerated for stream callers. */
    if (size >= 12u && memcmp(data, "RIFF", 4u) == 0 &&
        memcmp(data + 8u, "WEBP", 4u) == 0)
    {
        uint32_t riffSize = Sniff_ReadLe32(data + 4u);

        if (riffSize >= 4u &&
            (uint64_t)riffSize <= (uint64_t)size - 8u)
        {
            return ImageFormat_Webp;
        }
    }

    if (size >= sizeof k_qoiMagic &&
        memcmp(data, k_qoiMagic, sizeof k_qoiMagic) == 0)
    {
        return ImageFormat_Qoi;
    }

    if (size >= sizeof k_gifMagic &&
        memcmp(data, k_gifMagic, sizeof k_gifMagic) == 0)
    {
        return ImageFormat_Gif;
    }

    if (Sniff_IsSvg(data, size))
    {
        return ImageFormat_Svg;
    }

    return ImageFormat_Unknown;
}
