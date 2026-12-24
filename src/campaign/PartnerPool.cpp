#include <multiplayer/campaign/PartnerPool.hpp>

#include <foundry/GAllocator.hpp>
#include <foundry/Logger.hpp>
#include <foundry/Runner.hpp>
#include <foundry/black/Collision.hpp>
#include <foundry/game/CodeSearch.hpp>
#include <foundry/game/CodeSite.hpp>

#include <bjit/hook/Manager.hpp>

#include <algorithm>

namespace multiplayer::campaign
{
    using black::AIBrain;
    using black::AIManager;
    using black::Character;
    using black::CharacterPool;
    using foundry::GPointer;

    namespace
    {
        using bjit::guest::Register;
        using bjit::hook::InstructionContext;
        using foundry::game::CodeSite;

        /// Just past the sixteen Initialize calls, before the other two controllers.
        constexpr CodeSite Initialized = { { 0x001AE90B }, "A1 ? ? ? ? 8D 8E 00 29 02 00 89 8E 40 2C 02 00" };
        /// EAX is the requested count of pointer and used entries for the AI pool.
        constexpr CodeSite Allocate = { { 0x001AE778 }, "E8 ? ? ? ? 8D B5 88 00 00 00 B8 01 00 00 00" };
        /// Native behaviour factory stores one object at [table + ESI] per pass.
        constexpr CodeSite Create = { { 0x00197A00 }, "8B 0D ? ? ? ? 8B 11 8D 44 24 10 50 6A 70 89 5C 24 18 FF 52 14" };
        /// After the factory has saved the next byte offset in its stack frame.
        constexpr CodeSite Created = { { 0x00197C0F }, "8B 0D ? ? ? ? 8B 11 8D 44 24 14 50 6A 70 89 5C 24 1C FF 52 14" };
        /// EDI advances by sizeof(AIBrain) for the two action objects attached per controller.
        constexpr CodeSite Actions = { { 0x001AEA82 }, "48 89 44 24 10 0F 85 43 FF FF FF 8B BE 90 2C 02 00" };
        /// The release virtual has finished detaching ESI and is about to push it onto the AI free list.
        constexpr CodeSite Return = { { 0x001CCA42 }, "8B 85 DC 2C 02 00 89 86 00 1F 00 00 89 B5 DC 2C 02 00" };
        /// Ordinary return path after linking the controller.
        constexpr CodeSite Returned = { { 0x001CCA54 }, "5E 5D 5B C3 CC CC CC CC CC CC CC CC 0F" };
        /// Level reset reads capacity before clearing the live array in ESI.
        constexpr CodeSite Clear = { { 0x001DA455 }, "8B 8E B4 79 00 00 33 C0 3B CB 89 9E B8 79 00 00" };
    }

    bool PartnerPool::Install(foundry::HookGroup& hooks)
    {
        constexpr std::array Sites = { Initialized, Allocate, Create, Created, Actions, Return, Returned, Clear };
        if (!AIBrain::Construct || !AIBrain::Initialize ||
            !foundry::game::Present(foundry::game::CodeSearch(*foundry::GetRunner().Machine), "partner controllers", Sites) || !InstallPhysics(hooks))
            return false;

        hooks.HookInstruction(Initialized.Address, [this](InstructionContext& cpu)
        {
            auto* manager = AIManager::Get();
            if (manager && manager == GPointer<AIManager>(cpu.GetRegister(Register::ESI)).Get())
                Construct(*manager);
        });
        hooks.HookInstruction(Allocate.Address, [this](InstructionContext& cpu)
        {
            if (controllers && cpu.GetRegister(Register::EAX) == Native)
                cpu.GetRegister(Register::EAX) = Total;
        });
        hooks.HookInstruction(Created.Address, [this](InstructionContext& cpu)
        {
            const auto* manager = AIManager::Get();
            if (controllers && manager && manager->Count == Total && cpu.GetRegister(Register::ESI) < sizeof(GPointer<void>) * Total)
                cpu.ContinueAt(Create.Address);
        });
        hooks.HookInstruction(Actions.Address, [this](InstructionContext& cpu)
        {
            const auto* manager = AIManager::Get();
            if (!controllers || !manager || manager->Count != Total || cpu.GetRegister(Register::EAX) != 1)
                return;
            // The native loop starts at AIManager + 0x34E0, or AIBrain + 0x9E0.
            constexpr auto Offset = 0x9E0;
            auto& next = cpu.GetRegister(Register::EDI);
            const auto base = GPointer<const AIBrain>::Of(manager->Brains.data()).GetAddress();
            if (next == base + sizeof(manager->Brains) + Offset)
            {
                next = controllers.GetAddress() + Offset;
                cpu.GetRegister(Register::EAX) += Extra;
            }
            else if (next == controllers.GetAddress() + Extra * sizeof(AIBrain) + Offset)
            {
                prepared = true;
                foundry::Logger::Info("multiplayer: {} partner controllers ready alongside {} mission slots", Extra, Native);
            }
        });
        hooks.HookInstruction(Return.Address, [this](InstructionContext& cpu)
        {
            if (Owns(GPointer<AIBrain>(cpu.GetRegister(Register::ESI))))
                cpu.ContinueAt(Returned.Address);
        });
        hooks.HookInstruction(Clear.Address, [this](InstructionContext& cpu)
        {
            auto pool = GPointer<CharacterPool>(cpu.GetRegister(Register::ESI));
            if (pool)
                Reset(*pool);
        });
        return true;
    }

    void PartnerPool::Construct(AIManager& manager)
    {
        prepared = false;

        // Each character gets the same one-fixture registration as 0xDF5E5.
        struct Registration
        {
            black::PhysicsAssembly Assembly; ///< Header passed to the native solver.
            black::PhysicsFixture Fixture;   ///< Single inline body.
        };

        static_assert(sizeof(Registration) == 0x90);

        if (!controllers)
        {
            constexpr auto Bytes = Extra * (sizeof(AIBrain) + sizeof(black::CharacterCollider) + sizeof(Registration)) + sizeof(GPointer<Character>) * Total;
            const auto block = foundry::GAllocator::Allocate(15 + Bytes);
            if (!block)
                return;
            controllers = GPointer<AIBrain>((block.GetAddress() + 15) & ~15u);
            colliders = (controllers + Extra).As<black::CharacterCollider>();
            living = ((colliders + Extra).As<Registration>() + Extra).As<GPointer<Character>>();
        }
        auto registrations = (colliders + Extra).As<Registration>();

        // Only mission controllers need a time slice. The network drives all partner poses.
        const auto count = manager.ScheduleCount;
        for (unsigned i = 0; i < Extra; ++i)
        {
            auto brain = controllers + i;
            *brain = {};
            AIBrain::Construct(brain);
            AIBrain::Initialize(brain);
            brain->Index = Native + i;
            colliders[i] = {};
            colliders[i].Dynamic = 1;
            colliders[i].Assembly = (registrations + i).As<black::PhysicsAssembly>();
        }
        manager.ScheduleCount = count;
    }

    bool PartnerPool::Owns(foundry::GPointer<black::AIBrain> brain) const noexcept
    {
        const auto offset = brain.GetAddress() - controllers.GetAddress();
        return controllers && offset < sizeof(AIBrain) * Extra && offset % sizeof(AIBrain) == 0;
    }

    bool PartnerPool::Extended(const CharacterPool& pool) const noexcept
    {
        return living && pool.Living == living && pool.Capacity == Total;
    }

    void PartnerPool::Reset(CharacterPool& pool)
    {
        if (original && Extended(pool))
        {
            pool.Living = original;
            pool.Capacity = Native;
            original = {};
        }
    }

    void PartnerPool::Restore()
    {
        if (!original)
            return;
        auto* pool = CharacterPool::Get();
        if (!pool || !Extended(*pool) || pool->Count > Native)
            return;
        for (unsigned i = 0; i < Extra; ++i)
            if (living[Native + i] || colliders[i].Owner)
                return;
        std::copy_n(living.Get(), Native, original.Get());
        Reset(*pool);
    }

    GPointer<AIBrain> PartnerPool::Acquire(AIManager& manager, CharacterPool& pool)
    {
        if (!prepared || manager.Count != Total || !pool.Living)
            return {};
        if (pool.Capacity == Native && pool.Count <= Native)
        {
            std::copy_n(pool.Living.Get(), Native, living.Get());
            std::fill_n(living.Get() + Native, Extra, GPointer<Character>());
            original = pool.Living;
            pool.Living = living;
            pool.Capacity = Total;
        }
        if (Extended(pool))
            for (unsigned i = 0; i < Extra; ++i)
                if (!controllers[i].InUse && !living[Native + i] && !colliders[i].Owner)
                    return controllers + i;
        return {};
    }

    void PartnerPool::Place(CharacterPool& pool, AIBrain& brain)
    {
        if (!Extended(pool) || !Owns(GPointer<AIBrain>::Of(&brain)) || !brain.Body)
            return;
        const auto slot = brain.Index;
        if (slot < Native || slot >= Total || living[slot])
            return;
        // BLACK inserted at the first hole. Keep a contiguous mission range so its
        // normal full-list retirement policy never picks a network participant.
        auto list = std::span(living.Get(), Total);
        if (const auto it = std::ranges::find(list, brain.Body); it != list.end())
            std::swap(*it, living[slot]);
    }
}
