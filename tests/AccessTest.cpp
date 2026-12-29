#include "network/Nodes.hpp"

#include <multiplayer/campaign/ServerCommand.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <fstream>

namespace
{
    using namespace multiplayer;
    using namespace multiplayer::testing;
    using runner::tests::Suite;
    using session::Access;
    using session::Hosting;
    using session::Invitation;
    namespace net = foundry::network; ///< Real transport and credential provider.

    /// @return A distinct simulated installation without touching the user's profile.
    net::NetworkIdentity Key()
    {
        return net::NetworkIdentity::Generate().value();
    }

    /// Validate every truncation, especially the boundary after a private server pin.
    void Links()
    {
        Invitation link;
        RUNNER_CHECK(link.Text().empty());
        link.Server.Address = { 192, 168, 10, 45 };
        link.Server.Port = 65535;
        link.Key = Key().GetFingerprint();
        const auto open = link.Text();
        RUNNER_CHECK(open.starts_with("black://server/192.168.10.45:65535/"));
        RUNNER_CHECK(Invitation::Parse(open)->Text() == open);
        link.Token = net::AccessToken::Generate().value();
        const auto invite = link.Text();
        const auto pasted = Invitation::Parse("\t" + invite + "\r\n");
        RUNNER_CHECK(pasted && pasted->Text() == invite);
        RUNNER_CHECK(invite.starts_with("black://invite/") && pasted->Token->Matches(link.Token->Bytes));
        for (const auto& text : { open, invite })
        {
            for (std::size_t length = 0; length < text.size(); ++length)
                RUNNER_CHECK(!Invitation::Parse(std::string_view(text).substr(0, length)));
            for (std::size_t i = 0; i < text.size(); ++i)
            {
                auto invalid = text;
                invalid[i] = '\0';
                RUNNER_CHECK(!Invitation::Parse(invalid));
            }
            RUNNER_CHECK(!Invitation::Parse(text + "0"));
            RUNNER_CHECK(!Invitation::Parse(text + "\n" + text));
            RUNNER_CHECK(!Invitation::Parse(std::string(Invitation::Limit, ' ') + text));
        }
        for (const auto* destination : { "127.0.0.1:0", "192.0.2.1:65536", "0.0.0.0:4", "224.0.0.1:1080", "127.1:10", "1.2.3.4:+5", "example.com:5", "127.0.0.1:-1", "127.0.0.1:80 " })
            RUNNER_CHECK(!Invitation::Parse(std::string("black://server/") + destination + "/" + link.Key.Text()));
        RUNNER_CHECK(!Invitation::Parse(open + "#" + link.Token->Text()));
        RUNNER_CHECK(!Invitation::Parse(invite.substr(0, invite.find('#'))));
    }

    /// A public endpoint is always an explicit operator choice.
    void Scope()
    {
        using JSON = nlohmann::json;
        RUNNER_CHECK(Hosting::Parse({ { "role", "host" } }).Mode == Access::LAN);
        const auto options = Hosting::Parse({ { "role", "dedicated" }, { "access", "public" }, { "advertise", "203.0.113.1" }, { "advertise_port", 52100u } });
        RUNNER_CHECK(options.Mode == Access::Public && options.Dedicated && options.Port == 52100);
        for (const auto& fields : { JSON{ { "access", "internet" } }, JSON{ { "access", "lan" }, { "advertise", "127.0.0.1" } },
                                    JSON{ { "access", "invite" }, { "advertise_port", -1 } }, JSON{ { "access", "invite" }, { "advertise_port", 65536u } },
                                    JSON{ { "access", "invite" }, { "advertise", "0.0.0.0" } }, JSON{ { "invite", "not-a-host" } } })
        {
            JSON settings = { { "role", "host" } };
            settings.update(fields);
            bool rejected = false;
            try
            {
                Hosting::Parse(settings);
            }
            catch (const std::invalid_argument&)
            {
                rejected = true;
            }
            RUNNER_CHECK(rejected);
        }

        auto node = std::make_unique<Node>(Image, Key());
        auto& session = node->Campaign;
        RUNNER_CHECK(!session.Start(Role::Guest, "203.0.113.1", DefaultPort, "Peer"));
        RUNNER_CHECK(!session.Start(Role::Discover, "203.0.113.1", DefaultPort, "Peer"));
        RUNNER_CHECK(session.GetRoom().Mode == Role::Offline);
        RUNNER_CHECK(session.Host(Loopback, 0, "Server", options));
        const auto link = session.GetInvitation().value();
        RUNNER_CHECK(link.Server.Port == 52100 && link.Server.Text() == "203.0.113.1");
        RUNNER_CHECK(!link.Token && session.GetAccess() == Access::Public);
        session.Stop();
        RUNNER_CHECK(!session.GetInvitation() && session.GetAccess() == Access::LAN);
        RUNNER_CHECK(session.StartDedicated(Loopback, 0, "Server"));
        RUNNER_CHECK(!session.GetInvitation() && session.GetAccess() == Access::LAN);
    }

    /// Wrong credentials, exact package comparison and no automatic downgrade.
    void Admission()
    {
        auto host = std::make_unique<Node>(Image, Key());
        auto guest = std::make_unique<Node>(Image, Key());
        const Hosting options = { .Mode = Access::Invite };
        RUNNER_CHECK(host->Campaign.Host(Loopback, 0, "Host", options));
        const auto link = host->Campaign.GetInvitation().value();
        const auto reject = [&](const Invitation& candidate)
        {
            RUNNER_CHECK(guest->Campaign.Join(candidate, "Guest"));
            Exchange(*host, *guest, 1000);
            Exchange(*host, *guest, 16000);
            const auto room = guest->Campaign.GetRoom();
            RUNNER_CHECK(room.Error == JoinError::Authentication && room.IsDenied() && room.Local == Unassigned);
            RUNNER_CHECK(host->Campaign.GetRoom().Members == 1 && !host->Campaign.GetKey(1));
            guest->Campaign.Stop();
        };
        auto wrong = link;
        wrong.Key = Key().GetFingerprint();
        reject(wrong);
        wrong = link;
        wrong.Token->Bytes[0] ^= 1;
        reject(wrong);
        wrong.Token.reset();
        reject(wrong);

        RUNNER_CHECK(guest->Campaign.Start(Role::Discover, Loopback, link.Server.Port, "Browser"));
        Exchange(*host, *guest, 18000);
        RUNNER_CHECK(guest->Campaign.GetOffers().empty());
        guest->Campaign.Stop();
        auto different = Stock(Image);
        different.Mods[0].Version += "-preview";
        guest->Campaign.SetInstallation(different);
        RUNNER_CHECK(guest->Campaign.Join(link, "Guest"));
        Exchange(*host, *guest, 19000);
        RUNNER_CHECK(guest->Campaign.GetRoom().Error == JoinError::Mods && !host->Campaign.GetParticipant(1));
        guest->Campaign.Stop();
        host->Campaign.Stop();
        RUNNER_CHECK(host->Campaign.Host(Loopback, link.Server.Port, "Host", options));
        const auto changed = host->Campaign.GetInvitation().value();
        RUNNER_CHECK(changed.Key == link.Key && !changed.Token->Matches(link.Token->Bytes));
        reject(link);
    }

    /// A second mod's packet. It never names a player or imports the campaign SDK.
    struct Marker final : net::PacketOf<Marker>
    {
        static constexpr std::string_view Name = "markers:location"; ///< Independently registered wire type.
        std::uint32_t Location = 0;                                  ///< Application data.

        /// @copydoc foundry::network::Packet::WritePayload
        bool WritePayload(Writer& writer) const override
        {
            return writer.Write(Location);
        }

        /// @copydoc foundry::network::Packet::ReadPayload
        bool ReadPayload(Reader& reader) override
        {
            return reader.Read(Location);
        }
    };

    /// An extension must be able to identify the sender through bFoundry alone.
    void Attribution()
    {
        constexpr foundry::Identifier Campaign("foundry:campaign");
        constexpr foundry::Identifier First("multiplayer:connection_1");
        constexpr foundry::Identifier Authority("multiplayer:connection_0");
        const foundry::ModIdentity markers = { "markers", "other", "markers" };
        auto host = std::make_unique<Node>(Image);
        auto guest = std::make_unique<Node>(Image);
        auto pending = std::make_unique<Node>(Image);
        RUNNER_CHECK(host->Service.Attach(markers));
        auto& server = host->Campaign;
        RUNNER_CHECK(server.StartDedicated(Loopback, 0, "Server"));
        const auto port = server.GetRoom().Port;
        const auto room = host->Service.GetContexts().FindService(Campaign);
        RUNNER_CHECK(room && room.GetLocalServer() && !room.GetProperties()->Get<std::uint64_t>(First));

        unsigned delivered = 0;
        unsigned accepted = 0;
        auto subscription = room.GetPacketListener().Register<Marker>(markers, [&](const Marker& packet, const net::Connection& peer)
        {
            ++delivered;
            const auto properties = room.GetProperties();
            const auto* sender = properties->Get<std::uint64_t>(First);
            if (sender && peer.IsConnected() && *sender == peer.GetID())
                accepted += packet.Location;
        });
        RUNNER_CHECK(subscription);
        // Opening both transports alone does not entitle this connection to a seat.
        auto applicant = pending->Service.GetContexts().Register(pending->Owner, "campaign", { .Capabilities = net::Transport::Both, .DefaultTransport = net::Transport::TCP });
        RUNNER_CHECK(applicant && applicant->Connect({ .Port = port }, net::Transport::Both));
        Exchange(*host, *pending, 1000);
        const auto early = applicant->GetContext().GetLocalClient();
        RUNNER_CHECK(early && early->GetConnection().IsConnected());
        RUNNER_CHECK(!room.GetProperties()->Get<std::uint64_t>(First));
        Marker message;
        message.Location = 5;
        RUNNER_CHECK(early->Send(message));
        Exchange(*host, *pending, 1010);
        RUNNER_CHECK(delivered == 1 && !accepted);

        RUNNER_CHECK(guest->Campaign.Start(Role::Guest, Loopback, port, "Guest"));
        Exchange(*host, *guest, 1100);
        const auto client = guest->Service.GetContexts().FindService(Campaign);
        const auto player = client.GetLocalClient();
        RUNNER_CHECK(player && room.GetLocalServer()->GetClients().size() == 2);
        const auto properties = client.GetProperties();
        const auto* authority = properties->Get<std::uint64_t>(Authority);
        RUNNER_CHECK(authority && *authority == player->GetConnection().GetID());
        RUNNER_CHECK(!properties->Get<std::uint64_t>(First) && !room.GetProperties()->Get<std::uint64_t>(Authority));
        RUNNER_CHECK(player->Send(message));
        Exchange(*host, *guest, 1110);
        RUNNER_CHECK(delivered == 2 && accepted == 5);

        message.Location = 9;
        RUNNER_CHECK(early->Send(message));
        Exchange(*host, *pending, 1120);
        RUNNER_CHECK(delivered == 3 && accepted == 5);
        RUNNER_CHECK(player->Send(message));
        RUNNER_CHECK(server.Remove(1, server.GetParticipant(1), false));
        RUNNER_CHECK(!room.GetProperties()->Get<std::uint64_t>(First));
        Exchange(*host, *guest, 1130);
        RUNNER_CHECK(accepted == 5 && !client.GetProperties()->Get<std::uint64_t>(Authority));
        server.Stop();
        RUNNER_CHECK(!room && !room.GetProperties());
    }

    /// A departure frees one route permanently. Identity and grants have distinct lifetimes.
    void Membership()
    {
        const auto identity = Key();
        auto host = std::make_unique<Node>(Image, Key());
        auto one = std::make_unique<Node>(Image, identity);
        auto copy = std::make_unique<Node>(Image, identity);
        auto other = std::make_unique<Node>(Image, Key());
        auto& server = host->Campaign;
        RUNNER_CHECK(server.Host(Loopback, 0, "Host", { .Mode = Access::Public, .Dedicated = true }));
        const auto link = server.GetInvitation().value();
        RUNNER_CHECK(one->Campaign.Join(link, "One"));
        Exchange(*host, *one, 1000);
        const auto context = one->Service.GetContexts().GetContext("multiplayer:campaign");
        const auto admitted = [&]
        {
            return std::get<bool>(context.GetProperties()->Values.at(one->Owner.Identify("admitted")));
        };
        RUNNER_CHECK(admitted());
        const auto authority = host->Service.GetContexts().GetContext("multiplayer:campaign");
        const auto connection = [&](std::string_view name)
        {
            const auto properties = authority.GetProperties();
            const auto* id = properties->Get<std::uint64_t>(host->Owner.Identify(name));
            return id ? *id : std::uint64_t{};
        };
        const auto original = connection("connection_1");
        RUNNER_CHECK(original && !connection("connection_2"));
        const auto member = server.GetMember(1);
        const auto first = server.GetParticipant(1);
        RUNNER_CHECK(member.ID && first && server.GetKey(1) == identity.GetFingerprint());
        RUNNER_CHECK(!one->Campaign.GetKey(0) && !one->Campaign.GetInvitation() && !one->Campaign.Remove(1, first, true));
        RUNNER_CHECK(copy->Campaign.Join(link, "Copy"));
        Exchange(*host, *copy, 1100);
        RUNNER_CHECK(copy->Campaign.GetRoom().Error == JoinError::Duplicate);
        RUNNER_CHECK(connection("connection_1") == original && !connection("connection_2"));
        RUNNER_CHECK(server.GetRoom().Members == 2 && server.SetOperator(1, true));
        RUNNER_CHECK(!server.Remove(1, first + 1, true) && !server.Remove(0, server.GetParticipant(0), false));
        RUNNER_CHECK(server.Remove(1, first, false) && !server.IsOperator(1) && !server.GetMember(1).ID);
        Exchange(*host, *one, 1250);
        RUNNER_CHECK(one->Campaign.GetRoom().Error == JoinError::Kicked && one->Campaign.GetRoom().IsDenied());
        RUNNER_CHECK(!admitted());
        RUNNER_CHECK(other->Campaign.Join(link, "One"));
        Exchange(*host, *other, 1400);
        RUNNER_CHECK(server.GetMember(1) != member && !server.Remove(1, first, true));
        const auto replacement = connection("connection_1");
        RUNNER_CHECK(replacement && replacement != original);
        copy->Campaign.Stop();
        RUNNER_CHECK(copy->Campaign.Join(link, "Changed"));
        Exchange(*host, *copy, 1500);
        RUNNER_CHECK(server.GetMember(2) == member && !server.IsOperator(2));
        RUNNER_CHECK(connection("connection_1") == replacement);
        const auto returned = connection("connection_2");
        RUNNER_CHECK(returned && returned != original && returned != replacement);
        RUNNER_CHECK(server.GetParticipant(2) != first && server.GetKey(2) == identity.GetFingerprint());
        Exchange(*host, *one, 7400);
        RUNNER_CHECK(one->Campaign.GetRoom().Error == JoinError::Kicked && server.GetRoom().Members == 6);
    }

    /// Only the verified key is persisted. A malformed list cannot silently reopen a server.
    void Bans()
    {
        const auto key = Key();
        const auto blocked = key.GetFingerprint();
        const auto file = std::filesystem::temp_directory_path() / ("bmultiplayer-test-" + blocked.Text());
        auto host = std::make_unique<Node>(Image, Key(), file);
        auto guest = std::make_unique<Node>(Image, key);
        auto& server = host->Campaign;
        const Hosting options = { .Mode = Access::Public };
        RUNNER_CHECK(server.Host(Loopback, 0, "Host", options));
        RUNNER_CHECK(guest->Campaign.Join(*server.GetInvitation(), "Guest"));
        Exchange(*host, *guest, 1000);
        RUNNER_CHECK(server.Remove(1, server.GetParticipant(1), true));
        Exchange(*host, *guest, 1200);
        RUNNER_CHECK(guest->Campaign.GetRoom().Error == JoinError::Banned && !guest->Campaign.Unban(blocked));
        host.reset();
        auto again = std::make_unique<Node>(Image, Key(), file);
        auto& reopened = again->Campaign;
        RUNNER_CHECK(reopened.Host(Loopback, 0, "Other", options));
        RUNNER_CHECK(reopened.GetBans().size() == 1 && reopened.GetBans().front().Key == blocked && reopened.GetBans().front().Name == "Guest");
        guest->Campaign.Stop();
        RUNNER_CHECK(guest->Campaign.Join(*reopened.GetInvitation(), "Different"));
        Exchange(*again, *guest, 2000);
        RUNNER_CHECK(guest->Campaign.GetRoom().Error == JoinError::Banned && reopened.GetRoom().Members == 1);
        RUNNER_CHECK(!reopened.Unban(Key().GetFingerprint()) && reopened.Unban(blocked));
        guest->Campaign.Stop();
        RUNNER_CHECK(guest->Campaign.Join(*reopened.GetInvitation(), "Different"));
        Exchange(*again, *guest, 2100);
        RUNNER_CHECK(guest->Campaign.GetRoom().Local == 1);
        reopened.Stop();
        for (const auto& invalid : { std::string("broken"), blocked.Text() + "\tbad\tname", blocked.Text() + "\t" + std::string(64, 'a'), blocked.Text() + "\n" + blocked.Text() + "\tother" })
        {
            std::ofstream(file) << invalid << '\n';
            RUNNER_CHECK(!reopened.Host(Loopback, 0, "Other", options));
        }
        std::ofstream(file) << blocked.Text() << '\n';
        RUNNER_CHECK(reopened.Host(Loopback, 0, "Other", options));
        RUNNER_CHECK(reopened.GetBans().size() == 1 && reopened.GetBans().front().Name.empty());
        reopened.Stop();
        RUNNER_CHECK(std::filesystem::remove(file));
    }

    /// Full key required for unban. Console syntax is separate from guest orders.
    void ModerationCommands()
    {
        using campaign::CommandType;
        using campaign::ServerCommand;
        for (const auto* line : { "ban 0", "kick -1", "ban 9", "ban 1 extra", "invite now", "bans 3", "unban", "unban 1", "unban 0123" })
            RUNNER_CHECK(!ServerCommand::Parse(line));
        RUNNER_CHECK(ServerCommand::Parse("invite")->Type == CommandType::Invite);
        RUNNER_CHECK(ServerCommand::Parse("ban 8")->Type == CommandType::Ban);
        RUNNER_CHECK(ServerCommand::Parse("kick 1")->Type == CommandType::Kick);
        RUNNER_CHECK(ServerCommand::Parse("bans")->Type == CommandType::Bans);
        const auto key = Key().GetFingerprint();
        const auto command = ServerCommand::Parse("unban " + key.Text());
        RUNNER_CHECK(command && command->Type == CommandType::Unban && command->Key == key);
        for (unsigned value = 0; value <= UINT8_MAX; ++value)
        {
            protocol::Removal message;
            message.Reason = static_cast<JoinError>(value);
            const bool valid = message.Reason == JoinError::Kicked || message.Reason == JoinError::Banned ||
                               message.Reason == JoinError::Duplicate;
            RUNNER_CHECK(message.Valid() == valid);
        }
    }

    const Suite Text(BRUNNER_TEST_NAME, "links", Links);                    ///< Parse every truncated invitation.
    const Suite Policy(BRUNNER_TEST_NAME, "scope", Scope);                  ///< LAN safety and explicit publication.
    const Suite Checks(BRUNNER_TEST_NAME, "admission", Admission);          ///< Credentials and build checks.
    const Suite Routes(BRUNNER_TEST_NAME, "sender", Attribution);           ///< Campaign admission across independent mod packets.
    const Suite Seats(BRUNNER_TEST_NAME, "membership", Membership);         ///< Reconnection and operator release.
    const Suite Block(BRUNNER_TEST_NAME, "ban-file", Bans);                 ///< Persistent moderation.
    const Suite Commands(BRUNNER_TEST_NAME, "console", ModerationCommands); ///< Operator input grammar.
}
