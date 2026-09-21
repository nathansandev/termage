#ifndef TERMAGE_CONTEXT_HPP
#define TERMAGE_CONTEXT_HPP

#include <termage/animation.hpp>
#include <termage/config.hpp>
#include <termage/image.hpp>
#include <termage/placement.hpp>
#include <termage/result.hpp>
#include <termage/types.hpp>

#include <cstddef>
#include <utility>

namespace termage
{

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

#endif /* TERMAGE_CONTEXT_HPP */
