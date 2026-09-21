#ifndef TERMAGE_ANIMATION_HPP
#define TERMAGE_ANIMATION_HPP

#include <termage/placement.hpp>
#include <termage/result.hpp>
#include <termage/types.hpp>

namespace termage
{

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

    /* Copy a validated native-format frame into the bounded streaming queue.
     * The C frame-reference/source APIs intentionally remain C-only until a
     * binding can express their accepting-thread lifetime contract:
     * termage_animation_push_frame_ref and termage_animation_set_source. */
    [[nodiscard]] Status PushFrameCopy(const termage_frame_view &view,
                                       uint64_t ptsNs,
                                       uint64_t durationNs) noexcept
    {
        if (m_animation == nullptr)
        {
            return Status::InvalidArgument;
        }

        return FromCStatus(termage_animation_push_frame_copy(
            m_animation, &view, ptsNs, durationNs));
    }

    [[nodiscard]] Status SetOptions(
        const termage_animation_options &options) noexcept
    {
        if (m_animation == nullptr)
        {
            return Status::InvalidArgument;
        }

        return FromCStatus(
            termage_animation_set_options(m_animation, &options));
    }

    [[nodiscard]] Status EndStream() noexcept
    {
        if (m_animation == nullptr)
        {
            return Status::InvalidArgument;
        }

        return FromCStatus(termage_animation_end_stream(m_animation));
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

} // namespace termage

#endif /* TERMAGE_ANIMATION_HPP */
