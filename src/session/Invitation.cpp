#include <multiplayer/session/Invitation.hpp>

#include <nlohmann/json.hpp>

#include <charconv>
#include <format>

namespace multiplayer::session
{
    namespace
    {
        constexpr std::string_view Private = "black://invite/"; ///< Requires a secret after the pin.
        constexpr std::string_view Public = "black://server/";  ///< Requires a server pin only.
        constexpr std::string_view Whitespace = " \t\r\n";      ///< Allow a terminal's final newline.
    }

    Hosting Hosting::Parse(const nlohmann::json& options)
    {
        const auto role = options.value("role", "");
        if ((role != "host" && role != "dedicated") || options.contains("invite"))
            throw std::invalid_argument("role");
        Hosting hosting;
        hosting.Dedicated = role == "dedicated";
        const auto mode = options.value("access", "lan");
        if (mode == "invite")
            hosting.Mode = Access::Invite;
        else if (mode == "public")
            hosting.Mode = Access::Public;
        else if (mode != "lan")
            throw std::invalid_argument("access");

        if (options.contains("advertise"))
        {
            platform::Endpoint target;
            hosting.Advertise = options.at("advertise").get<std::string>();
            if (hosting.Mode == Access::LAN || !target.Parse(hosting.Advertise) || !target.IsUnicast())
                throw std::invalid_argument("advertise");
        }
        if (options.contains("advertise_port"))
        {
            const auto& port = options.at("advertise_port");
            if (hosting.Mode == Access::LAN || !port.is_number_unsigned() || port == 0 || port > 65535)
                throw std::invalid_argument("advertise_port");
            hosting.Port = port.get<std::uint16_t>();
        }
        return hosting;
    }

    std::string Invitation::Text() const
    {
        if (!Server.IsUnicast() || !Server.Port || Key == foundry::network::Fingerprint{} ||
            (Token && Token->Bytes == foundry::network::AccessToken{}.Bytes))
            return {};
        auto text = std::format("{}{}:{}/{}", Token ? Private : Public, Server.Text(), Server.Port, Key.Text());
        if (Token)
            text += "#" + Token->Text();
        return text;
    }

    std::optional<Invitation> Invitation::Parse(std::string_view text)
    {
        const auto first = text.find_first_not_of(Whitespace);
        if (text.size() > Limit || first == text.npos)
            return {};
        text = text.substr(first, text.find_last_not_of(Whitespace) - first + 1);
        const bool hidden = text.starts_with(Private);
        if (!hidden && !text.starts_with(Public))
            return {};
        text.remove_prefix(hidden ? Private.size() : Public.size());
        const auto colon = text.find(':');
        const auto slash = text.find('/');
        Invitation invitation;
        if (colon == text.npos || slash == text.npos || slash <= colon + 1 || slash - colon > 6 ||
            !invitation.Server.Parse(text.substr(0, colon)) || !invitation.Server.IsUnicast())
            return {};
        const auto* end = text.data() + slash;
        const auto port = std::from_chars(text.data() + colon + 1, end, invitation.Server.Port);
        if (port.ec != std::errc() || port.ptr != end || !invitation.Server.Port)
            return {};
        text.remove_prefix(slash + 1);
        if (hidden)
        {
            const auto marker = text.find('#');
            if (marker == text.npos)
                return {};
            invitation.Token = foundry::network::AccessToken::Parse(text.substr(marker + 1));
            if (!invitation.Token)
                return {};
            text = text.substr(0, marker);
        }
        const auto key = foundry::network::Fingerprint::Parse(text);
        if (!key)
            return {};
        invitation.Key = *key;
        return invitation;
    }
}
