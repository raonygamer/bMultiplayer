#include <multiplayer/campaign/WeaponClips.hpp>

#include <multiplayer/campaign/JointTrack.hpp>

#include <foundry/black/FirstPersonFile.hpp>
#include <foundry/black/ResourceKey.hpp>

#include <algorithm>
#include <bitset>
#include <cmath>
#include <cstring>
#include <string_view>
#include <type_traits>

namespace multiplayer::campaign
{
    namespace
    {
        using BundleView = std::span<const std::byte>; ///< Borrowed portion of a first-person animation bundle.
        constexpr std::size_t JointLimit = 47;         ///< Largest retail first-person skeleton.
        constexpr std::size_t KeyLimit = 256;          ///< Limit scratch space for a single firing or reloading action.

        /// @tparam T Unrelocated title structure.
        /// @param bytes Section containing the record.
        /// @param offset Section-relative byte position.
        /// @param value Aligned output.
        /// @return True for a complete record.
        template <typename T>
        bool Record(BundleView bytes, std::size_t offset, T& value) noexcept
        {
            static_assert(std::is_trivially_copyable_v<T>);
            if (offset > bytes.size() || sizeof(T) > bytes.size() - offset)
                return false;
            std::memcpy(&value, bytes.data() + offset, sizeof(T));
            return true;
        }

        /// @tparam T Header of an animation or skeleton dictionary.
        /// @param file Complete package.
        /// @param start Offset of a model dictionary.
        /// @param key Expected dictionary type.
        /// @param header Resource header in the dictionary's first entry.
        /// @return Bounded view of that entry.
        template <typename T>
        BundleView Section(BundleView file, std::size_t start, std::uint64_t key, T& header) noexcept
        {
            std::uint64_t name;
            std::uint32_t count, entries, offset;
            if (!Record(file, start, name) || name != key || !Record(file, start + 8, count) || count != 1 ||
                !Record(file, start + 12, entries) || !Record(file, start + entries + 8, offset))
                return {};
            start += offset;
            if (!Record(file, start, header) || header.Size < sizeof(T) || header.Size > file.size() - start)
                return {};
            return file.subspan(start, header.Size);
        }

        /// @param value Local XYZW quaternion.
        /// @param joint Receives the basis, preserving the origin.
        /// @return False for a missing or non-finite rotation.
        bool Orient(const JointTrack::Key& value, Joint& joint) noexcept
        {
            const auto [x, y, z, w] = value;
            const float norm = x * x + y * y + z * z + w * w;
            if (!(norm > .01f && norm < 9.f))
                return false;
            const float scale = 2.f / norm;
            joint.Right = { 1.f - scale * (y * y + z * z), scale * (x * y + z * w), scale * (x * z - y * w) };
            joint.Up = { scale * (x * y - z * w), 1.f - scale * (x * x + z * z), scale * (y * z + x * w) };
            joint.Forward = { scale * (x * z + y * w), scale * (y * z - x * w), 1.f - scale * (x * x + y * y) };
            return true;
        }

        /// Bone indices in one bundle, shared across its actions.
        struct Rig
        {
            std::array<black::SkeletonJoint, JointLimit> Bones{}; ///< Parent indices in evaluation order.
            std::bitset<JointLimit> Used;                         ///< Ancestors of the wrists, barrel and magazine.
            unsigned Count = 0;                                   ///< Palette size.
            unsigned Trigger = 0;                                 ///< Trigger hand.
            unsigned Support = 0;                                 ///< Forward hand.
            unsigned Barrel = 0;                                  ///< Parent of Flash_Loc.
            unsigned Magazine = 0;                                ///< Detachable magazine or the origin.
            Joint Socket;                                         ///< Rotation from the barrel bone to Flash_Loc.

            /// @param section Unrelocated RCBS bytes.
            /// @param header Validated skeleton header.
            /// @param magazine Detachable part's palette index.
            /// @return True when both hands and the muzzle resolve to a supported hierarchy.
            bool Bind(BundleView section, const black::SkeletonFile& header, unsigned magazine) noexcept
            {
                black::SkeletonTable hierarchy, sockets;
                if (!Record(section, header.Hierarchy, hierarchy) || !Record(section, header.Attachments, sockets) ||
                    hierarchy.Count < 40 || hierarchy.Count > JointLimit || magazine >= hierarchy.Count || sockets.Count > 16)
                    return false;
                Count = hierarchy.Count;
                for (unsigned i = 0; i < Count; ++i)
                {
                    auto& joint = Bones[i];
                    if (!Record(section, hierarchy.Offset + sizeof(joint) * i, joint) ||
                        (i == 0 ? joint.Parent != -1 : (joint.Parent < 0 || static_cast<unsigned>(joint.Parent) >= i)))
                        return false;
                }
                for (unsigned i = 0; i < sockets.Count && (!Support || !Barrel); ++i)
                {
                    black::SkeletonSocket socket;
                    if (!Record(section, sockets.Offset + sizeof(socket) * i, socket) || socket.Parent >= Count)
                        return false;
                    if (socket.Key == 0xB060794F)
                        Support = socket.Parent;
                    if (socket.Key == 0x15987491)
                    {
                        if (!Orient(socket.Rotation, Socket))
                            return false;
                        Barrel = socket.Parent;
                    }
                }
                if (!Support || !Barrel || Bones[Barrel].Parent <= 0)
                    return false;
                Trigger = static_cast<unsigned>(Bones[Barrel].Parent);
                Magazine = magazine;
                for (auto bone : { Trigger, Support, Barrel, Magazine })
                {
                    for (auto index = static_cast<int>(bone); index >= 0; index = Bones[static_cast<unsigned>(index)].Parent)
                        Used.set(static_cast<unsigned>(index));
                }
                return true;
            }
        };

        /// @param bank Complete animation bank.
        /// @param node Candidate action.
        /// @param track Receives its bounded key metadata.
        /// @param range Receives the 60 Hz playback interval.
        /// @return Whether a supported leaf covers exactly the advertised frames.
        bool ClipTrack(BundleView bank, const black::AnimationNode& node, black::AnimationTrack& track, black::AnimationRange& range) noexcept
        {
            if ((node.Type & 63) != 22 || !Record(bank, node.Range, range) || !Record(bank, node.First, track) ||
                track.Format != 4 || track.Keys < 2 || track.Keys > KeyLimit || range.Start != 0.f || range.Stride != 2.f ||
                !(range.Last >= static_cast<float>(track.Keys - 1) * range.Stride && range.Last < static_cast<float>(track.Keys) * range.Stride))
                return false;
            return true;
        }

        /// @param bank BNKS bytes.
        /// @param node Leaf selected by the shot or reload graph.
        /// @param rig Verified hierarchy and locators.
        /// @param clip Compact keys for the soldier renderer.
        /// @return True when every rotation and translation covers the same time interval.
        bool Decode(BundleView bank, const black::AnimationNode& node, const Rig& rig, WeaponClip& clip)
        {
            black::AnimationRange range;
            black::AnimationTrack track;
            if (!ClipTrack(bank, node, track, range))
                return false;
            auto cursor = bank.subspan(node.First + sizeof(track));
            std::vector<std::array<Joint, JointLimit>> poses(track.Keys);
            std::array<JointTrack::Key, KeyLimit> rotations{}, positions{};
            for (unsigned i = 0; i < rig.Count; ++i)
            {
                if (!JointTrack::Read(cursor, std::span(rotations).first(track.Keys), true) ||
                    !JointTrack::Read(cursor, std::span(positions).first(track.Keys), false))
                    return false;
                if (!rig.Used[i])
                    continue;
                for (unsigned k = 0; k < track.Keys; ++k)
                {
                    auto& pose = poses[k];
                    Joint local;
                    if (!Orient(rotations[k], local))
                        return false;
                    std::copy_n(positions[k].begin(), 3, local.Position.begin());
                    if (!std::ranges::all_of(local.Position, [](float value)
                    {
                        return std::abs(value) < 4.f;
                    }))
                        return false;
                    pose[i] = i ? pose[static_cast<unsigned>(rig.Bones[i].Parent)].Transform(local) : local;
                }
            }
            clip.Keys.reserve(track.Keys);
            clip.Frames = range.Last + 1.f;
            clip.Stride = range.Stride;
            if (const auto transfer = track.FindTrigger(bank, "animtrigger:weapon", "reload"); transfer && *transfer <= range.Last)
                clip.ReloadFrame = *transfer;
            for (const auto& pose : poses)
            {
                auto gun = pose[rig.Barrel].Transform(rig.Socket);
                gun.Position = pose[rig.Trigger].Position;
                clip.Keys.push_back({ gun, pose[rig.Support], pose[rig.Magazine] });
            }
            return true;
        }

        /// One named controller action and its single root link in the bank.
        struct ActionEntry
        {
            std::string_view Name;     ///< Bounded name in the original section.
            black::AnimationNode Node; ///< First node under the controller.
            std::uint32_t Offset;      ///< Section-relative address of Node.

            /// @param bank BNKS bytes.
            /// @param table Location of the dictionary entry reference.
            /// @return True for a bounded, single-root controller.
            bool Read(BundleView bank, std::size_t table) noexcept
            {
                std::uint32_t offset;
                black::AnimationEntry entry;
                black::AnimationNode root;
                if (!Record(bank, table, offset) || !Record(bank, offset, entry) || entry.Name >= bank.size() ||
                    !Record(bank, entry.Root, root) || (root.Type & 63) != 2 || root.Count != 1 || !Record(bank, root.First, Node))
                    return false;
                const char* first = reinterpret_cast<const char*>(bank.data() + entry.Name);
                const auto* end = static_cast<const char*>(std::memchr(first, 0, std::min<std::size_t>(bank.size() - entry.Name, 16)));
                if (!end)
                    return false;
                Name = { first, static_cast<std::size_t>(end - first) };
                Offset = root.First;
                return true;
            }
        };

        /// @param bank BNKS bytes.
        /// @param dictionary Root table.
        /// @param suffix Named action in this rig.
        /// @param node Root's action node.
        /// @param action Relative offset of this action.
        /// @return True after following the single action link of this root.
        bool Action(BundleView bank, const black::AnimationDictionary& dictionary, std::string_view suffix, black::AnimationNode& node, std::uint32_t& action) noexcept
        {
            ActionEntry entry;
            for (std::size_t i = 0; i < dictionary.Count; ++i)
            {
                if (!entry.Read(bank, dictionary.Entries + i * sizeof(std::uint32_t)) || !entry.Name.ends_with(suffix))
                    continue;
                node = entry.Node;
                action = entry.Offset;
                return true;
            }
            return false;
        }

        /// @param bank Native animation section.
        /// @param node Action or a type 8 wrapper carrying a duration multiplier.
        /// @param scale Length multiplier, applied to markers as well as the clip.
        /// @param track Leaf data.
        /// @param range Timing in unscaled ticks.
        /// @return True when the action resolves to a bounded track.
        bool TimedTrack(BundleView bank, black::AnimationNode node, float& scale, black::AnimationTrack& track, black::AnimationRange& range)
        {
            scale = 1.f;
            if ((node.Type & 63) == 8 && (node.Count != 1 || !Record(bank, node.Range, scale) ||
                                          !(scale > 0.f && scale <= 8.f) || !Record(bank, node.First, node)))
                return false;
            return ClipTrack(bank, node, track, range);
        }

        /// @param bank BNKS bytes.
        /// @param dictionary Root table.
        /// @param sounds Destination for the weapon's authored events.
        void ReadSounds(BundleView bank, const black::AnimationDictionary& dictionary, WeaponSounds& sounds)
        {
            ActionEntry entry;
            for (std::size_t i = 0; i < dictionary.Count; ++i)
            {
                if (!entry.Read(bank, dictionary.Entries + i * sizeof(std::uint32_t)))
                    continue;
                const auto action = ActionTime::At(entry.Name, 0.f);
                float scale;
                black::AnimationRange range;
                black::AnimationTrack track;
                if (action.Clip && TimedTrack(bank, entry.Node, scale, track, range))
                    sounds.Read(bank, action.Clip, track.Triggers, track.TriggerCount, range.Last, scale);
            }
        }

        /// @param bank BNKS bytes.
        /// @param dictionary Root table.
        /// @param suffix Action selected by the reload dispatcher at USA 0x17B850.
        /// @param duration Scaled length in 60 Hz ticks.
        /// @param marker If supplied, require a weapon reload event in the clip.
        /// @return Whether the time range and optional transfer event are usable.
        bool Timing(BundleView bank, const black::AnimationDictionary& dictionary, std::string_view suffix, float& duration, float* marker = nullptr)
        {
            black::AnimationNode node;
            std::uint32_t offset;
            if (!Action(bank, dictionary, suffix, node, offset))
                return false;
            float scale;
            black::AnimationRange range;
            black::AnimationTrack track;
            if (!TimedTrack(bank, node, scale, track, range))
                return false;
            duration = (range.Last + 1.f) * scale;
            if (!marker)
                return true;
            const auto frame = track.FindTrigger(bank, "animtrigger:weapon", "reload");
            if (!frame || *frame > range.Last)
                return false;
            *marker = *frame * scale;
            return true;
        }
    }

    ClipPose ClipPose::Blend(const ClipPose& a, const ClipPose& b, float t) noexcept
    {
        return { Joint::Blend(a.Gun, b.Gun, t), Joint::Blend(a.Support, b.Support, t), Joint::Blend(a.Magazine, b.Magazine, t) };
    }

    ClipPose WeaponClip::At(float phase) const noexcept
    {
        if (Keys.empty())
            return {};
        if (!(phase > 0.f) || !(Stride > 0.f))
            return Keys.front();
        const float frame = phase / Stride;
        if (frame >= static_cast<float>(Keys.size() - 1))
            return Keys.back();
        const auto lower = static_cast<std::size_t>(frame);
        return ClipPose::Blend(Keys[lower], Keys[lower + 1], frame - static_cast<float>(lower));
    }

    WeaponClips WeaponClips::Read(BundleView bundle, unsigned magazine, BundleView samples)
    {
        black::FirstPersonFile file;
        if (!Record(bundle, 0, file) || file.Count < 7)
            return {};
        black::AnimationDictionary dictionary{};
        black::SkeletonFile skeleton{};
        const auto bank = Section(bundle, file.Animations, *black::ResourceKey::Encode("BNKS"), dictionary);
        const auto section = Section(bundle, file.Skeleton, *black::ResourceKey::Encode("RCBS"), skeleton);
        Rig rig;
        if (bank.empty() || section.empty() || dictionary.Version != 8 || skeleton.Version != 21 || dictionary.Count > 128 ||
            !rig.Bind(section, skeleton, magazine))
            return {};
        WeaponClips result;
        black::AnimationNode reload, shot;
        std::uint32_t reloadOffset, shotOffset;
        if (!Action(bank, dictionary, "_S_101", reload, reloadOffset) || !Decode(bank, reload, rig, result.Reload) ||
            !Action(bank, dictionary, "_S_100", shot, shotOffset))
            return {};
        ReadSounds(bank, dictionary, result.Sounds);
        result.Sounds.Bind(file.SoundBank && file.SoundBank < bundle.size() ? bundle.subspan(file.SoundBank) : BundleView{}, samples);
        // USA 0x17B892 selects S_502 for each shell, with S_181 as its fallback.
        ShellLoop loop;
        if (Timing(bank, dictionary, "_S_180", loop.Open) && Timing(bank, dictionary, "_S_182", loop.Close) &&
            (Timing(bank, dictionary, "_S_502", loop.Period, &loop.Transfer) || Timing(bank, dictionary, "_S_181", loop.Period, &loop.Transfer)))
            result.Shells = loop;
        if ((shot.Type & 63) != 3)
        {
            if (!Decode(bank, shot, rig, result.Shots[0]))
                return {};
            result.Count = 1;
            return result;
        }
        if (!shot.Count || shot.Count > result.Shots.size())
            return {};
        // Child offsets of a selection node start in its First field.
        const auto where = shotOffset + offsetof(black::AnimationNode, First);
        for (unsigned i = 0; i < shot.Count; ++i)
        {
            std::uint32_t offset;
            black::AnimationNode take;
            if (!Record(bank, where + i * sizeof(offset), offset) || !Record(bank, offset, take) || !Decode(bank, take, rig, result.Shots[i]))
                return {};
        }
        result.Count = shot.Count;
        return result;
    }
}
