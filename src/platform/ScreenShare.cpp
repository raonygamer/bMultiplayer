#include <multiplayer/platform/ScreenSource.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace multiplayer::platform
{
    namespace
    {
        /// Resolve optional system libraries once, without blocking the game on disk or driver initialization.
        class Probe final
        {
        public:
            /// @return Empty while startup is pending.
            ScreenFeatures Get() const noexcept
            {
                return ready.load(std::memory_order_acquire) ? result : ScreenFeatures{};
            }

        private:
            /// No device is opened for capture and no permission is requested here.
            void Run() noexcept
            {
                try
                {
                    result = ScreenSource::Probe();
                }
                catch (...)
                {
                    result = {};
                }
                ready.store(true, std::memory_order_release);
            }

            ScreenFeatures result;           ///< Immutable after publication.
            std::atomic<bool> ready = false; ///< Publishes result to the title thread.
            std::jthread task = std::jthread([this]
            {
                Run();
            }); ///< Joined before module unload.
        };

        /// @return This installation's optional platform capabilities.
        ScreenFeatures Features() noexcept
        {
            try
            {
                static const Probe Devices;
                return Devices.Get();
            }
            catch (...)
            {
                return {};
            }
        }
    }

    /// Only queue operations and request transitions take the lock. Capture and encoding never hold it.
    struct ScreenShare::Worker
    {
        /// Size-limited compressed frames, recycled after each network submission.
        struct Frame
        {
            std::vector<std::byte> Bytes; ///< Complete frame.
            bool Key = false;             ///< Starts a new reference chain.
        };

        /// Wait without polling while inactive. Each request owns a separate picker and codec.
        void Run()
        {
            std::unique_lock lock(mutex);
            while (!closed)
            {
                changed.wait(lock, [this]
                {
                    return closed || state == ShareState::Picking;
                });
                if (closed)
                    break;
                const auto id = generation.load();
                ScreenSource session(*this, id, quality, audio);
                lock.unlock();
                ShareState end = ShareState::Failed;
                try
                {
                    end = session.Run();
                }
                catch (...)
                {
                    end = ShareState::Failed;
                }
                lock.lock();
                if (generation == id)
                    Change(end);
            }
        }

        /// @param next New state with no media from an earlier session.
        void Change(ShareState next) noexcept
        {
            ++generation;
            state = next;
            audience = 0;
            listeners = 0;
            first = size = 0;
            Discard();
            changed.notify_one();
        }

        /// Invalidate all buffered media for a stopped or suspended share.
        void Discard() noexcept
        {
            encoder = "";
            refresh = true;
            needKey = true;
            head = count = 0;
        }

        std::mutex mutex;                                 ///< Protect short transfers and command changes.
        std::condition_variable changed;                  ///< New request or shutdown.
        std::atomic<std::uint64_t> generation = 0;        ///< Immediate cancellation fence.
        std::atomic<ShareState> state = ShareState::Idle; ///< Title-visible request state.
        std::atomic<std::uint64_t> audience = 0;          ///< Odd while watching, even while idle.
        std::atomic<const char*> encoder = "";            ///< Static identifier of the active codec.
        std::atomic<bool> refresh = true;                 ///< Coalesce repeated keyframe requests.
        std::atomic<std::uint64_t> listeners = 0;         ///< Odd while listening, even while idle.
        ShareQuality quality;                             ///< Selected canvas and rate.
        std::atomic<bool> audio = false;                  ///< Consent for the current request only.
        bool closed = false;                              ///< Shut down after the active request releases its source.
        bool needKey = true;                              ///< Never publish a broken reference chain.
        std::array<Frame, QueueCapacity> frames;          ///< Compressed pictures only.
        std::size_t head = 0;                             ///< Next frame for transport.
        std::size_t count = 0;                            ///< Complete frames.
        std::array<float, 960 * 6> samples = {};          ///< At most 120 ms of system audio.
        std::size_t first = 0;                            ///< Oldest unconsumed sample.
        std::size_t size = 0;                             ///< Audio sample count.
        std::jthread task = std::jthread([this]
        {
            Run();
        }); ///< Released before storage.
    };

    ScreenShare::ScreenShare() = default;

    ScreenShare::~ScreenShare()
    {
        if (worker)
        {
            std::lock_guard lock(worker->mutex);
            worker->closed = true;
            worker->Change(ShareState::Idle);
        }
    }

    bool ScreenShare::CanCapture() noexcept
    {
        return Features().Capture;
    }

    bool ScreenShare::CanDecode() noexcept
    {
        return Features().Decode;
    }

    ShareAudio ScreenShare::GetAudioScope() noexcept
    {
        return Features().Audio;
    }

    bool ScreenShare::Start(bool audio, ShareQuality quality)
    {
        if (!quality.IsValid() || !CanCapture() || GetState() == ShareState::Picking || GetState() == ShareState::Live)
            return false;
        if (!worker)
            worker = std::make_unique<Worker>();
        std::lock_guard lock(worker->mutex);
        worker->quality = quality;
        worker->audio = audio && GetAudioScope() != ShareAudio::Unavailable;
        worker->Change(ShareState::Picking);
        return true;
    }

    void ScreenShare::Stop() noexcept
    {
        if (worker)
        {
            std::lock_guard lock(worker->mutex);
            worker->Change(ShareState::Idle);
        }
    }

    ShareState ScreenShare::GetState() const noexcept
    {
        return worker ? worker->state.load() : ShareState::Idle;
    }

    bool ScreenShare::HasAudio() const noexcept
    {
        return GetState() == ShareState::Live && worker->audio;
    }

    void ScreenShare::SetAudience(bool video, bool audio) noexcept
    {
        if (GetState() != ShareState::Live)
            return;
        audio = audio && worker->audio;
        if (static_cast<bool>(worker->audience & 1u) == video && static_cast<bool>(worker->listeners & 1u) == audio)
            return;
        std::lock_guard lock(worker->mutex);
        if (worker->state != ShareState::Live)
            return;
        if (static_cast<bool>(worker->listeners & 1u) != audio)
        {
            ++worker->listeners;
            worker->first = worker->size = 0;
        }
        if (static_cast<bool>(worker->audience & 1u) != video)
        {
            ++worker->audience;
            worker->Discard();
        }
    }

    std::string_view ScreenShare::GetEncoder() const noexcept
    {
        return worker ? worker->encoder.load() : "";
    }

    void ScreenShare::RequestKeyframe() noexcept
    {
        if (worker)
            worker->refresh = true;
    }

    bool ScreenShare::ReadVideo(std::vector<std::byte>& annexB, bool& key)
    {
        if (!worker)
            return false;
        std::unique_lock lock(worker->mutex, std::try_to_lock);
        if (!lock || !worker->count)
            return false;
        auto& frame = worker->frames[worker->head];
        annexB.swap(frame.Bytes);
        key = frame.Key;
        worker->head = (worker->head + 1) % worker->frames.size();
        --worker->count;
        return true;
    }

    bool ScreenShare::ReadAudio(std::span<float, 960> mono) noexcept
    {
        if (!worker)
            return false;
        std::unique_lock lock(worker->mutex, std::try_to_lock);
        if (!lock || worker->size < mono.size())
            return false;
        const auto count = std::min(mono.size(), worker->samples.size() - worker->first);
        std::copy_n(worker->samples.data() + worker->first, count, mono.data());
        std::copy_n(worker->samples.data(), mono.size() - count, mono.data() + count);
        worker->first = (worker->first + mono.size()) % worker->samples.size();
        worker->size -= mono.size();
        return true;
    }

    ScreenSource::ScreenSource(ScreenShare::Worker& owner, std::uint64_t id, ShareQuality options, bool audio) :
        output(owner),
        request(id),
        quality(options),
        playback(audio)
    {
    }

    bool ScreenSource::IsCancelled() const noexcept
    {
        return output.generation != request;
    }

    void ScreenSource::SetLive(bool allowAudio) noexcept
    {
        std::lock_guard lock(output.mutex);
        if (!IsCancelled())
        {
            output.audio = playback && allowAudio;
            output.state = ShareState::Live;
        }
    }

    bool ScreenSource::HasAudience() noexcept
    {
        const auto current = output.audience.load();
        if ((audience & 1u) && current != audience)
        {
            // Even a brief last-viewer departure requires discarding the old reference chain.
            audience = 0;
            return false;
        }
        audience = current;
        return (current & 1u) && !IsCancelled();
    }

    bool ScreenSource::HasAudioAudience() noexcept
    {
        const auto current = output.listeners.load();
        if ((listeners & 1u) && current != listeners)
        {
            listeners = 0;
            return false;
        }
        listeners = current;
        return playback && (current & 1u) && !IsCancelled();
    }

    void ScreenSource::SetEncoder(const char* name) noexcept
    {
        std::lock_guard lock(output.mutex);
        if (!IsCancelled() && audience == output.audience)
            output.encoder = name;
    }

    ShareQuality ScreenSource::GetQuality() const noexcept
    {
        return quality;
    }

    bool ScreenSource::WantsAudio() const noexcept
    {
        return playback;
    }

    bool ScreenSource::TakeKeyframe() noexcept
    {
        std::lock_guard lock(output.mutex);
        return !IsCancelled() && (audience & 1u) && audience == output.audience && output.refresh.exchange(false);
    }

    bool ScreenSource::Video(std::span<const std::byte> bytes, bool key)
    {
        if (IsCancelled() || !(audience & 1u) || audience != output.audience)
            return true;
        if (bytes.size() <= ScreenShare::Limit)
        {
            if (!IsScreenFrame(bytes, key, quality))
                return false;
            staging.assign(bytes.begin(), bytes.end());
        }
        std::lock_guard lock(output.mutex);
        if (IsCancelled() || !(audience & 1u) || audience != output.audience || output.state != ShareState::Live)
            return true;
        if (output.count == output.frames.size() || bytes.size() > ScreenShare::Limit)
        {
            output.count = 0;
            output.needKey = true;
        }
        if ((!key && output.needKey) || bytes.size() > ScreenShare::Limit)
        {
            output.refresh = true;
            return true;
        }
        auto& frame = output.frames[(output.head + output.count) % output.frames.size()];
        frame.Bytes.swap(staging);
        frame.Key = key;
        ++output.count;
        output.needKey = false;
        return true;
    }

    void ScreenSource::Audio(std::span<const float> samples) noexcept
    {
        if (!playback)
            return;
        std::unique_lock lock(output.mutex, std::try_to_lock);
        if (!lock || IsCancelled() || !output.audio || !(listeners & 1u) || listeners != output.listeners || output.state != ShareState::Live)
            return;
        if (samples.empty())
        {
            output.size = 0;
            return;
        }
        const auto limit = output.samples.size();
        samples = samples.last(std::min(limit, samples.size()));
        const auto write = (output.first + output.size) % limit;
        const auto left = std::min(samples.size(), limit - write);
        std::copy_n(samples.data(), left, output.samples.data() + write);
        std::copy_n(samples.data() + left, samples.size() - left, output.samples.data());
        output.size += samples.size();
        if (output.size > limit)
        {
            output.first = (output.first + output.size - limit) % limit;
            output.size = limit;
        }
    }
}
