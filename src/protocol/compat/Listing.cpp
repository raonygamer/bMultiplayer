#include <multiplayer/protocol/compat/Listing.hpp>

#include <algorithm>
#include <charconv>

namespace multiplayer::protocol::compat
{
    namespace
    {
        constexpr std::string_view Prefix = "BLCK1";                              ///< Service lobby ID prefix.
        constexpr std::string_view Alphabet = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789"; ///< Digits and letters used for invites.
        constexpr std::size_t MaxAttributes = 64;                                 ///< Upper bound on a provider snapshot.

        /// @param character One input byte.
        /// @return Locale-independent upper case for a lobby title or code.
        constexpr char Upper(char character) noexcept
        {
            return character >= 'a' && character <= 'z' ? static_cast<char>(character - 'a' + 'A') : character;
        }

        /// @param attributes Borrowed snapshot.
        /// @param key Public field required for this build.
        /// @return The unique field value, or an empty view on ambiguity or absence.
        std::string_view Field(std::span<const Attribute> attributes, std::string_view key) noexcept
        {
            const Attribute* found = nullptr;
            for (const auto& attribute : attributes)
                if (attribute.Key == key)
                {
                    if (found)
                        return {};
                    found = &attribute;
                }
            return found ? found->Value : std::string_view{};
        }

        /// @tparam T Unsigned destination type.
        /// @param attributes String fields returned by the provider.
        /// @param key Case-sensitive numeric field.
        /// @param maximum Largest supported value.
        /// @param result Destination, written on success.
        /// @return Whether the entire decimal value fits in the protocol range.
        template <typename T>
        bool Number(std::span<const Attribute> attributes, std::string_view key, unsigned maximum, T& result) noexcept
        {
            const auto value = Field(attributes, key);
            if (value.empty() || value.size() > 9 || (value.size() > 1 && value.front() == '0'))
                return false;
            unsigned parsed;
            const auto end = value.data() + value.size();
            const auto [last, error] = std::from_chars(value.data(), end, parsed);
            if (error != std::errc{} || last != end || parsed > maximum)
                return false;
            result = static_cast<T>(parsed);
            return true;
        }

        /// @param lobby Provider-owned session data.
        /// @return An owned row, including rooms which filled during admission.
        std::optional<Listing> Read(const Lobby& lobby) noexcept
        {
            if (!lobby.Owner || lobby.Bucket != Listing::Bucket || lobby.Capacity < 2 || lobby.Capacity > 4 ||
                lobby.Free >= lobby.Capacity || lobby.Attributes.size() > MaxAttributes ||
                lobby.ID.size() != 11 || !lobby.ID.starts_with(Prefix) ||
                lobby.ID.substr(Prefix.size()).find_first_not_of(Alphabet) != std::string_view::npos)
                return {};

            const auto data = lobby.Attributes;
            const auto title = Field(data, "title");
            if (Field(data, "build") != Listing::Build || title.empty() || title.size() > 12)
                return {};
            Listing row;
            for (std::size_t index = 0; index < title.size(); ++index)
            {
                const auto letter = Upper(title[index]);
                if (std::string_view("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 _-").find(letter) == std::string_view::npos)
                    return {};
                row.Title[index] = letter;
            }
            unsigned shared;
            if (!Number(data, "room", 999999999, row.Room) || row.Room < 100000000 ||
                !Number(data, "mission", 7, row.Mission) || !Number(data, "localPlayers", lobby.Free, shared) ||
                !Number(data, "skill", 3, row.Rules.Skill) || !Number(data, "lives", 99, row.Rules.Lives) ||
                !Number(data, "fire", 1, row.Rules.FriendlyFire) || !Number(data, "silver", 1, row.Rules.Silver) ||
                !Number(data, "ping", 9999, row.Ping))
                return {};
            row.Owner = lobby.Owner;
            row.Players = static_cast<std::uint8_t>(lobby.Capacity - lobby.Free + shared);
            row.Rules.Capacity = static_cast<std::uint8_t>(lobby.Capacity);
            std::ranges::copy(lobby.ID, row.ID.begin());
            return row;
        }
    }

    std::optional<std::array<char, 11>> Listing::Lookup(std::string_view code) noexcept
    {
        std::array<char, 11> id;
        if (code.size() != id.size() - Prefix.size())
            return {};
        auto destination = std::ranges::copy(Prefix, id.begin()).out;
        for (const auto character : code)
        {
            const auto letter = Upper(character);
            if (Alphabet.find(letter) == std::string_view::npos)
                return {};
            *destination++ = letter;
        }
        return id;
    }

    std::optional<Listing> Listing::Find(const Lobby& lobby, std::string_view code) noexcept
    {
        if (code.empty() && !lobby.Public)
            return {};
        const auto row = Read(lobby);
        if (!row || row->Players == row->Rules.Capacity || (!code.empty() && Lookup(code) != row->ID))
            return {};
        return row;
    }

    bool Listing::Matches(const Lobby& lobby) const noexcept
    {
        const auto row = Read(lobby);
        return row && row->ID == ID && row->Owner == Owner && row->Room == Room && row->Rules.Capacity == Rules.Capacity;
    }
}
