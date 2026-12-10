#include <termage/termage.hpp>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <utility>

struct Capture
{
    std::size_t bytes = 0U;
    unsigned int calls = 0U;
};

static int CaptureWrite(void *user_data, const void *, std::size_t size)
{
    auto *capture = static_cast<Capture *>(user_data);
    capture->bytes += size;
    capture->calls += 1U;
    return 0;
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
        .WriteFn(CaptureWrite, &capture);
    auto context_result = termage::Context::Create(config);
    if (!context_result.Ok())
    {
        return 1;
    }
    termage::Context context = std::move(context_result).Value();

    const std::uint8_t pixel[4] = {255U, 0U, 0U, 255U};
    auto image_result = context.CreateRgba(pixel, 1U, 1U, 4U);
    if (!image_result.Ok())
    {
        return 1;
    }
    termage::Image image = std::move(image_result).Value();
    termage::Placement placement;
    placement.Cols(2U).Rows(2U);
    if (context.Draw(image, placement) != termage::Status::Ok
        || context.Flush() != termage::Status::Ok
        || capture.calls == 0U || capture.bytes == 0U)
    {
        return 1;
    }
    return 0;
}
