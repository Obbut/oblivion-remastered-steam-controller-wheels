#include "twin/Touch.h"
#include "twin/Slots.h"
#include <cstdio>
#include <cstdlib>

void TwinTests()
{
    using namespace twin;
    int checks = 0;
    auto expect = [&](bool ok) {
        ++checks;
        if (!ok)
        {
            std::fprintf(stderr, "Twin test %d failed\n", checks);
            std::abort();
        }
    };
    Sample sample{};
    std::array<unsigned char, 54> r{};
    expect(!decode(r, sample));
    for (auto report : {0x42, 0x45, 0x47})
    {
        r.fill(0);
        r[0] = static_cast<unsigned char>(report);
        expect(!decode(std::span(r).first(13), sample));
        int offset = report == 0x47 ? 20 : 18;
        r[5] = 2;
        r[4] = 32;
        r[offset + 1] = 0x80;
        r[offset + 3] = 0x40;
        r[offset + 7] = 0x70;
        r[offset + 9] = 0xe0;
        r[offset + 4] = 0x94;
        r[offset + 5] = 0x5b;
        expect(decode(r, sample) && sample[0].down && sample[1].down);
        expect(!sample[0].click && !sample[1].click);
        expect(sample[0].pressure == 23444 && sample[0].x == -32768 && sample[0].y == 16384);
        expect(sample[1].x == 28672 && sample[1].y == -8192);
        r[4] |= 64;
        expect(decode(r, sample) && !sample[0].click && sample[1].click);
        r[5] |= 4;
        r[4] = 0;
        expect(decode(r, sample) && sample[0].click && !sample[1].down && !sample[1].click);
    }
    Gesture g;
    Slots slots{};
    for (int n = 0; n < 16; n++)
    {
        const int side = n / 8, key = n % 8;
        double x, y;
        radialselection::KeyDirection(key, x, y);
        sample = {};
        sample[side] = {short(x * 28000), short(y * 28000), true, false};
        expect(g.feed(sample) < 0 && g.slot == key && g.side == side);
        expect(g.feed({}) < 0 && g.side == -1);
        expect(g.feed(sample) < 0);
        sample[side].click = true;
        expect(g.feed(sample) == n);
        for (int tick = 0; tick < 300; tick++)
            expect(g.feed(sample) < 0 && g.side == side);
        sample[side].click = false;
        expect(g.feed(sample) < 0 && g.side == side && g.slot == key);
        expect(g.feed({}) < 0 && g.side == -1);
        slots = change(slots, n, {unsigned(300 + n), n % 2 == 1});
    }
    sample = {};
    sample[0].down = true;
    expect(g.feed(sample) < 0 && g.slot == -1);
    sample[0].click = true;
    expect(g.feed(sample) < 0);
    sample[0].x = 24000;
    expect(g.feed(sample) < 0);
    g.feed({});
    sample[0].click = false;
    expect(g.feed(sample) < 0 && g.slot == 2);
    sample[1] = {0, 20000, true, true};
    expect(g.feed(sample) < 0 && g.side == 0);
    sample[0] = {};
    expect(g.feed(sample) < 0 && g.side == -1);
    expect(g.feed(sample) < 0);
    g.feed({});
    sample[1].click = false;
    g.feed(sample);
    g.cancel();
    sample[1].click = true;
    expect(g.feed(sample) < 0 && g.side == -1);
    for (int side = 0; side < 2; ++side)
    {
        ClickRelay relay;
        g = {};
        sample = {};
        sample[side] = {0, 27000, true, false, side == 0 ? 7754u : 6904u};
        relay.track(sample, 1000);
        int fired = g.feed(sample);
        expect(fired == -1);
        expect(!relay.consume(1 - side, sample, 1000, g, fired));
        sample[side].stickClick = true;
        expect(!relay.consume(side, sample, 1000, g, fired) && fired == -1);
        sample[side].stickClick = false;
        expect(relay.consume(side, sample, 1000, g, fired) && fired == side * 8);
        sample[side].click = true;
        fired = g.feed(sample);
        expect(fired == -1);
        expect(relay.consume(side, sample, 1001, g, fired) && fired == -1);
        g.feed({});
        fired = g.feed(sample);
        expect(fired == side * 8);
        expect(relay.consume(side, sample, 1002, g, fired) && fired == side * 8);
        g.feed({});
        fired = -1;
        expect(relay.consume(side, {}, 1050, g, fired) && fired == -1);
        expect(!relay.consume(side, {}, 1081, g, fired));
    }
    for (int native = 0; native < 3; ++native)
    {
        for (int side = 0; side < 2; ++side)
        {
            sample = {};
            sample[side] = {22000, 0, true, false};
            g = {};
            expect(g.feed(sample) == -1 && g.side == side);
            expect(g.yieldToGame(native == 0, native == 1, native == 2));
            sample[side].click = true;
            expect(g.feed(sample) == -1 && g.side == -1);
            expect(!g.yieldToGame(false, false, false));
            expect(g.feed(sample) == -1 && g.side == -1);
            g.feed({});
            expect(g.feed(sample) == side * 8 + 2);
        }
    }
    auto text = serialize(slots, "character");
    Slots loaded{};
    std::istringstream correct(text), wrong(text), shortFile(text.substr(0, 40)), bad(text + "I 00000001\n");
    expect(!parse(wrong, "other", loaded) && loaded == Slots{});
    expect(!parse(shortFile, "character", loaded) && loaded == Slots{});
    expect(!parse(bad, "character", loaded) && loaded == Slots{});
    expect(parse(correct, "character", loaded) && loaded == slots);
    expect(change(slots, 15, slots[15])[15] == Slot{});
    expect(change(slots, 8, {})[8] == Slot{});
    expect(change(slots, 0, {789, true})[0] == Slot{789, true});
    std::printf("Twin Wheels: %d checks passed\n", checks);
}
