#include "twin/Touch.h"
#include "twin/Panel.h"
#include "twin/RowMarks.h"
#include "twin/SaveEntry.h"
#include "twin/Store.h"
#include "core/Settings.h"
#include "engine/Reflect.h"
#include "engine/PEHook.h"
#include "engine/Ui.h"
#include "engine/TesThread.h"
#include "game/Rows.h"
#include "game/SessionContext.h"
#include "wheels/WheelsInternal.h"
#include "input/Interop.h"
#include <Xinput.h>

namespace twin
{
namespace
{
using Menu = menus::Menu;
Gesture gesture;
Slots slots{};
std::string feedback;
Owner character;
bool usable = false;   // the slots in memory belong to the loaded game
bool stored = false;   // they came from or went to a save or file
bool embedded = false; // the game's texts hold them, so the next save will
sessionepoch::Token resolved{};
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

Owner playing()
{
    return owner(inventory::PlayerName(), inventory::CharacterId(), settings::Get().savingByPlayerName);
}

Store files()
{
    return {settings::PluginFolder() / L"TwinWheels"};
}

// Settles which slots belong to the loaded game. Call with a character in play. Cheap between checks.
bool load(bool now)
{
    static ULONGLONG next = 0;
    if (!now && GetTickCount64() < next)
        return usable;
    next = GetTickCount64() + 250;
    const auto who = playing();
    if (who.id.empty())
        return false;
    const auto session = sessioncontext::Current();
    // Without a load in between it is the same character, even if the game now reports another name or GUID.
    const bool same = !character.id.empty() && (who.id == character.id || session == resolved);
    const bool moreKnown = same && !who.guid.empty() && who.guid != character.guid;
    const auto entry = saveentry::read();
    const auto from = origin(entry.present, entry.ours, same);
    // Nothing in the save and nothing new to go on: keep what this session already settled.
    const bool settledBefore = same && session == resolved && !embedded && !(moreKnown && !stored);
    character = {who.id, who.guid.empty() && same ? character.guid : who.guid};
    resolved = session;
    if (from == Origin::Memory || (from == Origin::File && settledBefore))
        return usable;
    Slots loaded{};
    const char *source = "new character";
    if (from == Origin::Save)
    {
        saveentry::accept();
        embedded = true;
        usable = parse(entry.text, loaded);
        if (!usable)
        {
            logger::error("Twin Wheels: the slots in this save cannot be read and are left alone");
            return false;
        }
        stored = true;
        source = "savegame";
    }
    else
    {
        const auto store = files();
        std::error_code ec;
        std::filesystem::create_directories(store.folder, ec);
        const auto result = store.load(character, loaded);
        usable = result != Stored::Invalid;
        embedded = false;
        if (!usable)
        {
            logger::error("Twin Wheels: invalid assignment file preserved in {}", store.folder.string());
            return false;
        }
        stored = result == Stored::Loaded;
        if (stored)
            source = "slots file";
        else if (same)
            loaded = slots;
        // Take the file's layout along in the next save, and never another character's.
        // A character without one stays untouched until something is assigned.
        if (stored || entry.present)
            embedded = saveentry::write(serialize(loaded, character.id));
    }
    slots = loaded;
    logger::info("Twin Wheels: slots ready from {} ({} assigned, {} in the next save)", source,
                 std::ranges::count_if(slots, [](const Slot &s) { return s.id != 0; }), embedded ? "included" : "not");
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
    // The savegame is where the slots live. The file is the backup and what version 1.0 reads.
    embedded = saveentry::write(serialize(next, character.id));
    const bool backup = files().save(character, next);
    if (!backup)
        logger::warn("Twin Wheels: could not write the slots file");
    if (!embedded && !backup)
    {
        logger::error("Twin Wheels: could not write assignment");
        return "Save failed";
    }
    slots = next;
    stored = true;
    markRows(context, slots);
    logger::info("Twin Wheels: saved slot {} ({})", index + 1, embedded ? "savegame" : "file only");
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

// The remaster's level transition outlasts the legacy menu and player flags.
std::atomic<bool> fading{};
void onLevelEvent(UE::UObject *, UE::UFunction *fn, void *)
{
    if (!fn)
        return;
    const auto &name = pe::FunctionName(fn);
    const auto event = fadeEvent(name);
    if (event == FadeEvent::Unrelated)
        return;
    fading.store(event == FadeEvent::Block);
    logger::info("Twin Wheels: {}", name);
}

bool settled()
{
    if (!reflect::Ok())
        return false;
    static bool watching = false;
    if (!watching)
        watching = pe::Watch(ui::Class(L"/Script/Altar.VLevelChangeData"), &onLevelEvent);
    if (fading.load() || !static_cast<UE::UObject *>(UE::UWorld::GetSingleton()) ||
        !sessioncontext::Current().context.ready)
        return false;
    auto *pc = RE::PlayerCharacter::GetSingleton();
    auto *im = RE::InterfaceManager::GetInstance(false, false);
    if (!pc || !im || pc->loadingFromMainMenu || im->lockMenuModeForFade)
        return false;
    return im->menuMode == 1 ? !pc->controlsDisabled : menus::Active() != Menu::kNone;
}

const char* blocked(Menu menu)
{
    DWORD owner = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &owner);
    if (owner != GetCurrentProcessId()) return "out of focus";
    if (!reflect::Ok()) return "UI not ready";
    if (!sessioncontext::Current().context.ready) return "no active character";
    auto *pc = RE::PlayerCharacter::GetSingleton();
    if (!pc || pc->deadFlag) return "player unavailable";
    if (!RE::InterfaceManager::GetInstance(false, false)) return "no interface";
    if (menu == Menu::kNone && menus::AnyOpen()) return "other menu";
    if (quickkeys::GameMessageUp(false)) return "game dialog";
    if (interop::ControllerKeyboardOpen() || interop::AmfMenuOpen() || interop::TweenMenuOpen()) return "other mod UI";
    return nullptr;
}

unsigned threshold(bool deck)
{
    return deck ? settings::Get().deckPressure : settings::Get().padPressure;
}

bool previousX = false, clearing = false;
} // namespace

bool open()
{
    return visible && context == Menu::kNone;
}
void tick(WORD &buttons)
{
    // Only the explicit X clear shortcut can consume a button. Stick clicks always pass through.
    const bool xDown = (buttons & XINPUT_GAMEPAD_X) != 0;
    const bool pressedX = xDown && !previousX;
    previousX = xDown;
    clearing = clearing && xDown;
    if (clearing)
        buttons &= ~XINPUT_GAMEPAD_X;
    const auto now = GetTickCount64();
    const bool ready = settled();
    // Load the list markers before the user ever touches a pad this session.
    // This also brings slots from the file into the game's next save.
    const auto menu = ready ? menus::Active() : Menu::kNone;
    const bool loaded = ready && load(false);
    if (menu == Menu::kNone || loaded)
        markRows(menu, slots);
    else
        markRows(menu, Slots{});
    if (!ready && gesture.side >= 0)
    {
        close();
        gesture.cancel();
    }
    Input packet;
    int fired = -1;
    bool refresh = false;
    if (last && now > last + 300)
    {
        close();
        gesture.cancel();
        source = 0;
        last = 0;
        sample = {};
    }
    while (pop(packet))
    {
        if (!packet.device || packet.time + 250 < now)
        {
            close();
            gesture.cancel();
            source = 0;
            sample = {};
            fired = -1;
            continue;
        }
        static bool logged = false;
        if (!logged)
        {
            logger::info("Twin Wheels: {} reporting, pressure {}, haptics {}",
                         packet.deck ? "Steam Deck" : "Steam Controller (2026)", threshold(packet.deck),
                         settings::Get().padHaptics);
            logged = true;
        }
        if (source && packet.device != source)
            continue;
        sample = packet.sample;
        last = packet.time;
        const bool touching = sample[0].down || sample[1].down;
        if (touching && gesture.side < 0 && !gesture.waitUp)
        {
            source = packet.device;
            context = menus::Active();
            const auto* reason = ready ? blocked(context) : "loading or fading";
            if (reason || !load(true))
            {
                logger::info("Twin Wheels: {} pad ignored in {} ({})", sample[0].down ? "left" : "right",
                             menus::Name(context), reason ? reason : "slot file unavailable");
                gesture.cancel();
                continue;
            }
            epoch = sessioncontext::Current();
            logger::info("Twin Wheels: {} pad opened in {}", sample[0].down ? "left" : "right", menus::Name(context));
            refresh = true;
        }
        const int before = gesture.side;
        const int previousSlot = gesture.slot;
        fired = gesture.feed(sample, threshold(packet.deck));
        const int side = gesture.edge == Edge::Release ? before : gesture.side;
        if (gesture.side != before || gesture.slot != previousSlot)
            feedback.clear();
        if (before >= 0 && gesture.side >= 0 && before != gesture.side)
            refresh = true;
        if (side >= 0 && gesture.edge != Edge::None && settings::Get().padHaptics)
            requestClick(packet.device, side, gesture.edge);
        if (!touching)
            source = 0;
        if (fired >= 0)
            break;
        if (gesture.side < 0)
            close();
    }
    if ((gesture.side < 0 && fired < 0) || !ready ||
        gesture.yieldToGame((buttons & XINPUT_GAMEPAD_LEFT_SHOULDER) != 0,
                            context != Menu::kNone && (buttons & XINPUT_GAMEPAD_LEFT_THUMB) != 0,
                            quickkeys::PanelOpen() || quickkeys::RadialOpen()))
    {
        close();
        return;
    }
    if (menus::Active() != context || blocked(context) || epoch != sessioncontext::Current())
    {
        close();
        gesture.cancel();
        return;
    }
    bool assigning = context != Menu::kNone;
    const bool clear = assigning && gesture.slot >= 0 && !gesture.pressed && !gesture.awaitRelease && fired < 0 && pressedX;
    if (assigning && gesture.side >= 0 && pressedX)
    {
        clearing = true;
        buttons &= ~XINPUT_GAMEPAD_X;
    }
    if (clear)
    {
        fired = gesture.side * 8 + gesture.slot;
    }
    if (fired >= 0 && !quickkeys::GameMessageUp())
    {
        feedback = assigning ? assign(fired, clear) : activate(fired);
        logger::info("Twin Wheels: slot {} {}", fired + 1, feedback);
        if (gesture.side != fired / 8 || gesture.slot != fired % 8)
            feedback.clear();
        refresh = true;
    }
    if (gesture.side < 0)
    {
        close();
        return;
    }
    if (!show(slots, gesture, assigning, feedback, refresh))
    {
        logger::warn("Twin Wheels: unable to display wheel");
        close();
        gesture.cancel();
        return;
    }
    if (!visible)
        logger::info("Twin Wheels: wheel visible, slot {}", gesture.slot+1);
    visible = true;
}
} // namespace twin
