#include <multiplayer/platform/ScreenSource.hpp>

#include <array>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace multiplayer::platform
{
    /// A single decoder for the selected player. Queue overflow discards dependent pictures.
    struct ScreenDecoder::Worker
    {
        /// @param recover Ask the sender to restart prediction after an asynchronous failure.
        void Flush(bool recover = false)
        {
            ++generation;
            count = 0;
            needKey = true;
            ready = false;
            refresh = recover;
            changed.notify_one();
        }

        /// Decode without holding the frame queue lock. Ignore a late result after switching players.
        void Run()
        {
            std::unique_ptr<VideoDecoder> codec;
            std::vector<std::byte> bytes;
            std::vector<std::byte> pixels;
            std::uint64_t active = 0;
            std::unique_lock lock(mutex);
            while (!closed)
            {
                changed.wait(lock, [&]
                {
                    return closed || count || generation != active;
                });
                if (closed)
                    break;
                if (generation != active)
                {
                    active = generation;
                    lock.unlock();
                    codec.reset();
                    lock.lock();
                    continue;
                }
                const auto options = quality;
                bytes.swap(queue[head]);
                head = (head + 1) % queue.size();
                --count;
                lock.unlock();
                bool success = false;
                try
                {
                    if (!codec)
                        codec = VideoDecoder::Open(options);
                    success = codec && codec->Decode(bytes, pixels);
                }
                catch (...)
                {
                    success = false;
                }
                lock.lock();
                if (generation != active)
                    continue;
                if (!success || (!pixels.empty() && pixels.size() != static_cast<std::size_t>(options.Width) * options.Height * 4))
                    Flush(true);
                else if (!pixels.empty())
                {
                    image.swap(pixels);
                    ready = true;
                }
            }
        }

        ShareQuality quality;                                                 ///< Fixed until the next reference chain.
        std::mutex mutex;                                                     ///< Protects the bounded input queue and output swap.
        std::condition_variable changed;                                      ///< Wake on input, stream replacement or shutdown.
        std::array<std::vector<std::byte>, ScreenShare::QueueCapacity> queue; ///< Compressed pictures only.
        std::size_t head = 0;                                                 ///< Next input picture.
        std::size_t count = 0;                                                ///< Occupied queue slots.
        std::uint64_t generation = 0;                                         ///< Invalidate a result in flight.
        std::vector<std::byte> image;                                         ///< Most recently decoded display frame.
        bool needKey = true;                                                  ///< A partial reference chain cannot be decoded.
        std::atomic<bool> refresh = false;                                    ///< Asynchronous failure pending for this viewer.
        bool ready = false;                                                   ///< One unread frame is present.
        bool closed = false;                                                  ///< Exit after the current decode call.
        std::jthread task = std::jthread([this]
        {
            Run();
        }); ///< Joined before storage is freed.
    };

    ScreenDecoder::ScreenDecoder() = default;

    ScreenDecoder::~ScreenDecoder()
    {
        if (worker)
        {
            std::lock_guard lock(worker->mutex);
            worker->closed = true;
            worker->changed.notify_one();
        }
    }

    void ScreenDecoder::Reset() noexcept
    {
        if (worker)
        {
            std::lock_guard lock(worker->mutex);
            if (!worker->needKey || worker->refresh)
                worker->Flush();
        }
    }

    bool ScreenDecoder::Submit(std::span<const std::byte> annexB, bool key, ShareQuality quality)
    {
        if (!IsScreenFrame(annexB, key, quality))
        {
            Reset();
            return false;
        }
        if (!worker)
        {
            if (!key || !ScreenShare::CanDecode())
                return false;
            worker = std::make_unique<Worker>();
        }
        std::lock_guard lock(worker->mutex);
        if (worker->count == worker->queue.size() || worker->quality != quality)
            worker->Flush();
        if (!key && worker->needKey)
            return false;
        worker->quality = quality;
        auto& slot = worker->queue[(worker->head + worker->count) % worker->queue.size()];
        slot.assign(annexB.begin(), annexB.end());
        ++worker->count;
        worker->needKey = false;
        worker->refresh = false;
        worker->changed.notify_one();
        return true;
    }

    bool ScreenDecoder::TakeRefresh() noexcept
    {
        return worker && worker->refresh.exchange(false);
    }

    bool ScreenDecoder::Read(std::vector<std::byte>& bgra)
    {
        if (!worker)
            return false;
        std::unique_lock lock(worker->mutex, std::try_to_lock);
        if (!lock || !worker->ready)
            return false;
        bgra.swap(worker->image);
        worker->ready = false;
        return true;
    }
}
