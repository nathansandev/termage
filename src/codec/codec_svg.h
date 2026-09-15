#ifndef TERMAGE_CODEC_SVG_H
#define TERMAGE_CODEC_SVG_H

/* Optional static-SVG front end. The implementation is always compiled, but
 * the default build contains only the UNSUPPORTED stub. The enabled
 * implementation keeps all librsvg/cairo/GLib declarations private to
 * src/codec/svg.c and loads those libraries at runtime. */

#include "codec.h"

#ifdef __cplusplus
extern "C"
{
#endif

termage_status Svg_Decode(Context *context, const uint8_t *data, size_t size,
                          Image **out);

/* Called by Context_Deinit. Safe for a NULL slot and for a partially loaded
 * runtime. It releases only the Context-owned snapshot; librsvg/cairo/gobject
 * handles are deliberately pinned until process exit because librsvg's
 * Rust-backed GObject registration cannot be safely reinitialized. */
void Svg_Runtime_Destroy(SvgRuntime *runtime);

/* Pure, allocation-free conversion seam used by the SVG tests. Cairo's
 * FORMAT_ARGB32 pixels are native-endian 0xAARRGGBB words and premultiplied;
 * the output is tightly packed straight RGBA8. */
bool Svg_ConvertArgb32ToRgba(const uint8_t *source, uint32_t sourceStride,
                             uint8_t *destination, uint32_t width,
                             uint32_t height);

#ifdef __cplusplus
}
#endif

#endif /* TERMAGE_CODEC_SVG_H */
