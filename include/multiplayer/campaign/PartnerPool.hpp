#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/API.hpp>

#include <foundry/HookGroup.hpp>
#include <foundry/black/MissionObjects.hpp>

namespace multiplayer::campaign
{
    /// Private controllers for squad members. The title retains all sixteen mission brains.
    class MULTIPLAYER_API PartnerPool
    {
    public:
        /// @param hooks Installed before the title constructs its character managers.
        /// @return Whether both controller and behaviour setup can be extended together.
        bool Install(foundry::HookGroup& hooks);

        /// @param manager AI resources for this mission.
        /// @param pool Current living list.
        /// @return An idle partner controller, or null to fall back to the stock free list.
        foundry::GPointer<black::AIBrain> Acquire(black::AIManager& manager, black::CharacterPool& pool);

        /// @param pool Living list just extended by Create.
        /// @param brain Controller claimed for the new partner.
        void Place(black::CharacterPool& pool, black::AIBrain& brain);

        /// Returns the original table when the last partner leaves the game.
        void Restore();

        /// @param brain Controller returned by a character.
        /// @return True for one of the separate partner slots.
        bool Owns(foundry::GPointer<black::AIBrain> brain) const noexcept;

        /// @param pool The game's living list.
        /// @return True when the original sixteen entries are followed by reserved partner positions.
        bool Extended(const black::CharacterPool& pool) const noexcept;

    private:
        /// @param hooks Registration group shared with the controller hooks.
        /// @return True when both collision update passes and the registration paths match.
        bool InstallPhysics(foundry::HookGroup& hooks);
        /// @param collider Registration being returned to the physics system.
        /// @return True for a registration backed by partner storage.
        bool Owns(foundry::GPointer<black::CharacterCollider> collider) const noexcept;
        /// @param index Current iteration after the native loop.
        /// @return Next attached partner registration, or null after the final slot.
        foundry::GPointer<black::CharacterCollider> Next(std::uint32_t& index) const noexcept;
        /// @param manager Owner of BLACK's normal controller array.
        void Construct(black::AIManager& manager);
        /// @param pool Living list about to be cleared by the title.
        void Reset(black::CharacterPool& pool);

        static constexpr unsigned Native = std::tuple_size_v<decltype(black::AIManager::Brains)>; ///< Stock mission slots.
        static constexpr unsigned Extra = Capacity - 1;                                           ///< Remote participants at full occupancy.
        static constexpr unsigned Total = Native + Extra;                                         ///< Living and behaviour entries.
        foundry::GPointer<black::CharacterCollider> colliders;                                    ///< One slot per private controller.
        foundry::GPointer<black::AIBrain> controllers;                                            ///< Title allocation, aligned and reused across missions.
        foundry::GPointer<foundry::GPointer<black::Character>> living;                            ///< Expanded live table in the same allocation.
        foundry::GPointer<foundry::GPointer<black::Character>> original;                          ///< Table to return at the next pool reset.
        bool prepared = false;                                                                    ///< All the native constructors ran.
    };
}
