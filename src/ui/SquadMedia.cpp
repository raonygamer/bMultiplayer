#include <multiplayer/ui/LobbyScene.hpp>

#include <multiplayer/ui/Lobby.hpp>
#include <multiplayer/ui/RadioControl.hpp>
#include <multiplayer/ui/ScreenShare.hpp>

#include <foundry/Runtime.hpp>
#include <foundry/ui/options/OptionCatalog.hpp>

#include <algorithm>
#include <format>

namespace multiplayer::ui
{
    namespace
    {
        /// @param choices Ordered menu choices.
        /// @param value Current setting.
        /// @param direction Signed menu step.
        /// @return Adjacent entry with wraparound.
        template <std::size_t N>
        int Cycle(const std::array<int, N>& choices, int value, int direction) noexcept
        {
            const auto index = static_cast<std::size_t>(std::ranges::find(choices, value) - choices.begin());
            return choices[(index + (direction < 0 ? N - 1 : 1)) % N];
        }
    }

    std::string LobbyScene::MediaStatus(std::uint8_t seat) const
    {
        const auto bit = 1u << seat;
        if (seat == room.Local)
            return seat ? "YOU" : "HOST   /   YOU";
        if (lobby.Share.IsWatching(seat))
            return "WATCHING";
        if (shared & bit)
            return "SHARING";
        if (muted & bit)
            return "MUTED";
        if (talking & bit)
            return "TALKING";
        if (!seat)
            return "HOST";
        const auto percent = lobby.Radio.GetPercent(seat);
        return percent == 100 ? "" : std::format("{}%", percent);
    }

    void LobbyScene::ShowMedia(LobbyPanel& panel) const
    {
        const auto& share = lobby.Share;
        if (page == LobbyPage::Radio)
        {
            const auto& text = foundry::GetRuntime().GetTexts();
            const auto& options = lobby.Radio.GetPage();
            panel.Title = text.Caption(options.Title, true);
            panel.Status = lobby.Name;
            for (std::size_t i = 0; i < panel.Count; ++i)
            {
                const auto& row = options.Rows[panel.First + i];
                panel.Rows[i] = { text.Caption(row.GetLabel(), true), text.Caption(row.GetValue(), true), row.IsAvailable() };
            }
            return;
        }
        panel.CompactValues = true;
        if (page == LobbyPage::Sharing)
        {
            const bool active = pending || sharing;
            const auto scope = share.GetAudioLabel();
            panel.Title = "SCREEN SHARE";
            panel.Status = sharing ? "LIVE" : "";
            auto action = pending ? "CANCEL" : "SHARE SCREEN";
            if (sharing)
                action = "STOP SHARING";
            panel.Rows[0] = { action, {}, active || share.IsAvailable() };
            const bool withAudio = sharing ? share.HasAudio(room.Local) : audio;
            panel.Rows[1] = { scope.empty() ? "AUDIO" : std::string(scope), withAudio ? "ON" : "OFF", !active && !scope.empty() };
            panel.Rows[2] = { "RESOLUTION", std::format("{}P", share.GetHeight()), !active };
            panel.Rows[3] = { "FRAME RATE", std::format("{} FPS", share.GetRate()), !active };
            panel.Hint = sourceStatus;
            if (panel.Hint.empty() && !share.IsAvailable())
                panel.Hint = "SCREEN CAPTURE UNAVAILABLE";
            else if (!active && selected == 1 && !scope.empty())
                panel.Hint = std::format("INCLUDE {} IN THIS BROADCAST", scope);
            return;
        }
        panel.Title = targetName;
        panel.Status = MediaStatus(targetSlot);
        const bool current = IsCurrent();
        const bool live = share.IsSharing(targetSlot);
        const bool sound = share.HasAudio(targetSlot);
        const bool watching = share.IsWatching(targetSlot);
        if (page == LobbyPage::Watch)
        {
            const bool ready = current && live;
            const bool picture = ready && share.CanWatch();
            const bool video = picture && (!watching || share.HasPicture());
            panel.Rows[0] = { watching ? "STOP WATCHING" : "WATCH", {}, watching || picture };
            panel.Rows[1] = { "VIDEO ONLY", {}, picture && sound };
            panel.Rows[2] = { "AUDIO ONLY", {}, ready && sound };
            panel.Rows[3] = { "PICTURE IN PICTURE", floating ? "ON" : "OFF", video };
            panel.Rows[4] = { "POSITION", std::string(share.GetCorner()), video && floating };
            if (!ready)
                panel.Hint = "SCREEN UNAVAILABLE";
            else if (selected == 3)
                panel.Hint = "KEEP VIDEO VISIBLE WHILE PLAYING";
            else if (selected == 4)
                panel.Hint = "LEFT / RIGHT   MOVE PICTURE";
            else if (selected && !sound)
                panel.Hint = "NO AUDIO SHARED";
            else if ((!selected || selected == 2) && sound && lobby.Network.IsMuted(targetSlot))
                panel.Hint = "PLAYER MUTED";
            else if (!selected && !watching && sound)
                panel.Hint = "VIDEO AND AUDIO";
            return;
        }
        const auto volume = lobby.Radio.GetPercent(targetSlot);
        panel.Rows[0] = { "VOICE VOLUME", std::format("{}%", volume), current, false, volume };
        panel.Rows[1] = { "MUTE PLAYER", lobby.Network.IsMuted(targetSlot) ? "ON" : "OFF", current };
        panel.Rows[2] = { watching ? "VIEW OPTIONS" : "WATCH SCREEN", live ? "LIVE" : "", current && (watching || (live && (share.CanWatch() || sound))) };
        if (room.Mode == Role::Host)
        {
            panel.Rows[3] = { "KICK PLAYER", {}, current };
            if (targetKey)
                panel.Rows[4] = { "BAN PLAYER", {}, current };
        }
        if (!current)
            panel.Hint = "PLAYER HAS LEFT";
        else if (selected == 0)
            panel.Hint = "LEFT / RIGHT   VOLUME     CONFIRM   RESET";
        else if (selected == 1)
            panel.Hint = "MUTE VOICE, CHAT AND SHARED AUDIO FOR YOU";
        else if (selected == 2 && !watching && !live)
            panel.Hint = "NO SCREEN SHARED";
        else if (selected == 2)
            panel.Hint = sourceStatus;
    }

    void LobbyScene::AdjustManager(int direction)
    {
        error = notice = {};
        auto& share = lobby.Share;
        if (page == LobbyPage::Radio)
        {
            auto& row = lobby.Radio.GetPage().Rows[selected];
            if (!row.IsAvailable() || !row.Step(direction ? direction : 1))
                return;
        }
        else if (page == LobbyPage::Sharing)
        {
            const bool active = share.IsSharing() || share.Pending();
            if (!selected && !direction)
            {
                if (active)
                    share.Stop();
                else if (share.IsAvailable())
                    share.Start(audio && !share.GetAudioLabel().empty());
                else
                    error = "SCREEN CAPTURE UNAVAILABLE";
            }
            else if (active)
                return;
            else if (selected == 1 && !share.GetAudioLabel().empty())
                audio = !audio;
            else if (selected == 2)
                share.SetHeight(Cycle(std::array{ 360, 720, 1080, 1440 }, share.GetHeight(), direction));
            else if (selected == 3)
                share.SetRate(Cycle(std::array{ 15, 30, 60 }, share.GetRate(), direction));
            else
                return;
        }
        else if (!IsCurrent())
            error = "PLAYER HAS LEFT";
        else if (page == LobbyPage::Watch)
        {
            const bool watching = share.IsWatching(targetSlot);
            if (!selected && watching && !direction)
            {
                share.StopWatching();
                Open(LobbyPage::Player);
                selected = 2;
            }
            else if (!share.IsSharing(targetSlot))
                error = "SCREEN UNAVAILABLE";
            else if (selected == 3 && share.CanWatch() && (!watching || share.HasPicture()))
            {
                floating = !floating;
                if (watching)
                    share.SetFloating(floating);
            }
            else if (selected == 4 && share.CanWatch() && floating && (!watching || share.HasPicture()))
                share.Move(direction ? direction : 1);
            else if (!direction && selected < 3)
            {
                const bool picture = selected != 2;
                const bool sound = selected != 1 && share.HasAudio(targetSlot);
                if ((picture && !share.CanWatch()) || (selected && !share.HasAudio(targetSlot)))
                    return;
                share.Watch(targetSlot, picture, sound, picture && floating);
                selected = 0;
            }
            else
                return;
        }
        else if (selected == 0)
        {
            const int value = direction ? lobby.Radio.GetPercent(targetSlot) + 10 * direction : 100;
            lobby.Radio.SetPercent(targetSlot, targetID, value);
        }
        else if (selected == 1)
        {
            if (!lobby.Network.SetMuted(targetSlot, targetID, !lobby.Network.IsMuted(targetSlot)))
                error = "PLAYER HAS LEFT";
        }
        else if (selected == 2 && !direction)
        {
            if (share.IsWatching(targetSlot) || (share.IsSharing(targetSlot) && (share.HasAudio(targetSlot) || share.CanWatch())))
            {
                Open(LobbyPage::Watch);
                if (!share.CanWatch() && !share.IsWatching(targetSlot))
                    selected = 2;
            }
            else
                error = "SCREEN UNAVAILABLE";
        }
        else
            return;
        if (direction)
            Play(black::FrontEnd::Sound::Scroll);
        Poll();
        Refresh();
    }
}
