#include "twin/RowMarks.h"
#include "engine/PEHook.h"
#include "engine/Reflect.h"
#include "engine/Ui.h"
#include "game/Rows.h"
#include <unordered_map>

namespace twin
{
namespace
{
using Menu = menus::Menu;
using Object = UE::UObject;

// Only remember rows whose appearance we changed. Never write to the row's
// Properties, the list model, equipped state or the game's quick keys.
struct List
{
    bool magic{};
    UE::UClass *type{};
    int properties = -1, nativeFlag = -1;
    std::unordered_map<Object *, int> painted, released;
    bool dirty = true, logged = false, warned = false;
};
List items{}, spells{true};

void rowUpdated(Object *row, UE::UFunction *fn, void *)
{
    if (!row || !fn)
        return;
    const auto &name = pe::FunctionName(fn);
    if (name != "OnListItemObjectSet" && name != "UpdateItem" && name != "BP_OnEntryReleased")
        return;
    // The blueprint redraws its own marker on every item update. Re-evaluate the
    // newly bound form on the game thread, after all list events have completed.
    auto &list = row->GetClass() == spells.type ? spells : items;
    list.painted.erase(row);
    if (name == "BP_OnEntryReleased")
        list.released[row] = row->internalIndex;
    else
        list.released.erase(row);
    list.dirty = true;
}

void watch(List &list, UE::UClass *type)
{
    if (!type || list.type == type)
        return;
    auto *props = UE::StaticFindObject<UE::UStruct>(nullptr, nullptr,
        list.magic ? L"/Script/Altar.LegacyMagicMenuItemProperties" : L"/Script/Altar.OriginalInventoryMenuItemProperties");
    if (!props)
        return;
    list.properties = reflect::Offset(type, "Properties");
    list.nativeFlag = reflect::Offset(props, list.magic ? "IsEquiped" : "bIsFavorite");
    if (list.magic && list.nativeFlag < 0)
        list.nativeFlag = reflect::Offset(props, "bIsEquiped");
    if (list.properties < 0 || list.nativeFlag < 0)
    {
        if (!list.warned)
            logger::warn("Twin Wheels: {} row properties unavailable", list.magic ? "magic" : "inventory");
        list.warned = true;
        return;
    }
    if (pe::WatchPost(type, &rowUpdated))
    {
        list.type = type;
        list.dirty = true;
        list.painted.clear();
        list.released.clear();
    }
}

bool setMark(Object *row, bool magic, bool show)
{
    auto *widget = ui::FindInTree(row, magic ? "Magic_entry_focusBox" : "inv_entry_favorite_marker");
    if (!widget)
        return false;
    if (magic)
    {
        // This is the focus box's brushstroke animation, separate from SetIsFocused.
        ui::Call call(widget, L"SetIsEquiped");
        return call.Set("InIsEquiped", show) && call.RunGuarded();
    }
    ui::Call call(widget, L"SetVisibility");
    return call.Set("InVisibility", static_cast<std::uint8_t>(show ? 3 : 1)) && call.RunGuarded();
}

void update(List &list, Object *row, const Slots &slots)
{
    if (row->GetClass() != list.type || (!list.magic && rows::InventoryRowSide(row) != 0))
        return;
    if (auto it = list.released.find(row); it != list.released.end() && it->second == row->internalIndex)
        return;
    auto *props = reflect::At<void>(row, list.properties);
    auto *native = reflect::At<std::uint8_t>(props, list.nativeFlag);
    if (!native)
        return;
    if (*native)
    {
        // The game already owns this highlight. Clearing a pad must leave it alone.
        list.painted.erase(row);
        return;
    }
    const auto id = list.magic ? rows::MagicRowSpell(row) : rows::InventoryRowForm(row);
    const auto it = list.painted.find(row);
    const bool ours = it != list.painted.end() && it->second == row->internalIndex;
    const auto action = markerChange(slots, id, ours);
    if (action == MarkerChange::Keep)
        return;
    const bool show = action == MarkerChange::Show;
    if (!setMark(row, list.magic, show))
    {
        if (!list.warned)
            logger::warn("Twin Wheels: {} row marker unavailable", list.magic ? "magic" : "inventory");
        list.warned = true;
        return;
    }
    if (show)
        list.painted[row] = row->internalIndex;
    else
        list.painted.erase(row);
    if (!list.logged)
        logger::info("Twin Wheels: {} row marker active", list.magic ? "magic" : "inventory");
    list.logged = true;
}

void updateGuarded(List &list, Object *row, const Slots &slots)
{
    // Like the upstream row observer, tolerate a widget torn down mid-refresh.
    __try {
        update(list, row, slots);
    } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        list.dirty = true;
    }
}
} // namespace

void watchRows()
{
    watch(items, rows::InventoryRowClass());
    watch(spells, rows::MagicRowClass());
}

void markRows(Menu menu, const Slots &slots)
{
    static Menu previous{};
    static Slots displayed{};
    static ULONGLONG next = 0;
    const bool changed = previous != menu;
    previous = menu;
    if (menu == Menu::kNone)
        return;
    auto &list = menu == Menu::kMagic ? spells : items;
    if (!list.type)
        return;
    // Reconcile on menu entry, row recycling and assignment changes. The slow
    // pass catches late item names without replaying the animation each frame.
    const auto now = GetTickCount64();
    if (!changed && !list.dirty && displayed == slots && now < next)
        return;
    next = now + 250;
    displayed = slots;
    list.dirty = false;
    const auto expired = [](auto &e) { return !reflect::Get(e.first, e.second); };
    std::erase_if(list.painted, expired);
    std::erase_if(list.released, expired);
    const auto live = list.magic ? rows::LiveMagicRows() : rows::LiveInventoryRows();
    for (auto *row : live)
        updateGuarded(list, row, slots);
}
} // namespace twin
