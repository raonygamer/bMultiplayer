#include <multiplayer/campaign/MissionSchedule.hpp>
#include <multiplayer/campaign/ServerCommand.hpp>
#include <multiplayer/platform/Console.hpp>
#include <multiplayer/protocol/Packet.hpp>

#include <runner/tests/Suite.hpp>

#include <nlohmann/json.hpp>

namespace
{
    using namespace multiplayer;
    using namespace multiplayer::campaign;
    using runner::tests::Suite;
    using JSON = nlohmann::json; ///< Local configuration fixture.

    constexpr std::array<std::uint8_t, 8> Order = { 0, 1, 5, 3, 4, 6, 7, 8 }; ///< Retail selection order.

    /// Check every default without optional fields.
    void Defaults()
    {
        MissionSchedule schedule(ServerPolicy::Parse(JSON::object()));
        RUNNER_CHECK(!schedule.IsQueued() && schedule.GetLevel() == 0);
        RUNNER_CHECK(schedule.GetWipeMode() == WipeMode::Checkpoint);
        RUNNER_CHECK(schedule.Select() && schedule.IsQueued());
        schedule.Started();
        RUNNER_CHECK(!schedule.IsQueued());
        RUNNER_CHECK(schedule.Observe(false, 0) == Occupancy::Pause);
        RUNNER_CHECK(schedule.Observe(false, UINT64_MAX) == Occupancy::Pause);
        RUNNER_CHECK(schedule.Observe(true, UINT64_MAX) == Occupancy::Run);
        schedule.Won(Order);
        RUNNER_CHECK(!schedule.IsQueued() && schedule.GetLevel() == 1);
        RUNNER_CHECK(!schedule.Select(2, 0) && !schedule.Select(3, 4) && !schedule.IsQueued());
        RUNNER_CHECK(schedule.GetLevel() == 1 && schedule.GetDifficulty() == 0);
    }

    /// Campaign order is not numeric. Auto-start cannot loop on the final results.
    void Campaign()
    {
        MissionSchedule schedule(ServerPolicy::Parse({ { "start_mode", "automatic" } }));
        for (const auto level : Order)
        {
            RUNNER_CHECK(schedule.IsQueued() && schedule.GetLevel() == level);
            schedule.Started();
            schedule.Won(Order);
        }
        RUNNER_CHECK(!schedule.IsQueued());
        RUNNER_CHECK(schedule.Select(3, 2));
        RUNNER_CHECK(schedule.GetLevel() == 3 && schedule.GetDifficulty() == 2);
    }

    /// Repeated resources remain distinct, including when wrapping to the first entry.
    void Playlist()
    {
        MissionSchedule schedule(ServerPolicy::Parse({ { "start_mode", "automatic" }, { "on_victory", "playlist" }, { "playlist", { 5, 5, 1 } } }));
        for (const auto level : { 5, 5, 1, 5, 5, 1 })
        {
            RUNNER_CHECK(schedule.GetLevel() == level && schedule.IsQueued());
            schedule.Started();
            schedule.Won(Order);
        }
        schedule.Select(8);
        schedule.Won(Order);
        RUNNER_CHECK(schedule.GetLevel() == 5);
        MissionSchedule manual(ServerPolicy::Parse({ { "start_mode", "automatic" }, { "on_victory", "manual" } }));
        manual.Won(Order);
        RUNNER_CHECK(!manual.IsQueued());
    }

    /// A reconnect cancels the previous timeout, including on the exact deadline.
    void Vacancy()
    {
        MissionSchedule grace(ServerPolicy::Parse({ { "when_empty", "grace" }, { "grace_seconds", 2 } }));
        RUNNER_CHECK(grace.Observe(false, 0) == Occupancy::Pause);
        RUNNER_CHECK(grace.Observe(false, 1999) == Occupancy::Pause);
        RUNNER_CHECK(grace.Observe(true, 2000) == Occupancy::Run);
        RUNNER_CHECK(grace.Observe(false, 2001) == Occupancy::Pause);
        RUNNER_CHECK(grace.Observe(false, 4001) == Occupancy::Reset);
        MissionSchedule reset(ServerPolicy::Parse({ { "when_empty", "reset" } }));
        RUNNER_CHECK(reset.Observe(false, 300) == Occupancy::Reset);
        MissionSchedule run(ServerPolicy::Parse({ { "when_empty", "run" } }));
        RUNNER_CHECK(run.Observe(false, 0) == Occupancy::Run);
    }

    /// Reject out-of-range numbers before narrowing, including otherwise valid low bytes.
    void Invalid()
    {
        for (auto text : { "[]", R"({"start_mode":"auto"})", R"({"level":2})", R"({"level":256})", R"({"difficulty":-1})",
                           R"({"difficulty":0.5})", R"({"when_empty":"grace"})", R"({"when_empty":1})", R"({"grace_seconds":4294967297})",
                           R"({"on_victory":"playlist"})", R"({"playlist":[3,2]})", R"({"on_wipe":"unknown"})" })
        {
            bool rejected = false;
            try
            {
                ServerPolicy::Parse(JSON::parse(text));
            }
            catch (const std::invalid_argument&)
            {
                rejected = true;
            }
            RUNNER_CHECK(rejected);
        }
    }

    /// Consume one terminal command atomically. Invalid lines cannot execute a valid prefix.
    void Terminal()
    {
        for (auto text : { "op 0", "op 255", "op -1", "op 1x", "deop", "op 1 2", "restart x", "start 2", "start 1 4", "start -1", "start 256", "start 1 0 0", "", "help?" })
            RUNNER_CHECK(!ServerCommand::Parse(text));
        const auto start = ServerCommand::Parse(" \tstart 5 0  ");
        RUNNER_CHECK(start && start->Type == CommandType::Start && start->Level == 5 && start->Difficulty == 0);
        const auto grant = ServerCommand::Parse("op 1");
        RUNNER_CHECK(grant && grant->Type == CommandType::Grant && grant->Slot == 1);
        platform::Console console;
        for (auto c : std::string("op 1") + std::string(130, ' ') + "\n")
            RUNNER_CHECK(console.Feed(c).empty());
        for (auto c : std::string_view("op 1\b2"))
            RUNNER_CHECK(console.Feed(c).empty());
        RUNNER_CHECK(console.Feed('\r') == "op 2" && console.Feed('\n').empty());
    }

    /// Enumerate the complete remote command space and reject ambiguous encodings.
    void AdministrationFrames()
    {
        using namespace protocol;
        Buffer body = {};
        const auto frame = Bytes(body).first(8);
        body[4] = 1;
        RUNNER_CHECK(!Validate(Kind::Order, frame) && !Validate(Kind::Authority, frame));
        body[0] = 1;
        for (unsigned size = 0; size <= body.size(); ++size)
        {
            RUNNER_CHECK(Validate(Kind::Order, Bytes(body).first(size)) == (size == 8));
            RUNNER_CHECK(Validate(Kind::Authority, Bytes(body).first(size)) == (size == 8));
        }
        for (unsigned value = 0; value <= 255; ++value)
        {
            body[4] = static_cast<std::uint8_t>(value);
            RUNNER_CHECK(Validate(Kind::Order, frame) == (value >= 1 && value <= 4));
            RUNNER_CHECK(Validate(Kind::Authority, frame) == (value != 2 && value <= 8));
        }
        body[4] = 1;
        for (unsigned value = 0; value <= 255; ++value)
        {
            body[6] = static_cast<std::uint8_t>(value);
            RUNNER_CHECK(Validate(Kind::Order, frame) == (value < 4));
            RUNNER_CHECK(Validate(Kind::Authority, frame) == (value < 4 || value == 6 || value == 7));
        }
        body[6] = 0;
        body[7] = 1;
        RUNNER_CHECK(!Validate(Kind::Order, frame) && !Validate(Kind::Authority, frame));
    }

    const Suite Frames(BRUNNER_TEST_NAME, "administration", AdministrationFrames); ///< Remote grammar.
    const Suite Standard(BRUNNER_TEST_NAME, "defaults", Defaults);                 ///< Default policies.
    const Suite Sequence(BRUNNER_TEST_NAME, "campaign", Campaign);                 ///< Retail sequence.
    const Suite Rotation(BRUNNER_TEST_NAME, "playlist", Playlist);                 ///< Operator list.
    const Suite Empty(BRUNNER_TEST_NAME, "vacancy", Vacancy);                      ///< Empty transitions.
    const Suite Reject(BRUNNER_TEST_NAME, "invalid", Invalid);                     ///< Configuration errors.
    const Suite ConsoleInput(BRUNNER_TEST_NAME, "terminal", Terminal);             ///< Console grammar.
}
