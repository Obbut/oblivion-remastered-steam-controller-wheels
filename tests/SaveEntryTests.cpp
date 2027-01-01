#include "engine/TextMap.h"
#include "twin/Slots.h"
#include "twin/Store.h"
#include "twin/Touch.h"
#include <cstdio>
#include <cstdlib>
#include <string>

// The engine-free half of savegame storage and Steam Deck input.
void SaveEntryTests()
{
    using namespace twin;
    int checks = 0;
    auto expect = [&](bool ok) {
        ++checks;
        if (!ok)
        {
            std::fprintf(stderr, "Save entry test %d failed\n", checks);
            std::abort();
        }
    };
    int budget = -1;
    auto resize = [&](void *old, std::size_t bytes) -> void * {
        if (!bytes)
            return std::free(old), nullptr;
        if (budget == 0)
            return nullptr;
        if (budget > 0)
            --budget;
        return std::realloc(old, bytes);
    };
    auto name = [](int i) { return L"UI_UserInputText_" + std::to_wstring(i) + L"_416_0"; };
    auto empty = [] {
        textmap::Map m{};
        m.bitCapacity = 128;
        m.firstFree = -1;
        return m;
    };

    // The raw bytes of the game's own empty map, read from the running game on 2027-01-01.
    auto map = empty();
    expect(textmap::valid(map) && !textmap::find(map, L"TwinWheels:Slots"));
    // Keys and buckets from the running game with a character loaded, 16 buckets.
    for (auto [key, bucket] : {std::pair{L"UI_UserInputText_13_416_0", 4}, {L"UI_UserInputText_17_497_1", 1},
                               {L"UI_UserInputText_17_517_2", 4}, {L"UI_UserInputText_17_303_3", 0},
                               {L"UI_UserInputText_18_794_4", 10}})
        expect((textmap::hash(key) & 15) == static_cast<std::uint32_t>(bucket));
    expect(textmap::hash(L"ui_userinputtext") == textmap::hash(L"UI_USERINPUTTEXT"));

    // Grow past the inline allocation bits. Every key and text must survive each reallocation.
    for (int i = 0; i < 400; ++i)
    {
        auto *e = textmap::add(map, name(i), resize);
        expect(e != nullptr);
        std::memcpy(e->text, &i, sizeof(i));
        expect(textmap::valid(map));
    }
    for (int i = 0; i < 400; ++i)
    {
        auto *e = textmap::find(map, name(i));
        int text = -1;
        if (e)
            std::memcpy(&text, e->text, sizeof(text));
        expect(e && text == i);
    }
    expect(!textmap::find(map, name(400)));

    // The game can have rehashed into more buckets and freed entries in between.
    auto *buckets = static_cast<std::int32_t *>(std::malloc(64 * sizeof(std::int32_t)));
    std::fill_n(buckets, 64, -1);
    map.heapBuckets = buckets;
    map.bucketCount = 64;
    for (int i = 0; i < map.count; ++i)
    {
        auto &e = map.data[i];
        e.bucket = textmap::hash(textmap::key(e)) & 63;
        e.next = buckets[e.bucket];
        buckets[e.bucket] = i;
    }
    expect(textmap::valid(map));
    auto release = [&](int i) {
        auto &e = map.data[i];
        auto *link = &buckets[e.bucket];
        while (*link != i)
            link = &map.data[*link].next;
        *link = e.next;
        std::free(e.key);
        reinterpret_cast<textmap::FreeLink &>(e) = {-1, map.freeCount ? map.firstFree : -1};
        if (map.freeCount)
            reinterpret_cast<textmap::FreeLink &>(map.data[map.firstFree]).previous = i;
        map.firstFree = i;
        ++map.freeCount;
        map.bits()[i / 32] &= ~(1u << (i % 32));
    };
    release(7);
    release(300);
    expect(textmap::valid(map) && !textmap::find(map, name(7)));
    const int count = map.count;
    auto *ours = textmap::add(map, L"TwinWheels:Slots", resize);
    expect(ours == &map.data[300] && map.count == count && map.freeCount == 1 && textmap::valid(map));
    expect(textmap::add(map, name(7), resize) == &map.data[7] && map.freeCount == 0 && textmap::valid(map));
    expect(textmap::add(map, name(500), resize) == &map.data[count] && textmap::valid(map));

    // Running out of memory at any point leaves the map as it was.
    auto tiny = empty();
    for (budget = 0; budget < 2; ++budget)
    {
        const int allowed = budget;
        expect(!textmap::add(tiny, name(1), resize) && !tiny.count && textmap::valid(tiny));
        budget = allowed;
    }
    budget = -1;
    for (int i = 0; i < 128; ++i)
        textmap::add(tiny, name(i), resize);
    for (int allowed = 0; allowed < 3; ++allowed)
    {
        budget = allowed;
        if (!textmap::add(tiny, name(900), resize))
            expect(tiny.count == 128 && textmap::valid(tiny));
    }
    budget = -1;

    // Anything unlike the map we know is refused before a write.
    auto refused = [&](auto &&damage) {
        auto copy = map;
        auto element = map.data[3];
        damage(copy);
        const bool ok = !textmap::valid(copy);
        map.data[3] = element;
        return ok;
    };
    expect(refused([](auto &m) { m.data[3].bucket ^= 1; }));
    expect(refused([](auto &m) { m.data[3].next = 3; }));
    expect(refused([](auto &m) { m.data[3].next = 1 << 30; }));
    expect(refused([](auto &m) { m.data[3].keyCount = 0; }));
    expect(refused([](auto &m) { m.data[3].key = nullptr; }));
    expect(refused([](auto &m) { m.bucketCount = 48; }));
    expect(refused([](auto &m) { m.count = -1; }));
    expect(refused([](auto &m) { m.capacity = m.count - 1; }));
    expect(refused([](auto &m) { m.freeCount = 1; }));
    expect(textmap::valid(map));

    // What a loaded save carries always wins, whatever name or GUID the game reports.
    expect(origin(true, false, true) == Origin::Save && origin(true, false, false) == Origin::Save);
    expect(origin(true, true, true) == Origin::Memory);
    expect(origin(true, true, false) == Origin::File); // another character's leftover
    expect(origin(false, false, true) == Origin::File && origin(false, false, false) == Origin::File);
    Slots slots{}, loaded{};
    slots = change(slots, 0, {0xa97df, true});
    slots = change(slots, 13, {0x98496, false});
    expect(parse(serialize(slots, "UI_UserInputText_13_416_0 #6B37C721"), loaded) && loaded == slots);
    expect(parse(serialize(Slots{}, "anyone"), loaded) && loaded == Slots{});
    loaded = slots;
    expect(!parse(std::string("TwinWheels 2 x\n"), loaded) && !parse(std::string(), loaded) && loaded == slots);

    // Deck packet: header 01 00 09 40 behind Windows' zero report ID.
    std::array<unsigned char, 65> r{};
    Sample sample{};
    expect(!decodeDeck(r, sample));
    r[1] = 1, r[3] = 9, r[4] = 0x40;
    expect(decodeDeck(r, sample) && !sample[0].down && !sample[1].down);
    expect(!decodeDeck(std::span(r).first(60), sample));
    const auto put = [&](int at, int value) {
        r[1 + at] = static_cast<unsigned char>(value);
        r[2 + at] = static_cast<unsigned char>(value >> 8);
    };
    put(10, 0x08), put(16, -12000), put(18, 9000), put(56, 5200);
    expect(decodeDeck(r, sample) && sample[0].down && !sample[0].click && !sample[1].down);
    expect(sample[0].x == -12000 && sample[0].y == 9000 && sample[0].pressure == 5200);
    put(10, 0x10 | 0x04), put(20, 32767), put(22, -32768), put(58, 40000);
    expect(decodeDeck(r, sample) && !sample[0].down && sample[1].down && sample[1].click && !sample[0].click);
    expect(sample[1].x == 32767 && sample[1].y == -32768 && sample[1].pressure == 40000);
    put(10, 0x40), put(8, 0xffff);
    expect(decodeDeck(r, sample) && !sample[0].down && !sample[0].click && !sample[1].down && !sample[1].click);
    std::array<unsigned char, 65> command{};
    command.fill(0xff);
    expect(makeDeckClick(command, 0, Edge::Press) && command[0] == 0 && command[1] == 0xea && command[2] == 19);
    expect(command[3] == 1 && command[4] == 2 && command[5] == 0 && command[6] == 0 && command[64] == 0);
    expect(makeDeckClick(command, 1, Edge::Release) && command[3] == 2 && command[6] == 253);
    expect(!makeDeckClick(command, 2, Edge::Press) && !makeDeckClick(command, 0, Edge::None));
    // Linux's description of the Deck's controller. Only interface 2 has the trackpads.
    const std::string node = "DRIVER=hid-steam\nHID_ID=0003:000028DE:00001205\nHID_NAME=Valve Software Steam Deck Controller\n"
                             "HID_PHYS=usb-0000:04:00.4-3/input2\nHID_UNIQ=\nMODALIAS=hid:b0003g0103v000028DEp00001205\n";
    expect(isDeckNode(node));
    for (auto [from, to] : {std::pair{"/input2", "/input0"}, {"/input2", "/input1"}, {"/input2", "/input21"},
                            {"1205\nHID_NAME", "1302\nHID_NAME"}, {"1205\nHID_NAME", "12051\nHID_NAME"}, {"HID_PHYS", "HID_NONE"}})
    {
        auto other = node;
        other.replace(other.find(from), std::string_view(from).size(), to);
        expect(!isDeckNode(other));
    }
    expect(!isDeckNode("") && !isDeckNode("HID_ID=0003:000028DE:00001205"));
    std::printf("Savegame and Steam Deck: %d checks passed\n", checks);
}
