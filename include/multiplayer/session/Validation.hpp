#pragma once

#include <multiplayer/protocol/Admission.hpp>

namespace multiplayer::session
{
    /// On the title thread, materializes the exact packages currently executing.
    class Validation
    {
    public:
        /// @param image Retail executable fingerprint.
        explicit Validation(std::string_view image);
        /// @return New installation on first use or a material change, otherwise null.
        const protocol::Compatibility* Refresh();

    private:
        protocol::Compatibility current; ///< Cached snapshot for this process.
        std::uint64_t revision = 0;      ///< Most recent loader change.
    };
}
