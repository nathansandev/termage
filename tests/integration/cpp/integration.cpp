#include <termage/termage.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <utility>

struct Capture
{
    std::array<unsigned char, 4096> data{};
    std::size_t size = 0U;
    unsigned int calls = 0U;
};

static int CaptureWrite(void *user_data, const void *data, std::size_t size)
{
    auto *capture = static_cast<Capture *>(user_data);
    if (capture->size > capture->data.size()
        || size > capture->data.size() - capture->size)
    {
        return 1;
    }
    if (size != 0U)
    {
        std::memcpy(capture->data.data() + capture->size, data, size);
    }
    capture->size += size;
    capture->calls += 1U;
    return 0;
}

static bool ContainsBytes(const Capture &capture,
                          const unsigned char *needle,
                          std::size_t needle_size)
{
    if (needle_size == 0U || capture.size < needle_size)
    {
        return false;
    }
    for (std::size_t offset = 0U;
         offset + needle_size <= capture.size;
         ++offset)
    {
        if (std::memcmp(capture.data.data() + offset, needle, needle_size) == 0)
        {
            return true;
        }
    }
    return false;
}

int main()
{
    const char *version = termage::Version();
    if (version == nullptr || std::strcmp(version, TERMAGE_VERSION_STRING) != 0)
    {
        return 1;
    }

    Capture capture;
    termage::Config config;
    config.ProtocolOverride(termage::Protocol::Halfblock)
        .ColorDepthHint(24)
        .BackgroundRgba(0xFF000000U)
        .WriteFn(CaptureWrite, &capture);

    auto context_result = termage::Context::Create(config);
    if (!context_result.Ok())
    {
        return 1;
    }
    termage::Context context = std::move(context_result).Value();

    std::array<std::uint8_t, 4U * 2U * 4U> pixels{};
    for (std::size_t column = 0U; column < 4U; ++column)
    {
        pixels[column * 4U] = 255U;
        pixels[column * 4U + 3U] = 255U;
        pixels[16U + column * 4U + 1U] = 255U;
        pixels[16U + column * 4U + 3U] = 255U;
    }

    auto image_result = context.CreateRgba(pixels.data(), 4U, 2U, 16U);
    if (!image_result.Ok())
    {
        return 1;
    }
    termage::Image image = std::move(image_result).Value();

    termage::Placement placement;
    placement.Cols(4U).Rows(2U).PreserveAspect(false).HAlign(-1).VAlign(-1);
    if (context.Draw(image, placement) != termage::Status::Ok
        || context.Flush() != termage::Status::Ok)
    {
        return 1;
    }

    const auto protocol = context.GetProtocol();
    if (!protocol.Ok() || protocol.Value() != termage::Protocol::Halfblock)
    {
        return 1;
    }

    const unsigned char sgr[] = "38;2;255;0;0";
    const unsigned char block[] = {0xE2U, 0x96U, 0x80U};
    const unsigned char reset[] = {0x1BU, '[', '0', 'm', '\n'};
    if (capture.calls == 0U || capture.size == 0U
        || !ContainsBytes(capture, sgr, sizeof(sgr) - 1U)
        || !ContainsBytes(capture, block, sizeof(block))
        || !ContainsBytes(capture, reset, sizeof(reset)))
    {
        return 1;
    }
    return 0;
}
