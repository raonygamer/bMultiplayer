#include <multiplayer/campaign/JointTrack.hpp>

#include <algorithm>
#include <bit>
#include <cstdint>
#include <cstring>

namespace multiplayer::campaign
{
    namespace
    {
        using TrackView = std::span<const std::byte>; ///< Compressed track bounded by its parent block.
        using Key = JointTrack::Key;                  ///< One decoded translation and orientation.

        /// @param data A sequence of packed values.
        /// @param count Bytes in one component, at most four.
        /// @return The little-endian component as an unsigned word.
        std::uint32_t Bits(const std::byte* data, unsigned count) noexcept
        {
            std::uint32_t value = 0;
            std::memcpy(&value, data, count);
            return value;
        }

        /// @param data Twelve bytes holding three floats or four reduced precision floats.
        /// @param rotation Use four components.
        /// @return The unpacked vector.
        Key Unpack(const std::byte* data, bool rotation) noexcept
        {
            Key value{};
            if (rotation)
            {
                for (unsigned i = 0; i < 4; ++i)
                    value[i] = std::bit_cast<float>(Bits(data + 3 * i, 3) << 8);
            }
            else
                std::memcpy(value.data(), data, 12);
            return value;
        }

        /// @param data Cursor after a channel header.
        /// @param keys Output for a single run.
        /// @param mode Encoding number within the rotation or translation family.
        /// @param rotation Decode XYZW rather than XYZ.
        /// @return True after consuming the entire run.
        bool Run(TrackView& data, std::span<Key> keys, unsigned mode, bool rotation) noexcept
        {
            if (mode == 9)
            {
                std::ranges::fill(keys, Key{ 0.f, 0.f, 0.f, rotation ? 1.f : 0.f });
                return true;
            }
            if (mode < 2 || mode > 8)
                return false;
            const auto dimensions = rotation ? 4u : 3u;
            const unsigned width = mode == 8 ? 2u : 1u;
            std::size_t bytes = 0;
            if (mode <= 5)
                bytes = 12 * (mode - 1);
            else if (mode == 6)
                bytes = 12 * keys.size();
            else
                bytes = 24 + ((keys.size() * dimensions * width + 3) & ~std::size_t{ 3 });
            if (bytes > data.size())
                return false;
            const auto* values = data.data();
            data = data.subspan(bytes);
            if (mode <= 5)
            {
                std::array<Key, 4> coefficients{};
                for (unsigned i = 0; i < mode - 1; ++i)
                    coefficients[i] = Unpack(values + i * 12, rotation);
                for (std::size_t k = 0; k < keys.size(); ++k)
                {
                    auto& key = keys[k];
                    key = coefficients[0];
                    for (unsigned i = 1; i < mode - 1; ++i)
                        for (unsigned j = 0; j < dimensions; ++j)
                            key[j] = key[j] * static_cast<float>(k) + coefficients[i][j];
                }
            }
            else if (mode == 6)
            {
                for (std::size_t k = 0; k < keys.size(); ++k)
                    keys[k] = Unpack(values + 12 * k, rotation);
            }
            else
            {
                const auto base = Unpack(values, rotation);
                const auto step = Unpack(values + 12, rotation);
                values += 24;
                for (auto& key : keys)
                {
                    for (unsigned i = 0; i < dimensions; ++i, values += width)
                        key[i] = base[i] + step[i] * static_cast<float>(Bits(values, width));
                }
            }
            return true;
        }
    }

    bool JointTrack::Read(TrackView& data, std::span<Key> keys, bool rotation) noexcept
    {
        if (data.size() < 4 || keys.empty())
            return false;
        auto cursor = data;
        std::size_t runs = 1;
        if (cursor[0] == std::byte{ 1 })
        {
            runs = Bits(cursor.data() + 1, 2);
            if (!runs || runs > keys.size())
                return false;
            cursor = cursor.subspan(4);
        }
        // Adjacent polynomial and quantized runs share their end key.
        for (std::size_t i = 0; i < runs; ++i)
        {
            if (cursor.size() < 4)
                return false;
            const auto type = std::to_integer<unsigned>(cursor[0]);
            const auto count = Bits(cursor.data() + 1, 2);
            if ((type >= 10) != rotation || !count || count > keys.size() || (i + 1 == runs && count != keys.size()))
                return false;
            cursor = cursor.subspan(4);
            if (!Run(cursor, keys.first(count), rotation ? type - 8 : type, rotation))
                return false;
            keys = keys.subspan(count - 1);
        }
        data = cursor;
        return true;
    }
}
