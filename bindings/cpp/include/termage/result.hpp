#ifndef TERMAGE_RESULT_HPP
#define TERMAGE_RESULT_HPP

#include <termage/abi.hpp>

#include <utility>

namespace termage
{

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

} // namespace termage

#endif /* TERMAGE_RESULT_HPP */
