#include <multiplayer/ui/ScreenViewer.hpp>

#include <foundry/Runner.hpp>
#include <foundry/host/Presentation.hpp>
#include <foundry/interface/ControlSurface.hpp>
#include <foundry/ui/scene/Painter.hpp>
#include <foundry/ui/scene/SceneInput.hpp>
#include <multiplayer/ui/ScreenShare.hpp>

#include <algorithm>

namespace multiplayer::ui
{
    using namespace foundry::ui::scene;

    ScreenViewer::ScreenViewer(ScreenShare& control, platform::ScreenDecoder& decoder, platform::ShareQuality quality) :
        owner(control),
        source(decoder),
        format(quality)
    {
        SetLayer(SceneLayer::Overlay);
    }

    void ScreenViewer::SetFloating(bool floating) noexcept
    {
        SetModal(!floating);
        SetInteractive(!floating);
        SetOpaque(!floating);
        opening = true;
        pin = closing = false;
        hint = 4.f;
    }

    void ScreenViewer::SetCorner(unsigned index) noexcept
    {
        corner = index & 3;
        hint = 4.f;
    }

    void ScreenViewer::Exit()
    {
        if (auto* output = foundry::GetHost().Presentation; output && image)
            output->DestroyNativeImage(image);
        image = 0;
        owner.Closed(*this);
    }

    void ScreenViewer::Update(const FrameTime& time, SceneInput& input)
    {
        if (!IsModal())
            return;
        hint = std::max(0.f, hint - time.Delta);
        const bool held = input.Held(MenuAction::Confirm) || input.Held(MenuAction::Back) || input.IsPointerHeld();
        if (opening)
            opening = held;
        else if (closing || pin)
        {
            if (!held)
            {
                if (closing)
                    Close();
                else
                    owner.SetFloating(true);
            }
        }
        else
        {
            closing = input.Pressed(MenuAction::Back);
            pin = input.Pressed(MenuAction::Confirm) || input.IsClicked();
            if (input.Pressed(MenuAction::Left) || input.Pressed(MenuAction::Up))
                owner.Move(-1);
            if (input.Pressed(MenuAction::Right) || input.Pressed(MenuAction::Down))
                owner.Move(1);
            if (input.IsPointerMoved())
                hint = 4.f;
        }
        input.ConsumeAll();
    }

    void ScreenViewer::Draw(Painter& painter, const FrameTime&)
    {
        auto* output = foundry::GetHost().Presentation;
        if (!output)
            return;
        if (source.Read(pixels) && pixels.size() == static_cast<std::size_t>(format.Width * format.Height) * 4)
        {
            if (!image)
                image = output->CreateDisplayImage(format.Width, format.Height);
            if (image)
                output->UpdateNativeImage(image, pixels, format.Width * 4);
        }
        const float width = painter.GetWidth();
        const float height = painter.GetHeight();
        // Keep the preview beside the menu instead of covering controls.
        // Fit below the optional input legend in the lower left. The upper
        // corners start below BLACK's health and ammunition gauges.
        const bool docked = owner.IsDocked();
        const bool legend = !docked && corner == 3 && foundry::interface::ControlSurface::IsEnabled();
        const float scale = IsModal() ? 1.f : (legend ? .162f : .295f);
        const float extent = std::min(width, height * 16.f / 9.f) * scale;
        const float down = extent * 9.f / 16.f;
        const bool right = docked || corner == 1 || corner == 2;
        const auto top = corner >= 2 ? height - down - 12.f : height * .20f;
        const float x = IsModal() ? (width - extent) * .5f : (right ? width - extent - 12.f : 12.f);
        const float y = IsModal() ? (height - down) * .5f : (docked ? height - down - 66.f : top);
        const Rect box = { x, y, extent, down };
        constexpr auto White = RGBA(255, 255, 255);
        painter.Rectangle(IsModal() ? Rect{ 0, 0, width, height } : Rect{ x - 1, y - 1, extent + 2, down + 2 }, RGBA(0, 0, 0));
        if (image)
            painter.NativeImage(image, box, White);
        else
            painter.Text("WAITING FOR VIDEO", { x + extent * .5f, y + down * .5f - 7.f }, 13.f, White, TextAlign::Centre);
        if (IsModal() && hint > 0.f)
        {
            const auto ink = RGBA(230, 235, 232, static_cast<std::uint8_t>(std::min(hint * 2.f, 1.f) * 255.f));
            painter.Rectangle({ 0, height - 28.f, width, 28.f }, RGBA(0, 0, 0, static_cast<std::uint8_t>(std::min(hint * 2.f, 1.f) * 184.f)));
            painter.Text("CONFIRM   FLOAT      LEFT / RIGHT   POSITION      BACK   STOP", { 14.f, height - 20.f }, 11.f, ink);
            painter.Text(owner.GetCorner(), { width - 14.f, height - 20.f }, 11.f, ink, TextAlign::Right);
        }
    }
}
