// The port's own settings in the Extras menu (games/bo2/src/ui/menus.lua). Cheats are game patch files now (the
// Guide's Patches / Cheats page, rex/system/game_patches.h); the port still turns sv_cheats on (bo2zm_sv_cheats in
// bo2zm_autoexec.cpp) for the game's own cheat-protected dvars.
//
// Adding a setting: a row in kOptions (bo2zm_extras.cpp) and an item in one of the menu's ExtrasPages.

#pragma once

#include <cstdint>
#include <string_view>

#include <rex/ppc.h>

namespace bo2zm::extras {

// From the game's main-frame hook: loads saved settings and publishes menu index
// values. Personal settings use bo2zm_p<controller>_<name>_ui; legacy
// bo2zm_<name>_ui follows the primary player. Only existing preferences are saved.
void EveryFrame(PPCContext& ctx, uint8_t* base);
// From the start of the game's per-frame hook: in a match with FPS CAP below 60, waits until the frame's time at that
// rate is up.
void PaceFrame();

// Compatibility commands without a controller default to the primary player.
// Values accept a menu index or a name (off/on, noclip/ufo).
bool RunCommand(std::string_view name, std::string_view argument);

// The command bridge resolves an active controller before calling this. The settings are the console's: only the
// primary local player (or local -1) changes them.
bool RunPlayerCommand(int local, std::string_view name, std::string_view argument);

// Registers the BO2 pages of the SDK's Guide overlay (rex/ui/guide.h): every Extras setting. The Guide runs on
// the UI thread, so its changes queue a command that EveryFrame runs on the game's thread through RunCommand, the same path the Extras menu takes. From OnPostSetup.
void RegisterGuidePages();

}  // namespace bo2zm::extras
