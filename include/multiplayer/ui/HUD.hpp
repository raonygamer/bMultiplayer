#pragma once

#include <multiplayer/campaign/Life.hpp>
#include <multiplayer/ui/Callsigns.hpp>

#include <foundry/ui/scene/Scene.hpp>

namespace multiplayer::ui
{
    /// Native, non-interactive teammate and rescue indicators.
    class HUD final : public foundry::ui::scene::Scene
    {
    public:
        /// @param service Current mission samples.
        /// @param recovery Local downed player and camera state.
        HUD(const API& service, const campaign::Life& recovery);

    private:
        /// @param painter Game canvas recorder.
        /// @param time Local scene clock.
        void Draw(foundry::ui::scene::Painter& painter, const foundry::ui::scene::FrameTime& time) override;

        const API& network;                                  ///< Borrowed while the campaign is active.
        const campaign::Life& life;                          ///< Local revive and spectate state.
        std::array<campaign::Rescue, Capacity> helping = {}; ///< Local prediction for each downed teammate.
        Callsigns names;                                     ///< In-game names, including seat numbers for duplicates.
    };
}
