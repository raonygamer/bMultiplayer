#include <multiplayer/ui/SpectatorPanel.hpp>

#include <multiplayer/campaign/Inventory.hpp>

#include <foundry/Features.hpp>
#include <foundry/Runtime.hpp>
#include <foundry/input/Controls.hpp>
#include <foundry/interface/artwork/PromptAtlas.hpp>
#include <foundry/interface/prompts/ControllerArtwork.hpp>
#include <foundry/ui/screens/MovieStage.hpp>

#include <algorithm>
#include <bit>

namespace multiplayer::ui
{
    using namespace foundry::ui::scene;

    namespace
    {
        using foundry::ui::screens::ShadedFromARGB;
        constexpr auto Brass = ShadedFromARGB(0xFFEAC77F); ///< Selection accent.
        constexpr auto Ivory = ShadedFromARGB(0xFFF0EFE5); ///< Primary label.
        constexpr auto Muted = ShadedFromARGB(0xFFC2C8BF); ///< Secondary label.
        constexpr auto Back = ShadedFromARGB(0xD50B0D0D);  ///< Backing behind the callsign.

        /// @param player Watched teammate.
        /// @return The most relevant public action.
        std::string_view Activity(const Player& player) noexcept
        {
            if (player.Waiting)
                return "AT EXIT";
            if (!player.Playing)
                return "PAUSED";
            if (player.Stance & Player::Reloading)
                return "RELOADING";
            if (player.Stance & Player::Using)
                return "INTERACTING";
            if (player.Stance & Player::Suppressed)
                return "SUPPRESSED";
            if (player.Stance & Player::Crouched)
                return "CROUCHED";
            return {};
        }

        /// @param view Current camera preference.
        /// @return Description of the active view.
        std::string_view ViewName(const campaign::Spectator& view) noexcept
        {
            using Mode = campaign::FollowCamera::Mode;
            if (view.Camera().GetMode() == Mode::Eyes)
                return "EYE LEVEL";
            return view.Camera().GetMode() == Mode::Right ? "RIGHT SHOULDER" : "LEFT SHOULDER";
        }
    }

    void SpectatorPanel::Resolve()
    {
        using foundry::interface::ControllerArtwork;
        auto& features = foundry::GetRuntime().GetFeatures();
        auto* controls = features.GetControls();
        if (!controls)
        {
            valid = false;
            return;
        }
        const bool keys = controls->GetDevice().IsKeyboardActive();
        const auto device = keys ? foundry::host::ControllerFamily::Generic : controls->GetArtwork().GetFamily();
        const auto generation = keys ? controls->GetMapping().GetRevision() : controls->GetBindings().GetRevision();
        if (valid && keyboard == keys && device == family && generation == revision)
            return;
        keyboard = keys;
        family = device;
        revision = generation;
        valid = true;
        constexpr std::array Actions{ 7, 10, 11 };
        for (unsigned i = 0; i < prompts.size(); ++i)
        {
            auto& prompt = prompts[i];
            prompt = {};
            if (keyboard)
            {
                prompt.Key = controls->GetMapping().ButtonKey(Actions[i]);
                if (!prompt.Key.empty())
                    prompt.Image = features.GetAtlas().Find("K:" + prompt.Key);
            }
            else if (const auto mask = controls->GetBindings().GetButtons(Actions[i]))
            {
                prompt.Key = ControllerArtwork::Combination(family, mask);
                if (std::has_single_bit(mask))
                    prompt.Image = features.GetAtlas().Find(ControllerArtwork::Resolve(family, std::countr_zero(mask)).Icon);
            }
        }
    }

    void SpectatorPanel::Draw(Painter& painter, const campaign::Spectator& view, const Player& player, std::string_view name)
    {
        Resolve();
        constexpr std::array<std::string_view, 3> Labels = { "VIEW", "PREV", "NEXT" };
        constexpr float Inset = 34.f, Top = 24.f, Padding = 11.f;
        constexpr float Glyph = 14.f, Small = 11.f;
        const auto action = Activity(player);
        const auto weapon = player.Weapon ? campaign::Item{ campaign::ItemKind::Weapon, static_cast<std::uint8_t>(player.Weapon - 1) }.Name() : std::string_view{};
        const auto side = ViewName(view);
        const auto count = !valid ? 0u : view.CanSwitch() ? 3u
                                                          : 1u;
        float controls = 0.f;
        std::array<float, 3> widths{};
        for (unsigned i = 0; i < count; ++i)
        {
            const auto& key = prompts[i];
            if (key.Key.empty())
                continue;
            widths[i] = key.Image ? Glyph : painter.Measure(key.Key, Small);
            controls += widths[i] + painter.Measure(Labels[i], Small) + 17.f;
        }
        const float width = std::min(painter.GetWidth() - Inset * 2.f, 2.f * Padding + std::max({
                                                                                           232.f,
                                                                                           painter.Measure(name, 17) + 20.f + painter.Measure(weapon, 14),
                                                                                           controls - 14.f,
                                                                                       }));
        const float x = Inset + Padding, right = Inset + width - Padding;
        painter.Rectangle({ Inset, Top, width, 45 }, Back);
        painter.Rectangle({ Inset, Top, 3, 45 }, Brass);
        painter.Text("SPECTATING", { x, Top + 6 }, Small, Brass, TextAlign::Left, true);
        painter.Text(side, { right, Top + 6 }, Small, Muted, TextAlign::Right, true);
        painter.Text(name, { x, Top + 21 }, 17, Ivory, TextAlign::Left, true);
        painter.Text(weapon, { right, Top + 23 }, 14, Ivory, TextAlign::Right, true);
        if (controls == 0)
            return;
        const float y = Top + 51;
        painter.Rectangle({ Inset, y - 5, width, 24 }, ShadedFromARGB(0xAE0B0D0D));
        float next = x;
        const float scale = std::min(1.f, (right - x) / (controls - 13.f));
        for (unsigned i = 0; i < count; ++i)
        {
            if (widths[i] <= 0.f)
                continue;
            const auto& key = prompts[i];
            const float size = Small * scale;
            if (key.Image)
                painter.Image(key.Image, { next, y, Glyph * scale, Glyph * scale }, Ivory);
            else
                painter.Text(key.Key, { next, y + 1 }, size, Brass, TextAlign::Left, true);
            next += (widths[i] + 4) * scale;
            painter.Text(Labels[i], { next, y + 1 }, size, Ivory, TextAlign::Left, true);
            next += painter.Measure(Labels[i], size) + 13 * scale;
        }
        if (!action.empty() && right - next >= painter.Measure(action, Small))
            painter.Text(action, { right, y + 1 }, Small, Brass, TextAlign::Right, true);
    }
}
