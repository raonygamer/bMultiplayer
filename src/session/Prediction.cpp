#include <multiplayer/session/Prediction.hpp>

#include <algorithm>
#include <cmath>

namespace multiplayer::session
{
    void Prediction::Record(std::uint32_t sequence, const Vector& feet) noexcept
    {
        history[recorded++ % history.size()] = { sequence, feet };
    }

    std::optional<Correction> Prediction::Compare(const protocol::Feedback& feedback) const noexcept
    {
        if (!feedback.Placement || feedback.Down())
            return {};
        if (feedback.Placement != placement)
        {
            if (placement && !protocol::IsNewer(feedback.Placement, placement))
                return {};
            return Correction{ feedback.Feet, feedback.Yaw, feedback.Placement };
        }
        // Compare at the acknowledged command. Subtracting today's prediction
        // here would turn ordinary latency into a pull against the player's input.
        for (std::size_t n = 0; n < std::min(recorded, history.size()); ++n)
        {
            const auto& past = history[(recorded - 1 - n) % history.size()];
            if (past.Sequence != feedback.Command)
                continue;
            Vector offset = {};
            float distance = 0;
            for (unsigned i = 0; i < offset.size(); ++i)
            {
                offset[i] = feedback.Feet[i] - past.Position[i];
                distance += offset[i] * offset[i];
            }
            if (!std::isfinite(distance) || distance <= .0009f)
                return {};
            if (distance < .25f)
                for (auto& axis : offset)
                    axis *= .32f;
            return Correction{ offset };
        }
        return {};
    }

    void Prediction::Applied(const Correction& step) noexcept
    {
        if (step.Placement)
        {
            placement = step.Placement;
            recorded = 0;
            return;
        }
        // Samples already in flight were recorded before this correction.
        for (std::size_t i = 0; i < std::min(recorded, history.size()); ++i)
            for (unsigned axis = 0; axis < step.Point.size(); ++axis)
                history[i].Position[axis] += step.Point[axis];
    }
}
