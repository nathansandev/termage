#ifndef TERMAGE_CONFIG_HPP
#define TERMAGE_CONFIG_HPP

#include <termage/abi.hpp>

#include <cstdint>

namespace termage
{

class Config
{
  public:
    Config() = default;

    Config &WriteFd(int writeFd) noexcept
    {
        m_writeFd = writeFd;
        return *this;
    }

    Config &WriteFn(termage_write_fn writeFn, void *userData = nullptr) noexcept
    {
        m_writeFn = writeFn;
        m_writeUserData = userData;
        return *this;
    }

    Config &ProbeTimeoutMs(int probeTimeoutMs) noexcept
    {
        m_probeTimeoutMs = probeTimeoutMs;
        return *this;
    }

    Config &ProtocolOverride(Protocol protocol) noexcept
    {
        m_protocolOverride = protocol;
        return *this;
    }

    Config &ColorDepthHint(int colorDepthHint) noexcept
    {
        m_colorDepthHint = colorDepthHint;
        return *this;
    }

    Config &BackgroundRgba(uint32_t backgroundRgba) noexcept
    {
        m_backgroundRgba = backgroundRgba;
        return *this;
    }

    Config &SixelDither(bool enabled) noexcept
    {
        m_sixelDither = enabled ? 1 : 0;
        return *this;
    }

    Config &CellResolution(termage::CellResolution resolution) noexcept
    {
        m_cellResolution = resolution;
        return *this;
    }

    Config &CellDither(termage::CellDither dither) noexcept
    {
        m_cellDither = dither;
        return *this;
    }

    Config &BlockfitGrid(uint32_t grid) noexcept
    {
        m_blockfitGrid = grid;
        return *this;
    }

    Config &BlockfitGlyphs(termage::BlockfitGlyphs glyphs) noexcept
    {
        m_blockfitGlyphs = glyphs;
        return *this;
    }

    [[nodiscard]] termage_config ToC() const noexcept
    {
        termage_config config{};
        config.write_fd = m_writeFd;
        config.write_fn = m_writeFn;
        config.write_user_data = m_writeUserData;
        config.probe_timeout_ms = m_probeTimeoutMs;
        config.protocol_override = static_cast<int>(m_protocolOverride);
        config.color_depth_hint = m_colorDepthHint;
        config.background_rgba = m_backgroundRgba;
        config.sixel_dither = m_sixelDither;
        config.cell_resolution = static_cast<termage_cell_resolution>(m_cellResolution);
        config.cell_dither = static_cast<termage_cell_dither>(m_cellDither);
        config.blockfit_grid = m_blockfitGrid;
        config.blockfit_glyphs = static_cast<termage_blockfit_glyphs>(m_blockfitGlyphs);
        return config;
    }

  private:
    int m_writeFd = -1;
    termage_write_fn m_writeFn = nullptr;
    void *m_writeUserData = nullptr;
    int m_probeTimeoutMs = 0;
    Protocol m_protocolOverride = Protocol::None;
    int m_colorDepthHint = 0;
    uint32_t m_backgroundRgba = 0;
    int m_sixelDither = 0;
    termage::CellResolution m_cellResolution = termage::CellResolution::Inherit;
    termage::CellDither m_cellDither = termage::CellDither::Inherit;
    uint32_t m_blockfitGrid = 0;
    termage::BlockfitGlyphs m_blockfitGlyphs = termage::BlockfitGlyphs::Inherit;
};

} // namespace termage

#endif /* TERMAGE_CONFIG_HPP */
