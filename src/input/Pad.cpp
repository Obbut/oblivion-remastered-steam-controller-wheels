#include "twin/Touch.h"
#include "input/Pad.h"
#include "core/ReadMemo.h"
#include "slowtime/SlowTime.h"
#include <Xinput.h>

namespace pad
{
	namespace
	{
		using XInputGetState_t = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);
		XInputGetState_t g_previous = nullptr;    // what the game's import pointed at before us (Steam's, or AMF's gate)
		std::atomic<bool> g_installed{ false };
		std::string g_previousTarget;
		std::atomic<FrameCallback> g_frameCallback{ nullptr };

		// The game's own reads come from its main thread (the one OBSE loads plugins on and the one ProcessEvent runs
		// on). Another thread reads through the same import too (seen 2026-09-29: a queued A press was consumed on it and
		// ran the assign there) - it is passed straight through, untouched, so every rule and every inventory change
		// stays on the game thread.
		DWORD g_gameThread = 0;
        // We use the upstream game-thread callback only. Only the X clear shortcut can consume a gamepad button.
        DWORD WINAPI Chained(DWORD user, XINPUT_STATE* state)
        {
            static thread_local bool inside = false;
            DWORD rc=g_previous ? g_previous(user, state) : ERROR_DEVICE_NOT_CONNECTED;
            if (user == 0 && !inside && GetCurrentThreadId() == g_gameThread) {
                readmemo::Scope scope;
                inside = true;
                if (auto callback = g_frameCallback.load(std::memory_order_acquire)) callback();
                WORD buttons=rc==ERROR_SUCCESS && state ? state->Gamepad.wButtons : 0;
                twin::tick(buttons);
                slowtime::Tick();
                if (rc==ERROR_SUCCESS && state) {
                    static DWORD offset=0;
                    static WORD previousMask=0;
                    const WORD mask=(buttons ^ state->Gamepad.wButtons) & XINPUT_GAMEPAD_X;
                    if (mask!=previousMask) ++offset;
                    previousMask=mask;
                    state->Gamepad.wButtons ^= mask;
                    state->dwPacketNumber+=offset;
                }
                inside = false;
            }
            return rc;
        }

		std::string ModuleOf(const void* a_p)
		{
			HMODULE m = nullptr;
			wchar_t w[MAX_PATH]{};
			if (a_p && GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<LPCWSTR>(a_p), &m) && m &&
				GetModuleFileNameW(m, w, MAX_PATH)) {
				return std::filesystem::path(w).filename().string();
			}
			return "an unknown module";
		}
	}

	bool Install()
	{
		if (g_installed.load()) {
			return true;
		}
		static bool s_tried = false;
		if (s_tried) {
			return false;
		}
		s_tried = true;
		g_gameThread = GetCurrentThreadId();   // Install runs at OBSE's post-load, on the game's main thread
		// Wine and Proton answer this ntdll export; a Steam Deck report then says what it runs on.
		if (const auto ntdll = GetModuleHandleW(L"ntdll.dll")) {
			using WineVersion_t = const char*(__cdecl*)();
			if (const auto wineVersion = reinterpret_cast<WineVersion_t>(GetProcAddress(ntdll, "wine_get_version"))) {
				const char* v = wineVersion();
				logger::info("pad: running under Wine / Proton {} (the game thread is {})", v ? v : "(no version)", g_gameThread);
			}
		}
		auto* base = reinterpret_cast<std::uint8_t*>(GetModuleHandleW(nullptr));
		const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
		const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
		const auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
		if (!dir.VirtualAddress) {
			logger::error("pad: the game has no import table - no controller rules");
			return false;
		}
		for (auto* desc = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress); desc->Name; ++desc) {
			const char* dll = reinterpret_cast<const char*>(base + desc->Name);
			if (_strnicmp(dll, "xinput", 6) != 0) {
				continue;
			}
			auto* names = reinterpret_cast<const IMAGE_THUNK_DATA64*>(base + (desc->OriginalFirstThunk ? desc->OriginalFirstThunk : desc->FirstThunk));
			auto* slots = reinterpret_cast<IMAGE_THUNK_DATA64*>(base + desc->FirstThunk);
			for (; names->u1.AddressOfData; ++names, ++slots) {
				const bool match = IMAGE_SNAP_BY_ORDINAL64(names->u1.Ordinal)
				                       ? IMAGE_ORDINAL64(names->u1.Ordinal) == 2
				                       : std::strcmp(reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base + names->u1.AddressOfData)->Name, "XInputGetState") == 0;
				if (!match) {
					continue;
				}
				auto* slot = reinterpret_cast<XInputGetState_t*>(&slots->u1.Function);
				DWORD old = 0;
				if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old)) {
					logger::error("pad: the import slot could not be made writable ({})", GetLastError());
					return false;
				}
				g_previous = *slot;
				*slot = &Chained;
				VirtualProtect(slot, sizeof(void*), old, &old);
				g_previousTarget = ModuleOf(reinterpret_cast<const void*>(g_previous));
				g_installed.store(true);
				logger::info("pad: the game's {} XInputGetState import now runs the wheel's controller rules (previously {} in {})",
					dll, reinterpret_cast<const void*>(g_previous), g_previousTarget);
				return true;
			}
		}
		logger::error("pad: the game imports no XInputGetState - no controller rules");
		return false;
	}

	void SetFrameCallback(FrameCallback a_callback)
	{
		g_frameCallback.store(a_callback, std::memory_order_release);
	}

}
