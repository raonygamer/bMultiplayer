#include <multiplayer/campaign/Scenery.hpp>

#include "Placements.hpp"

#include <foundry/Runner.hpp>
#include <foundry/black/Collision.hpp>
#include <foundry/black/UnitProp.hpp>
#include <foundry/game/CodeSearch.hpp>
#include <foundry/game/CodeSite.hpp>

#include <algorithm>
#include <cmath>
#include <numeric>

namespace multiplayer::campaign
{
    using namespace black;
    using namespace placements;

    namespace
    {
        /// USA 0x1E906F (pellet), 0x1E8EDF (blast), 0x1E3D3A (command) and their
        /// compound equivalents ensure ESI has a physical body before applying an impulse.
        constexpr foundry::game::CodeSite Acquire = { { 0x001DDF50 }, "A1 ? ? ? ? 56 05 D4 0C 00 00 E8 ? ? ? ? 8B 06 8B CE FF 50 60" };
        using AcquireBody = foundry::GFunction<bool(foundry::InRegister<bjit::guest::Register::ESI, GPointer<UnitProp>>)>;
        /// USA 0xE09AF publishes the fixture's centre-of-mass offset, basis and
        /// spatial node. 0xE0972 copies the scene back into the solver next step.
        constexpr foundry::game::CodeSite Publish = { { 0x00020120 }, "55 8B EC 83 E4 F0 83 EC 40 8B 46 30 8B 88 C4 00 00 00" };
        using PublishPose = foundry::GFunction<void(foundry::InRegister<bjit::guest::Register::ESI, GPointer<PropCollider>>)>;
        /// USA 0xE08B2 suspends every fixture in the assembly as a single unit.
        constexpr foundry::game::CodeSite Rest = { { 0x0007BF70 }, "53 56 8B F1 8B 46 08 33 DB 85 C0 76 31 57 33 FF 8B 46" };
        using SleepAssembly = foundry::GFunction<void(foundry::InRegister<bjit::guest::Register::ECX, GPointer<PhysicsAssembly>>)>;
        /// USA 0xE095B removes the object from the active set, then 0xE0967
        /// returns its registration to the prop pool. Characters use a separate pool.
        constexpr foundry::game::CodeSite Unlist = { { 0x000E0720 }, "56 8B 77 30 8B 06 8B CE FF 50 64 84 C0 74 15 8B 0D ? ? ? ?" };
        constexpr foundry::game::CodeSite Release = { { 0x000DBB60 }, "55 8B 6C 24 08 57 33 FF 8D 43 50 EB 03 8D 49 00 3B C5" };
        constexpr foundry::game::CodeSite Scan = { { 0x000E0C15 }, "8A 84 33 B0 22 00 00 84 C0 74 07 8B C7 E8 ? ? ? ? 46" };
        using RemoveActive = foundry::GFunction<void(foundry::InRegister<bjit::guest::Register::EDI, GPointer<PropCollider>>)>;
        using ReleaseBody = foundry::GFunction<void(foundry::InRegister<bjit::guest::Register::EBX, GPointer<PhysicsSystem>>, GPointer<PropCollider>)>;
        /// 0x1DE00E releases a driven object and 0x1DDFD2 pins one. Both
        /// rebuild the registration, including the solver's body index.
        constexpr foundry::game::CodeSite Dynamic = { { 0x000DBAA0 }, "8B 46 34 53 8B 5C 24 08 8B 0B 57 50 E8 ? ? ? ? 8B 4E 34 6A 04 51 8B 0B" };
        constexpr foundry::game::CodeSite Static = { { 0x000DBB00 }, "8B 46 34 53 8B 5C 24 08 8B 0B 57 50 E8 ? ? ? ? 8B 4E 34 6A 01 51 8B 0B" };
        using RegisterBody = foundry::GFunction<void(foundry::InRegister<bjit::guest::Register::ESI, GPointer<PropCollider>>, GPointer<PhysicsSystem>)>;
        constexpr std::size_t Limit = 8192;             ///< Distinct moving fixtures remembered during this mission.
        constexpr unsigned Frequency = 30;              ///< Samples per second while awake.
        constexpr unsigned Interval = 1000 / Frequency; ///< Approximate step in milliseconds.

        /// Prop slot occupied between 0xDF120 and 0xDBB60. Neither a body ID
        /// nor its registration address identifies a placement after recycling.
        struct Registration
        {
            foundry::Padding<0x30> Contact; ///< Solver contact state.
            GPointer<UnitProp> Owner;       ///< Set alongside UnitProp::Physics at 0xDF125.
            GPointer<PhysicsAssembly> Link; ///< The solver side of PropCollider.
            foundry::Padding<7> State;      ///< Transition flags.
            std::uint8_t Listed;            ///< Membership set at 0xDEC57.
            foundry::Padding<0x10> Tail;    ///< Collision properties.
        };

        /// 0xE0C15 walks this occupancy table before visiting the character pool.
        struct PropPool
        {
            foundry::Padding<0x50> Header;         ///< Physics system and timing.
            std::array<Registration, 110> Entries; ///< Registrations at +0x50.
            std::array<std::uint8_t, 110> Used;    ///< Parallel occupancy flags.
        };

        static_assert(offsetof(Registration, Listed) == 0x3F && sizeof(Registration) == 0x50);
        static_assert(offsetof(PropPool, Used) == 0x22B0 && sizeof(PropPool) <= offsetof(PhysicsSystem, Characters));

        /// @param object Placement from the corresponding unit pool.
        /// @param compound Whether the object has a component table.
        /// @return Whether the placement still has a physical model.
        /// @note BLACK can leave a destroyed placement active for several frames.
        ///       USA 0xDF175 needs a component and 0xDF1B7 reads the compact
        ///       model part even for state -1, dereferencing null at 0xDF1DD.
        bool HasModel(GPointer<const UnitProp> object, bool compound) noexcept
        {
            const auto model = object->Model.As<const PropModel>();
            if (!model || !model->Parts)
                return false;
            if (!compound)
                return static_cast<unsigned>(object.As<const CompactProp>()->State) < model->StateCount;
            const auto prop = object.As<const CompoundProp>();
            return prop->Parts && prop->Count;
        }

        /// @param object Resident object with a potentially recycled registration.
        /// @return Assembly still registered in the active world.
        GPointer<PhysicsAssembly> Assembly(const UnitProp& object)
        {
            const auto* system = PhysicsSystem::Get();
            const auto solver = system ? system->Active : nullptr;
            const auto record = object.Physics.As<Registration>();
            const auto body = record && record->Owner.Get() == &object ? record->Link : nullptr;
            if (!body || !solver || !solver->World || !solver->Assemblies || body->Index >= solver->AssemblyCapacity ||
                solver->Assemblies[body->Index] != body || !body->Fixtures || body->Count > solver->FixtureCapacity)
                return nullptr;
            return body;
        }

        /// @param value Vector of increments or velocities.
        /// @param scale Seconds per physics step or its reciprocal.
        /// @return Value in the other time base.
        Vector3 Scale(const Vector3& value, float scale)
        {
            return { value[0] * scale, value[1] * scale, value[2] * scale };
        }
    }

    bool Scenery::InstallMotion(foundry::HookGroup& hooks)
    {
        constexpr std::array Sites = { Acquire, Publish, Rest, Unlist, Release, Scan, Dynamic, Static };
        if (!PhysicsAssembly::Wake || !PhysicsSystem::Current ||
            !foundry::game::Present(foundry::game::CodeSearch(*foundry::GetRunner().Machine), "prop physics", Sites))
            return false;
        return hooks.HookFunction(ReleaseBody(Release.Address), [this](auto& original, GPointer<PhysicsSystem> system, GPointer<PropCollider> record)
        {
            if (owner && !applying && record && system.Get() == PhysicsSystem::Get() && network.GetRoom().Mode == Role::Host)
                if (const auto object = record.As<Registration>()->Owner; object && object->Physics == record)
                    Sample(*object, true);
            original(system, record);
        }, Stdcall);
    }

    bool Scenery::Motion::Valid() const noexcept
    {
        const float norm = std::inner_product(Orientation.begin(), Orientation.end(), Orientation.begin(), 0.f);
        return norm > .99f && norm < 1.01f &&
               std::ranges::all_of(Position, [](float x)
        {
            return std::abs(x) < 32768;
        }) && std::ranges::all_of(Linear, [](float x)
        {
            return std::abs(x) < 512;
        }) && std::ranges::all_of(Angular, [](float x)
        {
            return std::abs(x) < 512;
        });
    }

    Scenery::Motion Scenery::Motion::Blend(const Motion& next, float t) const noexcept
    {
        Motion value;
        for (unsigned i = 0; i < Position.size(); ++i)
        {
            value.Position[i] = std::lerp(Position[i], next.Position[i], t);
            value.Linear[i] = std::lerp(Linear[i], next.Linear[i], t);
            value.Angular[i] = std::lerp(Angular[i], next.Angular[i], t);
        }
        // q and -q describe the same rotation. Stay on one hemisphere before
        // normalising the interpolated quaternion in Apply.
        const float dot = std::inner_product(Orientation.begin(), Orientation.end(), next.Orientation.begin(), 0.f);
        for (unsigned i = 0; i < Orientation.size(); ++i)
            value.Orientation[i] = std::lerp(Orientation[i], dot < 0 ? -next.Orientation[i] : next.Orientation[i], t);
        return value;
    }

    void Scenery::Motion::Apply(PhysicsBody& body, float step) const noexcept
    {
        body.Position = Position;
        body.Linear = Scale(Linear, step);
        body.Angular = Scale(Angular, step);
        // The fixture reader at 0x116F0 consumes these axes directly, even on
        // steps where the solver skips integration because the body is at rest.
        const float inverse = 1.f / std::sqrt(std::inner_product(Orientation.begin(), Orientation.end(), Orientation.begin(), 0.f));
        std::ranges::transform(Orientation, body.Orientation.begin(), [inverse](float value)
        {
            return inverse * value;
        });
        const auto [x, y, z, w] = body.Orientation;
        body.AxisX = { 1.f - 2.f * (y * y + z * z), 2.f * (x * y + z * w), 2.f * (z * x - y * w) };
        body.AxisY = { 2.f * (x * y - z * w), 1.f - 2.f * (x * x + z * z), 2.f * (y * z + x * w) };
        body.AxisZ = { 2.f * (z * x + y * w), 2.f * (y * z - x * w), 1.f - 2.f * (x * x + y * y) };
    }

    void Scenery::Sample(const UnitProp& object, bool retiring)
    {
        const auto* world = World::Get();
        if (!world || world->LoadState != UnitSlot::Ready || !object.Active)
            return;
        for (const auto& slot : world->Slots)
        {
            if (!slot.Active || slot.State != UnitSlot::Ready || slot.Resident < 1 || slot.Resident > 255)
                continue;
            int index = Index(object, slot.Compact, slot.CompactCount);
            const bool compound = index < 0;
            if (compound)
                index = Index(object, slot.Compound, slot.CompoundCount);
            if (index < 0)
                continue;
            if (!HasModel(GPointer<const UnitProp>::Of(&object), compound))
                return;
            const auto id = Name(object);
            const auto assembly = Assembly(object);
            if (!assembly || !id || assembly->Count > 255)
                return;
            for (unsigned i = 0; i < assembly->Count; ++i)
            {
                const Placement key = { id, static_cast<std::uint8_t>(slot.Resident), static_cast<std::uint8_t>(i), compound };
                if (bodies.size() >= Limit && !bodies.contains(key))
                    return;
                const auto body = assembly->Fixtures[i].Body;
                if (!body || !body->World || !(body->World->Step > 0.f && body->World->Step <= 1.f))
                    continue;
                const unsigned flags = body->Flags & 7;
                // Intact driven props already have the file transform. They must
                // stay fixed until the host actually moves or releases them.
                if (flags == 1 && !bodies.contains(key))
                    continue;
                const float rate = 1.f / body->World->Step;
                const Motion value = { body->Position, body->Orientation, Scale(body->Linear, rate), Scale(body->Angular, rate) };
                const auto state = retiring ? Activity::Removed : flags == 1 ? Activity::Fixed
                                                              : flags == 2   ? Activity::Resting
                                                                             : Activity::Moving;
                if (!value.Valid())
                    continue;
                auto& entry = bodies[key];
                entry.Hint = index;
                if (entry.Restore || (entry.State == state && entry.Sample == value))
                    continue;
                entry.State = state;
                entry.Sample = value;
                const auto peers = network.GetRoom().Members;
                for (unsigned peer = 1; peer < Capacity; ++peer)
                {
                    if (!(peers & (1u << peer)) || entry.Dirty[peer])
                        continue;
                    motion[peer].push_back(key);
                    entry.Dirty.set(peer);
                }
            }
            return;
        }
    }

    void Scenery::ReceiveMotion(const Event& event, std::uint64_t now)
    {
        const auto& data = event.Data;
        const auto* world = World::Get();
        if (network.GetRoom().Mode != Role::Guest || event.Actor() || !world || !world->Definition ||
            !event.ID() || data[7] > static_cast<unsigned>(Activity::Fixed) || !data[18] || data[18] > world->Definition->UnitCount || data[20] > 1 || data[21] != 1)
            return;
        const Placement key = { event.ID(), data[18], data[19], data[20] != 0 };
        static_assert(sizeof(Motion) == Event::Motion - 22);
        const auto value = protocol::Read<Motion>(data, 22);
        if (!value.Valid() || (bodies.size() >= Limit && !bodies.contains(key)))
            return;
        auto& entry = bodies[key];
        const auto& a = entry.Sample.Position;
        const auto& b = value.Position;
        entry.Blending = entry.Received && now > entry.Received && now - entry.Received <= 4 * Interval &&
                         entry.State == Activity::Moving && std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]) < 4.f;
        entry.Received = now;
        entry.Previous = entry.Sample;
        entry.Sample = value;
        entry.State = static_cast<Activity>(data[7]);
        entry.Attempts = 0;
        entry.Restore = true;
        entry.Next = 0;
    }

    void Scenery::Simulate(World& world, std::uint64_t now)
    {
        const auto* system = PhysicsSystem::Get();
        const auto physics = system && system->Active ? system->Active->World : nullptr;
        if (!physics || !(physics->Step > 0 && physics->Step <= 1.f))
            return;
        // A collision can wake a resting prop without hitting any weapon, script
        // or damage entry. Inspect the small occupied table at the network cadence.
        if (network.GetRoom().Mode == Role::Host && now >= nextSample)
        {
            nextSample = ((now * Frequency / 1000 + 1) * 1000 + Frequency - 1) / Frequency;
            const auto table = GPointer<const PhysicsSystem>::Of(system).As<const PropPool>();
            for (unsigned i = 0; i < table->Entries.size(); ++i)
            {
                const auto& link = table->Entries[i];
                if (table->Used[i] && link.Owner && link.Owner->Physics.GetAddress() == GPointer<const Registration>::Of(&link).GetAddress())
                    Sample(*link.Owner, false);
            }
        }

        for (auto& [key, entry] : bodies)
        {
            if (!entry.Restore || now < entry.Next)
                continue;
            const auto slot = std::ranges::find_if(world.Slots, [&](const UnitSlot& unit)
            {
                return unit.State == UnitSlot::Ready && unit.Active && unit.Resident == key.Unit;
            });
            if (slot == world.Slots.end() || !entry.Sample.Valid() || ++entry.Attempts > 30)
            {
                entry.Restore = false;
                continue;
            }
            entry.Next = now + Interval;
            const auto object = key.Compound ? Find(slot->Compound, slot->CompoundCount, key.ID, &entry.Hint).As<UnitProp>() : Find(slot->Compact, slot->CompactCount, key.ID, &entry.Hint).As<UnitProp>();
            if (!object || !object->Active)
                continue;
            // Destruction supersedes in-flight motion, including the last
            // transform sent when BLACK releases a sleeping registration.
            if (!HasModel(object, key.Compound))
            {
                entry.Restore = false;
                continue;
            }
            if (!object->Physics)
            {
                applying = true;
                AcquireBody{ Acquire.Address }(object);
                applying = false;
            }
            const auto assembly = Assembly(*object);
            if (!assembly || key.Fixture >= assembly->Count)
                continue;
            auto body = assembly->Fixtures[key.Fixture].Body;
            if (!body || body->World != physics)
                continue;
            const float t = entry.Blending ? std::min(1.f, static_cast<float>(now - entry.Received) * Frequency / 1000.f) : 1.f;
            const auto state = t < 1.f ? Activity::Moving : entry.State;
            if (state != Activity::Removed && ((body->Flags & 7) == 1) != (state == Activity::Fixed))
            {
                RegisterBody{ state == Activity::Fixed ? Static.Address : Dynamic.Address }(object->Physics, *PhysicsSystem::Current);
                body = assembly->Fixtures[key.Fixture].Body;
                if (!body || body->World != physics)
                    continue;
            }
            entry.Restore = t < 1.f;
            entry.Next = 0;
            entry.Attempts = 0;
            if (state == Activity::Moving && (body->Flags & 7) != 4)
                PhysicsAssembly::Wake(assembly);
            if (entry.Restore)
                entry.Previous.Blend(entry.Sample, t).Apply(*body, physics->Step);
            else
                entry.Sample.Apply(*body, physics->Step);
            if (!key.Fixture)
                PublishPose{ Publish.Address }(object->Physics);
            if (state == Activity::Resting && (body->Flags & 7) != 2)
                SleepAssembly{ Rest.Address }(assembly);
            else if (state == Activity::Removed && key.Fixture + 1u == assembly->Count)
            {
                applying = true;
                const auto record = object->Physics;
                if (record.As<Registration>()->Listed)
                    RemoveActive{ Unlist.Address }(record);
                ReleaseBody{ Release.Address }(*PhysicsSystem::Current, record);
                applying = false;
            }
        }
    }

    void Scenery::SendMotion(std::uint8_t slot)
    {
        unsigned budget = 4;
        auto& queue = motion[slot];
        while (!queue.empty() && budget)
        {
            const auto& key = queue.front();
            const auto found = bodies.find(key);
            if (found == bodies.end())
            {
                queue.pop_front();
                continue;
            }
            auto& entry = found->second;
            Event event(Operation::Motion);
            event.Data[7] = static_cast<std::uint8_t>(entry.State);
            protocol::Write(event.Data, 10, key.ID);
            event.Data[18] = key.Unit;
            event.Data[19] = key.Fixture;
            event.Data[20] = key.Compound;
            protocol::Write(event.Data, 22, entry.Sample);
            if (!events.SendTo(slot, event))
                return;
            entry.Dirty.reset(slot);
            queue.pop_front();
            --budget;
        }
    }
}
