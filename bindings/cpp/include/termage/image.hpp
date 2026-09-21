#ifndef TERMAGE_IMAGE_HPP
#define TERMAGE_IMAGE_HPP

#include <termage/result.hpp>
#include <termage/types.hpp>

namespace termage
{

class Context;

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

} // namespace termage

#endif /* TERMAGE_IMAGE_HPP */
