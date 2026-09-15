#ifndef TERMAGE_HPP
#define TERMAGE_HPP

/* termage — header-only C++20 binding over the frozen C ABI (termage.h).
 *
 * DStyle-Cpp + DStyle-Cpp-Ownership:
 *   - namespace termage
 *   - RAII move-only Context / Image
 *   - Status-bearing Result<T> (no exceptions across the C boundary)
 *   - enum class mirrors of ABI enums, pinned by static_assert
 *
 * Ownership:
 *   - Context owns the C termage_context; destructor calls destroy.
 *   - Image owns the C termage_image; destructor calls destroy.
 *   - Images are independent caller-owned handles and may outlive Context.
 *     A live Context is still required for drawing.
 *   - Animation owns the C termage_animation; it is bound to the Context that
 *     created it. The Context tracks bound animations and destroys them before
 *     its C handle, so wrapper destruction remains safe even if scope order is
 *     accidental. Explicit `Animation::Release()` transfers responsibility to
 *     the caller, who must destroy the C handle before its Context.
 *   - Never throw across the C ABI; all failures surface as Status / Result.
 */

#include <termage.h>

#include <cstddef>
#include <cstdint>
#include <utility>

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
    Protocol = TERMAGE_STATUS_PROTOCOL
};

enum class Protocol : int
{
    None = TERMAGE_PROTOCOL_NONE,
    Halfblock = TERMAGE_PROTOCOL_HALFBLOCK,
    Sixel = TERMAGE_PROTOCOL_SIXEL,
    Iterm2 = TERMAGE_PROTOCOL_ITERM2,
    KittyGraphics = TERMAGE_PROTOCOL_KITTY_GRAPHICS
};

static_assert(static_cast<int>(Status::Ok) == TERMAGE_STATUS_OK);
static_assert(static_cast<int>(Status::InvalidArgument)
              == TERMAGE_STATUS_INVALID_ARGUMENT);
static_assert(static_cast<int>(Status::OutOfMemory)
              == TERMAGE_STATUS_OUT_OF_MEMORY);
static_assert(static_cast<int>(Status::Io) == TERMAGE_STATUS_IO);
static_assert(static_cast<int>(Status::Timeout) == TERMAGE_STATUS_TIMEOUT);
static_assert(static_cast<int>(Status::Unsupported)
              == TERMAGE_STATUS_UNSUPPORTED);
static_assert(static_cast<int>(Status::Decode) == TERMAGE_STATUS_DECODE);
static_assert(static_cast<int>(Status::Encode) == TERMAGE_STATUS_ENCODE);
static_assert(static_cast<int>(Status::Protocol) == TERMAGE_STATUS_PROTOCOL);

static_assert(static_cast<int>(Protocol::None) == TERMAGE_PROTOCOL_NONE);
static_assert(static_cast<int>(Protocol::Halfblock)
              == TERMAGE_PROTOCOL_HALFBLOCK);
static_assert(static_cast<int>(Protocol::Sixel) == TERMAGE_PROTOCOL_SIXEL);
static_assert(static_cast<int>(Protocol::Iterm2) == TERMAGE_PROTOCOL_ITERM2);
static_assert(static_cast<int>(Protocol::KittyGraphics)
              == TERMAGE_PROTOCOL_KITTY_GRAPHICS);

inline constexpr int k_versionMajor = TERMAGE_VERSION_MAJOR;
inline constexpr int k_versionMinor = TERMAGE_VERSION_MINOR;
inline constexpr int k_versionPatch = TERMAGE_VERSION_PATCH;
inline constexpr int k_defaultProbeTimeoutMs = TERMAGE_DEFAULT_PROBE_TIMEOUT_MS;
inline constexpr uint32_t k_maxImageDimension = TERMAGE_MAX_IMAGE_DIMENSION;
inline constexpr uint32_t k_maxImagePixels = TERMAGE_MAX_IMAGE_PIXELS;
inline constexpr uint32_t k_maxPngUncompressedBytes =
    TERMAGE_MAX_PNG_UNCOMPRESSED_BYTES;
inline constexpr uint32_t k_defaultBgRgba = TERMAGE_DEFAULT_BG_RGBA;
inline constexpr uint32_t k_kittyGraphicsMaxChunkRaw =
    TERMAGE_KITTY_GRAPHICS_MAX_CHUNK_RAW;

[[nodiscard]] inline const char *Version() noexcept
{
    return termage_version();
}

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

/* ------------------------------ Result -------------------------------- */

template <typename T>
class Result
{
public:
    explicit Result(Status status) noexcept : m_status(status), m_value()
    {
    }

    explicit Result(T value) noexcept
        : m_status(Status::Ok), m_value(std::move(value))
    {
    }

    Result(Result &&other) noexcept = default;
    Result &operator=(Result &&other) noexcept = default;

    Result(const Result &) = delete;
    Result &operator=(const Result &) = delete;

    ~Result() = default;

    [[nodiscard]] bool Ok() const noexcept
    {
        return m_status == Status::Ok;
    }

    [[nodiscard]] explicit operator bool() const noexcept
    {
        return Ok();
    }

    [[nodiscard]] Status GetStatus() const noexcept
    {
        return m_status;
    }

    [[nodiscard]] T &Value() & noexcept
    {
        return m_value;
    }

    [[nodiscard]] const T &Value() const & noexcept
    {
        return m_value;
    }

    [[nodiscard]] T &&Value() && noexcept
    {
        return std::move(m_value);
    }

private:
    Status m_status;
    T m_value;
};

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
};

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

/* ------------------------------- Image -------------------------------- */

class Image
{
public:
    Image() noexcept = default;

    Image(Image &&other) noexcept : m_image(other.m_image)
    {
        other.m_image = nullptr;
    }

    Image &operator=(Image &&other) noexcept
    {
        if (this != &other)
        {
            Reset();
            m_image = other.m_image;
            other.m_image = nullptr;
        }
        return *this;
    }

    Image(const Image &) = delete;
    Image &operator=(const Image &) = delete;

    ~Image()
    {
        Reset();
    }

    [[nodiscard]] explicit operator bool() const noexcept
    {
        return m_image != nullptr;
    }

    [[nodiscard]] bool IsValid() const noexcept
    {
        return m_image != nullptr;
    }

    [[nodiscard]] Result<Size> GetSize() const noexcept
    {
        if (m_image == nullptr)
        {
            return Result<Size>(Status::InvalidArgument);
        }

        uint32_t width = 0;
        uint32_t height = 0;
        const termage_status status =
            termage_image_get_size(m_image, &width, &height);

        if (status != TERMAGE_STATUS_OK)
        {
            return Result<Size>(FromCStatus(status));
        }

        Size size;
        size.width = width;
        size.height = height;
        return Result<Size>(size);
    }

    /* Relinquish ownership of the C handle. Caller becomes responsible for
     * termage_image_destroy. */
    [[nodiscard]] termage_image *Release() noexcept
    {
        termage_image *handle = m_image;
        m_image = nullptr;
        return handle;
    }

    [[nodiscard]] termage_image *Get() const noexcept
    {
        return m_image;
    }

private:
    friend class Context;

    explicit Image(termage_image *image) noexcept : m_image(image)
    {
    }

    void Reset() noexcept
    {
        if (m_image != nullptr)
        {
            termage_image_destroy(m_image);
            m_image = nullptr;
        }
    }

    termage_image *m_image = nullptr;
};

/* ----------------------------- Animation ------------------------------- */

class Context;

class Animation
{
public:
    Animation() noexcept = default;

    Animation(Animation &&other) noexcept
        : m_animation(other.m_animation), m_context(other.m_context),
          m_link(other.m_link), m_next(other.m_next)
    {
        if (m_link != nullptr)
        {
            *m_link = this;
        }
        if (m_next != nullptr)
        {
            m_next->m_link = &m_next;
        }
        other.m_animation = nullptr;
        other.m_context = nullptr;
        other.m_link = nullptr;
        other.m_next = nullptr;
    }

    Animation &operator=(Animation &&other) noexcept
    {
        if (this != &other)
        {
            Reset();
            m_animation = other.m_animation;
            m_context = other.m_context;
            m_link = other.m_link;
            m_next = other.m_next;
            if (m_link != nullptr)
            {
                *m_link = this;
            }
            if (m_next != nullptr)
            {
                m_next->m_link = &m_next;
            }
            other.m_animation = nullptr;
            other.m_context = nullptr;
            other.m_link = nullptr;
            other.m_next = nullptr;
        }
        return *this;
    }

    Animation(const Animation &) = delete;
    Animation &operator=(const Animation &) = delete;

    ~Animation()
    {
        Reset();
    }

    [[nodiscard]] explicit operator bool() const noexcept
    {
        return m_animation != nullptr;
    }

    [[nodiscard]] bool IsValid() const noexcept
    {
        return m_animation != nullptr;
    }

    [[nodiscard]] Status FeedFrame(const uint8_t *rgba, uint32_t width,
                                   uint32_t height, uint32_t stride,
                                   uint32_t delayMs) noexcept
    {
        if (m_animation == nullptr)
        {
            return Status::InvalidArgument;
        }

        return FromCStatus(termage_animation_feed_frame(
            m_animation, rgba, width, height, stride, delayMs));
    }

    [[nodiscard]] Status SetLoop(uint32_t loopCount) noexcept
    {
        if (m_animation == nullptr)
        {
            return Status::InvalidArgument;
        }

        return FromCStatus(
            termage_animation_set_loop(m_animation, loopCount));
    }

    [[nodiscard]] Result<uint32_t> GetFrameCount() const noexcept
    {
        if (m_animation == nullptr)
        {
            return Result<uint32_t>(Status::InvalidArgument);
        }

        uint32_t count = 0;
        const termage_status status =
            termage_animation_get_frame_count(m_animation, &count);
        if (status != TERMAGE_STATUS_OK)
        {
            return Result<uint32_t>(FromCStatus(status));
        }
        return Result<uint32_t>(count);
    }

    [[nodiscard]] Result<Size> GetSize() const noexcept
    {
        if (m_animation == nullptr)
        {
            return Result<Size>(Status::InvalidArgument);
        }

        uint32_t width = 0;
        uint32_t height = 0;
        const termage_status status =
            termage_animation_get_size(m_animation, &width, &height);
        if (status != TERMAGE_STATUS_OK)
        {
            return Result<Size>(FromCStatus(status));
        }

        Size size;
        size.width = width;
        size.height = height;
        return Result<Size>(size);
    }

    [[nodiscard]] Result<uint32_t> GetFrameDelay(uint32_t index) const noexcept
    {
        if (m_animation == nullptr)
        {
            return Result<uint32_t>(Status::InvalidArgument);
        }

        uint32_t delay = 0;
        const termage_status status = termage_animation_get_frame_delay(
            m_animation, index, &delay);
        if (status != TERMAGE_STATUS_OK)
        {
            return Result<uint32_t>(FromCStatus(status));
        }
        return Result<uint32_t>(delay);
    }

    [[nodiscard]] Result<FramePixels> GetFramePixels(uint32_t index) const noexcept
    {
        if (m_animation == nullptr)
        {
            return Result<FramePixels>(Status::InvalidArgument);
        }

        const uint8_t *rgba = nullptr;
        uint32_t stride = 0;
        const termage_status status = termage_animation_get_frame_pixels(
            m_animation, index, &rgba, &stride);
        if (status != TERMAGE_STATUS_OK)
        {
            return Result<FramePixels>(FromCStatus(status));
        }

        FramePixels pixels;
        pixels.rgba = rgba;
        pixels.stride = stride;
        return Result<FramePixels>(pixels);
    }

    [[nodiscard]] Result<uint64_t> Play(uint64_t nowMs) noexcept
    {
        return Play(nullptr, nowMs);
    }

    [[nodiscard]] Result<uint64_t> Play(const Placement &placement,
                                        uint64_t nowMs) noexcept
    {
        const termage_placement cPlacement = placement.ToC();
        return Play(&cPlacement, nowMs);
    }

    [[nodiscard]] Result<uint64_t> Tick(uint64_t nowMs) noexcept
    {
        if (m_animation == nullptr)
        {
            return Result<uint64_t>(Status::InvalidArgument);
        }

        uint64_t nextDueMs = 0;
        const termage_status status = termage_animation_tick(
            m_animation, nowMs, &nextDueMs);
        if (status != TERMAGE_STATUS_OK)
        {
            return Result<uint64_t>(FromCStatus(status));
        }
        return Result<uint64_t>(nextDueMs);
    }

    [[nodiscard]] Status Stop() noexcept
    {
        if (m_animation == nullptr)
        {
            return Status::InvalidArgument;
        }

        return FromCStatus(termage_animation_stop(m_animation));
    }

    /* Relinquish ownership of the C handle. */
    [[nodiscard]] termage_animation *Release() noexcept
    {
        termage_animation *handle = m_animation;
        m_animation = nullptr;
        /* The caller now owns the bound C handle and must destroy it before
         * the creating Context, so it no longer belongs to this registry. */
        Detach();
        return handle;
    }

    [[nodiscard]] termage_animation *Get() const noexcept
    {
        return m_animation;
    }

private:
    friend class Context;

    explicit Animation(termage_animation *animation) noexcept
        : m_animation(animation)
    {
    }

    [[nodiscard]] Result<uint64_t> Play(const termage_placement *placement,
                                        uint64_t nowMs) noexcept
    {
        if (m_animation == nullptr)
        {
            return Result<uint64_t>(Status::InvalidArgument);
        }

        uint64_t nextDueMs = 0;
        const termage_status status = termage_animation_play(
            m_animation, placement, nowMs, &nextDueMs);
        if (status != TERMAGE_STATUS_OK)
        {
            return Result<uint64_t>(FromCStatus(status));
        }
        return Result<uint64_t>(nextDueMs);
    }

    void Reset() noexcept
    {
        if (m_animation != nullptr)
        {
            termage_animation_destroy(m_animation);
            m_animation = nullptr;
        }
        Detach();
    }

    void Attach(Context *context) noexcept;

    void Detach() noexcept
    {
        if (m_link != nullptr)
        {
            *m_link = m_next;
            if (m_next != nullptr)
            {
                m_next->m_link = m_link;
            }
        }
        m_context = nullptr;
        m_link = nullptr;
        m_next = nullptr;
    }

    termage_animation *m_animation = nullptr;
    Context *m_context = nullptr;
    Animation **m_link = nullptr;
    Animation *m_next = nullptr;
};

/* ------------------------------ Context ------------------------------- */

class Context
{
public:
    Context() noexcept = default;

    Context(Context &&other) noexcept
        : m_context(other.m_context), m_animations(other.m_animations)
    {
        if (m_animations != nullptr)
        {
            m_animations->m_link = &m_animations;
            for (Animation *animation = m_animations; animation != nullptr;
                 animation = animation->m_next)
            {
                animation->m_context = this;
            }
        }
        other.m_context = nullptr;
        other.m_animations = nullptr;
    }

    Context &operator=(Context &&other) noexcept
    {
        if (this != &other)
        {
            Reset();
            m_context = other.m_context;
            m_animations = other.m_animations;
            if (m_animations != nullptr)
            {
                m_animations->m_link = &m_animations;
                for (Animation *animation = m_animations;
                     animation != nullptr; animation = animation->m_next)
                {
                    animation->m_context = this;
                }
            }
            other.m_context = nullptr;
            other.m_animations = nullptr;
        }
        return *this;
    }

    Context(const Context &) = delete;
    Context &operator=(const Context &) = delete;

    ~Context()
    {
        Reset();
    }

    [[nodiscard]] static Result<Context> Create() noexcept
    {
        return Create(Config{});
    }

    [[nodiscard]] static Result<Context> Create(const Config &config) noexcept
    {
        termage_context *handle = nullptr;
        const termage_config cConfig = config.ToC();
        const termage_status status = termage_context_create(&handle, &cConfig);

        if (status != TERMAGE_STATUS_OK)
        {
            return Result<Context>(FromCStatus(status));
        }

        if (handle == nullptr)
        {
            return Result<Context>(Status::OutOfMemory);
        }

        return Result<Context>(Context(handle));
    }

    [[nodiscard]] explicit operator bool() const noexcept
    {
        return m_context != nullptr;
    }

    [[nodiscard]] bool IsValid() const noexcept
    {
        return m_context != nullptr;
    }

    [[nodiscard]] Result<Protocol> GetProtocol() const noexcept
    {
        if (m_context == nullptr)
        {
            return Result<Protocol>(Status::InvalidArgument);
        }

        termage_protocol protocol = TERMAGE_PROTOCOL_NONE;
        const termage_status status =
            termage_context_get_protocol(m_context, &protocol);

        if (status != TERMAGE_STATUS_OK)
        {
            return Result<Protocol>(FromCStatus(status));
        }

        return Result<Protocol>(FromCProtocol(protocol));
    }

    [[nodiscard]] Result<CellMetrics> GetCellMetrics() const noexcept
    {
        if (m_context == nullptr)
        {
            return Result<CellMetrics>(Status::InvalidArgument);
        }

        termage_cell_metrics metrics{};
        const termage_status status =
            termage_context_get_cell_metrics(m_context, &metrics);

        if (status != TERMAGE_STATUS_OK)
        {
            return Result<CellMetrics>(FromCStatus(status));
        }

        return Result<CellMetrics>(CellMetrics::FromC(metrics));
    }

    [[nodiscard]] Status Detect(int ttyFd) noexcept
    {
        if (m_context == nullptr)
        {
            return Status::InvalidArgument;
        }

        return FromCStatus(termage_detect(m_context, ttyFd));
    }

    [[nodiscard]] Status ProbeBegin() noexcept
    {
        if (m_context == nullptr)
        {
            return Status::InvalidArgument;
        }

        return FromCStatus(termage_probe_begin(m_context));
    }

    [[nodiscard]] Status ProbeFeed(const void *data, std::size_t size) noexcept
    {
        if (m_context == nullptr)
        {
            return Status::InvalidArgument;
        }

        return FromCStatus(termage_probe_feed(m_context, data, size));
    }

    [[nodiscard]] Result<Protocol> ProbeEnd() noexcept
    {
        if (m_context == nullptr)
        {
            return Result<Protocol>(Status::InvalidArgument);
        }

        termage_protocol protocol = TERMAGE_PROTOCOL_NONE;
        const termage_status status = termage_probe_end(m_context, &protocol);

        if (status != TERMAGE_STATUS_OK)
        {
            return Result<Protocol>(FromCStatus(status));
        }

        return Result<Protocol>(FromCProtocol(protocol));
    }

    [[nodiscard]] Status ProbeReadPassthrough(void *data, std::size_t capacity,
                                               std::size_t *size) noexcept
    {
        if (m_context == nullptr)
        {
            return Status::InvalidArgument;
        }

        return FromCStatus(termage_probe_read_passthrough(m_context, data,
                                                           capacity, size));
    }

    [[nodiscard]] Result<Image> Load(const void *data, std::size_t size) noexcept
    {
        return LoadImage(termage_image_load, data, size);
    }

    [[nodiscard]] Result<Image> LoadFile(const char *path) noexcept
    {
        return LoadImagePath(termage_image_load_file, path);
    }

    [[nodiscard]] Result<Image> LoadPng(const void *data,
                                        std::size_t size) noexcept
    {
        return LoadImage(termage_image_load_png, data, size);
    }

    [[nodiscard]] Result<Image> LoadPngFile(const char *path) noexcept
    {
        return LoadImagePath(termage_image_load_png_file, path);
    }

    [[nodiscard]] Result<Image> LoadJpeg(const void *data,
                                         std::size_t size) noexcept
    {
        return LoadImage(termage_image_load_jpeg, data, size);
    }

    [[nodiscard]] Result<Image> LoadWebp(const void *data,
                                         std::size_t size) noexcept
    {
        return LoadImage(termage_image_load_webp, data, size);
    }

    [[nodiscard]] Result<Image> LoadGif(const void *data,
                                        std::size_t size) noexcept
    {
        return LoadImage(termage_image_load_gif, data, size);
    }

    [[nodiscard]] Result<Image> CreateRgba(const uint8_t *rgba, uint32_t width,
                                           uint32_t height,
                                           uint32_t stride) noexcept
    {
        if (m_context == nullptr)
        {
            return Result<Image>(Status::InvalidArgument);
        }

        termage_image *handle = nullptr;
        const termage_status status = termage_image_create_rgba(
            m_context, rgba, width, height, stride, &handle);

        if (status != TERMAGE_STATUS_OK)
        {
            return Result<Image>(FromCStatus(status));
        }

        if (handle == nullptr)
        {
            return Result<Image>(Status::OutOfMemory);
        }

        return Result<Image>(Image(handle));
    }

    [[nodiscard]] Result<Animation> CreateAnimation() noexcept
    {
        if (m_context == nullptr)
        {
            return Result<Animation>(Status::InvalidArgument);
        }

        termage_animation *handle = nullptr;
        const termage_status status =
            termage_animation_create(m_context, &handle);
        if (status != TERMAGE_STATUS_OK)
        {
            return Result<Animation>(FromCStatus(status));
        }

        if (handle == nullptr)
        {
            return Result<Animation>(Status::OutOfMemory);
        }

        Animation animation(handle);
        animation.Attach(this);
        return Result<Animation>(std::move(animation));
    }

    [[nodiscard]] Result<Animation> LoadGifAnimation(const void *data,
                                                     std::size_t size) noexcept
    {
        return LoadAnimation(termage_animation_load_gif, data, size);
    }

    [[nodiscard]] Result<Animation> LoadWebpAnimation(const void *data,
                                                      std::size_t size) noexcept
    {
        return LoadAnimation(termage_animation_load_webp, data, size);
    }

    [[nodiscard]] Status Draw(const Image &image) noexcept
    {
        return Draw(image, nullptr);
    }

    [[nodiscard]] Status Draw(const Image &image,
                              const Placement &placement) noexcept
    {
        const termage_placement cPlacement = placement.ToC();
        return Draw(image, &cPlacement);
    }

    [[nodiscard]] Status ClearScreen() noexcept
    {
        if (m_context == nullptr)
        {
            return Status::InvalidArgument;
        }

        return FromCStatus(termage_clear_screen(m_context));
    }

    [[nodiscard]] Status ClearRegion(uint32_t col, uint32_t row, uint32_t cols,
                                     uint32_t rows) noexcept
    {
        if (m_context == nullptr)
        {
            return Status::InvalidArgument;
        }

        return FromCStatus(termage_clear_region(m_context, col, row, cols, rows));
    }

    [[nodiscard]] Status Flush() noexcept
    {
        if (m_context == nullptr)
        {
            return Status::InvalidArgument;
        }

        return FromCStatus(termage_flush(m_context));
    }

    [[nodiscard]] termage_context *Release() noexcept
    {
        /* Do not leave a C animation holding a context that this wrapper no
         * longer owns. Its handle is destroyed while the context is live. */
        DestroyBoundAnimations();
        termage_context *handle = m_context;
        m_context = nullptr;
        return handle;
    }

    [[nodiscard]] termage_context *Get() const noexcept
    {
        return m_context;
    }

private:
    friend class Animation;

    explicit Context(termage_context *context) noexcept : m_context(context)
    {
    }

    void Reset() noexcept
    {
        DestroyBoundAnimations();
        if (m_context != nullptr)
        {
            termage_context_destroy(m_context);
            m_context = nullptr;
        }
    }

    [[nodiscard]] Status Draw(const Image &image,
                              const termage_placement *placement) noexcept
    {
        if (m_context == nullptr || !image.IsValid())
        {
            return Status::InvalidArgument;
        }

        return FromCStatus(termage_draw(m_context, image.Get(), placement));
    }

    using LoadBytesFn = termage_status (*)(termage_context *, const void *,
                                           size_t, termage_image **);
    using LoadPathFn = termage_status (*)(termage_context *, const char *,
                                           termage_image **);
    using LoadAnimationFn = termage_status (*)(termage_context *, const void *,
                                               std::size_t,
                                               termage_animation **);

    [[nodiscard]] Result<Image> LoadImage(LoadBytesFn loadFn, const void *data,
                                          std::size_t size) noexcept
    {
        if (m_context == nullptr || loadFn == nullptr)
        {
            return Result<Image>(Status::InvalidArgument);
        }

        termage_image *handle = nullptr;
        const termage_status status = loadFn(m_context, data, size, &handle);

        if (status != TERMAGE_STATUS_OK)
        {
            return Result<Image>(FromCStatus(status));
        }

        if (handle == nullptr)
        {
            return Result<Image>(Status::OutOfMemory);
        }

        return Result<Image>(Image(handle));
    }

    [[nodiscard]] Result<Image> LoadImagePath(LoadPathFn loadFn,
                                              const char *path) noexcept
    {
        if (m_context == nullptr || loadFn == nullptr || path == nullptr)
        {
            return Result<Image>(Status::InvalidArgument);
        }

        termage_image *handle = nullptr;
        const termage_status status = loadFn(m_context, path, &handle);

        if (status != TERMAGE_STATUS_OK)
        {
            return Result<Image>(FromCStatus(status));
        }

        if (handle == nullptr)
        {
            return Result<Image>(Status::OutOfMemory);
        }

        return Result<Image>(Image(handle));
    }

    [[nodiscard]] Result<Animation> LoadAnimation(LoadAnimationFn loadFn,
                                                   const void *data,
                                                   std::size_t size) noexcept
    {
        if (m_context == nullptr || loadFn == nullptr)
        {
            return Result<Animation>(Status::InvalidArgument);
        }

        termage_animation *handle = nullptr;
        const termage_status status = loadFn(m_context, data, size, &handle);
        if (status != TERMAGE_STATUS_OK)
        {
            return Result<Animation>(FromCStatus(status));
        }

        if (handle == nullptr)
        {
            return Result<Animation>(Status::OutOfMemory);
        }

        Animation animation(handle);
        animation.Attach(this);
        return Result<Animation>(std::move(animation));
    }

    void DestroyBoundAnimations() noexcept
    {
        while (m_animations != nullptr)
        {
            m_animations->Reset();
        }
    }

    termage_context *m_context = nullptr;
    Animation *m_animations = nullptr;
};

inline void Animation::Attach(Context *context) noexcept
{
    if (context == nullptr)
    {
        return;
    }

    m_context = context;
    m_link = &context->m_animations;
    m_next = context->m_animations;
    if (m_next != nullptr)
    {
        m_next->m_link = &m_next;
    }
    context->m_animations = this;
}

} // namespace termage

#endif /* TERMAGE_HPP */
