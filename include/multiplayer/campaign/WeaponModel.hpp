#pragma once

#include <foundry/black/PickupModel.hpp>

#include <array>

namespace multiplayer::campaign
{
    class WeaponLibrary;
    struct WeaponDetail;

    /// Immutable close-up weapon resources shared by all partners holding this weapon.
    class WeaponModel
    {
    public:
        /// Handles copied into the same alternating palette as the hands.
        struct Selection
        {
            foundry::GPointer<const void> Source;   ///< Stage model whose masks and material layout were used.
            foundry::GPointer<const void> Complete; ///< One draw when the magazine is seated.
            foundry::GPointer<const void> Body;     ///< Receiver with the moving magazine removed.
            foundry::GPointer<const void> Magazine; ///< Detached part, absent on fixed magazines.
        };

        WeaponModel() = default;
        WeaponModel(const WeaponModel&) = delete;
        WeaponModel& operator=(const WeaponModel&) = delete;

        /// Release the shared physical buffers after the renderer has stopped using the mod.
        ~WeaponModel();

        /// @param library Disc assets published by the action loader.
        /// @param id Weapon definition index.
        /// @param source Native world attachment. Custom or unsupported attachments keep their own geometry.
        /// @return Stable handles for this actor, empty when the original model should be kept.
        Selection Prepare(const WeaponLibrary& library, std::uint8_t id, foundry::GPointer<const void> source);

        /// Forget the previous mission's borrowed model addresses. Keep immutable payloads for the next level.
        void Reset() noexcept;

    private:
        struct Storage;

        /// One standard or silver texture and its geometry.
        struct Finish
        {
            const WeaponDetail* Asset = nullptr; ///< Identity in the session's immutable library.
            foundry::GPointer<Storage> Block;    ///< Owned contiguous allocation for draw headers, vertex and texture data.
        };

        std::array<Finish, 2> finishes = {}; ///< Bound by the actual stage texture, independent of save options.
        Selection active = {};               ///< Borrowed handles for the current dictionary.
    };
}
