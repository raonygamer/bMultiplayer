#include <multiplayer/session/Validation.hpp>

#include <foundry/Runner.hpp>
#include <foundry/Runtime.hpp>
#include <foundry/mods/ModManager.hpp>

#include <algorithm>

namespace multiplayer::session
{
    namespace
    {
        /// @param manifest Running installation from the loader.
        /// @return Platform-independent identity sent during admission.
        protocol::Package Describe(const foundry::mods::Manifest& manifest)
        {
            return { manifest.UUID, manifest.ID, manifest.Namespace, manifest.VersionText, manifest.APIVersion };
        }
    }

    Validation::Validation(std::string_view image)
    {
        const auto& launch = foundry::GetRunner().Startup;
        current.Image = image;
        current.Runner = launch.RunnerVersion;
        current.JIT = launch.JITVersion;
        current.Kernel = launch.KernelVersion;
    }

    const protocol::Compatibility* Validation::Refresh()
    {
        auto& manager = foundry::GetRuntime().GetMods();
        const auto next = manager.GetRevision();
        if (!current.Mods.empty() && revision == next)
            return nullptr;
        revision = next;
        std::vector<protocol::Package> active;
        for (const auto* manifest : manager.GetLoadedManifests())
            active.push_back(Describe(*manifest));
        std::ranges::sort(active, {}, &protocol::Package::UUID);
        if (active == current.Mods)
            return nullptr;
        current.Runtime = Describe(manager.GetRuntimeManifest());
        current.Mods = std::move(active);
        return &current;
    }
}
