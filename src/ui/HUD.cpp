#include <multiplayer/ui/HUD.hpp>

#include <multiplayer/ui/ChatScene.hpp>
#include <multiplayer/ui/Lobby.hpp>
#include <multiplayer/ui/Marker.hpp>

#include <foundry/black/Display.hpp>
#include <foundry/interface/HUDPlacement.hpp>
#include <foundry/ui/scene/Painter.hpp>
#include <foundry/ui/screens/MovieStage.hpp>

#include <algorithm>
#include <cmath>
#include <format>

namespace multiplayer::ui
{
    using namespace foundry::ui::scene;

    namespace
    {
        using foundry::ui::screens::ShadedFromARGB;

        constexpr auto Brass = ShadedFromARGB(0xFFEAC77F); ///< Squad colour.
        constexpr auto Ivory = ShadedFromARGB(0xFFF0EFE5); ///< Mission caption.
        constexpr auto Red = ShadedFromARGB(0xFFFF8061);   ///< Wounded teammate.
        constexpr auto Back = ShadedFromARGB(0xC00B0D0D);  ///< Dark backing over bright levels.

        /// @param painter Native game canvas.
        /// @param status Active microphones on this playback tick.
        /// @param labels Local sanitized names.
        void DrawRadio(Painter& painter, const radio::Status& status, const Callsigns& labels)
        {
            using radio::Microphone;
            float y = 103;
            const auto line = [&](std::string_view text, bool error)
            {
                const auto colour = error ? Red : Brass;
                painter.Rectangle({ 34, y - 3, painter.Measure(text, 12) + 18, 18 }, Back);
                painter.Rectangle({ 34, y - 3, 3, 18 }, colour);
                painter.Text(text, { 42, y }, 12, Ivory, TextAlign::Left, true);
                y += 20;
            };
            if (status.Input == Microphone::Live)
                line("RADIO   TRANSMITTING", false);
            else if (status.Input == Microphone::Listening)
                line("MIC   LISTENING", false);
            else if (status.Input == Microphone::Opening)
                line("RADIO   OPENING MIC", false);
            else if (status.Input == Microphone::Unavailable)
                line("RADIO   CHECK MIC ACCESS", true);
            if (status.Silent)
                line("RADIO   NO AUDIO OUTPUT", true);
            for (std::uint8_t slot = 0; slot < Capacity; ++slot)
                if (status.Speakers & (1u << slot))
                    line(std::format("{}   {}", status.Direct & (1u << slot) ? "NEARBY" : "RADIO", labels.Get(slot)), false);
        }

        /// @param painter Game canvas.
        /// @param message Instruction for the player.
        /// @param progress Optional completion fraction.
        void Prompt(Painter& painter, std::string_view message, float progress = -1)
        {
            const float x = painter.GetWidth() * .5f;
            const float y = painter.GetHeight() * .79f;
            const float width = painter.Measure(message, 20) + 30;
            const float left = x - width * .5f;
            painter.Rectangle({ left, y - 7, width, 34 }, Back);
            painter.Text(message, { x, y }, 20, Ivory, TextAlign::Centre, true);
            if (progress >= 0)
            {
                painter.Rectangle({ left, y + 27, width, 4 }, Back);
                painter.Rectangle({ left, y + 27, width * std::min(1.f, progress), 4 }, Brass);
            }
        }

        /// @param painter Game canvas.
        /// @param camera Current world camera with BLACK's projected texture coordinates.
        /// @param player Teammate in this unit.
        /// @param body Interpolated partner when present.
        /// @param name Sanitized callsign.
        /// @param slot Remote participant.
        /// @param marker Projected placement before resolving overlaps.
        /// @return Whether the projection was finite.
        bool Project(Painter& painter, const black::RenderCamera& camera, const Player& player, const black::Character* body, std::string_view name, std::uint8_t slot, Marker& marker)
        {
            auto point = player.Feet;
            if (body && !player.Down)
                std::copy_n(body->Position.begin(), 3, point.begin());
            // Include the helmet above the eye joint. Using a fixed height
            // per stance prevents the label bobbing with every step.
            const float height = player.Stance & Player::Crouched ? 1.39f : 1.92f;
            point[1] += player.Down ? .72f : height;
            Vector clip = camera.Projection[3].Direction;
            for (unsigned i = 0; i < 3; ++i)
                for (unsigned axis = 0; axis < 3; ++axis)
                    clip[axis] += point[i] * camera.Projection[i].Direction[axis];

            const auto [u, v, depth] = clip;
            if (!std::isfinite(u) || !std::isfinite(v) || !std::isfinite(depth))
                return false;
            const float w = painter.GetWidth(), h = painter.GetHeight();
            const float half = painter.Measure(name, Marker::TextSize) * .5f;
            const float inset = std::min(w * .45f, half + 19.f);
            const bool behind = depth <= .05f;
            const int side = u < .5f * depth ? -1 : 1;
            const int edge = behind || u < 0 || u > depth ? side : 0;
            const float limit = side < 0 ? inset : w - inset;
            const float x = behind ? limit : std::clamp(w * u / depth, inset, w - inset);
            const float gap = player.Down ? 10.f : 16.f;
            const float y = behind ? .5f * h : h * v / depth - gap;
            marker = { x, y, half, edge, slot, player.Down != 0 };
            return true;
        }

        /// @param painter Game canvas.
        /// @param marker Resolved teammate placement.
        /// @param name Sanitized callsign.
        void DrawMarker(Painter& painter, const Marker& marker, std::string_view name)
        {
            const float x = marker.X, y = marker.Y;
            const auto colour = marker.Down ? Red : Brass;
            if (marker.Edge)
            {
                const float edge = marker.Edge < 0 ? 15.f : painter.GetWidth() - 15.f;
                painter.Triangle({ edge + marker.Edge * 5, y }, { edge, y - 4 }, { edge, y + 4 }, colour);
            }
            else if (marker.Down)
            {
                painter.Rectangle({ x - 5, y + 8, 10, 2 }, Red);
                painter.Rectangle({ x - 1, y + 4, 2, 10 }, Red);
            }
            else
            {
                painter.Triangle({ x - 4, y + 7 }, { x + 4, y + 7 }, { x, y + 11 }, colour);
            }
            painter.Text(name, { x - marker.Half, y - Marker::TextSize * .5f }, Marker::TextSize, colour, TextAlign::Left, true);
        }
    }

    HUD::HUD(const session::Session& service, const campaign::Life& recovery, const campaign::Actors& characters, const campaign::Pause& clock, const radio::Status& voice) :
        radio(voice),
        pause(clock),
        network(service),
        actors(characters),
        life(recovery)
    {
        SetLayer(SceneLayer::Overlay);
        SetModal(false);
        SetInteractive(false);
    }

    void HUD::Draw(Painter& painter, const FrameTime& time)
    {
        ChatScene::Recent(painter, network.GetChat());
        if (pause.IsLocked())
        {
            helping = {};
            return Prompt(painter, "PAUSED BY HOST");
        }
        const auto room = network.GetRoom();
        if (room.Mode == Role::Guest && room.Local == Unassigned)
        {
            helping = {};
            return Prompt(painter, room.IsDenied() ? Admission(room.Error) : "RECONNECTING TO HOST");
        }
        const auto* local = network.GetPlayer(room.Local);
        const auto* display = black::Display::Get();
        if (!local || !local->Ready || !display || !display->Camera.Render || (!local->Playing && !local->Down && !local->Waiting))
        {
            helping = {};
            return;
        }
        if (local->Joining)
        {
            helping = {};
            return Prompt(painter, "SYNCHRONIZING MISSION");
        }

        names.Update(network);
        DrawRadio(painter, radio, names);
        std::array<Marker, Capacity - 1> markers = {};
        std::array<std::string_view, Capacity> captions = {};
        std::size_t count = 0;
        std::uint8_t nearby = Unassigned;
        unsigned wounded = 0;
        float progress = 0.f;
        const auto now = static_cast<std::uint64_t>(time.Time * 1000);
        for (std::uint8_t slot = 0; slot < Capacity; ++slot)
        {
            const auto* peer = network.GetPlayer(slot);
            auto& hold = helping[slot];
            if (slot == room.Local || !peer || !peer->Ready || peer->Joining || peer->Level != local->Level || peer->Unit != local->Unit)
            {
                hold = {};
                continue;
            }
            if (campaign::Rescue::InReach(*peer, *local) && network.GetSampleAge(slot) <= campaign::Rescue::Freshness)
            {
                nearby = slot;
                ++wounded;
                hold.Step((local->Stance & Player::Using) ? network.GetParticipant(slot) : 0, now);
                progress = std::max(progress, hold.Progress());
                continue;
            }
            hold = {};
            captions[slot] = names.Get(slot, !peer->Playing && !peer->Down && !peer->Waiting);
            if (slot != life.Watching() && Project(painter, *display->Camera.Render, *peer, actors.Partner(slot), captions[slot], slot, markers[count]))
                ++count;
        }
        auto visible = std::span(markers).first(count);
        const auto caption = foundry::interface::HUDPlacement::GetUpperCaption();
        const float w = painter.GetWidth(), h = painter.GetHeight();
        Marker::Arrange(visible, w, h, { caption.X * w, caption.Y * h, (caption.X + caption.Width) * w, (caption.Y + caption.Height) * h });
        for (const auto& marker : visible)
            DrawMarker(painter, marker, captions[marker.Slot]);
        if (actors.IsWaiting() || (room.Mode == Role::Guest && network.GetSampleAge(0) > 1000))
            Prompt(painter, "WAITING FOR HOST");
        else if (local->Down)
        {
            if (life.Progress() > 0)
                Prompt(painter, "BEING REVIVED", life.Progress());
            else if (const auto* subject = network.GetPlayer(life.Watching()))
                watch.Draw(painter, life.GetSpectator(), *subject, names.Get(life.Watching()));
            else
                Prompt(painter, "WAITING FOR REVIVE");
        }
        else if (life.RegroupProgress() > 0)
            Prompt(painter, "REGROUPING", life.RegroupProgress());
        else if (wounded > 1)
            Prompt(painter, std::format("HOLD INTERACT TO REVIVE {} TEAMMATES", wounded), progress);
        else if (nearby != Unassigned)
            Prompt(painter, std::format("HOLD INTERACT TO REVIVE   {}", names.Get(nearby)), progress);
        else if (local->Waiting)
            Prompt(painter, "WAIT FOR YOUR TEAM");
    }
}
