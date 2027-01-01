#pragma once
#include "twin/Touch.h"

namespace twin
{
// A critically damped spring with an exact time step. Real time keeps cursor response
// independent of frame rate and of the wheel's gameplay slowdown.
struct Spring
{
    double value{}, speed{};
    void step(double target, double dt, double rate)
    {
        const double offset = value - target, v = speed + rate * offset;
        const double decay = std::exp(-rate * dt);
        value = target + (offset + v * dt) * decay;
        speed = (speed - rate * v * dt) * decay;
    }
};
struct Cursor
{
    Spring x, y, capture, depth;
    void update(const Gesture &g, double dt, bool first)
    {
        const bool aimed = g.slot >= 0;
        double tx = g.x, ty = g.y;
        if (aimed)
        {
            double dx, dy;
            radialselection::KeyDirection(g.slot, dx, dy);
            // Retain a little thumb travel inside the selected ring.
            tx = dx + (tx - dx) * .075;
            ty = dy + (ty - dy) * .075;
        }
        if (first)
        {
            *this = {};
            x.value = tx;
            y.value = ty;
        }
        x.step(tx, dt, 85.);
        y.step(ty, dt, 85.);
        capture.step(aimed ? 1. : 0., dt, 58.);
        depth.step(g.pressed ? 1. : 0., dt, 85.);
    }
};
} // namespace twin
