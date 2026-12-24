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
        /// @param hooks Session hook group for observing native title operations.
        Scenario(API& service, const campaign::WorldEvents& campaign, foundry::HookGroup& hooks);

    private:
        std::uint32_t flashes = 0;                ///< World-space shots accepted by the particle queue.
        std::uint32_t tracers = 0;                ///< Segments that acquired a tracer slot.
        std::uint32_t sounds = 0;                 ///< Shots delivered to a bound voice.
        std::uint32_t noises = 0;                 ///< AI hearing events originating from partners.
        foundry::debug::http::ModCommand command; ///< Owned until test mod teardown.
    };
}
