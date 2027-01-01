#pragma once
#include "core/AtomicFile.h"
#include "twin/Slots.h"
#include "wheels/WheelStorage.h"
#include <fstream>
#include <iterator>

namespace twin
{
// The game reports a character GUID only after some loads. Reloading after a death can make one
// appear halfway through a session, so it must never decide which character is playing.
// Name plus seed is there from the first load. The GUID is a second way to find the same slots.
struct Owner
{
    std::string id, guid;
};
inline Owner owner(const std::string &player, const std::string &guid, bool byName)
{
    if (byName)
        return {std::string(wheelstorage::IdentityBase(player)), {}};
    // Without a seed the name placeholder is shared by unrelated characters.
    if (wheelstorage::IdentityBase(player) == player && !guid.empty())
        return {guid, {}};
    return {player, guid};
}

enum class Stored { Missing, Loaded, Invalid };
struct Store
{
    std::filesystem::path folder;
    std::filesystem::path file(const std::string &id) const
    {
        return folder / (wheelstorage::SafeName(id) + ".slots");
    }
    Stored read(const std::string &id, Slots &slots) const
    {
        std::error_code ec;
        if (id.empty() || (!std::filesystem::exists(file(id), ec) && !ec))
            return Stored::Missing;
        std::ifstream input(file(id));
        return !ec && input && parse(input, id, slots) ? Stored::Loaded : Stored::Invalid;
    }
    Stored load(const Owner &who, Slots &slots) const
    {
        const auto found = read(who.id, slots);
        return found == Stored::Missing ? read(who.guid, slots) : found;
    }
    // The GUID copy finds the slots again if the seed ever changes. Its failure is harmless.
    bool save(const Owner &who, const Slots &slots) const
    {
        if (!atomicfile::Write(file(who.id), serialize(slots, who.id)))
            return false;
        if (!who.guid.empty())
        {
            // 1.0.0 could start a separate layout under the GUID. Keep the first one we replace.
            Slots old{};
            std::error_code ec;
            if (read(who.guid, old) != Stored::Missing && old != slots)
                std::filesystem::copy_file(file(who.guid), file(who.guid).replace_extension(".slots-old"),
                                           std::filesystem::copy_options::skip_existing, ec);
            atomicfile::Write(file(who.guid), serialize(slots, who.guid));
        }
        return true;
    }
};
} // namespace twin
