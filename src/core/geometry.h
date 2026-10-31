#ifndef TERMAGE_GEOMETRY_H
#define TERMAGE_GEOMETRY_H

/* Geometry, scaling and color helpers shared by all backends. DStyle-C
 * naming. See DStyle-C-Ownership: out-params never leak on failure. */

#include "core.h"

#ifdef __cplusplus
extern "C"
{
#endif

    /* Placement math. Inputs are the image's natural size, the caller's target
     * (0 = natural), aspect policy, alignment, and the terminal cell metrics.
     * Outputs: pixel size the backend should render, and the cell rect that the
     * image will occupy (used for cursor positioning and clears). Behavior:
     *   - preserveAspect: scale to fit inside the target box keeping aspect;
     *     the result may be smaller than the target on one axis.
     *   - no preserveAspect: fill the target box exactly.
     *   - halign/valign apply only when the fitted image is smaller than the
     *     box (or when one axis is 0).
     */
    typedef struct Place_Input
    {
        uint32_t imageW;
        uint32_t imageH;
        uint32_t targetCols; /* 0 = natural width */
        uint32_t targetRows; /* 0 = natural height */
        bool preserveAspect;
        int32_t halign; /* -1 left, 0 center, 1 right */
        int32_t valign; /* -1 top, 0 middle, 1 bottom */
        termage_cell_metrics metrics;
        uint32_t windowPixelWidth;
        uint32_t windowPixelHeight;
        uint32_t windowGridCols;
        uint32_t windowGridRows;
    } Place_Input;

    typedef struct Place_Result
    {
        uint32_t outWpx; /* pixel dims the backend should render */
        uint32_t outHpx;
        uint32_t cellCol;  /* top-left cell column */
        uint32_t cellRow;  /* top-left cell row (starts at 1, cursor coords) */
        uint32_t cellCols; /* cells covered horizontally (>= 1) */
        uint32_t cellRows; /* cells covered vertically (>= 1) */
    } Place_Result;

    termage_status Place_Compute(const Place_Input *input, Place_Result *out);

    /* Box-filter downscale / nearest upscale into a new owned Image. Output
     * dims clamped to TERMAGE limits. */
    termage_status Scale_BoxTo(const Image *src, uint32_t width, uint32_t height, Image **out);

    /* Same scaling operation into caller-owned RGBA storage. */
    termage_status Scale_BoxToBuffer(const Image *src, uint32_t width, uint32_t height,
                                     uint8_t *outPixels, size_t outCapacity);

    /* In-place straight-alpha composite of the image over an opaque background
     * color (0xAARRGGBB). Fully-opaque images are a no-op. */
    void Composite_OverBg(Image *image, uint32_t bgRgba);

#ifdef __cplusplus
}
#endif

#endif /* TERMAGE_GEOMETRY_H */
