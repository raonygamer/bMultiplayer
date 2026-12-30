#pragma once

#include <runner/platform/SharedLibrary.hpp>

/// Optional Linux media services.
namespace multiplayer::platform::posix
{
    /// Bind a matched library ABI lazily. A missing codec or capture service must not prevent loading the mod.
    class MediaLibrary final
    {
    public:
        /// @param name System library with its ABI major.
        explicit MediaLibrary(const char* name) :
            module(runner::platform::SharedLibrary::Open(name)),
            available(module.has_value())
        {
        }

        /// @tparam Symbol Signature from the system header.
        /// @param name System export.
        /// @return Null if the module or any required export was missing.
        template <typename Symbol>
        Symbol Bind(const char* name)
        {
            auto value = available ? module->FindFunction<Symbol>(name) : nullptr;
            available = value != nullptr;
            return value;
        }

        /// @return Whether all requested exports resolved.
        bool IsAvailable() const noexcept
        {
            return available;
        }

    private:
        std::expected<runner::platform::SharedLibrary, std::string> module; ///< Lifetime of the function table.
        bool available;                                                     ///< Preserves the first failure.
    };
}
