#include <multiplayer/platform/AVC.hpp>

#include <algorithm>
#include <array>

namespace multiplayer::platform
{
    namespace
    {
        /// Read the bounded prefix of a baseline SPS before handing a picture to a system decoder.
        class Sequence final
        {
        public:
            /// @param bytes Escaped sequence parameter set without its NAL header.
            explicit Sequence(std::span<const std::byte> bytes)
            {
                unsigned zeros = 0;
                for (auto value : bytes)
                {
                    if (zeros == 2 && value == std::byte{ 3 })
                    {
                        zeros = 0;
                        continue;
                    }
                    zeros = value == std::byte{} ? zeros + 1 : 0;
                    data[size++] = std::to_integer<unsigned char>(value);
                    if (size == data.size())
                        break;
                }
            }

            /// @param quality Selected output canvas.
            /// @return Whether the SPS describes our exact progressive 4:2:0 canvas.
            bool Valid(ShareQuality quality) noexcept
            {
                if (Read(8) != 66)
                    return false;
                Read(8);
                if (Read(8) > 52 || Value() > 31 || Value() > 12)
                    return false;
                const auto order = Value();
                if (order == 0)
                {
                    if (Value() > 12)
                        return false;
                }
                else if (order == 1)
                {
                    Read(1);
                    Value();
                    Value();
                    const auto offsets = Value();
                    if (offsets > 8)
                        return false;
                    for (unsigned index = 0; index < offsets; ++index)
                        Value();
                }
                else if (order != 2)
                    return false;

                if (Value() > 8)
                    return false;
                Read(1);
                if (Value() != static_cast<unsigned>(quality.Width / 16 - 1) || Value() != static_cast<unsigned>((quality.Height + 15) / 16 - 1) || !Read(1))
                    return false;
                Read(1);
                const auto crop = static_cast<unsigned>((16 - quality.Height % 16) % 16);
                if (!Read(1))
                    return !failed && !crop;
                if (Value() != 0 || Value() != 0)
                    return false;
                const auto top = Value();
                const auto bottom = Value();
                return !failed && top <= 4 && bottom <= 4 && 2 * (top + bottom) == crop;
            }

        private:
            /// @param count Number of bits from the unescaped bitstream.
            /// @return Next field, or zero on underrun.
            unsigned Read(unsigned count) noexcept
            {
                if (bit + count > size * 8)
                {
                    failed = true;
                    return 0;
                }
                unsigned value = 0;
                while (count--)
                {
                    value = (value << 1) | ((data[bit / 8] >> (7 - bit % 8)) & 1);
                    ++bit;
                }
                return value;
            }

            /// @return Unsigned Exp-Golomb field. Cap shifts and reject a truncated code.
            unsigned Value() noexcept
            {
                unsigned zeros = 0;
                while (!Read(1))
                {
                    if (++zeros > 24 || failed)
                    {
                        failed = true;
                        return 0;
                    }
                }
                return (1U << zeros) - 1 + Read(zeros);
            }

            std::array<unsigned char, 96> data = {}; ///< Prefix long enough for supported syntax.
            unsigned size = 0;                       ///< Stored bytes.
            unsigned bit = 0;                        ///< Current bit index.
            bool failed = false;                     ///< Truncated input or out-of-range code.
        };

        /// @param bytes Remaining access unit.
        /// @return Bytes before the next start code, or the input length.
        std::size_t Prefix(std::span<const std::byte> bytes) noexcept
        {
            for (std::size_t index = 2; index < bytes.size(); ++index)
                if (bytes[index] == std::byte{ 1 } && bytes[index - 1] == std::byte{} && bytes[index - 2] == std::byte{})
                    return index - 2;
            return bytes.size();
        }

        /// A complete local encoder sample, borrowing the encoder's own storage.
        struct Units
        {
            /// @param input Annex B or length-prefixed access unit.
            /// @param length Preferred number of big-endian length bytes, zero if unspecified.
            /// @return Whether the sample could be split into bounded complete NAL units.
            bool Read(std::span<const std::byte> input, unsigned length)
            {
                if (input.empty() || input.size() > ScreenShare::Limit)
                    return false;
                if (length && Sized(input, length))
                    return true;
                Count = 0;
                auto start = Prefix(input);
                if (start > 1 || (start == 1 && input.front() != std::byte{}))
                    return !length && Sized(input, 4);
                AnnexB = true;
                while (start < input.size())
                {
                    input = input.subspan(start + 3);
                    start = Prefix(input);
                    auto end = start;
                    while (end && input[end - 1] == std::byte{})
                        --end;
                    if (!end || Count == Parts.size())
                        return false;
                    Parts[Count++] = input.first(end);
                }
                return Count != 0;
            }

            /// @param input Length-prefixed AVC sample.
            /// @param length Number of bytes in each length.
            /// @return Whether the entire sample contains valid length fields.
            bool Sized(std::span<const std::byte> input, unsigned length)
            {
                while (!input.empty())
                {
                    if (input.size() < length || Count == Parts.size())
                        return false;
                    std::size_t size = 0;
                    for (const auto value : input.first(length))
                        size = (size << 8) | std::to_integer<unsigned>(value);
                    input = input.subspan(length);
                    if (!size || input.size() < size)
                        return false;
                    Parts[Count++] = input.first(size);
                    input = input.subspan(size);
                }
                return Count != 0;
            }

            std::array<std::span<const std::byte>, 64> Parts = {}; ///< Excludes length and start codes.
            std::size_t Count = 0;                                 ///< Number of borrowed NAL payloads.
            bool AnnexB = false;                                   ///< May publish the original sample directly.
        };

        /// @param unit Nonempty NAL without its prefix.
        /// @return The H.264 syntax type.
        unsigned Kind(std::span<const std::byte> unit)
        {
            return std::to_integer<unsigned>(unit.front()) & 31;
        }
    }

    bool AVC::Remember(std::span<const std::byte> unit)
    {
        if (unit.empty() || unit.size() > 4096 || (Kind(unit) != 7 && Kind(unit) != 8))
            return false;
        auto& slot = Kind(unit) == 7 ? sequence : picture;
        slot.assign(unit.begin(), unit.end());
        return true;
    }

    bool AVC::Configure(std::span<const std::byte> bytes)
    {
        if (bytes.empty())
            return true;
        if (Kind(bytes) == 7 || Kind(bytes) == 8)
            return Remember(bytes);
        if (bytes.size() >= 7 && bytes.front() == std::byte{ 1 })
        {
            length = 1 + (std::to_integer<unsigned>(bytes[4]) & 3);
            bytes = bytes.subspan(5);
            for (unsigned type : { 7u, 8u })
            {
                if (bytes.size() < 4 || (std::to_integer<unsigned>(bytes[0]) & (type == 7 ? 31u : 255u)) != 1)
                    return false;
                const auto size = (std::to_integer<unsigned>(bytes[1]) << 8) | std::to_integer<unsigned>(bytes[2]);
                bytes = bytes.subspan(3);
                if (!size || bytes.size() < size || Kind(bytes) != type || !Remember(bytes.first(size)))
                    return false;
                bytes = bytes.subspan(size);
            }
            return true;
        }
        Units sample;
        if (!sample.Read(bytes, length))
            return false;
        for (std::size_t i = 0; i < sample.Count; ++i)
        {
            const auto part = sample.Parts[i];
            if ((Kind(part) == 7 || Kind(part) == 8) && !Remember(part))
                return false;
        }
        return true;
    }

    bool AVC::Publish(ScreenSource& output, std::span<const std::byte> bytes)
    {
        Units sample;
        if (!sample.Read(bytes, length))
            return false;
        bool sps = false;
        bool pps = false;
        bool key = false;
        bool dependent = false;
        for (std::size_t i = 0; i < sample.Count; ++i)
        {
            const auto part = sample.Parts[i];
            const auto type = Kind(part);
            if ((type == 7 || type == 8) && !Remember(part))
                return false;
            sps |= type == 7;
            pps |= type == 8;
            key |= type == 5;
            dependent |= type == 1;
        }
        if (!key && !dependent)
            return sps || pps;
        if (key && (sequence.empty() || picture.empty()))
            return false;
        if (sample.AnnexB && key == sps && key == pps)
            return output.Video(bytes, key);

        converted.clear();
        auto append = [&](std::span<const std::byte> unit)
        {
            if (converted.size() + 4 + unit.size() > ScreenShare::Limit)
                return false;
            converted.insert(converted.end(), { std::byte{}, std::byte{}, std::byte{}, std::byte{ 1 } });
            converted.insert(converted.end(), unit.begin(), unit.end());
            return true;
        };
        if (key && (!append(sequence) || !append(picture)))
            return false;
        for (std::size_t i = 0; i < sample.Count; ++i)
        {
            const auto part = sample.Parts[i];
            if (Kind(part) != 7 && Kind(part) != 8 && !append(part))
                return false;
        }
        return output.Video(converted, key);
    }

    bool IsScreenFrame(std::span<const std::byte> annexB, bool key, ShareQuality quality) noexcept
    {
        if (!quality.IsValid() || annexB.empty() || annexB.size() > ScreenShare::Limit)
            return false;
        auto start = Prefix(annexB);
        if (start > 1 || (start == 1 && annexB.front() != std::byte{}))
            return false;
        bool sequence = false;
        bool parameters = false;
        bool picture = false;
        unsigned units = 0;
        while (start < annexB.size())
        {
            annexB = annexB.subspan(start + 3);
            start = Prefix(annexB);
            if (start < 2 || ++units > 64 || (annexB.front() & std::byte{ 0x80 }) != std::byte{})
                return false;
            const auto type = std::to_integer<unsigned>(annexB.front()) & 31;
            switch (type)
            {
            case 7:
                if (!key || sequence || picture || !Sequence(annexB.subspan(1, start - 1)).Valid(quality))
                    return false;
                sequence = true;
                break;
            case 8:
                if (!sequence || parameters || picture)
                    return false;
                parameters = true;
                break;
            case 1:
            case 5:
                if (key != (type == 5) || (key && !parameters))
                    return false;
                picture = true;
                break;
            case 6:  // Supplemental information.
            case 9:  // Access unit delimiter.
            case 12: // Filler.
                break;
            default:
                return false;
            }
        }
        return picture;
    }
}
