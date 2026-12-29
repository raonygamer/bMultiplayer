#pragma once

#include <multiplayer/protocol/Packet.hpp>

namespace multiplayer::session
{
    /// A one-shot correction for the guest's own player controller.
    struct Correction
    {
        Vector Point = {};           ///< Absolute feet for a placement, relative adjustment otherwise.
        float Yaw = 0;               ///< Heading chosen by the server for a placement.
        std::uint32_t Placement = 0; ///< Nonzero for a spawn, rescue or regroup.
    };

    /// Reconciles a delayed authoritative sample while preserving movement after its command.
    class MULTIPLAYER_API Prediction
    {
    public:
        /// @param sequence Sent input packet serial.
        /// @param feet Local prediction when the pad was sampled.
        void Record(std::uint32_t sequence, const Vector& feet) noexcept;

        /// @param feedback Newest reply in the current attempt and unit.
        /// @return A correction for the local controller, if needed.
        std::optional<Correction> Compare(const protocol::Feedback& feedback) const noexcept;

        /// @param step Change actually made to the controller.
        void Applied(const Correction& step) noexcept;

        /// @return Placement to acknowledge on the next input.
        std::uint32_t GetPlacement() const noexcept
        {
            return placement;
        }

    private:
        /// Prediction at the time a particular command left the client.
        struct RecordPoint
        {
            std::uint32_t Sequence = 0; ///< Input serial, including wrapping zero.
            Vector Position = {};       ///< Adjusted predicted feet.
        };

        std::array<RecordPoint, 64> history = {}; ///< Two seconds of local samples at 30 Hz.
        std::size_t recorded = 0;                 ///< Circular buffer cursor.
        std::uint32_t placement = 0;              ///< Last applied absolute placement.
    };
}
