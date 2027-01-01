#include "twin/Touch.h"
#include "twin/Panel.h"
#include "core/Settings.h"
#include "core/AtomicFile.h"
#include "engine/Reflect.h"
#include "engine/TesThread.h"
#include "game/Rows.h"
#include "game/SessionContext.h"
#include "wheels/WheelsInternal.h"
#include "input/Interop.h"
#include <Xinput.h>
#include <fstream>

namespace twin
{
namespace
{
using Menu = menus::Menu;
Gesture gesture;
Slots slots{};
std::string character, feedback;
std::filesystem::path file;
bool visible = false;
Menu context = Menu::kNone;
sessionepoch::Token epoch{};
unsigned source = 0;
ULONGLONG last = 0;
Sample sample{};

void close()
{
    if (visible)
        hide();
    visible = false;
    feedback.clear();
}

bool load(const std::string &id)
{
    if (id.empty())
        return false;
    if (id == character)
        return true;
    const auto folder = settings::PluginFolder() / L"TwinWheels";
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
    if (ec)
        return false;
    auto path = folder / (wheelstorage::SafeName(id) + ".slots");
    Slots loaded{};
    if (std::filesystem::exists(path, ec))
    {
        std::ifstream input(path);
        if (!input || !parse(input, id, loaded))
        {
            logger::error("Twin Wheels: invalid assignment file preserved at {}", path.string());
            return false;
        }
    }
    if (ec)
        return false;
    file = path;
    character = id;
    slots = loaded;
    logger::info("Twin Wheels: character slots ready");
    return true;
}

bool supported(std::uint32_t id)
{
    return wheels::detail::Equippable(id) || wheels::detail::Consumable(id) || wheels::detail::IsAmmo(id) ||
           inventory::IsScroll(id);
}
std::string assign(int index, bool clear)
{
    Slot item{};
    if (!clear)
    {
        if (context == Menu::kMagic)
        {
            item = {rows::HighlightedSpell(), true};
        }
        else
        {
            item.id = rows::HighlightedItem();
            if (item.id && !supported(item.id))
                return "Cannot equip";
            item.magic = item.id && inventory::IsScroll(item.id);
        }
        if (!item.id || !owned(item))
            return "Highlight an entry";
    }
    const auto next = change(slots, index, item);
    if (!atomicfile::Write(file, serialize(next, character)))
    {
        logger::error("Twin Wheels: could not write assignment");
        return "Save failed";
    }
    slots = next;
    logger::info("Twin Wheels: saved slot {}", index + 1);
    return slots[index].id ? "Assigned" : "Cleared";
}

std::string activate(int index)
{
    auto s = slots[index];
    if (!s.id)
        return "Empty slot";
    if (!testhread::Installed())
        return "Action unavailable";
    if (!owned(s))
        return "Unavailable";
    if (s.magic)
        wheels::SelectMagic(s.id, index % 8);
    else if (wheels::detail::Equippable(s.id))
        inventory::ToggleKeyed(s.id);
    else if (wheels::detail::IsAmmo(s.id))
        inventory::EquipAmmo(s.id);
    else if (wheels::detail::Consumable(s.id))
        inventory::EquipKeyed(s.id);
    else
        return "Unavailable";
    return s.magic ? "Readied" : "Selected";
}

bool allowed(Menu menu)
{
    DWORD owner = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &owner);
    if (owner != GetCurrentProcessId() || !reflect::Ok() || !sessioncontext::Current().context.ready)
        return false;
    auto *pc = RE::PlayerCharacter::GetSingleton();
    if (!pc || pc->deadFlag || !RE::InterfaceManager::GetInstance(false, false))
        return false;
    if (menu == Menu::kNone && menus::AnyOpen())
        return false;
    return !quickkeys::GameMessageUp(false) &&
           !interop::ControllerKeyboardOpen() && !interop::AmfMenuOpen() && !interop::TweenMenuOpen();
}

// Steam's per-game single-button pads carry the normal haptic click over L3/R3.
// Physical stick clicks pass through. The hardware click bits also work without that binding.
constexpr WORD clicks[2] = {XINPUT_GAMEPAD_LEFT_THUMB, XINPUT_GAMEPAD_RIGHT_THUMB};
WORD previous = 0, swallow = 0;
ClickRelay relay;
} // namespace

bool open()
{
    return visible && context == Menu::kNone;
}
void tick(WORD &buttons)
{
    const WORD pressed = buttons & ~previous;
    previous = buttons;
    swallow &= buttons;
    const auto now = GetTickCount64();
    Input packet;
    int fired = -1;
    bool refresh = false;
    if (last && now - last > 300)
    {
        close();
        gesture.cancel();
        source = 0;
        last = 0;
        sample = {};
        relay = {};
    }
    while (pop(packet))
    {
        if (!packet.device || packet.time + 250 < now)
        {
            close();
            gesture.cancel();
            source = 0;
            sample = {};
            relay = {};
            fired = -1;
            continue;
        }
        static bool logged = false;
        if (!logged)
        {
            logger::info("Twin Wheels: receiving Steam Controller (2026) reports");
            logged = true;
        }
        if (source && packet.device != source)
            continue;
        sample = packet.sample;
        last = packet.time;
        if (!sample[0].down && !sample[1].down)
        {
            source = 0;
            gesture.feed(sample);
            if (fired >= 0)
                break;
            close();
            continue;
        }
        source = packet.device;
        relay.track(sample, now);
        if (gesture.side < 0 && !gesture.waitUp)
        {
            context = menus::Active();
            if (!allowed(context) || !load(inventory::CharacterId()))
            {
                gesture.cancel();
                continue;
            }
            epoch = sessioncontext::Current();
            logger::info("Twin Wheels: {} pad opened in {}", sample[0].down ? "left" : "right", menus::Name(context));
            refresh = true;
        }
        fired = gesture.feed(sample);
        if (fired >= 0)
            break;
    }
    for (int i = 0; i < 2; ++i)
    {
        if (sample[i].stickClick)
            swallow &= ~clicks[i];
        if ((pressed & clicks[i]) && relay.consume(i, sample, now, gesture, fired))
        {
            swallow |= clicks[i];
            if (gesture.side == i)
                logger::debug("Twin Wheels: Steam pad click {}", i);
        }
    }
    buttons &= ~swallow;
    // Test L3 after removing the Steam trackpad relay. Physical L3 stays available.
    if (gesture.side < 0 ||
        gesture.yieldToGame((buttons & XINPUT_GAMEPAD_LEFT_SHOULDER) != 0,
                            context != Menu::kNone && (buttons & XINPUT_GAMEPAD_LEFT_THUMB) != 0,
                            quickkeys::PanelOpen() || quickkeys::RadialOpen()))
    {
        close();
        return;
    }
    if (menus::Active() != context || !allowed(context) || epoch != sessioncontext::Current() ||
        inventory::CharacterId() != character)
    {
        close();
        gesture.cancel();
        return;
    }
    bool assigning = context != Menu::kNone;
    const bool clear = assigning && gesture.slot >= 0 && !gesture.pressed && (pressed & XINPUT_GAMEPAD_X);
    if (assigning && (pressed & XINPUT_GAMEPAD_X))
    {
        swallow |= XINPUT_GAMEPAD_X;
        buttons &= ~XINPUT_GAMEPAD_X;
    }
    if (clear)
    {
        fired = gesture.side * 8 + gesture.slot;
        gesture.pressed = true;
    }
    if (!show(slots, gesture.side, gesture.slot, assigning, feedback, refresh))
    {
        logger::warn("Twin Wheels: unable to display wheel");
        close();
        gesture.cancel();
        return;
    }
    visible = true;
    if (fired >= 0 && !quickkeys::GameMessageUp())
    {
        feedback = assigning ? assign(fired, clear) : activate(fired);
        logger::info("Twin Wheels: slot {} {}", fired + 1, feedback);
        show(slots, gesture.side, gesture.slot, assigning, feedback, true);
    }
}
} // namespace twin
