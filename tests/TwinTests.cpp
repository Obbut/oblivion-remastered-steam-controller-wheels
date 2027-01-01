#include "twin/Cursor.h"
#include "twin/Slots.h"
#include "twin/Store.h"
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
        expect(g.feed(sample) < 0 && g.pressed && g.edge == Edge::Press);
        for (int tick = 0; tick < 300; tick++)
            expect(g.feed(sample) < 0 && g.side == side);
        sample[side].click = false;
        expect(g.feed(sample) == n && g.side == side && g.slot == key && g.edge == Edge::Release);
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
    expect(g.feed(sample) < 0 && g.side == 1 && g.slot == 0);
    expect(g.feed(sample) < 0 && !g.pressed);
    expect(g.feed({}) < 0);
    sample[1].click = false;
    g.feed(sample);
    g.cancel();
    sample[1].click = true;
    expect(g.feed(sample) < 0 && g.side == -1);
    for (int side = 0; side < 2; ++side)
    {
        g = {};
        sample = {};
        const int other = 1 - side;
        sample[side] = {22000, 0, true, false, 6000};
        expect(g.feed(sample, 4000) == -1 && g.pressed);
        sample[side] = {0, 22000, true, false, 1000};
        expect(g.feed(sample, 4000) == side * 8 + 2 && g.slot == 0 && !g.pressed);
        sample[side].pressure = 5500;
        sample[other] = {-22000, 0, true, false, 5000};
        expect(g.feed(sample, 4000) == -1 && g.side == side && g.pressed);
        sample[side] = {};
        expect(g.feed(sample, 4000) == side * 8 && g.side == other && g.slot == 6 && g.edge == Edge::Release);
        sample[other].pressure = 500;
        expect(g.feed(sample, 4000) < 0 && !g.pressed);
        sample[other].pressure = 5100;
        expect(g.feed(sample, 4000) < 0 && g.pressed);
        expect(g.feed({}, 4000) == other * 8 + 6);
        std::array<unsigned char, 64> command{};
        command.fill(0xff);
        expect(makeClick(command, side, Edge::Press));
        expect(command[0] == 0x82 && command[1] == side && command[2] == 2);
        for (size_t j = 3; j < command.size(); ++j)
            expect(command[j] == 0);
        expect(makeClick(command, side, Edge::Release) && command[3] == 253);
        expect(!makeClick(command, 2, Edge::Press));
        expect(!makeClick(std::span(command).first(3), side, Edge::Press));

        // Physical stick presses never act as pad presses, even during or after a glide.
        r.fill(0);
        r[0] = 0x42;
        r[2] = 0x20;
        r[3] = 0x80;
        r[side == 0 ? 5 : 4] = side == 0 ? 2 : 32;
        r[21 + 6 * side] = 0x70;
        expect(decode(r, sample) && sample[side].down && !sample[side].click);
        g = {};
        for (unsigned pressure : {0u, 262u, 841u, 3999u, 4000u, 6904u, 7754u, 14068u, 23444u, 3990u, 2201u, 1u, 4000u})
        {
            r[22 + 6 * side] = static_cast<unsigned char>(pressure);
            r[23 + 6 * side] = static_cast<unsigned char>(pressure >> 8);
            expect(decode(r, sample) && sample[side].pressure == pressure);
            int expected = (pressure == 1 && g.pressed) ? side * 8 : -1;
            expect(g.feed(sample, 4000) == expected);
        }
        expect(g.feed({}, 4000) == side * 8);
        expect(g.feed(sample, 4000) == -1);
        expect(g.feed({},4000)==side*8 && g.side==-1 && g.edge==Edge::Release);
        sample[side].click = true;
        expect(g.feed(sample, 5000) == -1);
        expect(g.feed(sample, 0) == -1);
        expect(g.feed({}) == side*8);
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
            expect(g.feed(sample) == -1);
            expect(g.feed({}) == side*8+2);
        }
    }
    g = {};
    sample = {};
    Cursor cursor;
    for (int degree=0; degree<360; ++degree)
    {
        const double a = degree * std::numbers::pi / 180.;
        sample[0]={short(19000*std::sin(a)),short(19000*std::cos(a)),true,false};
        expect(g.feed(sample)<0 && g.slot>=0);
        cursor.update(g, .008, degree==0);
    }
    sample[0]={0,0,true,false};
    expect(g.feed(sample)<0 && g.slot<0);
    cursor.update(g,.2,false);
    expect(cursor.capture.value<.01);
    sample[0]={22000,0,true,false,4000};
    expect(g.feed(sample,4000)<0 && g.slot==2);
    sample[0]={0,22000,true,false,3000};
    expect(g.feed(sample,4000)<0 && g.slot==2);
    expect(g.feed({},4000)==2);
    expect(fadeEvent("OnFadeToBlackBeginEventReceived") == FadeEvent::Block);
    expect(fadeEvent("OnFadeToBlackEndEventReceived") == FadeEvent::Block);
    expect(fadeEvent("ReloadSaveAfterFadeToBlack") == FadeEvent::Block);
    expect(fadeEvent("QuickLoadSaveAfterFadeToBlack") == FadeEvent::Block);
    expect(fadeEvent("OnFadeToGameBeginEventReceived") == FadeEvent::Block);
    expect(fadeEvent("OnFadeToGameEndEventReceived") == FadeEvent::Resume);
    expect(fadeEvent("OnFadeToGameAnimationOver") == FadeEvent::Resume);
    expect(fadeEvent("Other") == FadeEvent::Unrelated);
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
    // Moving is atomic, including when a scroll is selected from a different list.
    Slots moved{};
    expect(!assigned(moved, 0));
    moved = change(moved, 0, {101, true});
    moved = change(moved, 5, {202, false});
    expect(assigned(moved, 101) && assigned(moved, 202));
    moved = change(moved, 5, {101, true});
    expect(moved[0] == Slot{} && moved[5].id == 101 && !assigned(moved, 202));
    moved = change(moved, 15, {101, true});
    expect(moved[5] == Slot{} && moved[15].id == 101 && assigned(moved, 101));
    moved = change(moved, 4, {101, false});
    expect(moved[15] == Slot{} && moved[4].id == 101);
    expect(change(moved, 4, {101, true}) == Slots{});
    moved[7] = moved[12] = {101, true};
    moved[13] = {203, false};
    std::istringstream legacy(serialize(moved, "character"));
    expect(parse(legacy, "character", loaded));
    expect(loaded[4].id == 101 && loaded[7] == Slot{} && loaded[12] == Slot{} && loaded[13].id == 203);
    expect(!assigned(change(loaded, 4, {}), 101));
    expect(markerChange(loaded, 101, false) == MarkerChange::Show);
    expect(markerChange(loaded, 101, true) == MarkerChange::Keep);
    expect(markerChange(loaded, 202, true) == MarkerChange::Hide);
    expect(markerChange(loaded, 0, true) == MarkerChange::Hide);
    expect(markerChange(loaded, 202, false) == MarkerChange::Keep);
    expect(markerChange(change(loaded, 4, {}), 101, true) == MarkerChange::Hide);
    expect(markerChange(change(loaded, 15, {101, true}), 101, true) == MarkerChange::Keep);

    // Reloading after a death made the game report a GUID mid-session. 1.0.0 then opened an empty layout.
    {
        const std::string name = "UI_UserInputText_13_416_0 #6B37C721", guid = "9B5815B3-4E5B18C9-BAB0ABBF-A5DEE43B";
        const Store store{std::filesystem::temp_directory_path() /
                          ("twin-wheels-test-" + std::to_string(GetCurrentProcessId()))};
        std::filesystem::create_directories(store.folder);
        const auto before = owner(name, "", false), after = owner(name, guid, false);
        expect(before.id == after.id && after.guid == guid);
        expect(store.load(before, loaded) == Stored::Missing);
        expect(atomicfile::Write(store.file(name), serialize(slots, name)));
        for (const auto &who : {before, after, before})
        {
            loaded = {};
            expect(store.load(who, loaded) == Stored::Loaded && loaded == slots);
        }
        // A player who reassigned one slot after the 1.0.0 bug still gets the full layout back.
        const auto stray = change({}, 3, {777, true});
        expect(atomicfile::Write(store.file(guid), serialize(stray, guid)));
        expect(store.load(after, loaded) == Stored::Loaded && loaded == slots);
        const auto edited = change(slots, 2, {888, false});
        expect(store.save(after, edited));
        expect(store.load(before, loaded) == Stored::Loaded && loaded == edited);
        std::ifstream kept(store.file(guid).replace_extension(".slots-old"));
        expect(parse(kept, guid, loaded) && loaded == stray);
        kept.close();
        // A changed seed or a layout that only exists under the GUID is still found.
        expect(store.load(owner("UI_UserInputText_13_416_0 #00000001", guid, false), loaded) == Stored::Loaded &&
               loaded == edited);
        // Other characters stay separate. Damaged files are reported instead of replaced.
        expect(store.load(owner("UI_UserInputText_13_416_0 #00000002", "", false), loaded) == Stored::Missing);
        expect(atomicfile::Write(store.file(name), "damaged"));
        expect(store.load(after, loaded) == Stored::Invalid);
        expect(owner("UI_UserInputText_0_705_0", guid, false).id == guid);
        expect(owner(name, guid, true).id == "UI_UserInputText_13_416_0" && owner(name, guid, true).guid.empty());
        std::filesystem::remove_all(store.folder);
    }
    std::printf("Twin Wheels: %d checks passed\n", checks);
}
