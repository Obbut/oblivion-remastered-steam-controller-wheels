#pragma once
#include <array>
#include <cstdint>
#include <sstream>
#include <string>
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
    slots = candidate;
    return true;
}
inline Slots change(Slots slots, int index, Slot chosen)
{
    auto &slot = slots.at(index);
    slot = (slot == chosen) ? Slot{} : chosen;
    return slots;
}
} // namespace twin
