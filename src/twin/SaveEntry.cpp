#include "twin/SaveEntry.h"
#include "engine/PEHook.h"
#include "engine/Reflect.h"
#include "engine/TextMap.h"
#include "engine/Ui.h"

namespace twin::saveentry
{
namespace
{
constexpr std::wstring_view kKey = L"TwinWheels:Slots";
// Our own reference to the text last seen in the map. It keeps that object alive, so a text at another address
// can only have come from a loaded save. Deliberately never released at process exit.
UE::FText *known = nullptr;

template <class F> bool guarded(F &&f)
{
    __try
    {
        f();
        return true;
    }
    __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH)
    {
        return false;
    }
}
bool checked(textmap::Map *map)
{
    bool ok = false;
    return guarded([&] { ok = textmap::valid(*map); }) && ok;
}
textmap::Map *locate()
{
    static reflect::Handle handle;
    static ULONGLONG retry = 0;
    auto *data = reflect::Get(handle);
    if (!data)
    {
        if (!reflect::Ok() || GetTickCount64() < retry)
            return nullptr;
        retry = GetTickCount64() + 1000;
        data = reflect::FirstOf(ui::Class(L"/Script/Altar.UserInputTextSaveData"));
        if (!data)
            return nullptr;
        handle = reflect::Hold(data);
    }
    const auto offset = reflect::Offset(reinterpret_cast<UE::UStruct *>(data->GetClass()), "UserInputTextsMap");
    auto *map = reflect::At<textmap::Map>(data, offset);
    if (map && checked(map))
        return map;
    static bool warned = false;
    if (!warned)
        logger::warn("Twin Wheels: the save's text map is not as expected. Assignments stay in the slots file only.");
    warned = true;
    return nullptr;
}
UE::FText *textOf(textmap::Element *e)
{
    return reinterpret_cast<UE::FText *>(e->text);
}
bool same(const UE::FText &a, const UE::FText &b)
{
    return &a.textData.Get() == &b.textData.Get();
}
void remember(const UE::FText &text)
{
    auto *old = known;
    known = new UE::FText(text);
    delete old;
}
} // namespace

Entry read()
{
    Entry entry;
    auto *map = locate();
    entry.available = map != nullptr;
    auto *e = map ? textmap::find(*map, kKey) : nullptr;
    if (e && reflect::TextSet(*textOf(e)))
    {
        entry.present = true;
        entry.ours = known && same(*known, *textOf(e));
        if (!entry.ours)
            entry.text = reflect::Text(*textOf(e));
    }
    return entry;
}
void accept()
{
    auto *map = locate();
    auto *e = map ? textmap::find(*map, kKey) : nullptr;
    if (e && reflect::TextSet(*textOf(e)))
        remember(*textOf(e));
}
bool write(const std::string &text)
{
    auto *map = locate();
    if (!map)
        return false;
    // Culture invariant: the game stores the plain string, as it does for a name without a translation.
    const UE::FText fresh = UE::FText::AsCultureInvariant(UE::FString(pe::Wide(text).c_str()));
    if (!reflect::TextSet(fresh))
        return false;
    auto *e = textmap::find(*map, kKey);
    if (e && reflect::TextSet(*textOf(e)))
        textOf(e)->~FText();
    else if (!e)
        e = textmap::add(*map, kKey, [](void *old, std::size_t bytes) -> void * {
            if (bytes)
                return UE::FMemory::Realloc(old, bytes);
            UE::FMemory::Free(old);
            return nullptr;
        });
    if (!e)
        return false;
    new (e->text) UE::FText(fresh);
    remember(fresh);
    if (checked(map))
        return true;
    logger::error("Twin Wheels: the save's text map failed its check after writing");
    return false;
}
} // namespace twin::saveentry
