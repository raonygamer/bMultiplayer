#include <multiplayer/platform/posix/VideoCodec.hpp>

namespace multiplayer::platform
{
    ScreenFeatures ScreenSource::Probe()
    {
        return { false, posix::VideoEncoder::Probe().Decode, ShareAudio::Unavailable };
    }

    ShareState ScreenSource::Run()
    {
        return ShareState::Failed;
    }
}
