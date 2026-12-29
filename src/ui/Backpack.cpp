#include <multiplayer/ui/Backpack.hpp>

#include <foundry/Features.hpp>
#include <foundry/Runtime.hpp>
#include <foundry/black/Game.hpp>
#include <foundry/input/Controls.hpp>

#include <utility>

namespace multiplayer::ui
{
    using foundry::input::ButtonBit;
    using foundry::input::DesktopKeys;

    Backpack::Backpack() :
        inventory(foundry::GetRuntime().GetFeatures().GetSettings(), "bmultiplayer", "inventory", { "bmultiplayer/inventory", DesktopKeys::Code("I"), -1 }, ButtonBit(13) | ButtonBit(8)),
        drop(foundry::GetRuntime().GetFeatures().GetSettings(), "bmultiplayer", "drop_weapon", { "bmultiplayer/drop_weapon", DesktopKeys::Code("B"), -1 }, ButtonBit(13) | ButtonBit(9))
    {
        inventory.SetActive(false);
        drop.SetActive(false);
    }

    Backpack::~Backpack()
    {
        auto& scenes = foundry::GetRuntime().GetScenes();
        if (page && scenes.Contains(page))
            scenes.Remove(*page);
    }

    std::optional<campaign::Item> Backpack::Update(bool enabled, std::string_view feedback)
    {
        auto& scenes = foundry::GetRuntime().GetScenes();
        if (page && !scenes.Contains(page))
            page = nullptr;
        const auto* world = enabled ? black::World::Get() : nullptr;
        auto* controls = foundry::GetRuntime().GetFeatures().GetControls();
        const bool ready = world && !world->Transition && controls && controls->GetInput().IsFocused();
        const bool active = ready && !page && !scenes.CapturesInput() && !controls->GetWindow().IsMenu() && !controls->GetWindow().IsInputReserved();
        inventory.SetActive(active);
        drop.SetActive(active);
        const bool show = inventory.IsHeld();
        const bool quick = drop.IsHeld();
        const bool wasOpen = std::exchange(opened, show);
        const bool wasDown = std::exchange(pressed, quick);
        if (page)
        {
            if (!ready)
            {
                scenes.Remove(*page);
                page = nullptr;
                return {};
            }
            page->Sync(campaign::Inventory::Read(world->Local), feedback);
            return page->TakeDrop();
        }
        if (active && ((show && !wasOpen) || (quick && !wasDown)))
        {
            const auto contents = campaign::Inventory::Read(world->Local);
            if (show)
                page = &scenes.Push<InventoryScene>(art, contents);
            else if (contents.Count && contents.Items[0].Held.Equipped && contents.Items[0].Held.Kind == campaign::ItemKind::Weapon)
                return contents.Items[0].Held;
        }
        return {};
    }
}
