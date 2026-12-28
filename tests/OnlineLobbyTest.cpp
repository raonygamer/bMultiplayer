#include "OnlineFixtures.hpp"

#include <runner/tests/Suite.hpp>

#include <charconv>

namespace
{
    using namespace online;
    using runner::tests::Suite;

    /// A direct lookup works for private lobbies, browsing never reveals them.
    void Directory()
    {
        const auto row = Listing::Find(Advert);
        RUNNER_CHECK(row && row->Owner == Owner && row->Room == Room);
        RUNNER_CHECK(row->Players == 2 && row->Ping == 65 && row->Rules.Capacity == 4);
        RUNNER_CHECK(row->Mission == 2 && Listing::Levels[row->Mission] == 5);
        RUNNER_CHECK(row->Code() == "H2WX3P" && std::string_view(row->Title.data()) == "SQUAD 17");
        RUNNER_CHECK(Listing::Lookup("h2Wx3p") == row->ID);
        auto privateRoom = Advert;
        privateRoom.Public = false;
        RUNNER_CHECK(!Listing::Find(privateRoom));
        RUNNER_CHECK(Listing::Find(privateRoom, "h2wx3p"));
        RUNNER_CHECK(!Listing::Find(privateRoom, "H2WX3Q"));
        for (const auto code : { "", "11WX3P", "I2WX3P", "O2WX3P", "H2WX3P ", " H2WX3", "H2WX3" })
            RUNNER_CHECK(!Listing::Lookup(code));
        for (auto field = 0u; field < 10; ++field)
        {
            auto data = Fields;
            auto source = Advert;
            source.Attributes = data;
            data[field].Value = {};
            RUNNER_CHECK(!Listing::Find(source) && !row->Matches(source));
            data[field].Value = "1-";
            if (field != 2)
                RUNNER_CHECK(!Listing::Find(source));
            data[field] = Fields[field];
            data.back() = Fields[field];
            RUNNER_CHECK(!Listing::Find(source));
        }
    }

    /// A join may take the last slot. Recheck the build, lobby, owner and numeric room.
    void Admission()
    {
        const auto selected = Listing::Find(Advert);
        RUNNER_CHECK(selected);
        auto data = Fields;
        auto current = Advert;
        current.Attributes = data;
        current.Free = 1;
        RUNNER_CHECK(!Listing::Find(current) && selected->Matches(current));
        current.Free = 0;
        RUNNER_CHECK(!selected->Matches(current));
        data[8].Value = "0";
        RUNNER_CHECK(!Listing::Find(current) && selected->Matches(current));
        current.Free = 2;
        for (const auto code : { "BLCK1H2WX3Q", "BLCK2H2WX3P", "BLCK1H2WX3p", "BLCK1H2WX3P1" })
        {
            current.ID = code;
            RUNNER_CHECK(!selected->Matches(current));
        }
        current.ID = Advert.ID;
        ++current.Owner;
        RUNNER_CHECK(!selected->Matches(current));
        current.Owner = Owner;
        current.Capacity = 3;
        RUNNER_CHECK(!selected->Matches(current));
        current.Capacity = 4;
        current.Bucket = "BLCKONLINE2";
        RUNNER_CHECK(!selected->Matches(current));
        current.Bucket = Advert.Bucket;
        data[1].Value = "123456788";
        RUNNER_CHECK(!selected->Matches(current));
        constexpr std::array Invalid{ "7BE592AC", "099999999", "PLAYER\nNAME", "8", "4", "100", "2", "-1", "3", "10000" };
        for (std::size_t i = 0; i < Invalid.size(); ++i)
        {
            data = Fields;
            data[i].Value = Invalid[i];
            RUNNER_CHECK(!Listing::Find(current) && !selected->Matches(current));
        }
    }

    /// The peer authenticates separately. An in-band hello still has to match the selected room.
    void Announcement()
    {
        const auto selected = Listing::Find(Advert);
        RUNNER_CHECK(selected);
        const auto data = Announce(0x37);
        const auto title = Title::Read(data, *selected);
        RUNNER_CHECK(title && title->Members == 7 && title->Ready && title->Start && title->Page == 3);
        RUNNER_CHECK(title->Rules == selected->Rules && title->Compact);
        for (std::size_t size = 0; size < data.size(); ++size)
            RUNNER_CHECK(!Title::Read(Bytes(data).first(size), *selected));
        for (const auto offset : { 0u, 4u, 8u, 2348u })
        {
            auto mismatch = data;
            mismatch[offset] ^= 1;
            RUNNER_CHECK(!Title::Read(mismatch, *selected));
        }
        for (const auto flags : { 0x39870097u, 0x39870997u, 0x39870396u, 0x398703D7u, 0x398703A7u,
                                  0x39E40397u, 0x29870397u, 0x35870397u, 0xB9870397u })
        {
            auto malformed = data;
            Put(malformed, 524, flags);
            RUNNER_CHECK(!Title::Read(malformed, *selected));
        }
    }

    /// Guest starts with no selection and can only acknowledge a locked host page.
    void Reply()
    {
        const auto selected = Listing::Find(Advert);
        RUNNER_CHECK(selected);
        auto expected = Announce();
        Put(expected, 2356, Local.Session);
        Put(expected, 2360, Local.Member);
        Packet buffer;
        buffer.fill(0xCD);
        Put(expected, 524, 0x20000001);
        RUNNER_CHECK(std::ranges::equal(Title{}.Write(buffer, Room, Local, false, false), expected));
        auto title = Title::Read(Announce(), *selected);
        RUNNER_CHECK(title);
        Put(expected, 524, 0x20000017);
        RUNNER_CHECK(std::ranges::equal(title->Write(buffer, Room, Local, true, false), expected));
        RUNNER_CHECK(title->Write(buffer, Room, Local, true, true).empty());
        title->Start = true;
        Put(expected, 524, 0x20000357);
        RUNNER_CHECK(std::ranges::equal(title->Write(buffer, Room, Local, true, true), expected));
        RUNNER_CHECK(title->Write(buffer, Room, Local, false, true).empty());
        for (const auto identity : { Identity{}, Identity{ 0, 1 }, Identity{ 1, 0 }, Identity{ 1, 0x400000 } })
            RUNNER_CHECK(title->Write(buffer, Room, identity, true, true).empty());
        std::uint32_t fingerprint;
        const auto value = Listing::Build;
        const auto parsed = std::from_chars(value.data(), value.data() + value.size(), fingerprint, 16);
        RUNNER_CHECK(parsed.ec == std::errc{} && fingerprint == Title::Fingerprint && Listing::Socket.substr(4) == value);
    }

    const Suite Browse(BRUNNER_TEST_NAME, "directory", Directory); ///< Visibility and invite code.
    const Suite Check(BRUNNER_TEST_NAME, "admission", Admission);  ///< Stale lobby data.
    const Suite Read(BRUNNER_TEST_NAME, "host", Announcement);     ///< Invalid host announcements.
    const Suite Write(BRUNNER_TEST_NAME, "guest", Reply);          ///< Exact guest records.
}
