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
    bool stickClick{};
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
        word(off),       word(off + 2), bool(r[5] & 2), bool(r[5] & 4), static_cast<unsigned short>(word(off + 4)),
        bool(r[3] & 128)};
    out[1] = {
        word(off + 6),  word(off + 8), bool(r[4] & 32), bool(r[4] & 64), static_cast<unsigned short>(word(off + 10)),
        bool(r[2] & 32)};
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
    int feed(const Sample &s)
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
        if (!p.click)
            return -1;
        pressed = true;
        if (slot < 0)
            return -1;
        return side * 8 + slot;
    }
};
// Only borrow L3/R3 for pad presses while the corresponding physical stick is up.
// A Steam packet may trail the release. Consume that edge but never use it to fire after lift.
struct ClickRelay
{
    std::array<std::uint64_t, 2> touched{};
    void track(const Sample &sample, std::uint64_t now)
    {
        for (int i = 0; i < 2; ++i)
            if (sample[i].down)
                touched[i] = now;
    }
    bool consume(int side, const Sample &sample, std::uint64_t now, Gesture &gesture, int &fired) const
    {
        if (sample[side].stickClick || !touched[side] || now - touched[side] >= 80)
            return false;
        if (gesture.side == side && !gesture.pressed && sample[side].down && fired < 0)
        {
            auto clicked = sample;
            clicked[side].click = true;
            fired = gesture.feed(clicked);
        }
        return true;
    }
};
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
