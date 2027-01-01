// Runtime UMG overlay. All calls run on the game thread, as in the upstream ammo wheel.
#include "twin/Panel.h"
#include "twin/Cursor.h"
#include "game/QuickKeys.h"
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
struct View
{
    Handle root, world, anchor, wheel, material, caption, cursor, cursorSlot, dot;
    std::array<Handle, 8> missing{};
    Cursor motion{};
    std::chrono::steady_clock::time_point last{};
    bool up = false;
    int side = -1, selected = -2;
    std::string feedback;
};
View view;
constexpr double radius = 317., ring = radius * .695;
constexpr float fill[]{1.f, .77f, .34f, .12f};
constexpr float edge[]{1.f, .83f, .51f, .95f};
constexpr float light[]{1.f, .90f, .69f, .91f};
constexpr float shade[]{.08f, .045f, .012f, .7f};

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
    UE::UObject *lastSlot = nullptr;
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
        lastSlot = slot;
        return obj;
    };
    View v{};
    auto *wheel = add(false, 0, 0, 2 * radius, 2 * radius);
    auto *asset = ui::Load(quickkeys::kWheelMaterial);
    auto *material = asset ? ui::MakeMaterialInstance(asset) : nullptr;
    if (!wheel || !material || !ui::SetBrushMaterial(wheel, material))
        return false;
    v.wheel = reflect::Hold(wheel);
    v.material = reflect::Hold(material);
    for (int i = 0; i < 8; ++i)
    {
        double x, y;
        radialselection::CellCentre(i, 0, 0, ring, 1., x, y);
        auto *number = add(true, x, y, 0, 0);
        if (!number)
            return false;
        uix::SetText(number, std::to_string(i + 1));
        uix::ApplyFont(number, 22.);
        uix::InsideWheelInk(number);
        ui::Visible(number, false);
        v.missing[i] = reflect::Hold(number);
    }
    auto *caption = add(true, 0, 0, 0, 0);
    auto *cursor = add(false, 0, 0, 86, 86);
    v.cursorSlot = reflect::Hold(lastSlot);
    auto *dot = add(false, 0, 0, 20, 20);
    if (!caption || !cursor || !dot)
        return false;
    ui::RoundedBox(cursor, true, fill, edge, 2.f);
    ui::RoundedBox(dot, true, light, shade, 1.4f);
    v.cursor = reflect::Hold(cursor);
    v.dot = reflect::Hold(dot);
    v.caption = reflect::Hold(caption);
    uix::ApplyFont(caption, 24.);
    uix::InsideWheelInk(caption);
    ui::Call viewport(root, L"AddToViewport");
    viewport.Set<std::int32_t>("ZOrder", 75);
    if (!viewport.RunGuarded())
        return false;
    ui::Visible(root, false);
    v.world = reflect::Hold(world);
    v.root = reflect::Hold(root);
    v.anchor = reflect::Hold(anchor);
    logger::info("Twin Wheels: using MIC_UI_QuickKeys");
    view = v;
    return true;
}
std::string name(Slot s)
{
    if (!s.id)
        return "";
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
bool show(const Slots &slots, const Gesture &gesture, bool assigning, const std::string &feedback, bool refresh)
{
    auto *world = static_cast<UE::UObject *>(UE::UWorld::GetSingleton());
    if (!world || !reflect::Ok())
        return false;
    const int side = gesture.side, selected = gesture.slot;
    if (!reflect::Get(view.root) || reflect::Get(view.world) != world || !reflect::Get(view.material))
    {
        hide();
        if (!build(world))
            return false;
    }
    auto *mid = reflect::Get(view.material);
    auto *wheel = reflect::Get(view.wheel);
    if (!mid || !wheel)
        return false;
    const bool opening = !view.up || view.side != side;
    if (ui::BrushResource(wheel) != mid)
    {
        if (!ui::SetBrushMaterial(wheel, mid))
            return false;
        refresh = true;
    }
    if (opening || refresh)
    {
        const double ax = assigning ? 0.68 : 0.50;
        ui::Anchors(reflect::Get(view.anchor), ax, 0.5, ax, 0.5);
        for (int i = 0; i < 8; ++i)
        {
            const auto s = slots[side * 8 + i];
            auto *icon = !s.id || !RE::TESForm::LookupByID(s.id) ? nullptr
                              : (s.magic ? rows::SpellIcon(s.id) : rows::ItemIcon(s.id));
            const auto id = L"ID" + std::to_wstring(i + 1);
            if (icon)
                ui::SetMidTexture(mid, (id + L"Texture").c_str(), icon);
            ui::SetMidScalar(mid, (id + L"_Opacity").c_str(), icon ? (owned(s) ? 1.f : .28f) : 0.f);
            ui::Visible(reflect::Get(view.missing[i]), s.id && !icon);
        }
    }

    auto &m = view.motion;
    const auto now = std::chrono::steady_clock::now();
    const double dt = opening ? .008 : std::chrono::duration<double>(now - view.last).count();
    view.last = now;
    m.update(gesture, dt, opening);
    const double cx = ring * m.x.value, cy = -ring * m.y.value;
    const double cursorScale = (.23 + .77 * m.capture.value) * (1. - .16 * m.depth.value);
    ui::Vec2(reflect::Get(view.cursorSlot), L"SetPosition", 300 + cx, 300 + cy);
    auto *cursor = reflect::Get(view.cursor);
    auto *dot = reflect::Get(view.dot);
    ui::Vec2(cursor, L"SetRenderScale", cursorScale, cursorScale);
    ui::Vec2(dot, L"SetRenderTranslation", cx, cy);
    ui::Visible(dot, m.capture.value < .97);
    ui::Float(dot, L"SetRenderOpacity", static_cast<float>(1. - m.capture.value));
    const auto rotation = radialselection::ClockwiseDegrees(m.x.value, m.y.value) / 360.;
    ui::SetMidScalar(mid, L"SelectorRotator", static_cast<float>(rotation));
    ui::SetMidScalar(mid, L"SelectorArrowAlpha", static_cast<float>(m.capture.value));

    if (opening || refresh || view.selected != selected || view.feedback != feedback)
    {
        auto *caption = reflect::Get(view.caption);
        const auto item = selected < 0 ? Slot{} : slots[side * 8 + selected];
        const bool error = !feedback.empty() && feedback != "Selected" && feedback != "Assigned" &&
                           feedback != "Readied" && feedback != "Cleared" && feedback != "Empty slot";
        const auto text = error ? feedback : name(item);
        ui::Visible(caption, !text.empty());
        if (!text.empty())
        {
            ui::Vec2(caption, L"SetRenderScale", 1., 1.);
            uix::SetItemName(caption, text);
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
        }
    }
    view.selected = selected;
    view.side = side;
    view.feedback = feedback;
    if (!view.up)
        ui::Visible(reflect::Get(view.root), true);
    view.up = true;
    return true;
}
} // namespace twin
