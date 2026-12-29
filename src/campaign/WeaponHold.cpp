#include <multiplayer/campaign/WeaponHold.hpp>

#include <foundry/black/ResourceKey.hpp>

#include <algorithm>
#include <cmath>

namespace multiplayer::campaign
{
    WeaponHold WeaponHold::For(std::uint64_t key) noexcept
    {
        using black::ResourceKey;
        // These are contacts on the third-person meshes, whose stocks and
        // handguards differ from the models drawn by the first-person camera.
        if (key == *ResourceKey::Encode("BG1_GK1") || key == *ResourceKey::Encode("BG1_PST") || key == *ResourceKey::Encode("BG1_MGN"))
            return { { -.052f, -.034f, .463f }, { -.024f, .105f, .514f }, { .057f, -.119f, -.043f }, true };
        if (key == *ResourceKey::Encode("BG1_AK1"))
            return { { -.102f, -.042f, .310f }, { -.111f, .052f, .315f }, { .052f, -.057f, .274f } };
        if (key == *ResourceKey::Encode("BG1_ASR"))
            return { { -.105f, -.047f, .253f }, { -.111f, .043f, .250f }, { .052f, -.059f, .205f } };
        if (key == *ResourceKey::Encode("BG1_M16") || key == *ResourceKey::Encode("BG1_BNS"))
            return { { -.107f, -.052f, .250f }, { -.112f, .022f, .259f }, { .054f, -.063f, .228f } };
        if (key == *ResourceKey::Encode("BG1_HVY"))
            return { { -.118f, -.066f, .273f }, { -.119f, .014f, .301f }, { .059f, -.069f, .275f } };
        if (key == *ResourceKey::Encode("BG1_MP1"))
            return { { -.096f, -.053f, .293f }, { -.087f, .044f, .304f }, { .052f, -.063f, .181f } };
        if (key == *ResourceKey::Encode("BG1_SMG") || key == *ResourceKey::Encode("BG1_SM3"))
            return { { -.085f, -.044f, .348f }, { -.033f, .059f, .358f }, { .051f, -.069f, .097f }, true };
        if (key == *ResourceKey::Encode("BG1_P90"))
            return { { -.098f, -.042f, .290f }, { -.118f, .036f, .295f }, { .053f, -.077f, .101f }, true };
        if (key == *ResourceKey::Encode("BG1_RM1"))
            return { { -.106f, -.044f, .254f }, { -.111f, .061f, .251f }, { .052f, -.063f, .311f }, false, true };
        if (key == *ResourceKey::Encode("BG1_SHG"))
            return { { -.103f, -.039f, .289f }, { -.108f, .058f, .280f }, { .055f, -.066f, .274f }, false, true };
        if (key == *ResourceKey::Encode("BG1_SNR"))
            return { { -.110f, -.047f, .253f }, { -.113f, .019f, .247f }, { .054f, -.072f, .222f } };
        if (key == *ResourceKey::Encode("BG1_RPG"))
            return { { -.173f, .056f, .317f }, { -.197f, .079f, .317f }, { .055f, -.112f, .181f }, true };
        if (key == *ResourceKey::Encode("BG1_GRL"))
            return { { -.108f, -.051f, .315f }, { -.058f, .033f, .310f }, { .058f, -.072f, .186f } };
        return { { -.10f, -.04f, .26f }, { -.105f, .05f, .26f }, { .055f, -.062f, .215f } };
    }

    Joint WeaponHold::Place(const ArmPose& arms, const ClipPose& rest) const noexcept
    {
        // The view model's distance from the near plane is unrelated to
        // stock length. Only carry its movement away from rest into the pose.
        auto result = arms.Gun;
        const auto offset = result.Rotate(Trigger);
        for (unsigned i = 0; i < 3; ++i)
        {
            const float travel = arms.Gun.Position[i] - rest.Gun.Position[i];
            result.Position[i] = std::lerp(Socket[i], Sight[i], arms.Raised) + offset[i] + travel / (1.f + 4.f * std::abs(travel));
        }
        return result;
    }

    Joint WeaponHold::Grip(const Joint& gun, const ArmPose& arms, const ClipPose& rest) const noexcept
    {
        // Bind the closed glove to the weapon. A wrist from the first-person
        // rig alone cannot locate the fingers of the soldier's rigid glove.
        constexpr Joint Cup{ { -.792f, .02f, .61f }, { .61f, .025f, .792f }, { 0, 1, -.032f } };
        constexpr Joint Forearm{ { .075f, .079f, .994f }, { .992f, .101f, -.083f }, { -.107f, .992f, -.071f } };
        auto local = Brace ? Cup : Forearm;
        for (unsigned i = 0; i < 3; ++i)
            local.Position[i] = Wrist[i] - Trigger[i];
        if (Pump)
        {
            const auto depth = [](const Joint& grip, const Joint& palm)
            {
                auto span = palm.Position;
                for (unsigned i = 0; i < 3; ++i)
                    span[i] -= grip.Position[i];
                return grip.Inverse(span)[2];
            };
            local.Position[2] += std::clamp(depth(arms.Gun, arms.Support) - depth(rest.Gun, rest.Support), -.115f, .025f);
        }
        return gun.Transform(local);
    }
}
