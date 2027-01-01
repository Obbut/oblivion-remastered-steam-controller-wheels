#pragma once
#include "input/RadialSelection.h"
#include <array>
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

struct Gesture
{
    int side = -1, slot = -1;
    bool waitUp = false, pressed = false;
    void cancel()
    {
        side = slot = -1;
        waitUp = true;
        pressed = false;
    }
    // A native wheel has priority, including on the frame before its widget appears.
    bool yieldToGame(bool lb, bool assignmentButton, bool nativeWidget)
    {
        if (!lb && !assignmentButton && !nativeWidget)
            return false;
        if (side >= 0)
            cancel();
        return true;
    }
    // First contact owns the wheel. One click per contact, no action on release.
    int feed(const Sample &s, unsigned pressureThreshold = 0)
    {
        if (!s[0].down && !s[1].down)
        {
            *this = {};
            return -1;
        }
        if (waitUp)
            return -1;
        if (side < 0)
            side = s[0].down ? 0 : 1;
        const auto &p = s[side];
        if (!p.down)
        {
            cancel();
            return -1;
        }
        if (pressed)
            return -1;
        const double radius = std::hypot(p.x, p.y) / 32768.;
        if (radius < 0.20)
            slot = -1;
        else if (radius > 0.27)
        {
            double angle = radialselection::ClockwiseDegrees(p.x, p.y);
            if (slot < 0 || std::abs(std::remainder(angle - 45. * slot, 360.)) > 26.)
                slot = radialselection::KeyAt(p.x, p.y);
        }
        // Zero opts into the firmware click bit. Otherwise only the chosen pressure counts.
        if (pressureThreshold ? p.pressure < pressureThreshold : !p.click)
            return -1;
        pressed = true;
        if (slot < 0)
            return -1;
        return side * 8 + slot;
    }
};
// Triton output report 0x82, addressed to the same HID collection as the input.
// Left = 0, right = 1. Command 2 is a single click at the default gain.
inline bool makeClick(std::span<unsigned char> report, unsigned side)
{
    if (side > 1 || report.size() < 4)
        return false;
    for (auto &byte : report)
        byte = 0;
    report[0] = 0x82;
    report[1] = static_cast<unsigned char>(side);
    report[2] = 2;
    return true;
}
void requestClick(unsigned device, unsigned side);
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
