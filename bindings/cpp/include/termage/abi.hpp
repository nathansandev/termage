#ifndef TERMAGE_ABI_HPP
#define TERMAGE_ABI_HPP

#include <termage.h>

#include <cstdint>

namespace termage
{

/* ---------------------------- ABI mirrors ----------------------------- */

enum class Status : int
{
    Ok = TERMAGE_STATUS_OK,
    InvalidArgument = TERMAGE_STATUS_INVALID_ARGUMENT,
    OutOfMemory = TERMAGE_STATUS_OUT_OF_MEMORY,
    Io = TERMAGE_STATUS_IO,
    Timeout = TERMAGE_STATUS_TIMEOUT,
    Unsupported = TERMAGE_STATUS_UNSUPPORTED,
    Decode = TERMAGE_STATUS_DECODE,
    Encode = TERMAGE_STATUS_ENCODE,
    Protocol = TERMAGE_STATUS_PROTOCOL,
    WouldBlock = TERMAGE_STATUS_WOULD_BLOCK
};

enum class Protocol : int
{
    None = TERMAGE_PROTOCOL_NONE,
    Halfblock = TERMAGE_PROTOCOL_HALFBLOCK,
    Sixel = TERMAGE_PROTOCOL_SIXEL,
    Iterm2 = TERMAGE_PROTOCOL_ITERM2,
    KittyGraphics = TERMAGE_PROTOCOL_KITTY_GRAPHICS,
    Blockfit = TERMAGE_PROTOCOL_BLOCKFIT,
    DotCell = TERMAGE_PROTOCOL_DOT_CELL
};

static_assert(static_cast<int>(Status::Ok) == TERMAGE_STATUS_OK);
static_assert(static_cast<int>(Status::InvalidArgument) == TERMAGE_STATUS_INVALID_ARGUMENT);
static_assert(static_cast<int>(Status::OutOfMemory) == TERMAGE_STATUS_OUT_OF_MEMORY);
static_assert(static_cast<int>(Status::Io) == TERMAGE_STATUS_IO);
static_assert(static_cast<int>(Status::Timeout) == TERMAGE_STATUS_TIMEOUT);
static_assert(static_cast<int>(Status::Unsupported) == TERMAGE_STATUS_UNSUPPORTED);
static_assert(static_cast<int>(Status::Decode) == TERMAGE_STATUS_DECODE);
static_assert(static_cast<int>(Status::Encode) == TERMAGE_STATUS_ENCODE);
static_assert(static_cast<int>(Status::Protocol) == TERMAGE_STATUS_PROTOCOL);
static_assert(static_cast<int>(Status::WouldBlock) == TERMAGE_STATUS_WOULD_BLOCK);

static_assert(static_cast<int>(Protocol::None) == TERMAGE_PROTOCOL_NONE);
static_assert(static_cast<int>(Protocol::Halfblock) == TERMAGE_PROTOCOL_HALFBLOCK);
static_assert(static_cast<int>(Protocol::Sixel) == TERMAGE_PROTOCOL_SIXEL);
static_assert(static_cast<int>(Protocol::Iterm2) == TERMAGE_PROTOCOL_ITERM2);
static_assert(static_cast<int>(Protocol::KittyGraphics) == TERMAGE_PROTOCOL_KITTY_GRAPHICS);
static_assert(static_cast<int>(Protocol::Blockfit) == TERMAGE_PROTOCOL_BLOCKFIT);
static_assert(static_cast<int>(Protocol::DotCell) == TERMAGE_PROTOCOL_DOT_CELL);

enum class CellResolution : int
{
    Inherit = TERMAGE_CELL_RESOLUTION_AUTO,
    Low = TERMAGE_CELL_RESOLUTION_LOW,
    Medium = TERMAGE_CELL_RESOLUTION_MEDIUM,
    High = TERMAGE_CELL_RESOLUTION_HIGH,
    Extra = TERMAGE_CELL_RESOLUTION_EXTRA
};

enum class CellDither : int
{
    Inherit = TERMAGE_CELL_DITHER_INHERIT,
    Off = TERMAGE_CELL_DITHER_OFF,
    Fs = TERMAGE_CELL_DITHER_FS
};

enum class BlockfitGlyphs : int
{
    Inherit = TERMAGE_BLOCKFIT_GLYPHS_INHERIT,
    Minimal = TERMAGE_BLOCKFIT_GLYPHS_MINIMAL,
    Standard = TERMAGE_BLOCKFIT_GLYPHS_STANDARD,
    Full = TERMAGE_BLOCKFIT_GLYPHS_FULL
};

inline constexpr int k_versionMajor = TERMAGE_VERSION_MAJOR;
inline constexpr int k_versionMinor = TERMAGE_VERSION_MINOR;
inline constexpr int k_versionPatch = TERMAGE_VERSION_PATCH;
inline constexpr int k_defaultProbeTimeoutMs = TERMAGE_DEFAULT_PROBE_TIMEOUT_MS;
inline constexpr uint32_t k_maxImageDimension = TERMAGE_MAX_IMAGE_DIMENSION;
inline constexpr uint32_t k_maxImagePixels = TERMAGE_MAX_IMAGE_PIXELS;
inline constexpr uint32_t k_maxPngUncompressedBytes = TERMAGE_MAX_PNG_UNCOMPRESSED_BYTES;
inline constexpr uint32_t k_defaultBgRgba = TERMAGE_DEFAULT_BG_RGBA;
inline constexpr uint32_t k_kittyGraphicsMaxChunkRaw = TERMAGE_KITTY_GRAPHICS_MAX_CHUNK_RAW;

[[nodiscard]] inline const char *Version() noexcept { return termage_version(); }

[[nodiscard]] inline const char *StatusString(Status status) noexcept
{
    return termage_status_string(static_cast<termage_status>(status));
}

[[nodiscard]] inline Status FromCStatus(termage_status status) noexcept
{
    return static_cast<Status>(static_cast<int>(status));
}

[[nodiscard]] inline Protocol FromCProtocol(termage_protocol protocol) noexcept
{
    return static_cast<Protocol>(static_cast<int>(protocol));
}

} // namespace termage

#endif /* TERMAGE_ABI_HPP */
