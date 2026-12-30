#pragma once

#include <foundry/ui/scene/Scene.hpp>
#include <multiplayer/platform/ScreenShare.hpp>

namespace multiplayer::ui
{
    class ScreenShare;

    /// One presentation image on the same native canvas as the rest of the interface.
    class ScreenViewer final : public foundry::ui::scene::Scene
    {
    public:
        /// @param control The room's viewing controls.
        /// @param decoder Worker that produces native BGRA pixels.
        /// @param quality Fixed shape of the selected stream.
        ScreenViewer(ScreenShare& control, platform::ScreenDecoder& decoder, platform::ShareQuality quality);
        /// @param floating Release game input while the picture occupies one corner.
        void SetFloating(bool floating) noexcept;
        /// @param index Clockwise from the top left, in the range 0 to 3.
        void SetCorner(unsigned index) noexcept;

    private:
        /// Destroy the image in draw order and notify the owner.
        void Exit() override;
        /// @param time Presentation clock.
        /// @param input Only fullscreen has interactive controls.
        void Update(const foundry::ui::scene::FrameTime& time, foundry::ui::scene::SceneInput& input) override;
        /// @param painter Native canvas for this overlay.
        /// @param time Current frame, including the controls hint delay.
        void Draw(foundry::ui::scene::Painter& painter, const foundry::ui::scene::FrameTime& time) override;

        ScreenShare& owner;                  ///< Valid until the scene exits.
        platform::ScreenDecoder& source;     ///< Provides at most one presentation per frame.
        const platform::ShareQuality format; ///< Never resized by packet data.
        std::vector<std::byte> pixels;       ///< Reused through decoder swaps.
        std::uint32_t image = 0;             ///< One renderer-owned texture.
        unsigned corner = 2;                 ///< Lower right clears both original status bars.
        float hint = 4.f;                    ///< Fade controls out of the picture after opening.
        bool opening = true;                 ///< Do not consume the key which opened the scene twice.
        bool pin = false;                    ///< Wait for confirm to lift before handing controls back.
        bool closing = false;                ///< Likewise for Back.
    };
}
