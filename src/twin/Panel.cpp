// Runtime UMG overlay. All calls run on the game thread, as in the upstream ammo wheel.
#include "twin/Panel.h"
#include "input/RadialSelection.h"
#include "engine/Reflect.h"
#include "engine/Ui.h"
#include "engine/UiText.h"
#include "game/Rows.h"
#include "game/Inventory.h"

namespace twin
{
bool owned(Slot s)
{
    if (!s.id)
        return false;
    return s.magic ? rows::PlayerHasMagicEntry(s.id) : inventory::Has(s.id);
}
namespace
{
using Handle = reflect::Handle;
struct Cell
{
    Handle circle, picture, number;
};
struct View
{
    Handle root, world, anchor, title, caption, hint;
    std::array<Cell, 8> cells{};
    bool up = false;
    int side = -1, selected = -2;
    std::string feedback;
};
View view;
constexpr float gold[]{0.97f, 0.73f, 0.35f, 1.f};
constexpr float mist[]{0.81f, 0.91f, 0.99f, 1.f};
constexpr float dark[]{0.012f, 0.015f, 0.021f, 0.91f};
constexpr float rim[]{0.55f, 0.40f, 0.20f, 0.82f};
constexpr float passive[]{0.09f, 0.08f, 0.065f, 1.f};
constexpr float active[]{0.35f, 0.19f, 0.055f, 1.f};
constexpr float faint[]{0.65f, 0.57f, 0.41f, 0.8f};

bool build(UE::UObject *world)
{
    static unsigned serial = 0;
    const auto prefix = L"Twin" + std::to_wstring(++serial) + L"_";
    auto *root = ui::CreateWidget(L"/Script/UMG.UserWidget");
    auto *canvas = root ? ui::RootCanvas(root, (prefix + L"Canvas").c_str()) : nullptr;
    if (!canvas)
        return false;
    UE::UObject *anchor = nullptr;
    auto *panel = ui::AddToCanvas(canvas, L"/Script/UMG.CanvasPanel", (prefix + L"Panel").c_str(), &anchor);
    if (!panel || !anchor)
        return false;
    ui::Anchors(anchor, 0.5, 0.5, 0.5, 0.5);
    ui::Vec2(anchor, L"SetAlignment", 0.5, 0.5);
    ui::Vec2(anchor, L"SetSize", 600, 600);
    ui::Vec2(anchor, L"SetPosition", 0, 0);
    unsigned counter = 0;
    auto add = [&](bool text, double x, double y, double w, double h) {
        UE::UObject *slot = nullptr;
        auto *obj = ui::AddToCanvas(panel, text ? L"/Script/UMG.TextBlock" : L"/Script/UMG.Image",
                                    (prefix + std::to_wstring(++counter)).c_str(), &slot);
        if (!obj || !slot)
            return static_cast<UE::UObject *>(nullptr);
        ui::Anchors(slot, 0, 0, 0, 0);
        ui::Vec2(slot, L"SetAlignment", 0.5, 0.5);
        ui::Vec2(slot, L"SetPosition", 300 + x, 300 + y);
        if (text)
        {
            const bool yes = true;
            ui::CallFirst(slot, L"SetAutoSize", &yes, sizeof(yes));
        }
        else
            ui::Vec2(slot, L"SetSize", w, h);
        return obj;
    };
    View v{};
    auto *disc = add(false, 0, 0, 524, 524);
    auto *inner = add(false, 0, 0, 505, 505);
    auto *core = add(false, 0, 0, 289, 289);
    if (!disc || !inner || !core)
        return false;
    ui::RoundedBox(disc, true, dark, rim, 2.f);
    constexpr float clear[]{0.f, 0.f, 0.f, 0.f};
    ui::RoundedBox(inner, true, clear, rim, 1.f);
    ui::RoundedBox(core, true, dark, rim, 1.f);
    for (int i = 0; i < 8; i++)
    {
        double x, y;
        radialselection::CellCentre(i, 0, 0, 200, 1., x, y);
        auto *circle = add(false, x, y, 93, 93);
        auto *picture = add(false, x, y, 66, 66);
        auto *number = add(true, x, y, 0, 0);
        if (!circle || !picture || !number)
            return false;
        ui::RoundedBox(circle, true, passive, rim, 2.f);
        ui::Visible(picture, false);
        v.cells[i] = {reflect::Hold(circle), reflect::Hold(picture), reflect::Hold(number)};
    }
    auto *title = add(true, 0, -52, 0, 0);
    auto *caption = add(true, 0, 0, 0, 0);
    auto *hint = add(true, 0, 51, 0, 0);
    if (!title || !caption || !hint)
        return false;
    ui::Call viewport(root, L"AddToViewport");
    viewport.Set<std::int32_t>("ZOrder", 75);
    if (!viewport.RunGuarded())
        return false;
    ui::Visible(root, false);
    v.world = reflect::Hold(world);
    v.root = reflect::Hold(root);
    v.anchor = reflect::Hold(anchor);
    v.title = reflect::Hold(title);
    v.caption = reflect::Hold(caption);
    v.hint = reflect::Hold(hint);
    for (int i = 0; i < 8; i++)
    {
        auto *num = reflect::Get(v.cells[i].number);
        uix::SetText(num, std::to_string(i + 1));
        uix::ApplyFont(num, 21);
        uix::Ink(num, faint);
    }
    uix::ApplyFont(title, 15);
    uix::Ink(title, gold);
    uix::ApplyFont(caption, 21);
    uix::Ink(caption, mist);
    uix::ApplyFont(hint, 14);
    uix::Ink(hint, gold);
    view = v;
    return true;
}
std::string name(Slot s)
{
    if (!s.id)
        return "Empty";
    if (!RE::TESForm::LookupByID(s.id))
        return "Unavailable";
    auto typed = rows::DisplayName(s.id);
    if (!typed.empty())
        return typed;
    return s.magic ? rows::SpellName(s.id) : inventory::NameOf(s.id);
}
} // namespace
void hide()
{
    if (!view.up)
        return;
    if (reflect::Ok())
        ui::Visible(reflect::Get(view.root), false);
    view.up = false;
}
bool show(const Slots &slots, int side, int selected, bool assigning, const std::string &feedback, bool refresh)
{
    auto *world = static_cast<UE::UObject *>(UE::UWorld::GetSingleton());
    if (!world || !reflect::Ok())
        return false;
    if (!reflect::Get(view.root) || reflect::Get(view.world) != world)
    {
        hide();
        if (!build(world))
            return false;
    }
    if (!view.up || view.side != side)
        refresh = true;
    if (!refresh && view.selected == selected && view.feedback == feedback)
        return true;
    if (refresh)
    {
        const double ax = assigning ? 0.68 : 0.50;
        ui::Anchors(reflect::Get(view.anchor), ax, 0.5, ax, 0.5);
        uix::SetText(reflect::Get(view.title), side == 0 ? "LEFT PAD" : "RIGHT PAD");
    }
    for (int i = 0; i < 8; i++)
    {
        if (!refresh && i != selected && i != view.selected)
            continue;
        auto s = slots[side * 8 + i];
        const bool on = i == selected;
        auto &cell = view.cells[i];
        auto *circle = reflect::Get(cell.circle);
        auto *picture = reflect::Get(cell.picture);
        if (!circle || !picture)
            return false;
        ui::RoundedBox(circle, true, on ? active : passive, on ? gold : rim, on ? 4.f : 1.6f);
        const double size = on ? 1.12 : 1.;
        ui::Vec2(circle, L"SetRenderScale", size, size);
        ui::Vec2(picture, L"SetRenderScale", size, size);
        bool has = owned(s);
        auto *icon = !s.id || !RE::TESForm::LookupByID(s.id) ? nullptr
                                                             : (s.magic ? rows::SpellIcon(s.id) : rows::ItemIcon(s.id));
        if (icon)
        {
            ui::Call brush(picture, L"SetBrushFromTexture");
            brush.Set("Texture", icon);
            brush.Set("bMatchSize", false);
            brush.RunGuarded();
            ui::Colour(picture, 1, 1, 1, has ? (on ? 1.f : 0.85f) : 0.28f);
        }
        ui::Visible(picture, icon != nullptr);
        ui::Visible(reflect::Get(cell.number), !icon);
    }
    auto current = selected < 0 ? Slot{} : slots[side * 8 + selected];
    auto *caption = reflect::Get(view.caption);
    ui::Vec2(caption, L"SetRenderScale", 1., 1.);
    uix::SetItemName(caption, selected < 0 ? (assigning ? "Choose a slot" : "Choose a direction") : name(current));
    ui::Call measure(caption, L"ForceLayoutPrepass");
    measure.RunGuarded();
    ui::Call desired(caption, L"GetDesiredSize");
    double scale = 1.;
    if (desired.Size("ReturnValue") == 16 && desired.RunGuarded())
    {
        struct Size
        {
            double width, height;
        };
        auto w = desired.Get<Size>("ReturnValue").width;
        if (w > 245.)
            scale = 245. / w;
    }
    ui::Vec2(caption, L"SetRenderScale", scale, scale);
    auto hint = !feedback.empty()               ? feedback
                : assigning                     ? "Click: bind    X: clear"
                : current.id && !owned(current) ? "Unavailable"
                : current.id                    ? "Click to use"
                                                : "Lift to cancel";
    uix::SetText(reflect::Get(view.hint), hint);
    view.selected = selected;
    view.side = side;
    view.feedback = feedback;
    if (!view.up)
        ui::Visible(reflect::Get(view.root), true);
    view.up = true;
    return true;
}
} // namespace twin
