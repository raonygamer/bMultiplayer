#pragma once

#include <multiplayer/Export.hpp>

#include <cstdint>

namespace multiplayer::campaign
{
    /// Server-side cadence and duplicate suppression for a guest's native action.
    /// A guest load number is never an authority to refresh this budget.
    class MULTIPLAYER_API ActionWindow
    {
    public:
        /// @param participant Identity assigned by the session.
        /// @param now Monotonic server time in milliseconds.
        /// @param interval Minimum spacing in milliseconds.
        /// @param id Owner and sequence for tracked launches, zero for untagged actions.
        /// @return True once for a valid action in the current participant's time window.
        bool Accept(std::uint32_t participant, std::uint64_t now, std::uint32_t interval, std::uint64_t id = 0) noexcept;

    private:
        std::uint32_t owner = 0;    ///< A new connection receives a fresh budget.
        std::uint64_t accepted = 0; ///< Time of the most recent accepted action.
        std::uint32_t sequence = 0; ///< Last tracked launch, including wrap to zero.
        bool tracked = false;       ///< The first tracked sequence may start anywhere.
    };
}
