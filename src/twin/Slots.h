#pragma once
#include <array>
#include <cstdint>
#include <sstream>
#include <string>
#include <string_view>
#include <iomanip>

namespace twin
{
struct Slot
{
    std::uint32_t id{};
    bool magic{};
    bool operator==(const Slot &) const = default;
};
using Slots = std::array<Slot, 16>;
// The same scroll can be reached from both lists. A form ID identifies the
// assignment independently of the list and the pad used to make it.
inline bool assigned(const Slots &slots, std::uint32_t id)
{
    if (!id)
        return false;
    for (auto s : slots)
        if (s.id == id)
            return true;
    return false;
}

// Call only for non-native marks. A recycled row can still have our old paint.
enum class MarkerChange { Keep, Show, Hide };
inline MarkerChange markerChange(const Slots &slots, std::uint32_t id, bool painted)
{
    const bool want = assigned(slots, id);
    if (painted == want)
        return MarkerChange::Keep;
    return want ? MarkerChange::Show : MarkerChange::Hide;
}
inline std::string serialize(const Slots &slots, const std::string &character)
{
    std::ostringstream stream;
    stream << "TwinWheels 1 " << character << '\n';
    for (auto s : slots)
        stream << (s.magic ? 'M' : 'I') << ' ' << std::hex << std::setw(8) << std::setfill('0') << s.id << '\n';
    return stream.str();
}
inline bool parse(std::istream &stream, const std::string &character, Slots &slots)
{
    std::string line;
    if (!std::getline(stream, line) || line != "TwinWheels 1 " + character)
        return false;
    Slots candidate{};
    for (auto &slot : candidate)
    {
        if (!std::getline(stream, line) || line.size() != 10 || line[1] != ' ' || (line[0] != 'M' && line[0] != 'I') ||
            line.find_first_not_of("0123456789abcdefABCDEF", 2) != line.npos)
            return false;
        slot.magic = line[0] == 'M';
        std::istringstream input(line.substr(2));
        if (!(input >> std::hex >> slot.id))
            return false;
    }
    if (std::getline(stream, line) || !stream.eof())
        return false;
    // Older builds allowed duplicates. Keep the first slot in memory and leave
    // the original file alone until the player next changes an assignment.
    for (size_t i = 0; i < candidate.size(); ++i)
        for (size_t j = 0; j < i; ++j)
            if (candidate[i].id == candidate[j].id)
                candidate[i] = {};
    slots = candidate;
    return true;
}
// The layout inside a save belongs to that save, whatever character name it was written under.
inline bool parse(const std::string &text, Slots &slots)
{
    constexpr std::string_view head = "TwinWheels 1 ";
    if (!text.starts_with(head))
        return false;
    std::istringstream stream(text);
    return parse(stream, text.substr(head.size(), text.find('\n') - head.size()), slots);
}
inline Slots change(Slots slots, int index, Slot chosen)
{
    auto &slot = slots.at(index);
    const bool clear = !chosen.id || slot.id == chosen.id;
    if (chosen.id)
        for (auto &old : slots)
            if (old.id == chosen.id)
                old = {};
    slot = clear ? Slot{} : chosen;
    return slots;
}
} // namespace twin
