#pragma once

#include <array>
#include <atomic>
#include <cstddef>

namespace multiplayer::radio
{
    /// Bounded handoff between exactly one producer and one consumer.
    /// @tparam T Preallocated value copied into each slot.
    /// @tparam Size Number of items, a power of two for index wrap.
    template <class T, unsigned Size>
    class AudioQueue
    {
        static_assert(Size && !(Size & (Size - 1)));

    public:
        /// @param item Complete item to publish.
        /// @return False on overflow. The device thread never waits for space.
        bool Push(const T& item) noexcept
        {
            const auto tail = write.load(std::memory_order_relaxed);
            if (tail - read.load(std::memory_order_acquire) == Size)
                return false;
            data[tail % Size] = item;
            write.store(tail + 1, std::memory_order_release);
            return true;
        }

        /// @param item Copy of the next complete item, unchanged when empty.
        /// @return Whether the consumer took an item.
        bool Pop(T& item) noexcept
        {
            const auto head = read.load(std::memory_order_relaxed);
            if (head == write.load(std::memory_order_acquire))
                return false;
            item = data[head % Size];
            read.store(head + 1, std::memory_order_release);
            return true;
        }

        /// @return Whether the producer may publish another item.
        bool HasSpace() const noexcept
        {
            return write.load(std::memory_order_relaxed) - read.load(std::memory_order_acquire) < Size;
        }

        /// Drops unread items on the consumer thread.
        void Discard() noexcept
        {
            read.store(write.load(std::memory_order_acquire), std::memory_order_release);
        }

    private:
        std::array<T, Size> data{};      ///< Fixed storage, reused across calls.
        std::atomic<unsigned> read = 0;  ///< Next item to consume.
        std::atomic<unsigned> write = 0; ///< Next item to publish.
    };
}
