#pragma once

#include <foundry/events/EventBus.hpp>
#include <foundry/network/NetworkService.hpp>
#include <multiplayer/session/Session.hpp>
#include <runner/tests/Suite.hpp>

#include <utility>

/// Test processes with real socket services and independent loader lifetimes.
namespace multiplayer::testing
{
    using protocol::Compatibility;
    inline constexpr std::string_view Image = "0123456789abcdef0123456789abcdef01234567"; ///< Synthetic title identity.
    inline constexpr std::string_view Loopback = "127.0.0.1";                             ///< Keep tests on this machine.

    /// @param image Retail image fingerprint.
    /// @return Matching stock packages for a simulated process.
    inline Compatibility Stock(std::string_view image)
    {
        Compatibility packages;
        packages.Image = image;
        packages.Runner = "1.1.2";
        packages.Kernel = packages.JIT = "1.0.0";
        packages.Runtime = { "7c37cc81-34cb-4d7f-a735-c9ff2c4ae7fd", "bfoundry", "foundry", "1.4.5", 66 };
        packages.Mods.push_back({ "db196f8c-a167-409e-90fd-be46fad97684", "bmultiplayer", "multiplayer", "0.2.2", 66 });
        return packages;
    }

    /// Each process owns a separate real network reactor.
    struct Node
    {
        const foundry::ModIdentity Owner = { "bmultiplayer", "test", "multiplayer" }; ///< Loader identity.
        foundry::events::EventBus Events;                                             ///< Context lifecycle.
        foundry::network::NetworkService Service{ Events };                           ///< Title-thread socket poller.
        session::Session Campaign;                                                    ///< Independent room state.

        /// @param image Executable identity.
        /// @param identity Separate credential for protected room tests.
        /// @param banFile Optional temporary server ban list.
        explicit Node(std::string_view image, std::optional<foundry::network::NetworkIdentity> identity = {}, std::filesystem::path banFile = {}) :
            Campaign(Service.GetContexts(), Owner, std::move(banFile), std::move(identity))
        {
            RUNNER_CHECK(Service.Attach(Owner));
            Campaign.SetInstallation(Stock(image));
        }
    };

    /// @param node One title process.
    /// @param time Synthetic monotonic time in milliseconds.
    /// @param pose State prepared before the frame.
    inline void Tick(Node& node, std::uint64_t time, const Player& pose)
    {
        node.Service.Poll();
        node.Campaign.BeginFrame(time, pose);
        node.Campaign.EndFrame();
    }

    /// @param host Listening endpoint.
    /// @param guest Connecting endpoint.
    /// @param time Stable time while the independent transports are being negotiated.
    inline void Exchange(Node& host, Node& guest, std::uint64_t time)
    {
        for (unsigned i = 0; i < 24; ++i)
        {
            Tick(guest, time, {});
            Tick(host, time, {});
        }
    }
}
