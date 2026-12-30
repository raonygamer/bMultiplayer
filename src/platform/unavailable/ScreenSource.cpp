#include <multiplayer/platform/ScreenSource.hpp>

namespace multiplayer::platform
{
    ScreenFeatures ScreenSource::Probe()
    {
        return {};
    }

    ShareState ScreenSource::Run()
    {
        return ShareState::Failed;
    }

    std::unique_ptr<VideoDecoder> VideoDecoder::Open(ShareQuality)
    {
        return {};
    }
}
