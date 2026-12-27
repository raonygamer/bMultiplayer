#include <multiplayer/protocol/Admission.hpp>

#include <algorithm>

namespace multiplayer::protocol
{
    namespace
    {
        constexpr std::size_t MaxMods = 256;      ///< Also bounded by bFoundry's TCP frame limit.
        constexpr std::uint32_t FieldLimit = 128; ///< Per manifest string.

        /// @param field Text received before lobby admission.
        /// @return Whether safe to show as one plain label.
        bool Label(std::string_view field)
        {
            return !field.empty() && std::ranges::all_of(field, [](unsigned char c)
            {
                return c >= 32 && c < 127;
            });
        }

        /// @param reader Bounded packet input.
        /// @param package Manifest fields in wire order.
        /// @return False for malformed or missing identity fields.
        bool ReadPackage(foundry::network::Packet::Reader& reader, Package& package)
        {
            return reader.Read(package.UUID, 36) && Label(package.UUID) && reader.Read(package.ID, FieldLimit) && Label(package.ID) &&
                   reader.Read(package.Namespace, FieldLimit) && foundry::Identifier::IsName(package.Namespace) &&
                   reader.Read(package.Version, FieldLimit) && Label(package.Version) && reader.Read(package.API) && package.API;
        }

        /// @param writer Bounded TCP output.
        /// @param package Loaded package.
        /// @return Whether the complete package fits.
        bool WritePackage(foundry::network::Packet::Writer& writer, const Package& package)
        {
            return writer.Write(package.UUID, 36) && writer.Write(package.ID, FieldLimit) && writer.Write(package.Namespace, FieldLimit) &&
                   writer.Write(package.Version, FieldLimit) && writer.Write(package.API);
        }
    }

    JoinError Compatibility::Compare(const Compatibility& other, std::string& detail) const
    {
        detail.clear();
        if (Protocol != other.Protocol)
            return JoinError::Protocol;
        if (Image != other.Image)
            return JoinError::Revision;
        if (Runner != other.Runner)
            detail = "bRunner";
        else if (Kernel != other.Kernel)
            detail = "bKRNL";
        else if (JIT != other.JIT)
            detail = "bJIT";
        else if (Runtime != other.Runtime)
            detail = "bFoundry";
        else
        {
            const auto [local, remote] = std::ranges::mismatch(Mods, other.Mods);
            if (local == Mods.end() && remote == other.Mods.end())
                return JoinError::None;
            if (local == Mods.end() || (remote != other.Mods.end() && remote->UUID < local->UUID))
                detail = remote->ID + " MISSING LOCALLY";
            else if (remote == other.Mods.end() || local->UUID < remote->UUID)
                detail = local->ID + " MISSING ON PEER";
            else
                detail = local->ID + " " + local->Version + " / " + remote->Version;
            return JoinError::Mods;
        }
        return JoinError::Runtime;
    }

    bool Compatibility::ReadPayload(Reader& reader)
    {
        std::uint16_t count = 0;
        if (!reader.Read(Protocol) || !reader.Read(Image, 40) || Image.size() != 40 ||
            !reader.Read(Runner, FieldLimit) || !reader.Read(JIT, FieldLimit) || !reader.Read(Kernel, FieldLimit) ||
            !ReadPackage(reader, Runtime) || !reader.Read(count) || !count || count > MaxMods)
            return false;
        Mods.resize(count);
        for (std::size_t i = 0; i < count; ++i)
            if (!ReadPackage(reader, Mods[i]) || (i && Mods[i - 1].UUID >= Mods[i].UUID))
                return false;
        return true;
    }

    bool Compatibility::WritePayload(Writer& writer) const
    {
        if (Mods.empty() || Mods.size() > MaxMods || Image.size() != 40 ||
            !writer.Write(Protocol) || !writer.Write(Image, 40) ||
            !writer.Write(Runner, FieldLimit) || !writer.Write(JIT, FieldLimit) || !writer.Write(Kernel, FieldLimit) ||
            !WritePackage(writer, Runtime) || !writer.Write(static_cast<std::uint16_t>(Mods.size())))
            return false;
        for (const auto& package : Mods)
            if (!WritePackage(writer, package))
                return false;
        return true;
    }

    bool Enter::ReadPayload(Reader& reader)
    {
        for (auto& word : Resume)
            if (!reader.Read(word))
                return false;
        return true;
    }

    bool Enter::WritePayload(Writer& writer) const
    {
        for (const auto word : Resume)
            if (!writer.Write(word))
                return false;
        return true;
    }

    bool Assignment::ReadPayload(Reader& reader)
    {
        if (!reader.Read(Server) || !Server || !reader.Read(Participant) || !reader.Read(Slot) || !reader.Read(Dedicated))
            return false;
        for (auto& word : Resume)
            if (!reader.Read(word))
                return false;
        if (!Participant)
            return Slot == Unassigned && Resume == ResumeKey{};
        return Slot > 0 && Slot < PlayerLimit + unsigned(Dedicated) && Participant != Server && Resume != ResumeKey{};
    }

    bool Assignment::WritePayload(Writer& writer) const
    {
        if (!writer.Write(Server) || !writer.Write(Participant) || !writer.Write(Slot) || !writer.Write(Dedicated))
            return false;
        for (const auto word : Resume)
            if (!writer.Write(word))
                return false;
        return true;
    }

    bool Removal::Valid() const noexcept
    {
        return Reason == JoinError::Duplicate || Reason == JoinError::Kicked || Reason == JoinError::Banned;
    }

    bool Removal::ReadPayload(Reader& reader)
    {
        return reader.Read(Reason) && Valid();
    }

    bool Removal::WritePayload(Writer& writer) const
    {
        return Valid() && writer.Write(Reason);
    }

    bool Listing::ReadPayload(Reader& reader)
    {
        return reader.Read(Server) && Server && reader.Read(Image, 40) && Image.size() == 40 && reader.Read(Title, 63) && !Title.empty() && reader.Read(Full);
    }

    bool Listing::WritePayload(Writer& writer) const
    {
        return writer.Write(Server) && writer.Write(Image, 40) && writer.Write(Title, 63) && writer.Write(Full);
    }
}
