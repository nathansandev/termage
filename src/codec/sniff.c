#include "codec.h"

/* Magic-byte sniffing for the primary load API.
 * Never reads past `size` bytes; returns ImageFormat_Unknown when the
 * buffer is empty, NULL, or matches no known signature. */

ImageFormat Codec_Sniff(const uint8_t *data, size_t size)
{
    static const uint8_t k_pngMagic[] = {0x89, 0x50, 0x4E, 0x47,
                                         0x0D, 0x0A, 0x1A, 0x0A};
    static const uint8_t k_jpegMagic[] = {0xFF, 0xD8, 0xFF};
    static const uint8_t k_qoiMagic[] = {'q', 'o', 'i', 'f'};
    static const uint8_t k_gif87Magic[] = {'G', 'I', 'F', '8', '7', 'a'};
    static const uint8_t k_gif89Magic[] = {'G', 'I', 'F', '8', '9', 'a'};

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

    /* RIFF container: "RIFF" + 4-byte chunk size + "WEBP". */
    if (size >= 12u && memcmp(data, "RIFF", 4u) == 0 &&
        memcmp(data + 8u, "WEBP", 4u) == 0)
    {
        return ImageFormat_Webp;
    }

    if (size >= sizeof k_qoiMagic &&
        memcmp(data, k_qoiMagic, sizeof k_qoiMagic) == 0)
    {
        return ImageFormat_Qoi;
    }

    if ((size >= sizeof k_gif87Magic &&
         memcmp(data, k_gif87Magic, sizeof k_gif87Magic) == 0) ||
        (size >= sizeof k_gif89Magic &&
         memcmp(data, k_gif89Magic, sizeof k_gif89Magic) == 0))
    {
        return ImageFormat_Gif;
    }

    return ImageFormat_Unknown;
}
