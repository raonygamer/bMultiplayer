#include <multiplayer/campaign/WeaponLibrary.hpp>

#include <multiplayer/campaign/WeaponParts.hpp>

#include <foundry/Logger.hpp>
#include <foundry/Runner.hpp>
#include <foundry/black/ResourceKey.hpp>
#include <foundry/black/Weapon.hpp>
#include <runner/Disc.hpp>

#include <format>

namespace multiplayer::campaign
{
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
                            entry.Actions = WeaponClips::Read(disc->ReadFile(path), WeaponParts::Bone(entry.Key), samples);
                            if (entry.Actions.Count)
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

    const WeaponClips* WeaponLibrary::Find(std::uint8_t id, std::uint64_t key) const noexcept
    {
        if (!ready.load(std::memory_order_acquire) || id >= weapons.size())
            return nullptr;
        const auto& entry = weapons[id];
        return entry.Key == key && entry.Actions.Count ? &entry.Actions : nullptr;
    }
}
