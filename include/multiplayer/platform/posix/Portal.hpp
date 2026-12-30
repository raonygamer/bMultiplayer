#pragma once

#include <multiplayer/platform/ScreenSource.hpp>

namespace multiplayer::platform::posix
{
    /// One nonpersistent XDG ScreenCast request and its restricted PipeWire connection.
    class Portal final
    {
    public:
        /// @return Whether the session bus and its client library are available.
        static bool IsAvailable();

        /// Create a private connection so unrelated desktop requests are never consumed.
        Portal();
        /// Close the outstanding request and session, including a picker waiting for user input.
        ~Portal();

        /// @param source Lifetime and cancellation of this particular user action.
        /// @return Live when exactly one source was selected, Idle on cancellation, Failed on service errors.
        ShareState Select(const ScreenSource& source);
        /// @return True while the desktop still authorizes the stream.
        bool IsActive();
        /// @return Owned file descriptor restricted to the selected surface, or -1 if already taken.
        int TakeRemote() noexcept;
        /// @return Preferred stable PipeWire identifier, or zero on older portals.
        std::uint64_t GetSerial() const noexcept;
        /// @return Node on the restricted remote when no serial was supplied.
        std::uint32_t GetNode() const noexcept;

    private:
        /// Connection to the desktop service for the selected source.
        struct Session;
        std::unique_ptr<Session> session; ///< Lifetime of the picker and grant.
    };
}
