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

        constexpr auto Brass = ShadedFromARGB(0xFFEAC77F);   ///< Squad colour.
        constexpr auto Ivory = ShadedFromARGB(0xFFF0EFE5);   ///< Mission caption.
        constexpr auto Red = ShadedFromARGB(0xFFFF8061);     ///< Wounded teammate.
        constexpr auto Healthy = ShadedFromARGB(0xFF46AD4E); ///< Lit health hatching.
        constexpr auto Empty = ShadedFromARGB(0xFF393C37);   ///< Missing health or unused pack slot.
        constexpr float GaugeWidth = 58.f;                   ///< Twelve health ticks and three carried-pack symbols.
        constexpr float GunWidth = 32.f;                     ///< Two by one image spanning both lines of a marker.
        constexpr auto Back = ShadedFromARGB(0xC00B0D0D);    ///< Dark backing over bright levels.

        /// @param painter Native game canvas.
        /// @param status Active microphones on this playback tick.
        /// @param labels Local sanitized names.
        /// @param marked Speakers with a voice cue on their own marker.
        /// @return Occupied area to keep other markers clear.
        TextBounds DrawRadio(Painter& painter, const radio::Status& status, const Callsigns& labels, SeatMask marked)
        {
            using radio::Microphone;
            TextBounds bounds{};
            float y = 103;
            const auto line = [&](std::string_view text, bool error)
            {
                const auto colour = error ? Red : Brass;
                const auto width = painter.Measure(text, 10) + 16;
                painter.Rectangle({ 34, y - 3, width, 15 }, Back);
                painter.Rectangle({ 34, y - 3, 2, 15 }, colour);
                painter.Text(text, { 41, y }, 10, Ivory, TextAlign::Left, true);
                bounds = { 34, 100, std::max(bounds.Right, 34 + width), y + 12 };
                y += 17;
            };
            if (status.Input == Microphone::Unavailable)
                line("RADIO   CHECK MIC ACCESS", true);
            if (status.Silent)
                line("RADIO   NO AUDIO OUTPUT", true);
            for (std::uint8_t slot = 0; slot < Capacity; ++slot)
                if (status.Speakers & ~marked & (1u << slot))
                {
                    std::array<char, 48> text;
                    const auto end = std::format_to_n(text.begin(), text.size(), "{}   {}", status.Direct & (1u << slot) ? "NEARBY" : "RADIO", labels.Get(slot));
                    line(std::string_view(text.begin(), end.out), false);
                }
            return bounds;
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

        /// Text and icons for a single visible marker. Each item has its own measured advance.
        struct CaptionRow
        {
            std::string_view Name;       ///< Sanitized, disambiguated callsign.
            std::array<char, 8> Range{}; ///< Rounded metres, only when useful.
            bool Speaking = false;       ///< The peer is audible.
            std::uint32_t Gun = 0;       ///< Current held mesh including attachments.
            Vitals Gauge = {};           ///< Last host-confirmed health and carried packs.
            bool Radio = false;          ///< Their voice is on the radio.

            /// @param painter Canvas with the native lettering.
            /// @param down Include the rescue symbol.
            /// @return Width of the common marker strip.
            float Width(Painter& painter, bool down) const
            {
                float width = painter.Measure(Name, Marker::TextSize);
                if (down)
                    width += 12.f;
                if (Speaking)
                    width += 13.f;
                if (Radio)
                    width += painter.Measure("RADIO", Marker::TextSize) + 5.f;
                if (Range.front())
                    width += painter.Measure(Range.data(), Marker::TextSize) + 6.f;
                return std::max(width, GaugeWidth) + (Gun ? GunWidth + 3.f : 0.f);
            }
        };

        /// @param painter Native game canvas.
        /// @param camera Current game projection.
        /// @param player Participant to mark.
        /// @param actors Live character presentation.
        /// @param eye Current observer's position, including spectator offsets.
        /// @param row Prepared callsign and voice route, extended with distance when useful.
        /// @param slot Participant index.
        /// @param marker Projected placement before resolving overlaps.
        /// @return Whether the projection was finite.
        bool Project(Painter& painter, const black::RenderCamera& camera, const Player& player, const campaign::Actors& actors, const Vector& eye, CaptionRow& row, std::uint8_t slot, Marker& marker)
        {
            auto point = player.Feet;
            if (player.Down)
                point[1] += .72f;
            else if (!actors.Helmet(slot, point))
                point[1] += player.Stance & Player::Crouched ? 1.39f : 1.92f;

            Vector clip = camera.Projection[3].Direction;
            for (unsigned i = 0; i < 3; ++i)
                for (unsigned axis = 0; axis < 3; ++axis)
                    clip[axis] += point[i] * camera.Projection[i].Direction[axis];

            const auto [u, v, depth] = clip;
            if (!std::isfinite(u) || !std::isfinite(v) || !std::isfinite(depth))
                return false;
            const bool behind = depth <= .05f;
            const int side = u < .5f * depth ? -1 : 1;
            const int edge = behind || u < 0 || u > depth ? side : 0;
            const auto metres = Marker::Range(eye, point, player.Down || edge);
            if (metres)
                std::format_to(row.Range.begin(), "{} M", metres);

            const float w = painter.GetWidth(), h = painter.GetHeight();
            const float half = row.Width(painter, player.Down) * .5f;
            const float inset = std::min(w * .45f, half + 23.f);
            const float limit = side < 0 ? inset : w - inset;
            const float x = behind ? limit : std::clamp(w * u / depth, inset, w - inset);
            const float y = behind ? .5f * h : h * v / depth - 19.f;
            marker = { x, y, half, edge, slot, player.Down != 0 };
            return true;
        }

        /// @param painter Native game canvas.
        /// @param left Leading edge of the callsign.
        /// @param top Top of the miniature health display.
        /// @param vitals Host-confirmed health and first aid.
        void DrawGauge(Painter& painter, float left, float top, Vitals vitals)
        {
            constexpr unsigned Ticks = 12;
            const auto health = vitals.Health();
            const unsigned filled = (Ticks * health + Vitals::Full - 1) / Vitals::Full;
            auto colour = Healthy;
            if (filled <= 3)
                colour = Red;
            else if (filled <= 6)
                colour = Brass;
            for (unsigned i = 0; i < Ticks; ++i)
            {
                const float x = left + 2.8f * i;
                painter.Line({ x, top + 4 }, { x + 3, top }, i < filled ? colour : Empty, 1.3f);
            }
            for (unsigned i = 0; i < 3; ++i)
            {
                const float x = left + 39.f + 7.f * i;
                const auto ink = i < vitals.Packs() ? Ivory : Empty;
                painter.Rectangle({ x, top + 1, 5, 2 }, ink);
                painter.Rectangle({ x + 1.5f, top - .5f, 2, 5 }, ink);
            }
        }

        /// @param painter Native game canvas.
        /// @param texture Inventory icon already projected from a weapon model.
        /// @param x Leading edge of the icon.
        /// @param y Centre of the marker.
        void DrawGun(Painter& painter, std::uint32_t texture, float x, float y)
        {
            constexpr auto Tint = Colour{ .84f, .84f, .84f, 1.f };
            const Point a = { x, y - 8 }, b = { x + GunWidth, y - 8 }, c = { x + GunWidth, y + 8 }, d = { x, y + 8 };
            painter.TexturedTriangle(texture, { a, b, c }, { Point{ 0, 0 }, Point{ 1, 0 }, Point{ 1, 1 } }, Tint);
            painter.TexturedTriangle(texture, { a, c, d }, { Point{ 0, 0 }, Point{ 1, 1 }, Point{ 0, 1 } }, Tint);
        }

        /// @param painter Native game canvas.
        /// @param marker Placement with collisions resolved.
        /// @param row Name and detail measured when the marker was projected.
        void DrawMarker(Painter& painter, const Marker& marker, const CaptionRow& row)
        {
            const float x = marker.X, y = marker.Y;
            constexpr float Size = Marker::TextSize;
            const auto colour = marker.Down ? Red : Brass;
            if (marker.Edge)
            {
                const float edge = marker.Edge < 0 ? 15.f : painter.GetWidth() - 15.f;
                painter.Triangle({ edge + marker.Edge * 5, y }, { edge, y - 4 }, { edge, y + 4 }, colour);
            }
            else
            {
                painter.Triangle({ x - 3, y + 8 }, { x + 3, y + 8 }, { x, y + 12 }, colour);
            }
            float left = x - marker.Half;
            painter.Rectangle({ left - 4, y - 8, marker.Half * 2 + 8, 16 }, Back);
            if (row.Gun)
            {
                DrawGun(painter, row.Gun, left, y);
                left += GunWidth + 3.f;
            }
            DrawGauge(painter, left, y + 2, row.Gauge);
            const float baseline = y - 3.f;
            if (marker.Down)
            {
                painter.Rectangle({ left, baseline - 1, 8, 2 }, Red);
                painter.Rectangle({ left + 3, baseline - 4, 2, 8 }, Red);
                left += 12;
            }
            if (row.Speaking)
            {
                painter.Rectangle({ left, baseline - 2, 2, 4 }, Brass);
                painter.Rectangle({ left + 3, baseline - 4, 2, 8 }, Brass);
                painter.Rectangle({ left + 6, baseline - 3, 2, 6 }, Brass);
                left += 13;
            }
            const float top = baseline - Size * .5f;
            if (row.Radio)
            {
                painter.Text("RADIO", { left, top }, Size, Brass, TextAlign::Left, true);
                left += painter.Measure("RADIO", Size) + 5;
            }
            painter.Text(row.Name, { left, top }, Size, row.Speaking ? Ivory : colour, TextAlign::Left, true);
            if (row.Range.front())
                painter.Text(row.Range.data(), { x + marker.Half, top }, Size, Ivory, TextAlign::Right, true);
        }
    }

    HUD::HUD(const session::Session& service, const campaign::Life& recovery, const campaign::Actors& characters, const campaign::Pause& clock, const radio::Status& voice, ItemArt& icons) :
        art(icons),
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
        const auto* watchView = life.GetSpectator().GetView();
        const auto& eye = watchView ? (*watchView)[3] : local->View[3];
        SeatMask marked = 0;
        std::array<Marker, Capacity - 1> markers = {};
        std::array<CaptionRow, Capacity> captions = {};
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
            if (slot == life.Watching())
                continue;
            auto& row = captions[slot];
            row.Name = names.Get(slot, !peer->Playing && !peer->Down && !peer->Waiting);
            row.Gauge = peer->Gauge;
            if (peer->Weapon && !peer->Down)
            {
                if (const auto* carrier = actors.Partner(slot))
                {
                    const auto weapon = static_cast<std::uint8_t>(peer->Weapon - 1);
                    row.Gun = art.Get({ campaign::ItemKind::Weapon, weapon }, (peer->Stance & Player::Suppressed) != 0, carrier);
                }
            }
            row.Speaking = radio.Speakers & (1u << slot);
            row.Radio = row.Speaking && !(radio.Direct & (1u << slot));
            if (Project(painter, *display->Camera.Render, *peer, actors, eye, row, slot, markers[count]))
            {
                marked |= 1u << slot;
                ++count;
            }
        }
        auto visible = std::span(markers).first(count);
        const auto caption = foundry::interface::HUDPlacement::GetUpperCaption();
        const float w = painter.GetWidth(), h = painter.GetHeight();
        auto panel = DrawRadio(painter, radio, names, marked);
        if (watchView)
            panel = { 0, 0, std::max(panel.Right, .55f * w), std::max(panel.Bottom, 94.f) };
        Marker::Arrange(visible, w, h, { caption.X * w, caption.Y * h, (caption.X + caption.Width) * w, (caption.Y + caption.Height) * h }, panel);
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
