#pragma once

// Twin Wheels uses read-only access to the game's shortcut bindings.
// Inventory actions run through the game's normal equip and use methods.

namespace inventory
{
	constexpr int kSlots = 8;

	// formID of the item carrying each key (0 = none)
	using KeyMap = std::array<std::uint32_t, kSlots>;
	KeyMap Keys();

	bool Ready();                                     // the inventory list can be read now
	bool KeyPending(std::uint32_t a_formID);          // held only through the base record: its entry is being made, the key follows (IWP-041)
	bool HasEntry(std::uint32_t a_formID);            // it has an inventory entry, not only the player's base record (IWP-041)
	bool Has(std::uint32_t a_formID);                 // the player carries at least one
	std::string NameOf(std::uint32_t a_formID);
	std::uint32_t FindByName(const std::string& a_name);   // a carried item whose full name (a "LOC_FN_" key, or a custom name) matches

	// carried items whose full name is a placeholder for a name the player typed ("UI_UserInputText_..."): their id, count and weight
	struct Carried
	{
		std::uint32_t id = 0;
		int           count = 0;
		float         weight = 0.0f;
	};
	std::vector<Carried> CarriedWithTypedNames();

	int           PositionOf(std::uint32_t a_formID);   // where the item sits in the player's item list (-1 = not carried)

	// Disabled compatibility calls for the unused upstream wheel manager.
	void ClearKey(std::uint32_t);
	void ClearSlot(int);
	bool ClearAllNativeKeys();
	bool SetKey(std::uint32_t, int);

	std::string Identity();                           // what the wheel files are keyed on: the save's CharacterId, else PlayerName() (IWP-039); bSavingByPlayerName: the name without the seed
	std::string CharacterId();                        // the save's CharacterId as "XXXXXXXX-XXXXXXXX-XXXXXXXX-XXXXXXXX", "" while the game reports none
	std::string PlayerName();                         // the character the wheels are saved under

	// what can be seen of an item from outside: how many are carried and whether one is worn (a use of its quick key
	// changes one of the two - equipped, unequipped, drunk, read off the stack). Reads only: any thread.
	struct State
	{
		bool carried = false;
		int  count = 0;
		bool worn = false;
		bool operator==(const State&) const = default;
	};
	State StateOf(std::uint32_t a_formID);
	std::string Describe(const State& a_state);       // "x1, worn" / "not carried"

	// puts the item on (its quick-keyed instance), on the TES thread: RB / A on the inventory wheel, at once
	void EquipKeyed(std::uint32_t a_formID);

	// takes the item off (the worn instance, the quick-keyed one first), on the TES thread: RB / A / closing on the slot of an item already worn
	void UnequipKeyed(std::uint32_t a_formID);
	void ToggleKeyed(std::uint32_t a_formID);   // worn-state decision made at TES dispatch for repeated quick uses

	std::uint32_t WornAmmo();                   // the arrows worn now (0 = none); no bow needed. Reads only
	void EquipAmmo(std::uint32_t a_formID);     // puts those arrows on as the whole stack, on the TES thread (nothing if worn already)
	bool IsScroll(std::uint32_t a_formID);

}
