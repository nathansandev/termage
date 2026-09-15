#ifndef TERMAGE_EXIF_H
#define TERMAGE_EXIF_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "termage.h"

#ifdef __cplusplus
extern "C"
{
#endif

/* Returns the first valid EXIF orientation (1..8), or 1 when the JPEG has no
 * usable EXIF orientation. Malformed/foreign metadata is deliberately a
 * no-op; it must never make an otherwise decodable JPEG fail. */
int Exif_ReadJpegOrientation(const uint8_t *data, size_t size);

/* TERMAGE_EXIF=off disables orientation. Unset and invalid values leave it
 * enabled; only an explicit case-insensitive "off" turns it off. */
bool Exif_IsEnabled(void);

/* Creates an oriented RGBA8 copy for orientations 2..8. For orientation 1,
 * *outPixels is NULL and the input remains owned by the caller. The caller
 * owns a non-NULL output and releases it with free(). */
termage_status Exif_TransformRgba(const uint8_t *pixels, uint32_t width,
                                  uint32_t height, int orientation,
                                  uint8_t **outPixels, uint32_t *outWidth,
                                  uint32_t *outHeight);

#ifdef __cplusplus
}
#endif

#endif /* TERMAGE_EXIF_H */
