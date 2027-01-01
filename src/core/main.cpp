// Improved Wheel Menu (Oblivion Remastered) - entry point.
// SPDX-License-Identifier: GPL-3.0-or-later

#include "favourites/Favourites.h"
#include "input/Controls.h"
#include "game/Inventory.h"
#include "game/Menus.h"
#include "input/Pad.h"
#include "game/QuickKeys.h"
#include "game/Rows.h"
#include "game/SessionContext.h"
#include "core/Settings.h"
#include "slowtime/SlowTime.h"
#include "engine/TesThread.h"
#include "wheels/Wheels.h"

#include "twin/Touch.h"
#include "twin/RowMarks.h"

namespace
{
    void OnMessage(OBSE::MessagingInterface::Message* msg)
    {
        if (!msg || msg->type != OBSE::MessagingInterface::kPostLoad) return;
        quickkeys::Install(nullptr);
        pad::SetFrameCallback([] {
            static auto next = std::chrono::steady_clock::now();
            static bool installed = false;
            const auto now = std::chrono::steady_clock::now();
            if (now >= next) {
                next = now + 200ms;
                quickkeys::Tick();
                menus::Tick();
                rows::Tick();
                twin::watchRows();
                if (!installed) {
                    installed = true;
                    if (!testhread::Install()) logger::error("Twin Wheels: game action queue unavailable");
                }
            }
        });
        if (pad::Install()) twin::start();
    }
}

OBSE_PLUGIN_LOAD(const OBSE::LoadInterface* a_obse)
{
	OBSE::Init(a_obse);
	settings::Load();
	testhread::SetSessionSource(&sessioncontext::Current);
	{
		const auto level = static_cast<spdlog::level::level_enum>(std::clamp(settings::Get().logLevel, 0, 4));
		logger::set_level(level, logger::level::info);
	}
	logger::info("Twin Wheels (Improved Wheels Plus {}) loaded (Oblivion Remastered)", IWM_VERSION);

	if (auto* messaging = OBSE::GetMessagingInterface()) {
		if (!messaging->RegisterListener(&OnMessage)) {
			logger::error("OBSE messaging: listener refused - the quick keys hook will not be installed");
		}
	} else {
		logger::error("OBSE messaging interface missing - the quick keys hook will not be installed");
	}
	return true;
}
