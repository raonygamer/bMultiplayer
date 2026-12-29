#include "network/Nodes.hpp"

#include <multiplayer/campaign/Events.hpp>
#include <multiplayer/campaign/Scorecard.hpp>

#include <algorithm>
#include <memory>

namespace
{
    using namespace multiplayer;
    using namespace multiplayer::campaign;
    using namespace multiplayer::testing;
    using protocol::MissionResult;
    using runner::tests::Suite;

    /// A down state lasts across many snapshots. A reconnect retains it, a different owner does not.
    void Falls()
    {
        Score score;
        score.Bind(9).Kill();
        for (unsigned i = 0; i < 100; ++i)
            score.Bind(9).Observe(true);
        RUNNER_CHECK(score.Kills == 1 && score.Deaths == 1);
        score.Observe(false);
        score.Observe(true);
        RUNNER_CHECK(score.Deaths == 2);
        score.Bind(10);
        RUNNER_CHECK(!score.Kills && !score.Deaths && !score.Down);
        score.Kills = score.Deaths = UINT16_MAX;
        score.Kill();
        score.Observe(true);
        RUNNER_CHECK(score.Kills == UINT16_MAX && score.Deaths == UINT16_MAX);
    }

    /// Exercise both room types, membership changes, retry and the full authoritative report.
    /// @param dedicated Whether seat zero is reserved for simulation.
    void Campaign(bool dedicated)
    {
        auto host = std::make_unique<Node>(Image);
        auto guest = std::make_unique<Node>(Image);
        auto& server = host->Campaign;
        auto& client = guest->Campaign;
        RUNNER_CHECK(dedicated ? server.StartDedicated(Loopback, 0, "Server") : server.Start(Role::Host, Loopback, 0, "Host"));
        RUNNER_CHECK(client.Start(Role::Guest, Loopback, server.GetRoom().Port, "Guest"));
        Scorecard book(server);
        Scorecard copy(client);
        Player local = {};
        local.Level = 5;
        local.InMission = local.Playing = local.Unit = local.Load = local.Ready = 1;
        Player remote = local;
        std::uint64_t now = 0;
        const auto advance = [&](unsigned ticks)
        {
            for (unsigned i = 0; i < ticks; ++i)
            {
                now += 34;
                Tick(*host, now, local);
                Tick(*guest, now, remote);
                book.Update(local);
                copy.Update(remote);
            }
        };
        advance(24);
        RUNNER_CHECK(server.GetMember(1).ID && !book.GetResult() && !copy.GetResult());
        const std::array<std::uint8_t, 3> baseline = { 9, 2, 1 };
        RUNNER_CHECK(server.Send(1, Stream::Mission, baseline));
        advance(6);
        RUNNER_CHECK(server.Deploy(1, {}, 30.f));
        book.Kill(0);
        book.Kill(1);
        book.Kill(1);
        book.Kill(2);
        book.Kill(Unassigned);
        copy.Kill(1);
        remote.Down = 1;
        advance(8);
        remote.Down = 0;
        server.SetHealth(1, 0);
        advance(8);
        local.Down = 1;
        advance(4);
        local.Down = 0;
        advance(2);
        local.Unit = 2;
        advance(2);
        MissionResult result;
        book.Capture(result);
        RUNNER_CHECK(book.GetResult() && bool(result.Team[0].Participant) != dedicated);
        RUNNER_CHECK(result.Team[0].Kills == !dedicated && result.Team[0].Deaths == !dedicated);
        RUNNER_CHECK(result.Team[1].Participant == server.GetParticipant(1));
        RUNNER_CHECK(result.Team[1].Kills == 2 && result.Team[1].Deaths == 1 && !result.Team[2].Participant);
        copy.Finish(result);
        copy.Finish({});
        RUNNER_CHECK(copy.GetResult() && copy.GetResult()->Team[1].Kills == 2);
        book.Kill(1);
        book.Continue();
        ++local.Load;
        advance(2);
        RUNNER_CHECK(!book.GetResult());
        book.Capture(result);
        RUNNER_CHECK(result.Team[1].Kills == 2 && result.Team[1].Deaths == 1);
        ++local.Load;
        advance(2);
        book.Capture(result);
        RUNNER_CHECK(!result.Team[1].Kills && !result.Team[1].Deaths);
        client.Stop();
        RUNNER_CHECK(!copy.GetResult());
    }

    /// Completion includes seats through eight. Never consume bytes from the next queued operation.
    void Wire()
    {
        using protocol::Kind;
        using protocol::RecordSize;
        Event event(Operation::Flow);
        RUNNER_CHECK(event.Size() == Event::Short);
        event.Data[7] = MissionResult::Complete;
        MissionResult result;
        result.Objectives.Version = 1;
        result.Team[Capacity - 1] = { UINT32_MAX, 513, 18 };
        protocol::Write(event.Data, MissionResult::Offset, result);
        event.Address(8, 7);
        std::array<std::uint8_t, 4 + MissionResult::Offset + sizeof(MissionResult)> bytes = {};
        RUNNER_CHECK(event.Size() + 4 == bytes.size());
        std::copy_n(event.Data.begin(), event.Size(), bytes.begin() + 4);
        RUNNER_CHECK(RecordSize(Kind::World, bytes) == bytes.size());
        for (std::size_t n = 0; n < bytes.size(); ++n)
            RUNNER_CHECK(!RecordSize(Kind::World, Bytes(bytes).first(n)));
        const auto received = protocol::Read<MissionResult>(bytes, 4 + MissionResult::Offset);
        RUNNER_CHECK(received.Team.back().Kills == 513 && received.Team.back().Deaths == 18);
        bytes[12] = 1;
        RUNNER_CHECK(!RecordSize(Kind::World, bytes));
    }

    const Suite Life(BRUNNER_TEST_NAME, "falls", Falls); ///< Counter ownership.
    const Suite Play(BRUNNER_TEST_NAME, "host", []
    {
        Campaign(false);
    }); ///< Playable host.
    const Suite Server(BRUNNER_TEST_NAME, "dedicated", []
    {
        Campaign(true);
    });                                                ///< Simulation only.
    const Suite Flow(BRUNNER_TEST_NAME, "wire", Wire); ///< Completed report size.
}
