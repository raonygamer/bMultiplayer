#include <multiplayer/protocol/compat/Envelope.hpp>

#include <runner/tests/Suite.hpp>

#include <algorithm>
#include <array>
#include <numeric>
#include <vector>

namespace
{
    using namespace multiplayer::protocol::compat;
    using runner::tests::Suite;

    /// Independently specified 64-byte message with words at offsets 0, 28, 32 and 60.
    void Bitmap()
    {
        constexpr std::array<std::uint8_t, 34> Packed = {
            0x42, 0x4C, 0x4B, 0x36, 0x01, 0x02, 0x03, 0x04,
            18, 0, 64, 0, 0, 0, 0, 0,
            0x81, 0x81, 1, 0, 0, 0, 0, 0, 0, 2,
            3, 4, 5, 6, 7, 8, 9, 10
        };
        std::array<std::uint8_t, 64> raw{};
        raw[0] = 1;
        raw[31] = 2;
        std::iota(raw.begin() + 32, raw.begin() + 36, 3);
        std::iota(raw.begin() + 60, raw.end(), 7);
        Encoder sender;
        Decoder receiver;
        RUNNER_CHECK(std::ranges::equal(sender.Encode(raw, 0, false).front(), raw));
        const auto parts = sender.Encode(raw, 0x04030201, true);
        RUNNER_CHECK(parts.size() == 1 && std::ranges::equal(parts.front(), Packed));
        RUNNER_CHECK(std::ranges::equal(receiver.Receive(Packed, 1), raw));
        RUNNER_CHECK(receiver.Receive(Packed, 2).empty());
        receiver.Reset();
        RUNNER_CHECK(std::ranges::equal(receiver.Receive(Packed, 3), raw));

        for (std::size_t n = 0; n < Packed.size(); ++n)
        {
            receiver.Reset();
            RUNNER_CHECK(receiver.Receive(Bytes(Packed).first(n), 1).empty());
        }
        for (const auto offset : { 8, 9, 10, 11, 12, 13, 14, 15, 16, 17 })
        {
            auto bad = Packed;
            bad[offset] ^= 2;
            receiver.Reset();
            RUNNER_CHECK(receiver.Receive(bad, 1).empty());
        }
    }

    /// Assemble every fragment ordering, including a word split across the online payload boundary.
    void Fragmentation()
    {
        std::array<std::uint8_t, 2684> raw;
        std::iota(raw.begin(), raw.end(), 1);
        Encoder sender;
        const auto packets = sender.Encode(raw, 27, false);
        RUNNER_CHECK(packets.size() == 3);
        RUNNER_CHECK(packets[0].size() == 1170 && packets[1].size() == 1170 && packets[2].size() == 476);
        Decoder receiver;
        std::array order{ 0, 1, 2 };
        do
        {
            receiver.Reset();
            RUNNER_CHECK(receiver.Receive(packets[order[0]], 0).empty());
            RUNNER_CHECK(receiver.Receive(packets[order[0]], 1).empty());
            RUNNER_CHECK(receiver.Receive(packets[order[1]], 2).empty());
            RUNNER_CHECK(std::ranges::equal(receiver.Receive(packets[order[2]], 3), raw));
            for (auto d : packets)
                RUNNER_CHECK(receiver.Receive(d, 4).empty());
        }
        while (std::next_permutation(order.begin(), order.end()));
    }

    /// Old fragment sets may never finish a replacement that shares their ring index.
    void Generations()
    {
        std::array<std::uint8_t, Envelope::MaxPacket> dense;
        dense.fill(47);
        Encoder first;
        Encoder second;
        auto old = first.Encode(dense, 0xFFFFFFF0u, true);
        dense.back() = 91;
        auto fresh = second.Encode(dense, 0, true);
        Decoder receiver;
        RUNNER_CHECK(receiver.Receive(old[0], 12).empty());
        RUNNER_CHECK(receiver.Receive(fresh[1], 13).empty());
        RUNNER_CHECK(receiver.Receive(old[2], 14).empty());
        RUNNER_CHECK(receiver.Receive(old[1], 15).empty());
        RUNNER_CHECK(receiver.Receive(fresh[0], 16).empty());
        RUNNER_CHECK(std::ranges::equal(receiver.Receive(fresh[2], 17), dense));
        receiver.Reset();
        RUNNER_CHECK(receiver.Receive(fresh[1], 1).empty());
        RUNNER_CHECK(receiver.Receive(fresh[2], 2).empty());
        RUNNER_CHECK(receiver.Receive(fresh[0], 9000).empty());
        receiver.Reset();
        RUNNER_CHECK(receiver.Receive(fresh[0], 9001).empty());
        RUNNER_CHECK(receiver.Receive(fresh[2], 9002).empty());
        RUNNER_CHECK(std::ranges::equal(receiver.Receive(fresh[1], 9003), dense));
    }

    /// Every word-aligned size and the raw single-packet cutoff, across sparse and dense bodies.
    void Boundaries()
    {
        Encoder sender;
        Decoder receiver;
        std::vector<std::uint8_t> raw(Envelope::MaxPacket + 4);
        for (std::size_t i = 0; i < raw.size(); i += 12)
            raw[i] = static_cast<std::uint8_t>(1 + i % 251);
        for (std::size_t size = 0; size <= raw.size(); ++size)
        {
            const auto source = Bytes(raw).first(size);
            const auto datagrams = sender.Encode(source, static_cast<std::uint32_t>(size), true);
            const bool valid = size >= 16 && size <= 2684 && (size % 4 == 0 || size <= 1170);
            RUNNER_CHECK(datagrams.empty() != valid);
            if (!valid)
                continue;
            Bytes message;
            for (auto packet : datagrams)
            {
                RUNNER_CHECK(message.empty() && packet.size() <= 1170);
                message = receiver.Receive(packet, size);
            }
            RUNNER_CHECK(std::ranges::equal(message, source));
        }
        RUNNER_CHECK(receiver.Receive(Bytes(raw).first(1171), 2700).empty());
    }

    const Suite Encoding(BRUNNER_TEST_NAME, "bitmap", Bitmap);             ///< Exact byte order and invalid fields.
    const Suite Ordering(BRUNNER_TEST_NAME, "fragments", Fragmentation);   ///< Reordering and duplication.
    const Suite Connections(BRUNNER_TEST_NAME, "generation", Generations); ///< Timeouts and slot reuse.
    const Suite Sizes(BRUNNER_TEST_NAME, "limits", Boundaries);            ///< Datagram and logical packet limits.
}
