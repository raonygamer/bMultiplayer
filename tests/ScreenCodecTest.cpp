#include <multiplayer/platform/posix/VideoCodec.hpp>
#include <runner/tests/Suite.hpp>

#include <array>
#include <chrono>
#include <thread>

namespace
{
    using namespace multiplayer::platform;
    using namespace std::chrono_literals;
    using runner::tests::Suite;

    /// Invalid options must never open a picker or start a worker.
    void Bounds()
    {
        ScreenShare sender;
        ScreenDecoder decoder;
        std::vector<std::byte> packet(ScreenShare::Limit + 1);
        std::array<float, 960> samples = {};
        bool key = false;
        for (const auto options : { ShareQuality{ 3840, 2160, 30 }, ShareQuality{ 640, 360, 90 }, ShareQuality{ -1, 720, 60 } })
        {
            RUNNER_CHECK(!options.IsValid() && options.GetBitrate() == 0);
            RUNNER_CHECK(!posix::VideoEncoder::Open(options));
            RUNNER_CHECK(!sender.Start(true, options));
        }
        sender.SetAudience(true, true);
        RUNNER_CHECK(sender.GetState() == ShareState::Idle);
        RUNNER_CHECK(!sender.HasAudio() && sender.GetEncoder().empty());
        RUNNER_CHECK(!sender.ReadAudio(samples) && !sender.ReadVideo(packet, key));
        RUNNER_CHECK(!decoder.Submit(packet, true));
        RUNNER_CHECK(!decoder.Submit({}, false));
        RUNNER_CHECK(!decoder.Read(packet) && !decoder.TakeRefresh());
        decoder.Reset();
        sender.Stop();
    }

    /// @param condition Poll an asynchronous system operation with a fixed deadline.
    /// @return Whether the operation completed in time.
    template <class Condition>
    bool Wait(Condition condition)
    {
        const auto deadline = std::chrono::steady_clock::now() + 3s;
        do
        {
            if (condition())
                return true;
            std::this_thread::sleep_for(2ms);
        }
        while (std::chrono::steady_clock::now() < deadline);
        return false;
    }

    /// A synthetic square with row padding must appear centered and blue in a wider canvas.
    /// No real desktop session, picker, video source or audio device participates.
    void RoundTrip()
    {
        constexpr ShareQuality Quality = { 640, 360, 30 };
        const auto features = posix::VideoEncoder::Probe();
        if (!features.Capture || !features.Decode)
            return;
        auto encoder = posix::VideoEncoder::Open(Quality);
        if (!encoder)
            return; // Some FFmpeg builds only expose hardware encoders for absent devices.
        RUNNER_CHECK(Wait(ScreenShare::CanDecode));
        constexpr int Side = 192;
        constexpr int Stride = Side * 4 + 16;
        std::vector<std::uint8_t> source(Stride * Side);
        for (int row = 0; row < Side; ++row)
            for (int col = 0; col < Side; ++col)
                source[Stride * row + col * 4] = 255;
        const posix::Surface surface = { source.data(), Side, Side, Stride, true };

        ScreenDecoder decoder;
        std::vector<std::byte> pixels;
        std::array<std::vector<std::byte>, ScreenShare::QueueCapacity> pictures;
        std::array<bool, ScreenShare::QueueCapacity> keys = {};
        for (std::size_t index = 0; index < pictures.size(); ++index)
        {
            auto& picture = pictures[index];
            for (unsigned attempt = 0; attempt < 6 && picture.empty(); ++attempt)
            {
                const bool accepted = encoder->Encode(&surface, !index, picture, keys[index]);
                RUNNER_CHECK(accepted);
                if (!accepted)
                    return;
            }
            RUNNER_CHECK(!picture.empty() && picture.size() <= ScreenShare::Limit);
        }
        RUNNER_CHECK(keys.front());
        RUNNER_CHECK(!decoder.Submit(pictures.front(), false, Quality));
        RUNNER_CHECK(!decoder.Submit(pictures.front(), true, {}));
        RUNNER_CHECK(decoder.Submit(pictures.front(), true, Quality));
        decoder.Reset();
        RUNNER_CHECK(!decoder.Read(pixels) && !decoder.TakeRefresh());
        for (std::size_t index = 0; index < pictures.size(); ++index)
            RUNNER_CHECK(decoder.Submit(pictures[index], keys[index], Quality));
        RUNNER_CHECK(Wait([&]
        {
            return decoder.Read(pixels);
        }));
        RUNNER_CHECK(pixels.size() == Quality.Width * Quality.Height * 4);
        if (pixels.size() != Quality.Width * Quality.Height * 4)
            return;
        const auto* row = reinterpret_cast<const std::uint8_t*>(pixels.data()) + Quality.Width * Quality.Height * 2;
        const auto* center = row + Quality.Width * 2;
        RUNNER_CHECK(center[0] >= 240 && center[1] <= 15 && center[2] <= 15 && center[3] == 255);
        RUNNER_CHECK(row[0] <= 15 && row[1] <= 15 && row[2] <= 15 && row[3] == 255);
        RUNNER_CHECK(!decoder.TakeRefresh());
        decoder.Reset();
        RUNNER_CHECK(!decoder.Read(pixels));
    }

    const Suite Rejection(BRUNNER_TEST_NAME, "bounds", Bounds);      ///< Invalid input never starts capture.
    const Suite Colours(BRUNNER_TEST_NAME, "round-trip", RoundTrip); ///< Hardware or software media path.
}
