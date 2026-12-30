#pragma once

#include <multiplayer/API.hpp>

#include <algorithm>
#include <cmath>

namespace multiplayer::ui
{
    /// Visible objective or instruction in canvas coordinates.
    struct TextBounds
    {
        float Left;   ///< Left edge of the text.
        float Top;    ///< Upper edge.
        float Right;  ///< Right edge of the text.
        float Bottom; ///< Lower edge.
    };

    /// Caption of one teammate on the game canvas.
    struct Marker
    {
        static constexpr float TextSize = 8.f; ///< Callsign and status height on the native 480-line canvas.

        float X;           ///< Horizontal centre of the callsign.
        float Y;           ///< Preferred vertical centre, then the resolved position.
        float Half;        ///< Half the measured width including distance, voice and rescue details.
        int Edge;          ///< Left, in view or right as -1, 0 or 1.
        std::uint8_t Slot; ///< Participant owning the marker.
        bool Down;         ///< Include the wounded cross and use the rescue colour.

        /// @param eye Rendered camera position.
        /// @param point Projected helmet or downed teammate.
        /// @param urgent Whether the teammate is offscreen or needs help.
        /// @return Whole metres, or zero for nearby teammates in clear view.
        static unsigned Range(const Vector& eye, const Vector& point, bool urgent) noexcept
        {
            float squared = 0.f;
            for (unsigned axis = 0; axis < 3; ++axis)
            {
                const float delta = point[axis] - eye[axis];
                squared += delta * delta;
            }
            if (!std::isfinite(squared) || (!urgent && squared < 100.f))
                return 0;
            return static_cast<unsigned>(std::clamp(std::sqrt(squared) + .5f, 1.f, 9999.f));
        }

        /// Keep overlapping names apart and leave the native corner gauges and input hints clear.
        /// @param markers Up to seven visible partners.
        /// @param width Current canvas width.
        /// @param height Current canvas height.
        /// @param caption Visible native text to avoid, or an empty rectangle.
        /// @param panel Additional spectator or microphone area in the upper left.
        static void Arrange(std::span<Marker> markers, float width, float height, TextBounds caption = {}, TextBounds panel = {}) noexcept
        {
            if (markers.empty() || markers.size() >= Capacity)
                return;
            std::ranges::sort(markers, [](const Marker& a, const Marker& b)
            {
                return a.Y < b.Y || (a.Y == b.Y && a.Slot < b.Slot);
            });
            const auto overlaps = [](const Marker& a, const Marker& b)
            {
                return std::abs(a.X - b.X) < a.Half + b.Half + 10;
            };
            const auto crosses = [&](const Marker& mark)
            {
                return caption.Left < caption.Right && caption.Top < caption.Bottom &&
                       mark.X + mark.Half + 5 > caption.Left && mark.X - mark.Half - 5 < caption.Right;
            };
            const auto below = [](const Marker& mark)
            {
                if (mark.Edge)
                    return 8.f;
                return mark.Down ? 17.f : 14.f;
            };
            const auto gap = [&](const Marker& above)
            {
                return below(above) + 8.5f;
            };
            const float lower = caption.Bottom + 9;
            // Reserve space from the bottom first. All seven can land on one edge.
            std::array<float, Capacity - 1> bottom = {};
            for (auto end = markers.size(); end; --end)
            {
                const auto i = end - 1;
                const auto& mark = markers[i];
                bottom[i] = height * (mark.X - mark.Half < width * .17f ? .54f : .83f);
                for (auto j = end; j < markers.size(); ++j)
                    if (overlaps(mark, markers[j]))
                        bottom[i] = std::min(bottom[i], bottom[j] - gap(mark));
                if (crosses(mark) && bottom[i] < lower)
                    bottom[i] = std::min(bottom[i], caption.Top - below(mark));
            }
            for (std::size_t i = 0; i < markers.size(); ++i)
            {
                auto& mark = markers[i];
                const bool corner = mark.X - mark.Half < width * .24f || mark.X + mark.Half > width * .76f;
                float top = height * (corner ? .22f : .08f);
                if (panel.Right > panel.Left && mark.X - mark.Half - 5.f < panel.Right && mark.X + mark.Half + 5.f > panel.Left)
                    top = std::max(top, panel.Bottom + 9.f);
                for (std::size_t j = 0; j < i; ++j)
                    if (overlaps(mark, markers[j]))
                        top = std::max(top, markers[j].Y + gap(markers[j]));
                mark.Y = std::max(top, std::min(mark.Y, bottom[i]));
                if (crosses(mark))
                {
                    const float upper = caption.Top - below(mark);
                    if (mark.Y > upper && mark.Y < lower)
                        mark.Y = upper >= top && (lower > bottom[i] || mark.Y - upper <= lower - mark.Y) ? upper : lower;
                }
            }
        }
    };
}
