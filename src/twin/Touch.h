#pragma once
#include "input/RadialSelection.h"
#include <array>
#include <algorithm>
#include <cstdint>
#include <span>
#include <cmath>
#include <string_view>

namespace twin
{
struct Pad
{
    short x{}, y{};
    bool down{}, click{};
    unsigned pressure{};
};
using Sample = std::array<Pad, 2>;

// Valve Triton reports. See SDL_hidapi_steam_triton.c and steam/controller_structs.h.
// Timestamped firmware inserts a two-byte sample time before the pad records.
inline bool decode(std::span<const unsigned char> r, Sample &out)
{
    if (r.empty() || (r[0] != 0x42 && r[0] != 0x45 && r[0] != 0x47))
        return false;
    size_t off = r[0] == 0x47 ? 20 : 18;
    if (r.size() < off + 12)
        return false;
    auto word = [&](size_t i) { return static_cast<short>(r[i] | (r[i + 1] << 8)); };
    out[0] = {
        word(off),       word(off + 2), bool(r[5] & 2), bool(r[5] & 4), static_cast<unsigned short>(word(off + 4))};
    out[1] = {
        word(off + 6),  word(off + 8), bool(r[4] & 32), bool(r[4] & 64), static_cast<unsigned short>(word(off + 10))};
    return true;
}

// Steam Deck state report (type 9, interface 2). See SteamDeckStatePacket_t in SDL's steam/controller_structs.h.
// Windows and Wine put a zero report ID in front.
inline bool decodeDeck(std::span<const unsigned char> r, Sample &out)
{
    if (r.size() < 61 || r[0] != 0 || r[1] != 1 || r[2] != 0 || r[3] != 9)
        return false;
    r = r.subspan(1);
    auto word = [&](size_t i) { return static_cast<unsigned short>(r[i] | (r[i + 1] << 8)); };
    const unsigned buttons = word(8) | word(10) << 16;
    for (unsigned side = 0; side < 2; ++side)
        out[side] = {static_cast<short>(word(16 + 4 * side)), static_cast<short>(word(18 + 4 * side)),
                     bool(buttons & 0x80000u << side), bool(buttons & 0x20000u << side), word(56 + 2 * side)};
    return true;
}

// Steam tells Proton to hide the Deck's controller from games, so the plugin finds it in Linux's own device list.
// Interface 2 carries the trackpads. Interfaces 0 and 1 are the Deck's keyboard and mouse.
inline bool isDeckNode(std::string_view uevent)
{
    const auto has = [&](std::string_view line) {
        const auto at = uevent.find(line);
        return at != uevent.npos && (at + line.size() == uevent.size() || uevent[at + line.size()] == '\n');
    };
    const auto phys = uevent.find("HID_PHYS=");
    return has("HID_ID=0003:000028DE:00001205") && phys != uevent.npos &&
           uevent.substr(phys, uevent.find('\n', phys) - phys).ends_with("/input2");
}

// Raw position remains continuous. Only a settled target can capture a click.
struct Pointer
{
    double x{}, y{};
    int slot = -1;
    void track(const Pad &p)
    {
        const double r = std::hypot(p.x, p.y);
        const double reach = std::min(r / 24576., 1.10);
        x = r ? p.x * reach / r : 0.;
        y = r ? p.y * reach / r : 0.;
        if (reach < .36)
            slot = -1;
        else if (reach >= .42 || slot >= 0)
        {
            const double degrees = radialselection::ClockwiseDegrees(p.x, p.y);
            // Adjacent sectors overlap slightly so a thumb resting on a seam never flickers.
            if (slot < 0 || std::abs(std::remainder(degrees - slot * 45., 360.)) > 24.)
                slot = radialselection::KeyAt(p.x, p.y);
        }
    }
};

enum class Edge { None, Press, Release };
struct Gesture : Pointer
{
    int side = -1;
    bool waitUp = false, pressed = false, awaitRelease = false;
    Edge edge{};
    void cancel()
    {
        *this = {};
        waitUp = true;
    }
    bool yieldToGame(bool lb, bool assignmentButton, bool nativeWidget)
    {
        if (!lb && !assignmentButton && !nativeWidget)
            return false;
        if (side >= 0)
            cancel();
        return true;
    }
    // Capture on pressure down. A contact can release its click and lift in the same HID report.
    int feed(const Sample &s, unsigned pressureThreshold = 0)
    {
        edge = Edge::None;
        if (side < 0)
        {
            if (!s[0].down && !s[1].down)
                *this = {};
            else if (!waitUp)
                side = s[0].down ? 0 : 1;
            if (side < 0)
                return -1;
        }
        const auto &p = s[side];
        const auto held = [pressureThreshold](const Pad &pad) {
            return pressureThreshold ? pad.pressure > pressureThreshold * 55 / 100 : pad.click;
        };
        if (!pressed && p.down)
        {
            track(p);
            if (awaitRelease)
            {
                awaitRelease = held(p);
                return -1;
            }
            if (pressureThreshold ? p.pressure >= pressureThreshold : p.click)
            {
                pressed = true;
                edge = Edge::Press;
            }
            return -1;
        }
        if (p.down && held(p))
            return -1;
        // Commit the captured slot before updating the pointer or switching owners.
        const int result = pressed && slot >= 0 ? side * 8 + slot : -1;
        if (pressed)
            edge = Edge::Release;
        pressed = false;
        if (!p.down)
        {
            const int other = 1 - side;
            side = s[other].down ? other : -1;
            slot = -1;
            // A squeeze that began on an inactive pad cannot trigger a new action.
            awaitRelease = side >= 0 && held(s[side]);
        }
        if (side >= 0)
            track(s[side]);
        return result;
    }
};

// Black is still a transition. Resume only once the fade back to gameplay ends.
enum class FadeEvent { Unrelated, Block, Resume };
inline FadeEvent fadeEvent(std::string_view name)
{
    if (name == "OnFadeToBlackBeginEventReceived" || name == "OnFadeToBlackEndEventReceived" ||
        name == "QuickLoadSaveAfterFadeToBlack" || name == "ReloadSaveAfterFadeToBlack" ||
        name == "OnFadeToGameBeginEventReceived")
        return FadeEvent::Block;
    if (name == "OnFadeToGameEndEventReceived" || name == "OnFadeToGameAnimationOver")
        return FadeEvent::Resume;
    return FadeEvent::Unrelated;
}

// Triton output report 0x82, addressed to the same HID collection as the input.
// Left = 0, right = 1. Command 2 is a single click at the default gain.
inline bool makeClick(std::span<unsigned char> report, unsigned side, Edge edge)
{
    if (edge == Edge::None || side > 1 || report.size() < 4)
        return false;
    for (auto &byte : report)
        byte = 0;
    report[0] = 0x82;
    report[1] = static_cast<unsigned char>(side);
    report[2] = 2;
    report[3] = static_cast<unsigned char>(edge == Edge::Release ? -3 : 0);
    return true;
}
// Steam Deck feature report 0xEA, one click on one pad (1 left, 2 right) with the gain in the fourth byte.
inline bool makeDeckClick(std::span<unsigned char> report, unsigned side, Edge edge)
{
    if (edge == Edge::None || side > 1 || report.size() < 65)
        return false;
    for (auto &byte : report)
        byte = 0;
    report[1] = 0xea;
    report[2] = 19;
    report[3] = static_cast<unsigned char>(side + 1);
    report[4] = 2;
    report[6] = static_cast<unsigned char>(edge == Edge::Release ? -3 : 0);
    return true;
}
void requestClick(unsigned device, unsigned side, Edge edge);
struct Input
{
    Sample sample{};
    uint64_t time{};
    unsigned device{};
    bool deck{};
};
void start();
bool pop(Input &);
void tick(unsigned short &buttons);
bool open();
} // namespace twin
