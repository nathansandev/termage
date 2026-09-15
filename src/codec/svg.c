#include "codec_svg.h"

#include <math.h>
#include <stdlib.h>

#if defined(TERMAGE_CODEC_SVG) && TERMAGE_CODEC_SVG
#include <dlfcn.h>
#include <pthread.h>
#endif

/* Cairo stores FORMAT_ARGB32 as a native-endian 0xAARRGGBB word. On the
 * little-endian systems supported by termage that is the BGRA byte order; the
 * word extraction below also remains correct on big-endian systems. Cairo's
 * color channels are premultiplied by alpha. */
static uint8_t Svg_Unpremultiply(uint32_t component, uint32_t alpha)
{
    uint32_t value;

    if (alpha == 0U)
    {
        return 0U;
    }

    if (alpha == 255U)
    {
        return (uint8_t)component;
    }

    /* Round to nearest rather than truncating. The product is at most
     * 255*255, so this arithmetic is exact in uint32_t. Clamp defensively for
     * a malformed/non-Cairo source word whose channel exceeds alpha. */
    value = (component * 255U + alpha / 2U) / alpha;

    return (uint8_t)(value > 255U ? 255U : value);
}

bool Svg_ConvertArgb32ToRgba(const uint8_t *source, uint32_t sourceStride,
                             uint8_t *destination, uint32_t width,
                             uint32_t height)
{
    uint64_t rowBytes;
    uint64_t sourceSpan;
    uint64_t destinationSize;
    uint32_t y;

    if (source == NULL || destination == NULL || width == 0U || height == 0U)
    {
        return false;
    }

    rowBytes = (uint64_t)width * 4U;

    if (rowBytes > (uint64_t)SIZE_MAX ||
        (uint64_t)sourceStride < rowBytes ||
        rowBytes > (uint64_t)SIZE_MAX / (uint64_t)height)
    {
        return false;
    }

    destinationSize = rowBytes * (uint64_t)height;
    sourceSpan = (uint64_t)(height - 1U) * (uint64_t)sourceStride + rowBytes;

    if (destinationSize > (uint64_t)SIZE_MAX ||
        sourceSpan < rowBytes || sourceSpan > (uint64_t)SIZE_MAX)
    {
        return false;
    }

    for (y = 0U; y < height; ++y)
    {
        const uint8_t *sourceRow = source + (size_t)y * sourceStride;
        uint8_t *destinationRow =
            destination + (size_t)y * (size_t)rowBytes;
        uint32_t x;

        for (x = 0U; x < width; ++x)
        {
            uint32_t packed;
            uint32_t alpha;
            uint32_t red;
            uint32_t green;
            uint32_t blue;
            size_t offset = (size_t)x * 4U;

            memcpy(&packed, sourceRow + offset, sizeof packed);
            alpha = (packed >> 24U) & 0xFFU;
            red = (packed >> 16U) & 0xFFU;
            green = (packed >> 8U) & 0xFFU;
            blue = packed & 0xFFU;

            destinationRow[offset] = Svg_Unpremultiply(red, alpha);
            destinationRow[offset + 1U] = Svg_Unpremultiply(green, alpha);
            destinationRow[offset + 2U] = Svg_Unpremultiply(blue, alpha);
            destinationRow[offset + 3U] = (uint8_t)alpha;
        }
    }

    return true;
}

#if defined(TERMAGE_CODEC_SVG) && TERMAGE_CODEC_SVG

/* Do not include librsvg, cairo, or GLib headers here. These are the small
 * opaque ABI fragments used by this translation unit. All runtime calls go
 * through pointers resolved with dlsym. */
typedef struct SvgRsvgHandle SvgRsvgHandle;
typedef struct SvgCairo SvgCairo;
typedef struct SvgCairoSurface SvgCairoSurface;
typedef struct SvgGError SvgGError;

typedef struct SvgRsvgRectangle
{
    double x;
    double y;
    double width;
    double height;
} SvgRsvgRectangle;

typedef struct SvgRsvgDimensionData
{
    int width;
    int height;
    double em;
    double ex;
} SvgRsvgDimensionData;

typedef SvgRsvgHandle *(*SvgRsvgHandleNewFromDataFn)(const uint8_t *data,
                                                      size_t size,
                                                      SvgGError **error);
typedef SvgRsvgHandle *(*SvgRsvgHandleNewFn)(void);
typedef int (*SvgRsvgHandleWriteFn)(SvgRsvgHandle *handle,
                                    const uint8_t *data, size_t size,
                                    SvgGError **error);
typedef int (*SvgRsvgHandleCloseFn)(SvgRsvgHandle *handle,
                                    SvgGError **error);
typedef int (*SvgRsvgHandleGetIntrinsicSizeFn)(SvgRsvgHandle *handle,
                                               double *width, double *height);
typedef void (*SvgRsvgHandleGetDimensionsFn)(SvgRsvgHandle *handle,
                                             SvgRsvgDimensionData *dimensions);
typedef int (*SvgRsvgHandleRenderDocumentFn)(SvgRsvgHandle *handle,
                                             SvgCairo *cairo,
                                             const SvgRsvgRectangle *viewport,
                                             SvgGError **error);
typedef int (*SvgRsvgHandleRenderCairoFn)(SvgRsvgHandle *handle,
                                          SvgCairo *cairo);
typedef void (*SvgGObjectUnrefFn)(void *object);

typedef SvgCairoSurface *(*SvgCairoImageSurfaceCreateFn)(int format, int width,
                                                         int height);
typedef SvgCairo *(*SvgCairoCreateFn)(SvgCairoSurface *surface);
typedef void (*SvgCairoDestroyFn)(SvgCairo *cairo);
typedef void (*SvgCairoSurfaceDestroyFn)(SvgCairoSurface *surface);
typedef void (*SvgCairoSurfaceFlushFn)(SvgCairoSurface *surface);
typedef uint8_t *(*SvgCairoImageSurfaceGetDataFn)(SvgCairoSurface *surface);
typedef int (*SvgCairoImageSurfaceGetStrideFn)(SvgCairoSurface *surface);
typedef int (*SvgCairoStatusFn)(SvgCairo *cairo);
typedef int (*SvgCairoSurfaceStatusFn)(SvgCairoSurface *surface);
typedef void (*SvgCairoSetOperatorFn)(SvgCairo *cairo, int operation);
typedef int (*SvgCairoPaintFn)(SvgCairo *cairo);

struct SvgRuntime
{
    /* The library handles are borrowed from s_svgProcessRuntime.  They are
     * intentionally never closed: librsvg registers Rust-backed GObject
     * types in process-global state which cannot safely be initialized again
     * after the DSO is unloaded.  A Context owns only this function-pointer
     * snapshot and releases that snapshot at context destruction. */
    void *rsvgLibrary;
    void *cairoLibrary;
    void *gobjectLibrary;
    bool attempted;
    bool available;

    SvgRsvgHandleNewFromDataFn rsvgHandleNewFromData;
    SvgRsvgHandleNewFn rsvgHandleNew;
    SvgRsvgHandleWriteFn rsvgHandleWrite;
    SvgRsvgHandleCloseFn rsvgHandleClose;
    SvgRsvgHandleGetIntrinsicSizeFn rsvgHandleGetIntrinsicSize;
    SvgRsvgHandleGetDimensionsFn rsvgHandleGetDimensions;
    SvgRsvgHandleRenderDocumentFn rsvgHandleRenderDocument;
    SvgRsvgHandleRenderCairoFn rsvgHandleRenderCairo;
    SvgGObjectUnrefFn gObjectUnref;

    SvgCairoImageSurfaceCreateFn cairoImageSurfaceCreate;
    SvgCairoCreateFn cairoCreate;
    SvgCairoDestroyFn cairoDestroy;
    SvgCairoSurfaceDestroyFn cairoSurfaceDestroy;
    SvgCairoSurfaceFlushFn cairoSurfaceFlush;
    SvgCairoImageSurfaceGetDataFn cairoImageSurfaceGetData;
    SvgCairoImageSurfaceGetStrideFn cairoImageSurfaceGetStride;
    SvgCairoStatusFn cairoStatus;
    SvgCairoSurfaceStatusFn cairoSurfaceStatus;
    SvgCairoSetOperatorFn cairoSetOperator;
    SvgCairoPaintFn cairoPaint;
};

static void *Svg_OpenAny(const char *const *names)
{
    size_t index;

    for (index = 0U; names[index] != NULL; ++index)
    {
        void *library = dlopen(names[index], RTLD_NOW | RTLD_LOCAL);

        if (library != NULL)
        {
            return library;
        }
    }

    return NULL;
}

/* POSIX dlsym returns an object pointer while the destination is a function
 * pointer. Copying the representation avoids a non-portable function-pointer
 * cast diagnostic under the project's -Wpedantic -Werror policy. */
static bool Svg_Resolve(void *library, const char *name, void *destination,
                        size_t destinationSize)
{
    void *symbol;

    if (library == NULL || name == NULL || destination == NULL ||
        destinationSize != sizeof symbol)
    {
        return false;
    }

    symbol = dlsym(library, name);

    if (symbol == NULL)
    {
        return false;
    }

    memcpy(destination, &symbol, sizeof symbol);
    return true;
}

#define SVG_RESOLVE_REQUIRED(runtime, library, symbol, field)                    \
    (!Svg_Resolve((library), (symbol), &(runtime)->field, sizeof((runtime)->field)))

static SvgRuntime s_svgProcessRuntime;
static pthread_once_t s_svgProcessRuntimeOnce = PTHREAD_ONCE_INIT;

/* librsvg's GObject type registration is not reinitializable after its DSO
 * has been unloaded.  Keep the runtime DSOs pinned for the entire process and
 * initialize their resolved ABI exactly once.  This is the unavoidable
 * process-lifetime handle for the optional SVG runtime. */
static void Svg_RuntimeInitialize(void)
{
    static const char *const k_rsvgNames[] = {
        "librsvg-2.so.2", "librsvg-2.so", "librsvg-2.2.dylib",
        "librsvg-2.dylib", NULL};
    static const char *const k_cairoNames[] = {
        "libcairo.so.2", "libcairo.so", "libcairo.2.dylib", NULL};
    static const char *const k_gobjectNames[] = {
        "libgobject-2.0.so.0", "libgobject-2.0.so", "libgobject-2.0.0.dylib",
        "libgobject-2.0.dylib", NULL};

    memset(&s_svgProcessRuntime, 0, sizeof s_svgProcessRuntime);
    s_svgProcessRuntime.attempted = true;
    s_svgProcessRuntime.rsvgLibrary = Svg_OpenAny(k_rsvgNames);
    s_svgProcessRuntime.cairoLibrary = Svg_OpenAny(k_cairoNames);
    s_svgProcessRuntime.gobjectLibrary = Svg_OpenAny(k_gobjectNames);

    if (s_svgProcessRuntime.rsvgLibrary == NULL ||
        s_svgProcessRuntime.cairoLibrary == NULL ||
        s_svgProcessRuntime.gobjectLibrary == NULL)
    {
        return;
    }

    /* librsvg input and rendering fallbacks. Newer releases expose
     * get_intrinsic_size_in_pixels/render_document; older releases retain
     * get_dimensions/render_cairo and the streaming constructor. */
    (void)Svg_Resolve(s_svgProcessRuntime.rsvgLibrary,
                      "rsvg_handle_new_from_data",
                      &s_svgProcessRuntime.rsvgHandleNewFromData,
                      sizeof s_svgProcessRuntime.rsvgHandleNewFromData);
    (void)Svg_Resolve(s_svgProcessRuntime.rsvgLibrary, "rsvg_handle_new",
                      &s_svgProcessRuntime.rsvgHandleNew,
                      sizeof s_svgProcessRuntime.rsvgHandleNew);
    (void)Svg_Resolve(s_svgProcessRuntime.rsvgLibrary, "rsvg_handle_write",
                      &s_svgProcessRuntime.rsvgHandleWrite,
                      sizeof s_svgProcessRuntime.rsvgHandleWrite);
    (void)Svg_Resolve(s_svgProcessRuntime.rsvgLibrary, "rsvg_handle_close",
                      &s_svgProcessRuntime.rsvgHandleClose,
                      sizeof s_svgProcessRuntime.rsvgHandleClose);
    (void)Svg_Resolve(s_svgProcessRuntime.rsvgLibrary,
                      "rsvg_handle_get_intrinsic_size_in_pixels",
                      &s_svgProcessRuntime.rsvgHandleGetIntrinsicSize,
                      sizeof s_svgProcessRuntime.rsvgHandleGetIntrinsicSize);
    (void)Svg_Resolve(s_svgProcessRuntime.rsvgLibrary,
                      "rsvg_handle_get_dimensions",
                      &s_svgProcessRuntime.rsvgHandleGetDimensions,
                      sizeof s_svgProcessRuntime.rsvgHandleGetDimensions);
    (void)Svg_Resolve(s_svgProcessRuntime.rsvgLibrary,
                      "rsvg_handle_render_document",
                      &s_svgProcessRuntime.rsvgHandleRenderDocument,
                      sizeof s_svgProcessRuntime.rsvgHandleRenderDocument);
    (void)Svg_Resolve(s_svgProcessRuntime.rsvgLibrary,
                      "rsvg_handle_render_cairo",
                      &s_svgProcessRuntime.rsvgHandleRenderCairo,
                      sizeof s_svgProcessRuntime.rsvgHandleRenderCairo);

    if (s_svgProcessRuntime.rsvgHandleNewFromData == NULL &&
        (s_svgProcessRuntime.rsvgHandleNew == NULL ||
         s_svgProcessRuntime.rsvgHandleWrite == NULL ||
         s_svgProcessRuntime.rsvgHandleClose == NULL))
    {
        return;
    }

    if (s_svgProcessRuntime.rsvgHandleRenderDocument == NULL &&
        s_svgProcessRuntime.rsvgHandleRenderCairo == NULL)
    {
        return;
    }

    if (SVG_RESOLVE_REQUIRED(&s_svgProcessRuntime,
                             s_svgProcessRuntime.gobjectLibrary,
                             "g_object_unref", gObjectUnref))
    {
        return;
    }

    if (SVG_RESOLVE_REQUIRED(&s_svgProcessRuntime,
                             s_svgProcessRuntime.cairoLibrary,
                             "cairo_image_surface_create",
                             cairoImageSurfaceCreate) ||
        SVG_RESOLVE_REQUIRED(&s_svgProcessRuntime,
                             s_svgProcessRuntime.cairoLibrary,
                             "cairo_create", cairoCreate) ||
        SVG_RESOLVE_REQUIRED(&s_svgProcessRuntime,
                             s_svgProcessRuntime.cairoLibrary,
                             "cairo_destroy", cairoDestroy) ||
        SVG_RESOLVE_REQUIRED(&s_svgProcessRuntime,
                             s_svgProcessRuntime.cairoLibrary,
                             "cairo_surface_destroy", cairoSurfaceDestroy) ||
        SVG_RESOLVE_REQUIRED(&s_svgProcessRuntime,
                             s_svgProcessRuntime.cairoLibrary,
                             "cairo_surface_flush", cairoSurfaceFlush) ||
        SVG_RESOLVE_REQUIRED(&s_svgProcessRuntime,
                             s_svgProcessRuntime.cairoLibrary,
                             "cairo_image_surface_get_data",
                             cairoImageSurfaceGetData) ||
        SVG_RESOLVE_REQUIRED(&s_svgProcessRuntime,
                             s_svgProcessRuntime.cairoLibrary,
                             "cairo_image_surface_get_stride",
                             cairoImageSurfaceGetStride) ||
        SVG_RESOLVE_REQUIRED(&s_svgProcessRuntime,
                             s_svgProcessRuntime.cairoLibrary,
                             "cairo_status", cairoStatus) ||
        SVG_RESOLVE_REQUIRED(&s_svgProcessRuntime,
                             s_svgProcessRuntime.cairoLibrary,
                             "cairo_surface_status", cairoSurfaceStatus) ||
        SVG_RESOLVE_REQUIRED(&s_svgProcessRuntime,
                             s_svgProcessRuntime.cairoLibrary,
                             "cairo_set_operator", cairoSetOperator) ||
        SVG_RESOLVE_REQUIRED(&s_svgProcessRuntime,
                             s_svgProcessRuntime.cairoLibrary,
                             "cairo_paint", cairoPaint))
    {
        return;
    }

    s_svgProcessRuntime.available = true;
}

static bool Svg_RuntimeLoad(SvgRuntime *runtime)
{
    if (runtime == NULL)
    {
        return false;
    }

    if (pthread_once(&s_svgProcessRuntimeOnce, Svg_RuntimeInitialize) != 0)
    {
        memset(runtime, 0, sizeof *runtime);
        runtime->attempted = true;
        return false;
    }

    /* Contexts retain their own lazy/ownership slot, but only borrow the
     * process-pinned handles and resolved entry points. */
    *runtime = s_svgProcessRuntime;
    return runtime->available;
}

static termage_status Svg_RuntimeAcquire(Context *context,
                                         SvgRuntime *localRuntime,
                                         SvgRuntime **outRuntime)
{
    SvgRuntime *runtime;

    if (outRuntime == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    *outRuntime = NULL;

    if (context == NULL)
    {
        if (localRuntime == NULL)
        {
            return TERMAGE_STATUS_INVALID_ARGUMENT;
        }

        memset(localRuntime, 0, sizeof *localRuntime);
        runtime = localRuntime;
    }
    else
    {
        if (context->svgRuntime == NULL)
        {
            context->svgRuntime = calloc(1U, sizeof *context->svgRuntime);

            if (context->svgRuntime == NULL)
            {
                return TERMAGE_STATUS_OUT_OF_MEMORY;
            }
        }

        runtime = context->svgRuntime;
    }

    if (!runtime->attempted && !Svg_RuntimeLoad(runtime))
    {
        return TERMAGE_STATUS_UNSUPPORTED;
    }

    if (!runtime->available)
    {
        return TERMAGE_STATUS_UNSUPPORTED;
    }

    *outRuntime = runtime;
    return TERMAGE_STATUS_OK;
}

#define SVG_METADATA_SCAN_LIMIT (64U * 1024U)

static bool Svg_IsSpace(uint8_t byte)
{
    return byte == (uint8_t)' ' || byte == (uint8_t)'\t' ||
           byte == (uint8_t)'\r' || byte == (uint8_t)'\n';
}

static void Svg_SkipSpace(const uint8_t *data, size_t end, size_t *position)
{
    while (*position < end && Svg_IsSpace(data[*position]))
    {
        *position += 1U;
    }
}

static bool Svg_SkipToken(const uint8_t *data, size_t end, size_t *position,
                          const char *terminator, size_t terminatorSize)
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

static bool Svg_SkipDoctype(const uint8_t *data, size_t end, size_t *position)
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

static bool Svg_IsSvgStart(const uint8_t *data, size_t end, size_t position)
{
    size_t after;

    if (position > end || end - position < 4U ||
        memcmp(data + position, "<svg", 4U) != 0)
    {
        return false;
    }

    after = position + 4U;
    return after == end || Svg_IsSpace(data[after]) ||
           data[after] == (uint8_t)'>' || data[after] == (uint8_t)'/';
}

/* Finds the root <svg> start and its attribute span. This parser is only for
 * bounded geometry metadata; librsvg remains the authority for full XML
 * validity. */
typedef struct SvgRootTag
{
    size_t attributesStart;
    size_t attributesEnd;
} SvgRootTag;

static bool Svg_FindRootTag(const uint8_t *data, size_t size, SvgRootTag *tag)
{
    size_t end = size < SVG_METADATA_SCAN_LIMIT ? size : SVG_METADATA_SCAN_LIMIT;
    size_t position = 0U;

    if (data == NULL || tag == NULL || end == 0U)
    {
        return false;
    }

    if (end - position >= 3U && data[0] == 0xEFU && data[1] == 0xBBU &&
        data[2] == 0xBFU)
    {
        position = 3U;
    }

    for (;;)
    {
        size_t index;
        uint8_t quote = 0U;

        Svg_SkipSpace(data, end, &position);

        if (position >= end || data[position] != (uint8_t)'<')
        {
            return false;
        }

        if (end - position >= 4U &&
            memcmp(data + position, "<!--", 4U) == 0)
        {
            position += 4U;

            if (!Svg_SkipToken(data, end, &position, "-->", 3U))
            {
                return false;
            }

            continue;
        }

        if (end - position >= 2U &&
            memcmp(data + position, "<?", 2U) == 0)
        {
            position += 2U;

            if (!Svg_SkipToken(data, end, &position, "?>", 2U))
            {
                return false;
            }

            continue;
        }

        if (end - position >= 9U &&
            memcmp(data + position, "<!DOCTYPE", 9U) == 0)
        {
            position += 9U;

            if (!Svg_SkipDoctype(data, end, &position))
            {
                return false;
            }

            continue;
        }

        if (!Svg_IsSvgStart(data, end, position))
        {
            return false;
        }

        tag->attributesStart = position + 4U;

        for (index = tag->attributesStart; index < end; ++index)
        {
            if (quote != 0U)
            {
                if (data[index] == quote)
                {
                    quote = 0U;
                }
            }
            else if (data[index] == (uint8_t)'\'' ||
                     data[index] == (uint8_t)'"')
            {
                quote = data[index];
            }
            else if (data[index] == (uint8_t)'>')
            {
                tag->attributesEnd = index;
                return true;
            }
        }

        return false;
    }
}

static bool Svg_ParseNumber(const uint8_t *data, size_t start, size_t end,
                            size_t *position, double *value)
{
    char text[64];
    size_t tokenStart;
    size_t length;
    char *parseEnd;

    Svg_SkipSpace(data, end, position);

    if (*position < end && data[*position] == (uint8_t)',')
    {
        *position += 1U;
        Svg_SkipSpace(data, end, position);
    }

    tokenStart = *position;

    while (*position < end && !Svg_IsSpace(data[*position]) &&
           data[*position] != (uint8_t)',')
    {
        *position += 1U;
    }

    length = *position - tokenStart;

    if (tokenStart < start || length == 0U || length >= sizeof text)
    {
        return false;
    }

    memcpy(text, data + tokenStart, length);
    text[length] = '\0';
    parseEnd = NULL;
    *value = strtod(text, &parseEnd);

    return parseEnd != text && *parseEnd == '\0' && isfinite(*value);
}

static bool Svg_ParseViewBoxValue(const uint8_t *data, size_t start,
                                  size_t end, double *width, double *height)
{
    double values[4];
    size_t position = start;
    size_t index;

    for (index = 0U; index < 4U; ++index)
    {
        if (!Svg_ParseNumber(data, start, end, &position, &values[index]))
        {
            return false;
        }
    }

    Svg_SkipSpace(data, end, &position);

    if (position != end || values[2] <= 0.0 || values[3] <= 0.0)
    {
        return false;
    }

    *width = values[2];
    *height = values[3];
    return true;
}

typedef struct SvgRootGeometry
{
    bool widthPresent;
    bool heightPresent;
    bool viewBoxPresent;
    double viewBoxWidth;
    double viewBoxHeight;
} SvgRootGeometry;

static bool Svg_ParseRootGeometry(const uint8_t *data, size_t size,
                                  SvgRootGeometry *geometry)
{
    SvgRootTag tag;
    size_t position;

    if (geometry == NULL || !Svg_FindRootTag(data, size, &tag))
    {
        return false;
    }

    memset(geometry, 0, sizeof *geometry);
    position = tag.attributesStart;

    while (position < tag.attributesEnd)
    {
        size_t nameStart;
        size_t nameLength;
        size_t valueStart;
        size_t valueEnd;
        uint8_t quote;

        Svg_SkipSpace(data, tag.attributesEnd, &position);

        if (position >= tag.attributesEnd)
        {
            break;
        }

        if (data[position] == (uint8_t)'/')
        {
            position += 1U;
            continue;
        }

        nameStart = position;

        while (position < tag.attributesEnd && !Svg_IsSpace(data[position]) &&
               data[position] != (uint8_t)'=')
        {
            position += 1U;
        }

        nameLength = position - nameStart;
        Svg_SkipSpace(data, tag.attributesEnd, &position);

        if (nameLength == 0U || position >= tag.attributesEnd ||
            data[position] != (uint8_t)'=')
        {
            return false;
        }

        position += 1U;
        Svg_SkipSpace(data, tag.attributesEnd, &position);

        if (position >= tag.attributesEnd ||
            (data[position] != (uint8_t)'\'' &&
             data[position] != (uint8_t)'"'))
        {
            return false;
        }

        quote = data[position++];
        valueStart = position;

        while (position < tag.attributesEnd && data[position] != quote)
        {
            position += 1U;
        }

        if (position >= tag.attributesEnd)
        {
            return false;
        }

        valueEnd = position;
        position += 1U;

        if (nameLength == 5U && memcmp(data + nameStart, "width", 5U) == 0)
        {
            geometry->widthPresent = true;
        }
        else if (nameLength == 6U &&
                 memcmp(data + nameStart, "height", 6U) == 0)
        {
            geometry->heightPresent = true;
        }
        else if (nameLength == 7U &&
                 memcmp(data + nameStart, "viewBox", 7U) == 0)
        {
            geometry->viewBoxPresent = Svg_ParseViewBoxValue(
                data, valueStart, valueEnd, &geometry->viewBoxWidth,
                &geometry->viewBoxHeight);
        }
    }

    return true;
}

static bool Svg_DoubleToDimension(double value, uint32_t *dimension)
{
    double rounded;

    if (dimension == NULL || !isfinite(value) || value <= 0.0)
    {
        return false;
    }

    rounded = ceil(value);

    if (!isfinite(rounded) || rounded > (double)UINT32_MAX || rounded < 1.0)
    {
        return false;
    }

    *dimension = (uint32_t)rounded;
    return true;
}

static bool Svg_GetSize(const SvgRuntime *runtime, SvgRsvgHandle *handle,
                        const uint8_t *data, size_t size, uint32_t *width,
                        uint32_t *height)
{
    SvgRootGeometry geometry;
    double intrinsicWidth;
    double intrinsicHeight;
    SvgRsvgDimensionData dimensions;

    if (runtime == NULL || handle == NULL || width == NULL || height == NULL)
    {
        return false;
    }

    /* librsvg versions before the intrinsic-pixel API historically used
     * 300x150 when width/height were omitted. A root viewBox is the useful
     * intrinsic pixel canvas for this front end, so prefer it in that case. */
    if (Svg_ParseRootGeometry(data, size, &geometry) &&
        !geometry.widthPresent && !geometry.heightPresent &&
        geometry.viewBoxPresent &&
        Svg_DoubleToDimension(geometry.viewBoxWidth, width) &&
        Svg_DoubleToDimension(geometry.viewBoxHeight, height))
    {
        return true;
    }

    if (runtime->rsvgHandleGetIntrinsicSize != NULL)
    {
        intrinsicWidth = 0.0;
        intrinsicHeight = 0.0;

        if (runtime->rsvgHandleGetIntrinsicSize(handle, &intrinsicWidth,
                                                &intrinsicHeight) != 0 &&
            Svg_DoubleToDimension(intrinsicWidth, width) &&
            Svg_DoubleToDimension(intrinsicHeight, height))
        {
            return true;
        }
    }

    if (runtime->rsvgHandleGetDimensions != NULL)
    {
        memset(&dimensions, 0, sizeof dimensions);
        runtime->rsvgHandleGetDimensions(handle, &dimensions);

        if (Svg_DoubleToDimension((double)dimensions.width, width) &&
            Svg_DoubleToDimension((double)dimensions.height, height))
        {
            return true;
        }
    }

    if (Svg_ParseRootGeometry(data, size, &geometry) &&
        geometry.viewBoxPresent &&
        Svg_DoubleToDimension(geometry.viewBoxWidth, width) &&
        Svg_DoubleToDimension(geometry.viewBoxHeight, height))
    {
        return true;
    }

    return false;
}

static SvgRsvgHandle *Svg_CreateHandle(const SvgRuntime *runtime,
                                       const uint8_t *data, size_t size)
{
    SvgRsvgHandle *handle;

    if (runtime->rsvgHandleNewFromData != NULL)
    {
        return runtime->rsvgHandleNewFromData(data, size, NULL);
    }

    if (runtime->rsvgHandleNew == NULL || runtime->rsvgHandleWrite == NULL ||
        runtime->rsvgHandleClose == NULL)
    {
        return NULL;
    }

    handle = runtime->rsvgHandleNew();

    if (handle == NULL || runtime->rsvgHandleWrite(handle, data, size, NULL) == 0 ||
        runtime->rsvgHandleClose(handle, NULL) == 0)
    {
        if (handle != NULL)
        {
            runtime->gObjectUnref(handle);
        }

        return NULL;
    }

    return handle;
}

void Svg_Runtime_Destroy(SvgRuntime *runtime)
{
    if (runtime == NULL)
    {
        return;
    }

    /* The process-pinned DSOs in the runtime snapshot must not be dlclosed.
     * Only the Context-owned snapshot itself is released here. */
    free(runtime);
}

termage_status Svg_Decode(Context *context, const uint8_t *data, size_t size,
                          Image **out)
{
    SvgRuntime localRuntime;
    SvgRuntime *runtime = NULL;
    SvgRsvgHandle *handle = NULL;
    SvgCairoSurface *surface = NULL;
    SvgCairo *cairo = NULL;
    uint8_t *pixels = NULL;
    uint8_t *cairoData;
    int cairoStride;
    uint32_t width;
    uint32_t height;
    uint32_t outputStride;
    size_t outputSize;
    termage_status status = TERMAGE_STATUS_DECODE;
    Image *image = NULL;

    if (out == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (data == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (size == 0U || size > (size_t)TERMAGE_MAX_FILE_BYTES)
    {
        return TERMAGE_STATUS_DECODE;
    }

    status = Svg_RuntimeAcquire(context, &localRuntime, &runtime);

    if (status != TERMAGE_STATUS_OK)
    {
        return status;
    }

    handle = Svg_CreateHandle(runtime, data, size);

    if (handle == NULL ||
        !Svg_GetSize(runtime, handle, data, size, &width, &height))
    {
        status = TERMAGE_STATUS_DECODE;
        goto cleanup;
    }

    if (width > UINT32_MAX / 4U)
    {
        status = TERMAGE_STATUS_DECODE;
        goto cleanup;
    }

    outputStride = width * 4U;

    /* This is deliberately before both the output allocation and
     * cairo_image_surface_create. */
    status = Image_CheckLimits(width, height, outputStride);

    if (status != TERMAGE_STATUS_OK)
    {
        goto cleanup;
    }

    outputSize = (size_t)outputStride * (size_t)height;
    pixels = malloc(outputSize);

    if (pixels == NULL)
    {
        status = TERMAGE_STATUS_OUT_OF_MEMORY;
        goto cleanup;
    }

    /* CAIRO_FORMAT_ARGB32 is enum value zero in the cairo ABI. */
    surface = runtime->cairoImageSurfaceCreate(0, (int)width, (int)height);

    if (surface == NULL || runtime->cairoSurfaceStatus(surface) != 0)
    {
        status = TERMAGE_STATUS_DECODE;
        goto cleanup;
    }

    cairo = runtime->cairoCreate(surface);

    if (cairo == NULL || runtime->cairoStatus(cairo) != 0)
    {
        status = TERMAGE_STATUS_DECODE;
        goto cleanup;
    }

    /* Do not depend on cairo's initial surface contents. */
    runtime->cairoSetOperator(cairo, 0); /* CAIRO_OPERATOR_CLEAR */

    if (runtime->cairoPaint(cairo) != 0 || runtime->cairoStatus(cairo) != 0)
    {
        status = TERMAGE_STATUS_DECODE;
        goto cleanup;
    }

    runtime->cairoSetOperator(cairo, 2); /* CAIRO_OPERATOR_OVER */

    if (runtime->rsvgHandleRenderDocument != NULL)
    {
        SvgRsvgRectangle viewport = {0.0, 0.0, (double)width, (double)height};

        if (runtime->rsvgHandleRenderDocument(handle, cairo, &viewport, NULL) ==
            0)
        {
            status = TERMAGE_STATUS_DECODE;
            goto cleanup;
        }
    }
    else if (runtime->rsvgHandleRenderCairo == NULL ||
             runtime->rsvgHandleRenderCairo(handle, cairo) == 0)
    {
        status = TERMAGE_STATUS_DECODE;
        goto cleanup;
    }

    if (runtime->cairoStatus(cairo) != 0)
    {
        status = TERMAGE_STATUS_DECODE;
        goto cleanup;
    }

    runtime->cairoSurfaceFlush(surface);
    cairoData = runtime->cairoImageSurfaceGetData(surface);
    cairoStride = runtime->cairoImageSurfaceGetStride(surface);

    if (cairoData == NULL || cairoStride < 0 ||
        (uint32_t)cairoStride < outputStride ||
        !Svg_ConvertArgb32ToRgba(cairoData, (uint32_t)cairoStride, pixels,
                                 width, height))
    {
        status = TERMAGE_STATUS_DECODE;
        goto cleanup;
    }

    status = Image_CreateOwned(&image, pixels, width, height, outputStride,
                               false);

    if (status != TERMAGE_STATUS_OK)
    {
        goto cleanup;
    }

    pixels = NULL;

cleanup:
    free(pixels);

    if (cairo != NULL)
    {
        runtime->cairoDestroy(cairo);
    }

    if (surface != NULL)
    {
        runtime->cairoSurfaceDestroy(surface);
    }

    if (handle != NULL)
    {
        runtime->gObjectUnref(handle);
    }

    /* Commit the result only after every failure path has completed.  The
     * decoder is used behind public out-parameters, whose previous value must
     * survive every non-OK return. */
    if (status == TERMAGE_STATUS_OK)
    {
        *out = image;
        image = NULL;
    }

    if (image != NULL)
    {
        Image_Destroy(image);
    }

    return status;
}

#else

void Svg_Runtime_Destroy(SvgRuntime *runtime)
{
    free(runtime);
}

termage_status Svg_Decode(Context *context, const uint8_t *data, size_t size,
                          Image **out)
{
    (void)context;
    (void)data;
    (void)size;

    if (out == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    return TERMAGE_STATUS_UNSUPPORTED;
}

#endif
