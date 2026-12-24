#pragma once

#include <multiplayer/campaign/WorldEvents.hpp>

#include <foundry/debug/http/ModCommand.hpp>

/// Integration testing on a private pair of game instances.
namespace multiplayer::tests
{
    /// Typed, fixed operations for driving BLACK's handlers on the title thread.
    class Scenario
    {
    public:
        /// @param service Live instance.
        /// @param campaign World and recovery state.
        Scenario(API& service, const campaign::WorldEvents& campaign);

    private:
        foundry::debug::http::ModCommand command; ///< Owned until test mod teardown.
    };
}
