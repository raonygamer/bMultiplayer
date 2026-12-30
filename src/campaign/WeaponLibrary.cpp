#include <multiplayer/campaign/WeaponLibrary.hpp>

#include <multiplayer/campaign/WeaponParts.hpp>

#include <foundry/Logger.hpp>
#include <foundry/Runner.hpp>
#include <foundry/black/ResourceKey.hpp>
#include <foundry/black/Weapon.hpp>
#include <runner/Disc.hpp>

#include <format>
#include <string>

namespace multiplayer::campaign
{
    namespace
    {
        /// @param stem Seven-character weapon resource name.
        /// @return File name used by the silver stage dictionary, empty for weapons without an alternate.
        std::string Alternate(std::string stem)
        {
            if (stem == "BG1_RPG" || stem == "BG1_GRL" || stem == "BG1_BNS")
                return {};
            if (stem == "BG1_M16")
                return "BG1_M45";
            if (stem == "BG1_SM3")
                return "BG1_MC5";
            stem.back() = '5';
            return stem;
        }
    }

    void WeaponLibrary::Start()
    {
        if (started || !black::WeaponDatabase::Current)
            return;
        const auto* database = black::WeaponDatabase::Get();
        const auto* disc = foundry::GetRunner().Disc;
        if (!database || !database->Table || !database->Table->Definitions || !database->Table->Count || !disc)
            return;
        started = true;
        try
        {
            // Only copy names on the title thread. The loader never touches
            // the database, its dictionaries, or any guest memory.
            weapons.resize(database->Table->Count);
            for (std::size_t i = 0; i < weapons.size(); ++i)
                weapons[i].Key = database->Table->Definitions[i].Name;
            loader = std::jthread([this, disc](std::stop_token stop)
            {
                try
                {
                    for (auto& entry : weapons)
                    {
                        const auto stem = black::ResourceKey::Decode(entry.Key);
                        if (!stem.starts_with("BG1_") || stem.size() != 7)
                            continue;
                        for (unsigned level = 0; level <= 8; ++level)
                        {
                            if (stop.stop_requested())
                                return;
                            const auto path = std::format("levels/level_{:02}/fpguns/{}.db", level, stem);
                            if (!disc->Contains(path))
                                continue;
                            const auto audio = std::format("levels/level_{:02}/fpguns/{}.wdd", level, stem);
                            const auto samples = disc->Contains(audio) ? disc->ReadFile(audio) : std::vector<std::byte>{};
                            const auto bundle = disc->ReadFile(path);
                            const auto magazine = WeaponParts::Bone(entry.Key);
                            entry.Actions = WeaponClips::Read(bundle, magazine, samples);
                            if (!entry.Actions.Count)
                                continue;
                            // Match the actual attachment dictionary, independent of
                            // difficulty, unlocks and changes to the player's loadout.
                            const auto& rest = entry.Actions.Shots.front().Keys.front();
                            auto& base = entry.Models.front();
                            base.Texture = black::ResourceKey::Encode(stem + "_LOD").value_or(0);
                            base.Detail = WeaponDetail::Read(bundle, rest, magazine);
                            const auto second = Alternate(stem);
                            if (!second.empty() && !stop.stop_requested())
                            {
                                auto& alternate = entry.Models.back();
                                for (unsigned n = 0; n <= 8; ++n)
                                {
                                    const auto next = std::format("levels/level_{:02}/fpguns/{}.db", (level + n) % 9, second);
                                    if (!disc->Contains(next))
                                        continue;
                                    const auto silver = disc->ReadFile(next);
                                    alternate.Texture = black::ResourceKey::Encode(second + "_LOD").value_or(0);
                                    alternate.Detail = WeaponDetail::Read(silver, rest, magazine);
                                    break;
                                }
                            }
                            break;
                        }
                    }
                }
                catch (const std::exception& error)
                {
                    foundry::Logger::Warn("multiplayer: reading soldier actions: {}", error.what());
                }
                ready.store(true, std::memory_order_release);
            });
        }
        catch (const std::exception& error)
        {
            foundry::Logger::Warn("multiplayer: starting soldier action loader: {}", error.what());
        }
    }

    const WeaponDetail* WeaponLibrary::Model(std::uint8_t id, std::uint64_t texture) const noexcept
    {
        if (!texture || !ready.load(std::memory_order_acquire) || id >= weapons.size())
            return nullptr;
        for (const auto& model : weapons[id].Models)
            if (model.Texture == texture && !model.Detail.Body.empty())
                return &model.Detail;
        return nullptr;
    }

    const WeaponClips* WeaponLibrary::Find(std::uint8_t id, std::uint64_t key) const noexcept
    {
        if (!ready.load(std::memory_order_acquire) || id >= weapons.size())
            return nullptr;
        const auto& entry = weapons[id];
        return entry.Key == key && entry.Actions.Count ? &entry.Actions : nullptr;
    }
}
