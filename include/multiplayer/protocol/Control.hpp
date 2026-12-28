#pragma once

#include <multiplayer/API.hpp>

#include <cstddef>

namespace multiplayer::protocol
{
    /// Connection-local acknowledgement of the host's current mission.
    enum class Readiness : std::uint8_t
    {
        Lobby,    ///< No mission loaded.
        Loading,  ///< Loading or catching up to a different level.
        Baseline, ///< Ready for the host's mission data.
        Active,   ///< Mission data applied.
    };

    /// Sampled pad intent. There is no client-supplied time step, transform or result.
    struct Controls
    {
        static constexpr std::uint16_t Crouch = 1;                                                              ///< Request a lowered body.
        static constexpr std::uint16_t Interact = 2;                                                            ///< Use a nearby object or teammate.
        static constexpr std::uint16_t Suppressor = 4;                                                          ///< Request a fitted attachment.
        static constexpr std::uint16_t Trigger = 8;                                                             ///< Primary fire.
        static constexpr std::uint16_t Reload = 16;                                                             ///< Begin reloading.
        static constexpr std::uint16_t Grenade = 32;                                                            ///< Throw a grenade.
        static constexpr std::uint16_t Melee = 64;                                                              ///< Close attack.
        static constexpr std::uint16_t Menu = 128;                                                              ///< Block player input while browsing a menu.
        static constexpr std::uint16_t Aim = 256;                                                               ///< Sight or scope.
        static constexpr std::uint16_t Regroup = 512;                                                           ///< Continuous shortcut.
        static constexpr std::uint16_t Actions = Trigger | Reload | Grenade | Melee;                            ///< Mutually exclusive weapon actions.
        static constexpr std::uint16_t Known = Crouch | Interact | Suppressor | Actions | Menu | Aim | Regroup; ///< Assigned bits.

        float Strafe = 0;          ///< Signed lateral stick input.
        float Forward = 0;         ///< Signed longitudinal stick input.
        float Yaw = 0;             ///< Desired look heading in degrees.
        float Pitch = 0;           ///< Desired look elevation in degrees.
        std::uint16_t Buttons = 0; ///< Digital inputs.
        std::uint8_t Weapon = 0;   ///< Requested one-based catalogue ID, subject to server ownership.
        std::uint8_t Rally = 0;    ///< Sequence of menu requests, independent of shortcut hold time.
    };

    /// One replaceable client command, stamped with the last server placement it saw.
    struct Input
    {
        Controls Pad = {};                  ///< Desired controls.
        std::uint32_t Attempt = 0;          ///< Server-issued mission identity.
        std::uint32_t Placement = 0;        ///< Last applied discontinuity.
        std::uint32_t Token = 0;            ///< Mission transfer observed.
        std::uint32_t Shots = 0;            ///< Latest ordered shot.
        std::uint32_t World = 0;            ///< Latest ordered world event.
        std::uint16_t Next = 0;             ///< Next requested mission chunk.
        std::uint8_t Load = 0;              ///< Local receipt label, latched once per attempt.
        Readiness Phase = Readiness::Lobby; ///< Readiness to consume the current attempt.
        std::uint8_t Unit = 0;              ///< Acknowledgement of the server unit.
        std::uint8_t Reserved[3] = {};      ///< Zero.
    };

    /// Private server response. All controls before Placement are obsolete.
    struct Feedback
    {
        static constexpr std::uint8_t Checkpoint = 1;              ///< The last placement was a checkpoint revival.
        static constexpr std::uint8_t AtGate = 2;                  ///< The server counted this player at the next unit.
        static constexpr std::uint8_t Known = Checkpoint | AtGate; ///< Assigned feedback flags.

        std::uint32_t Attempt = 0;   ///< Server-issued mission identity.
        std::uint32_t Placement = 0; ///< Nonzero once the server has selected a spawn.
        std::uint32_t Command = 0;   ///< Sequence number at the authoritative sample.
        Vector Feet = {};            ///< Server collider position.
        float Yaw = 0;               ///< Initial heading following a placement.
        std::uint8_t Host = 0;       ///< Server load.
        std::uint8_t Guest = 0;      ///< Recipient load.
        std::uint8_t Unit = 0;       ///< Server unit.
        std::uint8_t Flags = 0;      ///< Independent state for the current placement.
        float Health = 0;            ///< Server balance at this exact position. Zero after a fatal hit.

        /// @return The next unit acknowledged by the server, or zero away from its gate.
        std::uint8_t WaitingUnit() const noexcept
        {
            return Flags & AtGate ? static_cast<std::uint8_t>(Unit + 1) : 0;
        }

        /// @return Whether a deployed character has fallen.
        bool Down() const noexcept
        {
            return Placement && !Health;
        }
    };

    static_assert(sizeof(Controls) == 20 && offsetof(Controls, Buttons) == 16);
    static_assert(sizeof(Input) == 48 && offsetof(Input, Next) == 40 && offsetof(Input, Unit) == 44);
    static_assert(sizeof(Feedback) == 36 && offsetof(Feedback, Host) == 28 && offsetof(Feedback, Health) == 32);
}
