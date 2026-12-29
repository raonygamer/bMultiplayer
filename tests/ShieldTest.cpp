#include <multiplayer/campaign/Actors.hpp>
#include <runner/tests/Suite.hpp>

namespace
{
    using multiplayer::campaign::Reaction;
    using runner::tests::Suite;

    /// @return A fresh mount with distinct stand-ins for BLACK's three shield models.
    black::CharacterAttachments Shield()
    {
        black::CharacterAttachments mount = {};
        mount.Weapon = foundry::GPointer<const void>(1);
        mount.Alternates[0] = foundry::GPointer<const void>(2);
        mount.Alternates[1] = foundry::GPointer<const void>(3);
        mount.ModelCount = 3;
        return mount;
    }

    /// Every generation survives damage, repeated samples and a late join after detachment.
    void Damage()
    {
        for (unsigned low = 0; low < 64; ++low)
        {
            Reaction hit = { 5, 0x29, 4, static_cast<std::uint8_t>(low) };
            auto host = Shield();
            auto guest = Shield();
            for (std::uint8_t stage = 0; stage < 3; ++stage)
            {
                host.Selected = stage;
                hit.CaptureShield(&host);
                RUNNER_CHECK(hit.Generation() == low / 2 && (hit.Flags & 1) == (low & 1));
                hit.ApplyShield(&guest);
                hit.ApplyShield(&guest);
                RUNNER_CHECK(guest.GetModel() == host.GetModel());
            }
            host.Alternates.back() = nullptr;
            hit.CaptureShield(&host);
            auto late = Shield();
            hit.ApplyShield(&late);
            hit.ApplyShield(&guest);
            RUNNER_CHECK(!late.GetModel() && !guest.GetModel() && hit.Generation() == low / 2);
            RUNNER_CHECK(hit.Sequence == 5 && hit.Clip == 0x29 && hit.Part == 4);
            auto next = Shield();
            hit.CaptureShield(&next);
            RUNNER_CHECK(hit.Flags == low);
        }
    }

    /// Normal riot shields and missing mounts must never be damaged by stale or mismatched state.
    void OtherModels()
    {
        auto riot = Shield();
        riot.ModelCount = 1;
        Reaction hit = { 1, 0, 0, 0xFF };
        hit.ApplyShield(&riot);
        hit.ApplyShield(nullptr);
        RUNNER_CHECK(riot.GetModel() && riot.Selected == 0);
        hit.CaptureShield(&riot);
        RUNNER_CHECK(hit.Flags == 0x3F);
        hit.Flags = 0xC0;
        hit.CaptureShield(nullptr);
        RUNNER_CHECK(!hit.Flags);
    }

    const Suite Stages(BRUNNER_TEST_NAME, "damage", Damage);     ///< Independent state and reaction bits.
    const Suite Mounts(BRUNNER_TEST_NAME, "other", OtherModels); ///< Absent and single-stage shields.
}
