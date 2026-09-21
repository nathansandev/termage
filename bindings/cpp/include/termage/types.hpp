#ifndef TERMAGE_TYPES_HPP
#define TERMAGE_TYPES_HPP

#include <termage.h>

#include <cstdint>

namespace termage
{

/* --------------------------- value types ------------------------------ */

struct Size
{
    uint32_t width = 0;
    uint32_t height = 0;
};

struct FramePixels
{
    const uint8_t *rgba = nullptr;
    uint32_t stride = 0;
};

struct CellMetrics
{
    uint32_t cellWidthPx = 0;
    uint32_t cellHeightPx = 0;
    uint32_t gridCols = 0;
    uint32_t gridRows = 0;

    [[nodiscard]] static CellMetrics FromC(const termage_cell_metrics &metrics) noexcept
    {
        CellMetrics out;
        out.cellWidthPx = metrics.cell_width_px;
        out.cellHeightPx = metrics.cell_height_px;
        out.gridCols = metrics.grid_cols;
        out.gridRows = metrics.grid_rows;
        return out;
    }
};

} // namespace termage

#endif /* TERMAGE_TYPES_HPP */
