#include "game/Inventory.h"

#include "engine/TesThread.h"

#include <mutex>
#include <unordered_set>

namespace inventory
{
	namespace
	{
		constexpr std::uint8_t kQuickKeyType = 0x55;
		constexpr std::ptrdiff_t kKeyIDOffset = 0x18;

		RE::BSExtraData* KeyExtra(RE::ExtraDataList* a_list)
		{
			for (RE::BSExtraData* x = a_list ? a_list->head : nullptr; x; x = x->next) {
				if (static_cast<std::uint8_t>(x->type.get()) == kQuickKeyType) {
					return x;
				}
			}
			return nullptr;
		}

		int KeyOf(const RE::BSExtraData* a_x)
		{
			return *(reinterpret_cast<const std::uint8_t*>(a_x) + kKeyIDOffset);
		}

		// The TES thread may change the player's item list while the UI thread reads it, and a node freed under a walk faults. Every raw
		// walk below sits in a small helper of plain pointers (__try cannot unwind C++ objects, C2712); a fault reads as "nothing there".
		// Nodes are walked as { item, next } from the list's inline first node (an empty list is a null item and a null next).
		using ItemNode = RE::BSSimpleList<RE::ItemChange*>::Node;
		using ExtraNode = RE::BSSimpleList<RE::ExtraDataList*>::Node;

		RE::BSSimpleList<RE::ItemChange*>* Items()
		{
			__try {
				auto* player = RE::PlayerCharacter::GetSingleton();
				auto* changes = player ? player->extra.GetExtraData<RE::ExtraContainerChanges>() : nullptr;
				return changes && changes->changes ? changes->changes->list : nullptr;
			} __except (EXCEPTION_EXECUTE_HANDLER) {
				return nullptr;
			}
		}

		bool IsWorn(const RE::ExtraDataList* a_list)
		{
			return a_list && (a_list->GetExtraData(RE::EXTRA_DATA_TYPE::Worn) || a_list->GetExtraData(RE::EXTRA_DATA_TYPE::WornLeft));
		}

		RE::ItemChange* FindGuarded(RE::BSSimpleList<RE::ItemChange*>* a_items, std::uint32_t a_formID)
		{
			__try {
				for (auto* node = reinterpret_cast<ItemNode*>(a_items); node; node = node->next) {
					RE::ItemChange* item = node->item;
					if (item && item->object && item->object->GetFormID() == a_formID) {
						return item;
					}
				}
			} __except (EXCEPTION_EXECUTE_HANDLER) {
			}
			return nullptr;
		}

		// IWP-041: the game holds the player's base container count plus the change entry's count (a delta). Starting gear such as
		// the prison clothes carries a change entry with count 0 while one is held. Native merged lookup RVA 0x663E080 (KB
		// docs/reference/game-internals.md "An item's count = base container count + ItemChange::count"): objectList at TESContainer +0x10,
		// ContainerObject count +0x0 and form +0x8, a negative count read by its magnitude.
		int BaseCountGuarded(std::uint32_t a_formID)
		{
			struct BaseEntry
			{
				std::int32_t  count;
				std::int32_t  pad;
				RE::TESForm*  form;
			};
			using BaseNode = RE::BSSimpleList<RE::ContainerObject*>::Node;
			__try {
				auto* player = RE::PlayerCharacter::GetSingleton();
				auto* object = player ? player->data.objectReference : nullptr;
				if (!object || object->GetFormType() != RE::FormType::NPC) {
					return 0;
				}
				const RE::TESContainer* container = static_cast<RE::TESNPC*>(object);
				int total = 0;
				for (auto* node = reinterpret_cast<const BaseNode*>(&container->objectList); node; node = node->next) {
					const auto* entry = reinterpret_cast<const BaseEntry*>(node->item);
					if (entry && entry->form && entry->form->GetFormID() == a_formID) {
						total += entry->count < 0 ? -entry->count : entry->count;
					}
				}
				return total;
			} __except (EXCEPTION_EXECUTE_HANDLER) {
				return 0;
			}
		}

		// the object pointer the player's base record holds for a form (nullptr = none). The typed LookupByID<TESBoundObject> is null
		// for clothing (diagnostic trace 2026-11-06, KB docs/reference/game-internals.md); the game's merged lookup copies this very pointer.
		RE::TESBoundObject* BaseObjectGuarded(std::uint32_t a_formID)
		{
			struct BaseEntry
			{
				std::int32_t  count;
				std::int32_t  pad;
				RE::TESForm*  form;
			};
			using BaseNode = RE::BSSimpleList<RE::ContainerObject*>::Node;
			__try {
				auto* player = RE::PlayerCharacter::GetSingleton();
				auto* object = player ? player->data.objectReference : nullptr;
				if (!object || object->GetFormType() != RE::FormType::NPC) {
					return nullptr;
				}
				const RE::TESContainer* container = static_cast<RE::TESNPC*>(object);
				for (auto* node = reinterpret_cast<const BaseNode*>(&container->objectList); node; node = node->next) {
					const auto* entry = reinterpret_cast<const BaseEntry*>(node->item);
					if (entry && entry->form && entry->form->GetFormID() == a_formID) {
						return static_cast<RE::TESBoundObject*>(entry->form);
					}
				}
			} __except (EXCEPTION_EXECUTE_HANDLER) {
			}
			return nullptr;
		}

		// how many of a form the player holds: base container plus its change entry (a_item may be nullptr: no change entry)
		int HeldGuarded(const RE::ItemChange* a_item, std::uint32_t a_formID)
		{
			__try {
				return BaseCountGuarded(a_formID) + (a_item ? a_item->count : 0);
			} __except (EXCEPTION_EXECUTE_HANDLER) {
				return 0;
			}
		}

		// starting gear that has no change entry yet, found by its display name in the base container (0 = none held)
		std::uint32_t BaseNamedGuarded(RE::BSSimpleList<RE::ItemChange*>* a_items, const char* a_name)
		{
			struct BaseEntry
			{
				std::int32_t  count;
				std::int32_t  pad;
				RE::TESForm*  form;
			};
			using BaseNode = RE::BSSimpleList<RE::ContainerObject*>::Node;
			__try {
				auto* player = RE::PlayerCharacter::GetSingleton();
				auto* object = player ? player->data.objectReference : nullptr;
				if (!object || object->GetFormType() != RE::FormType::NPC) {
					return 0;
				}
				const RE::TESContainer* container = static_cast<RE::TESNPC*>(object);
				for (auto* node = reinterpret_cast<const BaseNode*>(&container->objectList); node; node = node->next) {
					const auto* entry = reinterpret_cast<const BaseEntry*>(node->item);
					if (!entry || !entry->form) {
						continue;
					}
					const char* n = RE::TESFullName::GetFullName(entry->form);
					const auto  id = entry->form->GetFormID();
					if (n && std::strcmp(a_name, n) == 0 && HeldGuarded(FindGuarded(a_items, id), id) > 0) {
						return id;
					}
				}
			} __except (EXCEPTION_EXECUTE_HANDLER) {
			}
			return 0;
		}

		// the pointer is the game's own node: callers that change the item (keys) are on the thread that owns the list
		RE::ItemChange* Find(std::uint32_t a_formID)
		{
			auto* items = Items();
			return items && a_formID ? FindGuarded(items, a_formID) : nullptr;
		}

		bool KeysGuarded(RE::BSSimpleList<RE::ItemChange*>* a_items, KeyMap& a_out)
		{
			__try {
				for (auto* node = reinterpret_cast<ItemNode*>(a_items); node; node = node->next) {
					RE::ItemChange* item = node->item;
					if (!item || !item->object || !item->extraData) {
						continue;
					}
					for (auto* xn = reinterpret_cast<ExtraNode*>(item->extraData); xn; xn = xn->next) {
						if (auto* x = KeyExtra(xn->item)) {
							const int key = KeyOf(x);
							if (key >= 0 && key < kSlots) {
								a_out[key] = item->object->GetFormID();
							}
						}
					}
				}
				return true;
			} __except (EXCEPTION_EXECUTE_HANDLER) {
				return false;
			}
		}

		// how many are carried (0 = none, or the list changed under the walk)
		int CountGuarded(RE::BSSimpleList<RE::ItemChange*>* a_items, std::uint32_t a_formID, bool* a_worn)
		{
			__try {
				RE::ItemChange* item = FindGuarded(a_items, a_formID);
				const int       count = HeldGuarded(item, a_formID);
				if (count <= 0) {
					return 0;
				}
				if (a_worn && item && item->extraData) {
					for (auto* xn = reinterpret_cast<ExtraNode*>(item->extraData); xn; xn = xn->next) {
						if (IsWorn(xn->item)) {
							*a_worn = true;
						}
					}
				}
				return count;
			} __except (EXCEPTION_EXECUTE_HANDLER) {
				return 0;
			}
		}

		std::uint32_t FindNamedGuarded(RE::BSSimpleList<RE::ItemChange*>* a_items, const char* a_name)
		{
			__try {
				for (auto* node = reinterpret_cast<ItemNode*>(a_items); node; node = node->next) {
					RE::ItemChange* item = node->item;
					if (!item || !item->object) {
						continue;
					}
					const char* n = RE::TESFullName::GetFullName(item->object);
					if (n && std::strcmp(a_name, n) == 0 && HeldGuarded(item, item->object->GetFormID()) > 0) {
						return item->object->GetFormID();
					}
				}
			} __except (EXCEPTION_EXECUTE_HANDLER) {
				return 0;
			}
			return BaseNamedGuarded(a_items, a_name);
		}

		int PositionGuarded(RE::BSSimpleList<RE::ItemChange*>* a_items, std::uint32_t a_formID)
		{
			__try {
				int i = 0;
				for (auto* node = reinterpret_cast<ItemNode*>(a_items); node; node = node->next, ++i) {
					RE::ItemChange* item = node->item;
					if (item && item->object && item->object->GetFormID() == a_formID) {
						return i;
					}
				}
			} __except (EXCEPTION_EXECUTE_HANDLER) {
			}
			return -1;
		}

		std::uint32_t WornAmmoGuarded(RE::BSSimpleList<RE::ItemChange*>* a_items)
		{
			__try {
				for (auto* node = reinterpret_cast<ItemNode*>(a_items); node; node = node->next) {
					RE::ItemChange* item = node->item;
					if (!item || !item->object || !item->extraData || item->object->GetFormType() != RE::FormType::Ammo ||
						HeldGuarded(item, item->object->GetFormID()) <= 0) continue;
					for (auto* xn = reinterpret_cast<ExtraNode*>(item->extraData); xn; xn = xn->next) {
						if (IsWorn(xn->item)) return item->object->GetFormID();
					}
				}
			} __except (EXCEPTION_EXECUTE_HANDLER) {
			}
			return 0;
		}

	}

	KeyMap Keys()
	{
		KeyMap out{};
		if (auto* items = Items()) {
			if (!KeysGuarded(items, out)) {
				out = {};   // the list changed under the walk: no keys rather than half of them
			}
		}
		return out;
	}

	bool Ready()
	{
		return Items() != nullptr;
	}

	bool KeyPending(std::uint32_t a_formID)
	{
		return a_formID && !Find(a_formID) && HeldGuarded(nullptr, a_formID) > 0;
	}

	bool HasEntry(std::uint32_t a_formID)
	{
		return Find(a_formID) != nullptr;
	}

	bool Has(std::uint32_t a_formID)
	{
		auto* items = a_formID ? Items() : nullptr;
		return items && CountGuarded(items, a_formID, nullptr) > 0;
	}

	std::string NameOf(std::uint32_t a_formID)
	{
		auto* form = RE::TESForm::LookupByID(a_formID);
		const char* n = form ? RE::TESFullName::GetFullName(form) : nullptr;
		return n && *n ? std::string(n) : std::format("0x{:08X}", a_formID);
	}

	std::uint32_t FindByName(const std::string& a_name)
	{
		auto* items = Items();
		return items && !a_name.empty() ? FindNamedGuarded(items, a_name.c_str()) : 0;
	}

	std::vector<Carried> CarriedWithTypedNames()
	{
		std::vector<Carried> out;
		auto*                items = Items();
		if (!items) {
			return out;
		}
		for (RE::ItemChange* item : *items) {
			if (!item || !item->object || item->count <= 0) {
				continue;
			}
			const char* n = RE::TESFullName::GetFullName(item->object);
			if (!n || std::strncmp(n, "UI_UserInputText", 16) != 0) {
				continue;
			}
			const RE::TESWeightForm* w = nullptr;   // a mixin: reached through the item's own class
			switch (item->object->GetFormType()) {
			case RE::FormType::Weapon: w = item->object->As<RE::TESObjectWEAP>(); break;
			case RE::FormType::Armor: w = item->object->As<RE::TESObjectARMO>(); break;
			case RE::FormType::Clothing: w = item->object->As<RE::TESObjectCLOT>(); break;
			case RE::FormType::AlchemyItem: w = item->object->As<RE::AlchemyItem>(); break;
			case RE::FormType::Ingredient: w = item->object->As<RE::IngredientItem>(); break;
			default: break;
			}
			out.push_back({ item->object->GetFormID(), item->count, w ? w->weight : -1.0f });
		}
		return out;
	}

	int PositionOf(std::uint32_t a_formID)
	{
		auto* items = Items();
		return items && a_formID ? PositionGuarded(items, a_formID) : -1;
	}

	// Read currently worn arrows independently of the weapon: Ammo can be preselected with no bow.
	std::uint32_t WornAmmo()
	{
		auto* items = Items();
		return items ? WornAmmoGuarded(items) : 0;
	}

	void EquipAmmo(std::uint32_t a_id)
	{
		testhread::Post([a_id]() {
			auto* player = RE::PlayerCharacter::GetSingleton();
			auto* items = Items();
			if (!player || !items) {
				return;
			}
			for (RE::ItemChange* item : *items) {
				if (item && item->object && item->object->GetFormID() == a_id && HeldGuarded(item, a_id) > 0 &&
					item->object->GetFormType() == RE::FormType::Ammo) {
					// already worn: nothing to do. Every open of the wheel used to equip the stack again (40 equips of the
					// same iron arrows in one session) and the owner saw the arrows duplicated in the inventory (2026-09-30)
					bool worn = false;
					if (item->extraData) {
						for (RE::ExtraDataList* xl : *item->extraData) {
							worn = worn || IsWorn(xl);
						}
					}
					if (worn) {
						logger::info("ammo: {} are worn already - nothing equipped", NameOf(a_id));
						return;
					}
					// arrows are worn as the whole stack; no lock (EquipObject's last argument is the console's NoUnequip)
					// EquipObject may rebuild inventory entries: do not dereference item after it returns.
					const auto count = HeldGuarded(item, a_id);
					const auto name = NameOf(a_id);
					player->EquipObject(item->object, count, nullptr, false, false);
					logger::info("ammo: {} x{} equipped (TES thread)", name, count);
					return;
				}
			}
			logger::info("ammo: 0x{:08X} is not carried ammunition - nothing equipped", a_id);
		});
	}

	// Unused parts of the upstream UI still link against these functions. This build
	// has no implementation that can change the game's eight quick-key bindings.
	void ClearKey(std::uint32_t) {}
	void ClearSlot(int) {}
	bool ClearAllNativeKeys() { return false; }
	bool SetKey(std::uint32_t, int) { return false; }

	std::string PlayerName()
	{
		// the name chosen at character creation lives on the player's base record; the reference itself reads "Player"
		auto* player = RE::PlayerCharacter::GetSingleton();
		auto* base = player ? player->data.objectReference : nullptr;
		const char* n = base ? RE::TESFullName::GetFullName(base) : nullptr;
		if (!n || !*n) {
			n = player ? RE::TESFullName::GetFullName(player) : nullptr;
		}
		std::string name = n && *n ? std::string(n) : std::string("Player");
		// A new game must not inherit the last character's wheels: the typed name alone is not unique (the file of a new game
		// came out as the same "UI_UserInputText_0_705_0"), and a save loaded after another character's must not keep that one's
		// either. The character's own seed (set when the character is made, kept in the save) tells them apart.
		if (player && player->characterSeed != 0) {
			name += std::format(" #{:08X}", player->characterSeed);
		}
		return name;
	}

	State StateOf(std::uint32_t a_formID)
	{
		State out;
		auto* items = a_formID ? Items() : nullptr;
		if (!items) {
			return out;
		}
		out.count = CountGuarded(items, a_formID, &out.worn);
		out.carried = out.count > 0;
		return out;
	}

	std::string Describe(const State& a_state)
	{
		return a_state.carried ? std::format("x{}{}", a_state.count, a_state.worn ? ", worn" : ", not worn") : std::string("not carried");
	}

	namespace
	{
		enum class KeyedAction { kEquip, kUnequip, kToggle };

		void QueueKeyed(std::uint32_t id, KeyedAction action)
		{
			testhread::Post([id, action] {
				auto* player = RE::PlayerCharacter::GetSingleton();
				auto* item = Find(id);
				if (!player || HeldGuarded(item, id) <= 0) return;
				// held only through the base record (IWP-041): no change entry yet, the game makes one when it equips the form
				auto* object = item && item->object ? item->object : BaseObjectGuarded(id);
				if (!object) return;
				RE::ExtraDataList* keyed = nullptr;
				if (item && item->extraData) {
					for (RE::ExtraDataList* xl : *item->extraData) {
						if (xl && KeyExtra(xl)) { keyed = xl; break; }
					}
				}
				const bool unequip = action == KeyedAction::kUnequip || (action == KeyedAction::kToggle && StateOf(id).worn);
				if (unequip) player->UnequipObject(object, 1, keyed, false, false);
				else player->EquipObject(object, 1, keyed, false, false);
				logger::info("wheels: {} {} on the TES thread ({})", NameOf(id), unequip ? "unequipped" : "equipped", Describe(StateOf(id)));
			});
		}
	}

	void EquipKeyed(std::uint32_t id) { QueueKeyed(id, KeyedAction::kEquip); }
	void UnequipKeyed(std::uint32_t id) { QueueKeyed(id, KeyedAction::kUnequip); }
	void ToggleKeyed(std::uint32_t id) { QueueKeyed(id, KeyedAction::kToggle); }

	bool IsScroll(std::uint32_t a_formID)
	{
		auto* book = RE::TESForm::LookupByID<RE::TESObjectBOOK>(a_formID);
		return book && (book->data.flags & 1) != 0;
	}

}
