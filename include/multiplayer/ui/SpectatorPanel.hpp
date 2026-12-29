#pragma once

#include <multiplayer/campaign/Spectator.hpp>

#include <foundry/host/Input.hpp>
#include <foundry/ui/scene/Painter.hpp>

#include <array>
#include <string>
#include <string_view>

namespace multiplayer::ui
{
    /// Identification and camera controls in place of a fallen player's gauges.
    class SpectatorPanel
    {
    public:
        /// @param painter Active game canvas.
        /// @param view Available views and squad members.
        /// @param player Latest public state of the teammate on screen.
        /// @param name Sanitized name of the teammate.
        void Draw(foundry::ui::scene::Painter& painter, const campaign::Spectator& view, const Player& player, std::string_view name);

    private:
        /// Native keyboard or controller glyph, falling back to the actual chord.
        struct Binding
        {
            std::string Key;         ///< Key or chord label.
            std::uint32_t Image = 0; ///< One-based button artwork index.
        };

        /// Refresh glyphs on input device, controller layout and keyboard mapping changes.
        void Resolve();

        std::array<Binding, 3> prompts{};         ///< Camera, previous and next participant.
        std::uint64_t revision = 0;               ///< Revision of the active mapping.
        foundry::host::ControllerFamily family{}; ///< Glyph family of the active device.
        bool keyboard = false;                    ///< Keyboard and mouse are active.
        bool valid = false;                       ///< The mapping cache has been filled.
    };
}
