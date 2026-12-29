#include <multiplayer/ui/Callsigns.hpp>
#include <multiplayer/ui/MissionResults.hpp>

#include <foundry/ui/FrontEndPageRegistry.hpp>
#include <foundry/ui/MenuFont.hpp>
#include <foundry/ui/PageScene.hpp>
#include <foundry/ui/scene/NodeTree.hpp>
#include <foundry/ui/scene/components/Fill.hpp>
#include <foundry/ui/scene/components/Text.hpp>
#include <foundry/ui/screens/MovieStage.hpp>

#include <algorithm>
#include <format>

namespace multiplayer::ui
{
    using namespace foundry::ui::scene;

    void MissionResults(foundry::ui::PageSceneMade& page, const campaign::Scorecard& scores, const Room& room)
    {
        using namespace foundry::ui::screens;
        if (page.Movie != "ResultsScreen" && page.Movie != "ResultsEasy")
            return;
        const auto* result = scores.GetResult();
        if (!result)
            return;
        auto& tree = page.Scene.GetNodes();
        const auto sheet = tree.Find(tree.GetRoot(), "right-of-centre/page");
        if (!sheet)
            return;
        std::array<std::string, Capacity> names;
        unsigned count = 0;
        for (auto slot = room.FirstPlayer(); slot < room.RouteLimit(); ++slot)
        {
            if (!result->Team[slot].Participant)
                continue;
            names[slot] = Caption(scores.GetName(slot));
            ++count;
        }
        if (!count)
            return;

        // Use the same moving page as the objective list. The film behind this strip alternates
        // between very dark and near-white frames, so give the text its own translucent backing.
        constexpr float Width = 126.f;
        constexpr float Pitch = 37.f;
        constexpr auto Brass = ShadedFromARGB(0xFFFFD06B);
        constexpr auto Pale = ShadedFromARGB(0xFFBDC6BC);
        const auto panel = Box(tree, sheet, "bmultiplayer.results", { Width, 29.f + Pitch * count });
        tree.EditLayout(panel).Margin = { -145.f, 80.f, 0.f, 0.f };
        tree.Add<Fill>(panel, Fill{ .Tint = ShadedFromARGB(0xDC080D0B) });
        const auto font = foundry::ui::GetMenuFont().GetAddress();
        const auto text = [&](std::string_view key, std::string value, float y, float size, Colour tint, float align)
        {
            const auto line = Box(tree, panel, key, { Width - 14.f, 17.f });
            tree.EditLayout(line).Margin = { 7.f, y, 0.f, 0.f };
            tree.Add<Text>(line, Text{ .Value = std::move(value), .Size = size, .Tint = tint, .Align = { align, .5f }, .Font = font, .Capitals = true });
        };
        text("squad", "SQUAD", 4.f, 13.f, Pale, 0.f);
        text("kd", "K/D", 4.f, 13.f, Pale, 1.f);
        float y = 24.f;
        for (auto slot = room.FirstPlayer(); slot < room.RouteLimit(); ++slot)
        {
            if (names[slot].empty())
                continue;
            const auto& entry = result->Team[slot];
            auto name = names[slot];
            if (std::ranges::count(names, name) > 1 || scores.GetName(slot).empty())
                name = std::format("{:.14} [{}]", name, slot);
            const auto rule = Box(tree, panel, "rule", { Width - 14.f, 1.f });
            tree.EditLayout(rule).Margin = { 7.f, y, 0.f, 0.f };
            tree.Add<Fill>(rule, Fill{ .Tint = ShadedFromARGB(0x738EA18E) });
            text("player", std::move(name), y + 2.f, 13.f, slot == room.GetLocalPlayer() ? Brass : Shaded, 0.f);
            text("score", std::format("{} / {}", entry.Kills, entry.Deaths), y + 17.f, 14.f, Shaded, 1.f);
            y += Pitch;
        }
    }
}
