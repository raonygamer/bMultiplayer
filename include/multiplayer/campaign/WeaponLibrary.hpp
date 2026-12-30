#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/campaign/WeaponClips.hpp>
#include <multiplayer/campaign/WeaponDetail.hpp>

#include <atomic>
#include <thread>

namespace multiplayer::campaign
{
    /// Immutable first-person clips for AI soldiers, shared by all stages of a session.
    class MULTIPLAYER_API WeaponLibrary
    {
    public:
        /// Begin reading on entry to multiplayer. Ignore subsequent calls on the title thread.
        void Start();

        /// @param id Definition index of this instance.
        /// @param key Name of the held weapon.
        /// @return Its clips, or null while loading or when unavailable.
        const WeaponClips* Find(std::uint8_t id, std::uint64_t key) const noexcept;

        /// @param id Weapon definition index.
        /// @param texture Name of the loaded world texture, including its detail suffix.
        /// @return Matching receiver, or null for custom textures or unavailable data.
        const WeaponDetail* Model(std::uint8_t id, std::uint64_t texture) const noexcept;

    private:
        /// Disc model paired with one stage texture.
        struct Skin
        {
            std::uint64_t Texture = 0; ///< Original world texture key.
            WeaponDetail Detail;       ///< First-person receiver without arms.
        };

        /// Actions belonging to one supported weapon.
        struct Entry
        {
            std::uint64_t Key;          ///< Base weapon name, shared by all skin variants.
            WeaponClips Actions;        ///< Poses decoded from the mounted game.
            std::array<Skin, 2> Models; ///< Render-only finishes bound by the stage dictionary.
        };

        std::vector<Entry> weapons;     ///< Written once by the loader, immutable after publication.
        std::atomic_bool ready = false; ///< Publishes the completed library to the title thread.
        bool started = false;           ///< Prevent retries during play if the disc is unavailable.
        std::jthread loader;            ///< Cancelled and joined before the library is released.
    };
}
