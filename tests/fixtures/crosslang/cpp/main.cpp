#include <termage/termage.hpp>

#include <cstdint>
#include <cstdio>
#include <cstring>

namespace
{

const uint8_t kFrame0[16] = {
    255, 0,   0,   255, 0,   255, 0,   255,
    0,   0,   255, 255, 255, 255, 0,   255,
};

const uint8_t kFrame1[16] = {
    0,   255, 255, 255, 255, 0,   255, 255,
    255, 255, 255, 255, 0,   0,   0,   255,
};

bool ExerciseAbi()
{
    termage::Config config;
    config.WriteFd(-1).ProtocolOverride(termage::Protocol::Halfblock);

    auto contextResult = termage::Context::Create(config);
    if (!contextResult)
        return false;
    termage::Context context = std::move(contextResult).Value();

    std::size_t passthrough = 99;
    if (context.ProbeReadPassthrough(nullptr, 0, &passthrough) !=
            termage::Status::Ok ||
        passthrough != 0)
        return false;
    auto invalidGif = context.LoadGif("not a gif", 10);
    if (invalidGif || invalidGif.GetStatus() != termage::Status::Decode)
        return false;

    auto imageResult = context.CreateRgba(kFrame0, 2, 2, 8);
    if (!imageResult)
        return false;
    termage::Image image = std::move(imageResult).Value();
    auto imageSize = image.GetSize();
    if (!imageSize || imageSize.Value().width != 2 ||
        imageSize.Value().height != 2)
        return false;

    auto animationResult = context.CreateAnimation();
    if (!animationResult)
        return false;
    termage::Animation animation = std::move(animationResult).Value();
    if (animation.FeedFrame(kFrame0, 2, 2, 8, 40) != termage::Status::Ok ||
        animation.FeedFrame(kFrame1, 2, 2, 8, 0) != termage::Status::Ok ||
        animation.SetLoop(2) != termage::Status::Ok)
        return false;

    auto count = animation.GetFrameCount();
    auto size = animation.GetSize();
    auto delay0 = animation.GetFrameDelay(0);
    auto delay1 = animation.GetFrameDelay(1);
    auto frame = animation.GetFramePixels(1);
    if (!count || count.Value() != 2 || !size || size.Value().width != 2 ||
        size.Value().height != 2 || !delay0 || delay0.Value() != 40 ||
        !delay1 || delay1.Value() != 100 || !frame ||
        frame.Value().rgba == nullptr || frame.Value().stride != 8 ||
        std::memcmp(frame.Value().rgba, kFrame1, 16) != 0)
        return false;

    return animation.Stop() == termage::Status::Ok;
}

} // namespace

int main()
{
    static const char token[] = "hello world";

    if (!ExerciseAbi())
        return 1;
    (void)std::fwrite(token, 1, sizeof token - 1, stdout);
    return 0;
}
