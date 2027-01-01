# Twin Wheels for Steam Controller and Steam Deck

[![Windows build and tests](https://github.com/Obbut/oblivion-remastered-steam-controller-wheels/actions/workflows/build.yml/badge.svg?branch=main)](https://github.com/Obbut/oblivion-remastered-steam-controller-wheels/actions/workflows/build.yml)

Twin Wheels turns each trackpad on the **2026 Steam Controller** or **Steam Deck** into an eight-slot shortcut wheel for **The Elder Scrolls IV: Oblivion Remastered**. Your original LB Quick Keys wheel stays unchanged, giving you 24 shortcuts in total.

**[Download Twin Wheels on Nexus Mods](https://www.nexusmods.com/oblivionremastered/mods/5962)**

> [!IMPORTANT]
> **Keep Steam Input enabled. Set both trackpads to None.**
>
> In Steam, open Oblivion Remastered's **Controller Layout → Edit Layout → Trackpads**. Set **Left Trackpad Behavior** and **Right Trackpad Behavior** to **None**. Clear any remaining trackpad click bindings. Twin Wheels reads the pads directly. Vortex and manual installs both leave your Steam Input layout alone.

![Cycling through spells, switching trackpad wheels and returning to Shocking Touch outside the Imperial City](docs/switch-wheels.gif)

The plugin reads touch and pressure directly from the 2026 controller (Triton) on Windows and from the built-in pads on Steam Deck. Steam Input handles the rest of the layout. The 2015 Steam Controller is unsupported.

## Using the wheels

**Try it with a spell.** Open Magic, highlight a spell, touch the left pad at twelve o'clock, then press and release. Back in the world, repeat the gesture to ready that spell. Cast with your usual button.

| To do this | Use this gesture |
| --- | --- |
| Preview a wheel | Touch either pad and slide around the ring. The center is neutral. |
| Choose a slot | Press to lock the direction. Release pressure to activate it. Keep touching to make another choice. |
| Cancel | Lift without pressing. |
| Switch pads | Touch the other pad, then lift the first thumb. |
| Assign or replace | Highlight an Inventory or Magic entry, then click a direction on either pad. |
| Clear | Assign the same entry to the same slot again, or press X over the slot in the assignment wheel. |

Both wheels start empty. Mix spells, scrolls, equipment, ammo and consumables on either one. Moving an entry to another pad slot clears its previous slot. The original Quick Keys assignments stay independent. The menus mark assigned rows with the game's own indicators.

**Assigning a scroll.** The Chameleon scroll goes into the empty slot on the left of the wheel. The highlight stays on the scroll in the Magic menu.

![Selecting Chameleon in Magic and assigning the scroll to slot seven](docs/assign-chameleon.gif)

## Setup

Developed on the Steam version **1.512.105.0** with [OBSE64](https://www.nexusmods.com/oblivionremastered/mods/282) 0.2.2 and [Address Library for OBSE Plugins](https://www.nexusmods.com/oblivionremastered/mods/4475). Other game versions are untested.

1. Install OBSE64 and the Address Library. Configure the game's Steam launch to load OBSE64. Close the game before installing Twin Wheels.
   - **Steam Deck** — Use this as the game's launch option to start OBSE64:

     ```text
     bash -c 'exec "${@/OblivionRemastered.exe/OblivionRemastered/Binaries/Win64/obse64_loader.exe}"' -- %command%
     ```
2. Install Twin Wheels using one of these methods.
   - **Vortex** — With the [Oblivion Remastered extension](https://www.nexusmods.com/site/mods/1270) active, install the mod archive, enable it and deploy. Select the Windows ZIP if you use **Install From File**.
   - **Manual** — Extract [TwinWheels-windows-x64.zip](https://github.com/Obbut/oblivion-remastered-steam-controller-wheels/releases/latest/download/TwinWheels-windows-x64.zip) into the game folder so the existing `OblivionRemastered` directory merges with the one in the ZIP.
3. Confirm both trackpads are set to **None** as described above. Launch through Steam with the controller connected. Open Inventory or Magic to make your first assignment.

**Compatibility.** Twin Wheels and Improved Wheels Plus use the same DLL and INI filenames. Back up your settings and disable Improved Wheels Plus before installing Twin Wheels.

Check that `ImprovedWheelMenu.dll` and `ImprovedWheelMenu.ini` are directly inside `OblivionRemastered\Binaries\Win64\OBSE\Plugins`.

### Adjust the feel

Edit `ImprovedWheelMenu.ini` with the game closed. Under `[Trackpads]`, raise `uClickPressure` above the default of `4000` for a firmer click, lower it for a lighter click, or use `0` for the controller's own click signal. `uDeckClickPressure` does the same on Steam Deck. The file explains each setting. Set `bClickHaptics=0` to disable the press and release pulses. Under `[Wheel]`, `uSlowTimePercent=10` slows gameplay to 10% while a pad wheel is open. Set `bSlowTime=0` to keep normal speed. Updating the mod replaces this file, so keep a copy of your changes.

### Saves and troubleshooting

- **Assignments are part of your savegame.** Saving stores both wheels, loading brings back the wheels from that save, and they travel with the save file. Changes you never saved are gone after a reload, like everything else.
- **Updating from 1.0** imports your existing wheels the first time you load a character. They become part of the next save you make. Saves from before 1.1 use the character's most recent layout.
- A copy of the latest layout stays in `OBSE\Plugins\TwinWheels\`. Older saves and version 1.0 use it. Slots refer to game form IDs, so check them after changing your load order.
- If the pads do nothing, check `Documents\My Games\Oblivion Remastered\OBSE\Logs\ImprovedWheelMenu.log` for the Twin Wheels load and controller messages. If touching a pad also moves the camera, check the per-game Steam Input bindings.
- To uninstall, close the game. Remove the mod in Vortex and deploy, or remove the DLL and INI if you installed manually. Restore your previous Steam Input layout. Your saves keep one small text entry that the game ignores. Reinstalling the mod picks it up again.

## Build from source

Use Windows x64, Visual Studio 2022 with C++ and the Windows SDK, and [xmake](https://xmake.io/) 3.0 or later.

```powershell
git clone --recurse-submodules https://github.com/Obbut/oblivion-remastered-steam-controller-wheels.git
cd oblivion-remastered-steam-controller-wheels
xmake f -y -p windows -a x64 -m releasedbg
xmake build -y ImprovedWheelMenu
xmake build -y Tests
.\build\windows\x64\releasedbg\Tests.exe
```

Run `python .github/package.py` after building to create the install ZIP with the DLL, [default settings](local/ImprovedWheelMenu.ini) and notices.

Every push and pull request runs the Windows build and tests. A pushed tag such as `v1.2.3` sets the plugin version and publishes the tested install ZIP and a source ZIP including both submodules. Untagged builds use version `0.0.0`.

The [trackpad code](src/twin) handles controller input, gestures, wheel rendering, menu markers and character slots. The [tests](tests/TwinTests.cpp) exercise the input and assignment logic without launching the game.

## Credits and license

Twin Wheels is based on **[Improved Wheels Plus](https://github.com/cfa911/Oblivion-Remastered---Mod---Improved-Wheels-Plus)** by **cfa911** ([2.7.0 source](https://github.com/cfa911/Oblivion-Remastered---Mod---Improved-Wheels-Plus/tree/2d7191fcf45e51ba35d111331c7db3ab959a2813), [Nexus Mods](https://www.nexusmods.com/oblivionremastered/mods/5713)). That project builds on **[Improved Wheel Menu](https://github.com/ApocryphaRealm/ImprovedWheelMenuOR)** by **ApocryphaRealm**. Their work on the game's native radial menu, inventory and item use made these wheels possible.

I added the Steam Controller wheels, pressure and haptic handling, trackpad assignments and menu markers. [SteamlessController](https://github.com/ddeverill/SteamlessController/blob/main/src/steam/SteamController.cpp) provided a reference for the Triton haptic commands.

[GPL-3.0-or-later](LICENSE) with the [modding exception](EXCEPTIONS). See the [copyright notice](NOTICE.md) and [third-party notices](THIRD_PARTY_NOTICES.md).
