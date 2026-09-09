/* Self-checking C++ binding smoke test.
 *
 * Exercises decode (PNG load + create_rgba) and halfblock emit through the
 * header-only wrapper. Captures output via write_fn — no real tty required.
 *
 * Build (from repo root, with build/libtermage.a present):
 *   g++ -std=c++20 -Wall -Wextra -Wpedantic -Werror \
 *       -I bindings/cpp/include -I include \
 *       samples/cpp/smoke.cpp -o /tmp/termage_cpp_smoke \
 *       build/libtermage.a -lm
 */

#include <termage/termage.hpp>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace
{

struct Capture
{
    std::vector<uint8_t> data;
    int calls = 0;
};

int CaptureWrite(void *userData, const void *data, std::size_t size)
{
    auto *capture = static_cast<Capture *>(userData);

    if (size > 0 && data == nullptr)
    {
        return 1;
    }

    if (size > 0)
    {
        const auto *bytes = static_cast<const uint8_t *>(data);
        capture->data.insert(capture->data.end(), bytes, bytes + size);
    }

    capture->calls += 1;
    return 0;
}

bool CaptureContains(const Capture &capture, const char *text)
{
    const std::size_t needleSize = std::strlen(text);

    if (needleSize == 0 || needleSize > capture.data.size())
    {
        return false;
    }

    const auto *hay = capture.data.data();
    const std::size_t haySize = capture.data.size();

    for (std::size_t i = 0; i + needleSize <= haySize; ++i)
    {
        if (std::memcmp(hay + i, text, needleSize) == 0)
        {
            return true;
        }
    }

    return false;
}

#define CHECK(cond)                                                            \
    do                                                                         \
    {                                                                          \
        if (!(cond))                                                           \
        {                                                                      \
            std::fprintf(stderr, "FAIL: %s:%d: %s\n", __FILE__, __LINE__,      \
                         #cond);                                               \
            return 1;                                                          \
        }                                                                      \
    } while (0)

} // namespace

int main(int argc, char **argv)
{
    const char *pngPath = "samples/data/chicky_512.png";

    if (argc >= 2)
    {
        pngPath = argv[1];
    }

    /* Version string is non-empty and matches the ABI macros. */
    const char *version = termage::Version();
    CHECK(version != nullptr);
    CHECK(version[0] != '\0');
    CHECK(termage::k_versionMajor == TERMAGE_VERSION_MAJOR);
    CHECK(termage::StatusString(termage::Status::Ok) != nullptr);

    Capture capture;
    termage::Config config;
    config.WriteFd(-1)
        .WriteFn(CaptureWrite, &capture)
        .ProtocolOverride(termage::Protocol::Halfblock)
        .ColorDepthHint(24)
        .BackgroundRgba(termage::k_defaultBgRgba);

    termage::Result<termage::Context> contextResult =
        termage::Context::Create(config);
    CHECK(contextResult.Ok());
    termage::Context context = std::move(contextResult).Value();
    CHECK(context.IsValid());

    /* Protocol stays NONE until detect/draw applies the override. */
    termage::Result<termage::Protocol> protocolResult = context.GetProtocol();
    CHECK(protocolResult.Ok());
    CHECK(protocolResult.Value() == termage::Protocol::None);

    /* Decode path: load a real PNG fixture via the sniffing loader. */
    termage::Result<termage::Image> loadResult = context.LoadFile(pngPath);
    CHECK(loadResult.Ok());
    termage::Image image = std::move(loadResult).Value();
    CHECK(image.IsValid());

    termage::Result<termage::Size> sizeResult = image.GetSize();
    CHECK(sizeResult.Ok());
    CHECK(sizeResult.Value().width == 512U);
    CHECK(sizeResult.Value().height == 512U);

    /* Explicit PNG loader on the same bytes path (file). */
    termage::Result<termage::Image> pngResult = context.LoadPngFile(pngPath);
    CHECK(pngResult.Ok());
    termage::Image pngImage = std::move(pngResult).Value();
    CHECK(pngImage.IsValid());

    /* create_rgba path: 4x2 red/green bands. */
    uint8_t pixels[4 * 2 * 4];
    for (uint32_t i = 0; i < 4U; ++i)
    {
        pixels[i * 4U + 0U] = 255;
        pixels[i * 4U + 1U] = 0;
        pixels[i * 4U + 2U] = 0;
        pixels[i * 4U + 3U] = 255;
        pixels[16U + i * 4U + 0U] = 0;
        pixels[16U + i * 4U + 1U] = 255;
        pixels[16U + i * 4U + 2U] = 0;
        pixels[16U + i * 4U + 3U] = 255;
    }

    termage::Result<termage::Image> rgbaResult =
        context.CreateRgba(pixels, 4, 2, 16);
    CHECK(rgbaResult.Ok());
    termage::Image rgbaImage = std::move(rgbaResult).Value();

    termage::Placement placement;
    placement.Cols(4).Rows(2).PreserveAspect(false).HAlign(-1).VAlign(-1);

    const termage::Status drawStatus = context.Draw(rgbaImage, placement);
    CHECK(drawStatus == termage::Status::Ok);

    const termage::Status flushStatus = context.Flush();
    CHECK(flushStatus == termage::Status::Ok);
    CHECK(capture.data.size() > 0);
    CHECK(capture.calls > 0);

    /* Halfblock emit markers: CUP home + upper-half-block UTF-8. */
    CHECK(CaptureContains(capture, "\x1b[1;1H"));
    const char halfUtf8[] = "\xE2\x96\x80";
    CHECK(CaptureContains(capture, halfUtf8));

    /* Draw the decoded PNG as well (backend emit on decoded pixels). */
    capture.data.clear();
    capture.calls = 0;

    termage::Placement pngPlacement;
    pngPlacement.Cols(8).Rows(0).PreserveAspect(true);

    CHECK(context.Draw(image, pngPlacement) == termage::Status::Ok);
    CHECK(context.Flush() == termage::Status::Ok);
    CHECK(capture.data.size() > 0);

    /* Move-only smoke: moved-from handles are empty. */
    termage::Context moved = std::move(context);
    CHECK(moved.IsValid());
    CHECK(!context.IsValid());

    termage::Image movedImage = std::move(image);
    CHECK(movedImage.IsValid());
    CHECK(!image.IsValid());

    std::printf("ok: termage C++ binding smoke passed (version %s)\n", version);
    return 0;
}
