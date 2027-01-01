#pragma once
#include "input/RadialSelection.h"
#include <array>
#include <algorithm>
#include <cstdint>
#include <span>
#include <cmath>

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

// A load may return to the same player and world. Also watch frame stalls and
// the transition from non-game menus into play, including on the very first load.
struct Transition
{
    uint64_t previous{}, until{};
    bool playable = false, firstPlay = true;
    bool ready(uint64_t now, bool active, bool loading, bool newSession, bool playing = false)
    {
        const bool stalled = previous && now > previous + 550;
        previous = now;
        if (newSession)
            firstPlay = true;
        if (loading || newSession || stalled)
            until = std::max<uint64_t>(until, now + 2400);
        // Initial streaming can continue for several seconds after the last legacy fade.
        if (playing && firstPlay && !loading)
        {
            until = std::max<uint64_t>(until, now + 9500);
            firstPlay = false;
        }
        if (active && !playable && until < now + 280)
            until = now + 280;
        playable = active && !loading;
        return playable && now >= until;
    }
};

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
void requestClick(unsigned device, unsigned side, Edge edge);
struct Input
{
    Sample sample{};
    uint64_t time{};
    unsigned device{};
};
void start();
bool pop(Input &);
void tick(unsigned short &buttons);
bool open();
} // namespace twin
