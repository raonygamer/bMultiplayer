#include <multiplayer/campaign/RoomSettings.hpp>

#include <foundry/settings/Settings.hpp>

namespace multiplayer::campaign
{
    RoomSettings::RoomSettings(const std::filesystem::path& path)
    {
        if (path.empty())
            return;
        file = std::make_unique<foundry::Settings>(path);
        const auto mode = [this](const char* key)
        {
            return static_cast<RuleMode>(file->Integer("rules", key, 0, 0, static_cast<int>(RuleMode::On)));
        };
        const auto multiplier = [this](const char* key, unsigned limit)
        {
            return static_cast<std::uint8_t>(file->Integer("rules", key, ServerRules::Unit, 1, limit));
        };
        preferences.Infinite = mode("infinite_ammo");
        preferences.M16A2 = mode("m16a2");
        preferences.Exclusive = static_cast<std::uint8_t>(file->Integer("rules", "exclusive_mask", ServerRules::All, 0, ServerRules::All));
        preferences.EnemyDamage = multiplier("enemy_damage_quarters", ServerRules::Maximum);
        preferences.EnemyHealth = multiplier("enemy_health_quarters", ServerRules::Maximum);
        preferences.EnemyCount = multiplier("enemy_wave_quarters", ServerRules::PopulationLimit);
        preferences.FriendlyFire = file->Flag("rules", "friendly_fire", false);
        preferences.RespawnHealth = static_cast<std::uint8_t>(file->Integer("rules", "respawn_health_percent", ServerRules::FullHealth, 1, ServerRules::FullHealth));
        const auto delay = file->Integer("rules", "regroup_delay_ms", ServerRules::DefaultRegroup, 0, ServerRules::MaximumRegroup);
        preferences.RegroupDelay = file->Flag("rules", "regroup", true) ? static_cast<std::uint16_t>(delay) : ServerRules::NoRegroup;
    }

    RoomSettings::~RoomSettings()
    {
        Save();
    }

    void RoomSettings::Save()
    {
        if (!file || !edited)
            return;
        file->SetInteger("rules", "infinite_ammo", static_cast<int>(preferences.Infinite));
        file->SetInteger("rules", "m16a2", static_cast<int>(preferences.M16A2));
        file->SetInteger("rules", "exclusive_mask", preferences.Exclusive);
        file->SetInteger("rules", "enemy_damage_quarters", preferences.EnemyDamage);
        file->SetInteger("rules", "enemy_health_quarters", preferences.EnemyHealth);
        file->SetInteger("rules", "enemy_wave_quarters", preferences.EnemyCount);
        file->SetFlag("rules", "friendly_fire", preferences.FriendlyFire);
        file->SetInteger("rules", "respawn_health_percent", preferences.RespawnHealth);
        file->SetFlag("rules", "regroup", preferences.RegroupDelay != ServerRules::NoRegroup);
        if (preferences.RegroupDelay != ServerRules::NoRegroup)
            file->SetInteger("rules", "regroup_delay_ms", preferences.RegroupDelay);
        file->Save();
        edited = false;
    }

    void RoomSettings::Update(API& network) noexcept
    {
        const auto room = network.GetRoom();
        const auto identity = network.GetParticipant(0);
        if (host != identity || room.Local >= Capacity)
        {
            active.reset();
            host = identity;
        }
        if (room.Mode == Role::Host)
        {
            if (!active)
                Publish(network, preferences);
        }
        else if (room.Mode == Role::Guest && room.Local < Capacity)
        {
            if (auto rules = ServerRules::Decode(network.GetValue(ServerRules::Channel)))
                active = rules;
        }
        else
        {
            active.reset();
        }
    }

    bool RoomSettings::Set(API& network, const ServerRules& settings) noexcept
    {
        if (!Publish(network, settings))
            return false;
        if (preferences != settings)
        {
            preferences = settings;
            edited = true;
        }
        return true;
    }

    bool RoomSettings::Publish(API& network, const ServerRules& settings) noexcept
    {
        auto data = settings.Encode();
        if (network.GetRoom().Mode != Role::Host || !ServerRules::Decode(data))
            return false;
        // Rooms using the original rules still speak the four-byte format.
        Bytes wire(data);
        if (settings.RespawnHealth == ServerRules::FullHealth && settings.RegroupDelay == ServerRules::DefaultRegroup && !settings.FriendlyFire &&
            settings.EnemyCount == ServerRules::Unit && settings.EnemyHealth == ServerRules::Unit && settings.EnemyDamage == ServerRules::Unit)
        {
            data[0] = 1;
            wire = wire.first(4);
        }
        if (!network.Publish(ServerRules::Channel, wire))
            return false;
        host = network.GetParticipant(0);
        active = settings;
        return true;
    }
}
