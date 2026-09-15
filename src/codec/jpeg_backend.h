#ifndef TERMAGE_JPEG_BACKEND_H
#define TERMAGE_JPEG_BACKEND_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

/* Internal JPEG backend seam. The public decoder owns the policy (limits,
 * EXIF orientation, and Image construction); these functions only provide a
 * common RGBA8 implementation for stb_image or system libjpeg. */
int Jpeg_Backend_GetInfo(const uint8_t *data, size_t size, int *width,
                         int *height);
uint8_t *Jpeg_Backend_LoadRgba(const uint8_t *data, size_t size, int *width,
                               int *height);
void Jpeg_Backend_Free(void *pixels);
const char *Jpeg_Backend_Name(void);

#ifdef __cplusplus
}
#endif

#endif /* TERMAGE_JPEG_BACKEND_H */
