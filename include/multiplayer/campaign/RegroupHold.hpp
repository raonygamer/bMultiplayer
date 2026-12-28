#pragma once

#include <multiplayer/Rules.hpp>

namespace multiplayer::campaign
{
    /// A sustained shortcut or a single menu action runs on the same server clock.
    class RegroupHold
    {
    public:
        /// Forget elapsed time after loss of control. Preserve the last menu serial and release latch.
        void Cancel() noexcept
        {
            key = chord = menu = false;
            progress = 0;
        }

        /// Confirm a guest's hold on each newly received control sample.
        ///
        /// @param held Guest submitted a shortcut on this sample.
        /// @param now Server receipt time in milliseconds.
        /// @param lifetime Maximum time covered by one control sample.
        /// @param duration Configured server delay.
        /// @param request Current menu request sequence.
        /// @return Whether a fresh sample completed the server's timer.
        bool Receive(bool held, std::uint64_t now, std::uint64_t lifetime, std::uint16_t duration, std::uint8_t request) noexcept
        {
            if (key || menu)
            {
                // A dropped datagram on a slow guest can leave a short gap.
                // Do not credit time after the previous controls expired.
                if (now < received || now - received > MaxSilence)
                    Cancel();
                else if (now - received > lifetime)
                    start += now - received - lifetime;
            }
            received = now;
            return Step(held, false, now, duration, request);
        }

        /// @param desktop Assigned desktop combination, or aggregate shortcut on the server.
        /// @param controller Assigned controller combination or gesture.
        /// @param now Monotonic milliseconds in the authority's clock.
        /// @param duration Server delay, including instant and disabled.
        /// @param request Last pause menu serial in the accepted input stream.
        /// @return True only once on reaching the threshold.
        bool Step(bool desktop, bool controller, std::uint64_t now, std::uint16_t duration = ServerRules::DefaultRegroup, std::uint8_t request = 0) noexcept
        {
            const bool selected = serial != request;
            serial = request;
            if (duration == ServerRules::NoRegroup)
            {
                Cancel();
                blocked = desktop || controller;
                return false;
            }
            blocked &= desktop || controller;
            if (selected)
            {
                Cancel();
                menu = true;
                start = now;
            }
            if (!menu)
            {
                if (blocked || (!desktop && !controller))
                {
                    Cancel();
                    return false;
                }
                if ((!key || !desktop) && (!chord || !controller))
                {
                    key = desktop;
                    chord = controller;
                    start = now;
                }
                key &= desktop;
                chord &= controller;
            }
            const auto elapsed = now >= start ? now - start : 0;
            if (elapsed >= duration)
            {
                Cancel();
                blocked = desktop || controller;
                return true;
            }
            progress = static_cast<float>(elapsed) / duration;
            return false;
        }

        /// @return Visible fraction, zero after activation or cancellation.
        float Progress() const noexcept
        {
            return progress;
        }

    private:
        static constexpr std::uint64_t MaxSilence = 500; ///< Abandon a partial request after half a second without input.
        std::uint64_t received = 0;                      ///< Last confirmation on the server clock.
        std::uint64_t start = 0;                         ///< Start of this request.
        float progress = 0;                              ///< Fraction of the current delay.
        std::uint8_t serial = 0;                         ///< Last accepted menu input, independent of transport retries.
        bool menu = false;                               ///< The menu action needs no sustained hold.
        bool key = false;                                ///< Desktop assignment is still down.
        bool chord = false;                              ///< Controller assignment is still down.
        bool blocked = false;                            ///< Require release before accepting another shortcut.
    };
}
