#ifndef TERMAGE_PLACEMENT_HPP
#define TERMAGE_PLACEMENT_HPP

#include <termage.h>

#include <cstdint>

namespace termage
{

class Placement
{
public:
    Placement() = default;

    Placement &Cols(uint32_t cols) noexcept
    {
        m_cols = cols;
        return *this;
    }

    Placement &Rows(uint32_t rows) noexcept
    {
        m_rows = rows;
        return *this;
    }

    Placement &PreserveAspect(bool preserve) noexcept
    {
        m_preserveAspect = preserve ? 1 : 0;
        return *this;
    }

    Placement &HAlign(int32_t halign) noexcept
    {
        m_halign = halign;
        return *this;
    }

    Placement &VAlign(int32_t valign) noexcept
    {
        m_valign = valign;
        return *this;
    }

    Placement &ZIndex(int32_t zIndex) noexcept
    {
        m_zIndex = zIndex;
        return *this;
    }

    Placement &OffsetXPx(uint32_t offsetXPx) noexcept
    {
        m_offsetXPx = offsetXPx;
        return *this;
    }

    Placement &OffsetYPx(uint32_t offsetYPx) noexcept
    {
        m_offsetYPx = offsetYPx;
        return *this;
    }

    [[nodiscard]] termage_placement ToC() const noexcept
    {
        termage_placement placement{};
        placement.cols = m_cols;
        placement.rows = m_rows;
        placement.preserve_aspect = m_preserveAspect;
        placement.halign = m_halign;
        placement.valign = m_valign;
        placement.z_index = m_zIndex;
        placement.offset_x_px = m_offsetXPx;
        placement.offset_y_px = m_offsetYPx;
        return placement;
    }

private:
    uint32_t m_cols = 0;
    uint32_t m_rows = 0;
    int m_preserveAspect = 1;
    int32_t m_halign = 0;
    int32_t m_valign = 0;
    int32_t m_zIndex = 0;
    uint32_t m_offsetXPx = 0;
    uint32_t m_offsetYPx = 0;
};

} // namespace termage

#endif /* TERMAGE_PLACEMENT_HPP */
