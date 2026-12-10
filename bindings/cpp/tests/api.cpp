/* Self-contained C++20 binding API test suite (no external framework).
 *
 * Build (from repo root, with build/libtermage.a present):
 *   g++ -std=c++20 -Wall -Wextra -Wpedantic -Werror \
 *       -Iinclude -Ibindings/cpp/include \
 *       bindings/cpp/tests/api.cpp build/libtermage.a -lm \
 *       -o build/termage_cpp_api
 *
 * Run from the repo root so fixture paths resolve.
 */

#include <termage/termage.hpp>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace
{

int g_failures = 0;

#define CHECK(cond)                                                                                \
    do                                                                                             \
    {                                                                                              \
        if (!(cond))                                                                               \
        {                                                                                          \
            std::fprintf(stderr, "FAIL: %s:%d: %s\n", __FILE__, __LINE__, #cond);                  \
            ++g_failures;                                                                          \
        }                                                                                          \
    } while (0)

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

termage::Config MakeCaptureConfig(termage::Protocol protocol, Capture *capture)
{
    termage::Config config;
    config.WriteFd(-1)
        .WriteFn(CaptureWrite, capture)
        .ProtocolOverride(protocol)
        .ColorDepthHint(24)
        .BackgroundRgba(termage::k_defaultBgRgba);
    return config;
}

void FillRgbaBands4x2(uint8_t *pixels)
{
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
}

void TestVersionAndStatus()
{
    const char *version = termage::Version();
    CHECK(version != nullptr);
    CHECK(version[0] != '\0');

    CHECK(std::strcmp(version, TERMAGE_VERSION_STRING) == 0);

    CHECK(termage::k_versionMajor == TERMAGE_VERSION_MAJOR);
    CHECK(termage::k_versionMinor == TERMAGE_VERSION_MINOR);
    CHECK(termage::k_versionPatch == TERMAGE_VERSION_PATCH);

    const char *okStr = termage::StatusString(termage::Status::Ok);
    CHECK(okStr != nullptr);
    CHECK(okStr[0] != '\0');
}

void TestContextCreateDefault()
{
    termage::Result<termage::Context> result = termage::Context::Create();
    CHECK(result.Ok());
    termage::Context context = std::move(result).Value();
    CHECK(context.IsValid());

    termage::Result<termage::Protocol> protocol = context.GetProtocol();
    CHECK(protocol.Ok());
    CHECK(protocol.Value() == termage::Protocol::None);
}

void TestInvalidConfigRejected()
{
    Capture capture;
    termage::Config config;
    /* C ABI rejects write_fn != NULL && write_fd >= 0. */
    config.WriteFd(1).WriteFn(CaptureWrite, &capture);

    termage::Result<termage::Context> result = termage::Context::Create(config);
    CHECK(!result.Ok());
    CHECK(result.GetStatus() == termage::Status::InvalidArgument);
}

void TestLoadPngFixture()
{
    termage::Result<termage::Context> ctxResult = termage::Context::Create();
    CHECK(ctxResult.Ok());
    termage::Context context = std::move(ctxResult).Value();

    const char *path = "samples/data/chicky_512.png";

    termage::Result<termage::Image> loadResult = context.LoadFile(path);
    CHECK(loadResult.Ok());
    termage::Image image = std::move(loadResult).Value();
    CHECK(image.IsValid());

    termage::Result<termage::Size> sizeResult = image.GetSize();
    CHECK(sizeResult.Ok());
    CHECK(sizeResult.Value().width == 512U);
    CHECK(sizeResult.Value().height == 512U);

    termage::Result<termage::Image> pngResult = context.LoadPngFile(path);
    CHECK(pngResult.Ok());
    termage::Image pngImage = std::move(pngResult).Value();
    CHECK(pngImage.IsValid());

    termage::Result<termage::Size> pngSize = pngImage.GetSize();
    CHECK(pngSize.Ok());
    CHECK(pngSize.Value().width == 512U);
    CHECK(pngSize.Value().height == 512U);
}

void TestLoadJpegAndWebp()
{
    termage::Result<termage::Context> ctxResult = termage::Context::Create();
    CHECK(ctxResult.Ok());
    termage::Context context = std::move(ctxResult).Value();

    termage::Result<termage::Image> jpegResult =
        context.LoadFile("tests/fixtures/jpeg/baseline_gradient.jpg");
    CHECK(jpegResult.Ok());
    termage::Image jpegImage = std::move(jpegResult).Value();
    CHECK(jpegImage.IsValid());
    termage::Result<termage::Size> jpegSize = jpegImage.GetSize();
    CHECK(jpegSize.Ok());
    CHECK(jpegSize.Value().width > 0U);
    CHECK(jpegSize.Value().height > 0U);

    termage::Result<termage::Image> webpResult =
        context.LoadFile("tests/fixtures/webp/lossy_alpha.webp");
    CHECK(webpResult.Ok());
    termage::Image webpImage = std::move(webpResult).Value();
    CHECK(webpImage.IsValid());
    termage::Result<termage::Size> webpSize = webpImage.GetSize();
    CHECK(webpSize.Ok());
    CHECK(webpSize.Value().width > 0U);
    CHECK(webpSize.Value().height > 0U);
}

void TestLoadCorruptIsDecode()
{
    termage::Result<termage::Context> ctxResult = termage::Context::Create();
    CHECK(ctxResult.Ok());
    termage::Context context = std::move(ctxResult).Value();

    termage::Result<termage::Image> jpegCorrupt = context.LoadFile("tests/fixtures/jpeg/corrupt.jpg");
    CHECK(!jpegCorrupt.Ok());
    CHECK(jpegCorrupt.GetStatus() == termage::Status::Decode);

    termage::Result<termage::Image> webpCorrupt =
        context.LoadFile("tests/fixtures/webp/corrupt.webp");
    CHECK(!webpCorrupt.Ok());
    CHECK(webpCorrupt.GetStatus() == termage::Status::Decode);
}

void TestCreateRgbaDrawHalfblock()
{
    Capture capture;
    termage::Config config = MakeCaptureConfig(termage::Protocol::Halfblock, &capture);

    termage::Result<termage::Context> ctxResult = termage::Context::Create(config);
    CHECK(ctxResult.Ok());
    termage::Context context = std::move(ctxResult).Value();
    CHECK(context.IsValid());

    termage::Result<termage::Protocol> protocol = context.GetProtocol();
    CHECK(protocol.Ok());
    CHECK(protocol.Value() == termage::Protocol::Halfblock);

    uint8_t pixels[4 * 2 * 4];
    FillRgbaBands4x2(pixels);

    termage::Result<termage::Image> rgbaResult = context.CreateRgba(pixels, 4, 2, 16);
    CHECK(rgbaResult.Ok());
    termage::Image rgbaImage = std::move(rgbaResult).Value();
    CHECK(rgbaImage.IsValid());

    termage::Placement placement;
    placement.Cols(4).Rows(2).PreserveAspect(false).HAlign(-1).VAlign(-1);

    CHECK(context.Draw(rgbaImage, placement) == termage::Status::Ok);
    CHECK(context.Flush() == termage::Status::Ok);
    CHECK(capture.calls > 0);
    CHECK(capture.data.size() > 0);

    CHECK(CaptureContains(capture, "38;2;255;0;0"));
    CHECK(CaptureContains(capture, "\xE2\x96\x80"));
    CHECK(CaptureContains(capture, "\x1b[0m\n"));
}

void TestProtocolOverrideDraws()
{
    const uint8_t pixel[4] = {255, 0, 0, 255};

    {
        Capture capture;
        termage::Config config = MakeCaptureConfig(termage::Protocol::KittyGraphics, &capture);
        termage::Result<termage::Context> ctxResult = termage::Context::Create(config);
        CHECK(ctxResult.Ok());
        termage::Context context = std::move(ctxResult).Value();

        termage::Result<termage::Image> imageResult = context.CreateRgba(pixel, 1, 1, 4);
        CHECK(imageResult.Ok());
        termage::Image image = std::move(imageResult).Value();

        termage::Placement placement;
        placement.Cols(4).Rows(2);
        CHECK(context.Draw(image, placement) == termage::Status::Ok);
        CHECK(context.Flush() == termage::Status::Ok);
        CHECK(CaptureContains(capture, "\x1b_G"));
    }

    {
        Capture capture;
        termage::Config config = MakeCaptureConfig(termage::Protocol::Sixel, &capture);
        termage::Result<termage::Context> ctxResult = termage::Context::Create(config);
        CHECK(ctxResult.Ok());
        termage::Context context = std::move(ctxResult).Value();

        termage::Result<termage::Image> imageResult = context.CreateRgba(pixel, 1, 1, 4);
        CHECK(imageResult.Ok());
        termage::Image image = std::move(imageResult).Value();

        termage::Placement placement;
        placement.Cols(2).Rows(2);
        CHECK(context.Draw(image, placement) == termage::Status::Ok);
        CHECK(context.Flush() == termage::Status::Ok);
        CHECK(CaptureContains(capture, "\x1bP"));
    }

    {
        Capture capture;
        termage::Config config = MakeCaptureConfig(termage::Protocol::Iterm2, &capture);
        termage::Result<termage::Context> ctxResult = termage::Context::Create(config);
        CHECK(ctxResult.Ok());
        termage::Context context = std::move(ctxResult).Value();

        termage::Result<termage::Image> imageResult = context.CreateRgba(pixel, 1, 1, 4);
        CHECK(imageResult.Ok());
        termage::Image image = std::move(imageResult).Value();

        termage::Placement placement;
        placement.Cols(4);
        CHECK(context.Draw(image, placement) == termage::Status::Ok);
        CHECK(context.Flush() == termage::Status::Ok);
        CHECK(CaptureContains(capture, "\x1b]1337;"));
    }
}

void TestUndetectedDrawUnsupported()
{
    Capture capture;
    termage::Config config;
    config.WriteFd(-1).WriteFn(CaptureWrite, &capture);

    termage::Result<termage::Context> ctxResult = termage::Context::Create(config);
    CHECK(ctxResult.Ok());
    termage::Context context = std::move(ctxResult).Value();

    const uint8_t pixel[4] = {1, 2, 3, 255};
    termage::Result<termage::Image> imageResult = context.CreateRgba(pixel, 1, 1, 4);
    CHECK(imageResult.Ok());
    termage::Image image = std::move(imageResult).Value();

    CHECK(context.Draw(image) == termage::Status::Unsupported);
    CHECK(capture.calls == 0);
    CHECK(capture.data.empty());
}

void TestPlacementToCRoundTrip()
{
    termage::Placement placement;
    placement.Cols(40)
        .Rows(20)
        .PreserveAspect(false)
        .HAlign(-1)
        .VAlign(1)
        .ZIndex(3)
        .OffsetXPx(7)
        .OffsetYPx(11);

    const termage_placement c = placement.ToC();
    CHECK(c.cols == 40U);
    CHECK(c.rows == 20U);
    CHECK(c.preserve_aspect == 0);
    CHECK(c.halign == -1);
    CHECK(c.valign == 1);
    CHECK(c.z_index == 3);
    CHECK(c.offset_x_px == 7U);
    CHECK(c.offset_y_px == 11U);
}

void TestConfigCellOptionsToCRoundTrip()
{
    const termage_config defaults = termage::Config().ToC();
    CHECK(defaults.cell_resolution == TERMAGE_CELL_RESOLUTION_AUTO);
    CHECK(defaults.cell_dither == TERMAGE_CELL_DITHER_INHERIT);
    CHECK(defaults.blockfit_grid == 0U);
    CHECK(defaults.blockfit_glyphs == TERMAGE_BLOCKFIT_GLYPHS_INHERIT);

    const termage_config config = termage::Config()
                                      .CellResolution(termage::CellResolution::Extra)
                                      .CellDither(termage::CellDither::Fs)
                                      .BlockfitGrid(8U)
                                      .BlockfitGlyphs(termage::BlockfitGlyphs::Minimal)
                                      .ToC();
    CHECK(config.cell_resolution == TERMAGE_CELL_RESOLUTION_EXTRA);
    CHECK(config.cell_dither == TERMAGE_CELL_DITHER_FS);
    CHECK(config.blockfit_grid == 8U);
    CHECK(config.blockfit_glyphs == TERMAGE_BLOCKFIT_GLYPHS_MINIMAL);
}

void TestMoveSemantics()
{
    Capture capture;
    termage::Config config = MakeCaptureConfig(termage::Protocol::Halfblock, &capture);

    termage::Result<termage::Context> ctxResult = termage::Context::Create(config);
    CHECK(ctxResult.Ok());
    termage::Context context = std::move(ctxResult).Value();
    CHECK(context.IsValid());

    const uint8_t pixel[4] = {255, 0, 0, 255};
    termage::Result<termage::Image> imageResult = context.CreateRgba(pixel, 1, 1, 4);
    CHECK(imageResult.Ok());
    termage::Image image = std::move(imageResult).Value();
    CHECK(image.IsValid());

    termage::Result<termage::Animation> animResult = context.CreateAnimation();
    CHECK(animResult.Ok());
    termage::Animation animation = std::move(animResult).Value();
    CHECK(animation.IsValid());

    termage::Context movedContext = std::move(context);
    CHECK(movedContext.IsValid());
    CHECK(!context.IsValid());

    termage::Image movedImage = std::move(image);
    CHECK(movedImage.IsValid());
    CHECK(!image.IsValid());

    termage::Animation movedAnimation = std::move(animation);
    CHECK(movedAnimation.IsValid());
    CHECK(!animation.IsValid());
}

void TestAnimation()
{
    /* Play resolves a backend; use halfblock + capture (no tty). */
    Capture capture;
    termage::Config config = MakeCaptureConfig(termage::Protocol::Halfblock, &capture);

    termage::Result<termage::Context> ctxResult = termage::Context::Create(config);
    CHECK(ctxResult.Ok());
    termage::Context context = std::move(ctxResult).Value();

    termage::Result<termage::Animation> animResult = context.CreateAnimation();
    CHECK(animResult.Ok());
    termage::Animation animation = std::move(animResult).Value();
    CHECK(animation.IsValid());

    const uint8_t frame0[16] = {
        255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 0, 255,
    };
    const uint8_t frame1[16] = {
        0, 255, 255, 255, 255, 0, 255, 255, 255, 255, 255, 255, 0, 0, 0, 255,
    };

    CHECK(animation.FeedFrame(frame0, 2, 2, 8, 40) == termage::Status::Ok);
    CHECK(animation.FeedFrame(frame1, 2, 2, 8, 100) == termage::Status::Ok);

    termage::Result<uint32_t> count = animation.GetFrameCount();
    CHECK(count.Ok());
    CHECK(count.Value() == 2U);

    termage::Result<termage::Size> size = animation.GetSize();
    CHECK(size.Ok());
    CHECK(size.Value().width == 2U);
    CHECK(size.Value().height == 2U);

    termage::Result<uint32_t> delay0 = animation.GetFrameDelay(0);
    CHECK(delay0.Ok());
    CHECK(delay0.Value() == 40U);

    termage::Result<termage::FramePixels> pixels = animation.GetFramePixels(0);
    CHECK(pixels.Ok());
    CHECK(pixels.Value().rgba != nullptr);
    CHECK(pixels.Value().stride >= 2U * 4U);

    CHECK(animation.SetLoop(0) == termage::Status::Ok);
    termage::Result<uint64_t> playResult = animation.Play(0);
    CHECK(playResult.Ok());
    termage::Result<uint64_t> tickResult = animation.Tick(0);
    CHECK(tickResult.Ok());
    CHECK(animation.Stop() == termage::Status::Ok);
}

void TestClearAndFlush()
{
    Capture capture;
    termage::Config config = MakeCaptureConfig(termage::Protocol::Halfblock, &capture);

    termage::Result<termage::Context> ctxResult = termage::Context::Create(config);
    CHECK(ctxResult.Ok());
    termage::Context context = std::move(ctxResult).Value();

    CHECK(context.ClearScreen() == termage::Status::Ok);
    CHECK(context.ClearRegion(0, 0, 1, 1) == termage::Status::Ok);
    CHECK(context.Flush() == termage::Status::Ok);
}

void TestWriteCallbackCapture()
{
    Capture capture;
    termage::Config config = MakeCaptureConfig(termage::Protocol::Halfblock, &capture);

    termage::Result<termage::Context> ctxResult = termage::Context::Create(config);
    CHECK(ctxResult.Ok());
    termage::Context context = std::move(ctxResult).Value();

    const uint8_t pixel[4] = {255, 128, 0, 255};
    termage::Result<termage::Image> imageResult = context.CreateRgba(pixel, 1, 1, 4);
    CHECK(imageResult.Ok());
    termage::Image image = std::move(imageResult).Value();

    termage::Placement placement;
    placement.Cols(2).Rows(1);

    CHECK(context.Draw(image, placement) == termage::Status::Ok);
    CHECK(context.Flush() == termage::Status::Ok);
    CHECK(capture.calls > 0);
    CHECK(capture.data.size() > 0);
}

} // namespace

int main()
{
    TestVersionAndStatus();
    TestContextCreateDefault();
    TestInvalidConfigRejected();
    TestLoadPngFixture();
    TestLoadJpegAndWebp();
    TestLoadCorruptIsDecode();
    TestCreateRgbaDrawHalfblock();
    TestProtocolOverrideDraws();
    TestUndetectedDrawUnsupported();
    TestPlacementToCRoundTrip();
    TestConfigCellOptionsToCRoundTrip();
    TestMoveSemantics();
    TestAnimation();
    TestClearAndFlush();
    TestWriteCallbackCapture();

    if (g_failures != 0)
    {
        std::fprintf(stderr, "FAILED: %d check(s) failed\n", g_failures);
        return 1;
    }

    std::printf("ok: termage C++ binding tests passed\n");
    return 0;
}
