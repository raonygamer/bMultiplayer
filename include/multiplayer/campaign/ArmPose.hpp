#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/campaign/WeaponCue.hpp>
#include <multiplayer/protocol/Packet.hpp>

#include <array>

/// Retargeting of first-person hands to a campaign soldier.
namespace multiplayer::campaign
{
    /// One rigid transform, expressed in the parent's axes.
    struct MULTIPLAYER_API Joint
    {
        Vector Right{ 1, 0, 0 };   ///< Positive local X.
        Vector Up{ 0, 1, 0 };      ///< Positive local Y.
        Vector Forward{ 0, 0, 1 }; ///< Positive local Z.
        Vector Position{};         ///< Origin in metres.

        /// @param value Local XYZW quaternion from a skeleton socket or animation key.
        /// @return Whether the basis could be set. The origin is preserved.
        bool Orient(const std::array<float, 4>& value) noexcept;

        /// @param local Direction expressed in these axes.
        /// @return Direction expressed in the parent.
        Vector Rotate(Vector local) const noexcept;

        /// @param direction Direction in the parent.
        /// @return Components along these axes.
        Vector Inverse(Vector direction) const noexcept;

        /// @param child Local child.
        /// @return Child in parent space.
        Joint Transform(const Joint& child) const noexcept;

        /// @return Rotation removing the view model's resting tilt about its trigger wrist.
        Joint Straighten() const noexcept;

        /// @param yaw Heading in degrees, positive toward world X.
        /// @param pitch Elevation in degrees.
        /// @return Upright view looking along the indicated axis.
        static Joint View(float yaw, float pitch) noexcept;

        /// @param yaw Sampled heading in degrees.
        /// @param pitch Sampled elevation in degrees.
        /// @param eye Current server eye, independent of the client's prediction.
        /// @return View for resolving a discrete action.
        static ViewFrame Sight(float yaw, float pitch, const Vector& eye) noexcept;

        /// Apply a server view adjustment without changing the accepted line of aim.
        /// @param view Original sight frame, replaced only on success.
        /// @return Whether the adjusted eye is nearby and the basis is still rigid.
        bool Adjust(ViewFrame& view) const noexcept;

        /// @param from First orientation and position.
        /// @param to Second orientation and position.
        /// @param t Fraction between zero and one.
        /// @return Orthonormal frame between both poses.
        static Joint Blend(const Joint& from, const Joint& to, float t) noexcept;
    };

    /// A pair of live view-space joints including the weapon root motion.
    struct ArmPose
    {
        Joint Gun;               ///< Trigger wrist with the barrel's basis.
        Joint Support;           ///< Free hand including magazine changes and cycling the action.
        bool Aiming = false;     ///< Local sight state.
        std::uint8_t Action = 0; ///< Received pose's action, independent of the latest gameplay sample.
        float Raised = 0;        ///< Shoulder lift as the player takes aim.
        float Released = 0;      ///< Free hand released for a weapon action.
        Joint Magazine{};        ///< Detachable part relative to its latched pose.
        ActionTime Clock{};      ///< Equipment sound time, interpolated with the pose.
        Joint View{};            ///< World-space eye rotation sampled with the first-person rig.
        Joint Trigger{};         ///< Independent firing wrist axes. Gun already carries the wrist position.
    };

    /// Rigid basis in two signed normalized axes, shared by hands and moving pickups.
    struct MULTIPLAYER_API PackedBasis
    {
        using Axis = std::array<std::int16_t, 3>; ///< Signed fixed-point components.
        Axis Up{ 0, 32767, 0 };                   ///< Vertical axis.
        Axis Forward{ 0, 0, 32767 };              ///< Longitudinal axis.

        /// @param frame Current rigid transform.
        /// @return Whether the orientation can be transmitted.
        bool Encode(const Joint& frame) noexcept;

        /// @param frame Destination whose origin is preserved.
        /// @return Whether the two axes describe a valid orientation.
        bool Decode(Joint& frame) const noexcept;

        /// @return Whether both quantized axes are identical.
        bool operator==(const PackedBasis&) const = default;
    };

    static_assert(sizeof(PackedBasis) == 12);

    /// Camera-relative transform with millimetre-scale local translation.
    struct PackedJoint
    {
        PackedBasis Basis;            ///< Orientation, with implicit third axis.
        PackedBasis::Axis Position{}; ///< Translation in units of 1/8192 metre.
    };

    /// Unreliable arm sample. A late packet must never carry over to a different gun or spawn.
    struct MULTIPLAYER_API ArmSample
    {
        std::uint8_t Level = 0;                     ///< Campaign level.
        std::uint8_t Unit = 0;                      ///< Streaming unit.
        std::uint8_t Load = 0;                      ///< Mission incarnation.
        std::uint8_t Weapon = 0;                    ///< One-based active weapon.
        static constexpr std::uint8_t Sights = 1;   ///< Looking through the raised sights.
        static constexpr std::uint8_t FreeHand = 2; ///< The hand left its grip during this action.
        std::uint8_t Flags = 0;                     ///< Upper body transitions.
        std::uint8_t Action = 0;                    ///< Action at capture time.
        std::uint16_t Time = 0;                     ///< Sender clock in milliseconds, modulo 65536.
        PackedJoint Gun;                            ///< Camera-relative weapon pose.
        PackedJoint Support;                        ///< Camera-relative support hand.
        PackedJoint Magazine;                       ///< Relative magazine motion, identity when seated.
        ActionTime Clock{};                         ///< First-person clip and cursor, never a sample key.
        PackedBasis View;                           ///< Rotation only. The simulation always supplies the position.
        PackedBasis Trigger;                        ///< Firing hand rotation before the animated weapon socket.

        /// @param player Local campaign snapshot.
        /// @param pose Live first-person joints.
        /// @param now Sender's clock.
        /// @return False when either transform is unavailable or out of range.
        bool Encode(const Player& player, const ArmPose& pose, std::uint64_t now) noexcept;

        /// @param player Latest published state of the sender.
        /// @param pose Destination updated only for valid samples.
        /// @return True for a valid sample from this mission and weapon.
        bool Decode(const Player& player, ArmPose& pose) const noexcept;
    };

    static_assert(sizeof(ArmSample) == protocol::ArmsSize);

    /// Two consecutive first-person samples. Delivery and rendering have independent clocks.
    class MULTIPLAYER_API ArmTrack
    {
    public:
        /// @param player Sender's latest campaign state.
        /// @param sample Newest pose in sequence.
        /// @param now Local receive time in milliseconds.
        /// @return Whether the sample was adopted.
        bool Push(const Player& player, const ArmSample& sample, std::uint64_t now) noexcept;

        /// @param now Local render time in milliseconds.
        /// @param pose Interpolated joints.
        /// @return False if the track has expired or has no samples.
        bool Read(std::uint64_t now, ArmPose& pose) const noexcept;

        /// @param now Local render time in milliseconds.
        /// @param facing Campaign view at the soldier's current playback time.
        /// @param pose Display joints and matching view, bounded by the campaign view.
        /// @return Whether a live pose is available for display.
        bool Present(std::uint64_t now, const Joint& facing, ArmPose& pose) const noexcept;

    private:
        ArmPose previous;           ///< Source of the current blend.
        ArmPose current;            ///< Last accepted pose.
        std::uint64_t received = 0; ///< Local origin of the blend.
        std::uint16_t sent = 0;     ///< Previous wrapping sender timestamp.
        std::uint16_t duration = 0; ///< Length of the incoming frame.
        std::uint8_t weapon = 0;    ///< Zero until the first sample arrives.
        std::uint8_t load = 0;      ///< Current load generation.
        std::uint8_t unit = 0;      ///< Current streaming unit.
    };
}
