#include "bo2zm_script_manager.h"
#include "bo2zm_gsc_catalog.h"
#include "bo2zm_autoexec.h"
#include "bo2zm_launch_options.h"
#include "bo2zm_mode.h"
#include "bo2zm_settings.h"

#include <algorithm>
#include <mutex>
#include <vector>
#include <rex/cvar.h>
#include <rex/filesystem.h>
#include <rex/logging.h>
#include <rex/platform/process.h>
#include <rex/ui/guide.h>

REXCVAR_DEFINE_STRING(bo2zm_gsc_mod, "", "BO2", "Initial Zombies mod folder; the Guide's saved choice takes priority")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_STRING(bo2mp_gsc_mod, "", "BO2", "Initial Multiplayer mod folder; the Guide's saved choice takes priority")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_STRING(bo2zm_gsc_mods_root, "", "BO2", "Mod root; empty uses mods in the support folder")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(bo2zm_gsc_legacy_sizes, false, "BO2", "Accept legacy GSC code-size omissions and header literals")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

namespace bo2zm::scripts {
namespace {
std::mutex mutex;
std::vector<std::string> mods;
std::string selected, configured, missing, status = "Disabled";
bool map_restart = false, pending_change = false;

gsc::ScriptMode TargetMode() {
#if defined(BO2_GAME_CAMPAIGN)
  return gsc::ScriptMode::Zombies;
#else
  return mode::IsZombies() ? gsc::ScriptMode::Zombies : gsc::ScriptMode::Multiplayer;
#endif
}
const char* SelectionKey() {
  return TargetMode() == gsc::ScriptMode::Multiplayer ? "script_mod_mp" : "script_mod";
}
const char* ModeName() {
  return TargetMode() == gsc::ScriptMode::Multiplayer ? "Multiplayer" : "Zombies";
}

std::string Clean(std::string_view text, size_t limit = 180) {
  std::string result;
  for (const auto c : text.substr(0, limit))
    result += c >= 32 && c < 127 && c != '"' && c != ';' && c != '\\' ? c : ' ';
  return result;
}

bool Save(std::string_view mod);

void Refresh() {
  std::vector<std::string> found;
  try { found = gsc::ListMods(Root(), TargetMode()); }
  catch (const std::exception& e) {
    std::lock_guard lock(mutex);
    mods.clear();
    status = "Scan failed: " + Clean(e.what());
    return;
  }
  std::lock_guard lock(mutex);
  mods = std::move(found);
  if (!missing.empty() && std::find(mods.begin(), mods.end(), missing) != mods.end()) missing.clear();
  if (!selected.empty() && std::find(mods.begin(), mods.end(), selected) == mods.end()) {
    missing = selected;
    if (Save("")) {
      pending_change = true;
      status = "Missing mod " + missing + "; restart map to disable";
    } else {
      status = "Missing mod " + missing + "; could not clear selection";
    }
  }
}

bool Save(std::string_view mod) {
  if (!settings::SetAt(launch::SharedUserRoot() / "bo2zm_settings.txt", SelectionKey(), mod)) {
    status = "Could not save selection";
    return false;
  }
  selected = mod;
  return true;
}
}  // namespace

std::filesystem::path Root() {
  const auto override = REXCVAR_GET(bo2zm_gsc_mods_root);
  return override.empty() ? launch::SharedUserRoot() / "mods" : std::filesystem::path(override);
}
bool LegacySizes() { return REXCVAR_GET(bo2zm_gsc_legacy_sizes); }
std::string Selected() { std::lock_guard lock(mutex); return selected; }

void Boot() {
  {
    std::lock_guard lock(mutex);
    const auto saved = settings::GetAt(launch::SharedUserRoot() / "bo2zm_settings.txt", SelectionKey());
    selected = saved ? *saved : (TargetMode() == gsc::ScriptMode::Multiplayer ?
        REXCVAR_GET(bo2mp_gsc_mod) : REXCVAR_GET(bo2zm_gsc_mod));
    if (!selected.empty() && !gsc::ModName(selected)) {
      selected.clear(); status = "Invalid saved mod name";
    } else {
      status = selected.empty() ? "Disabled" : std::string("Selected for ") + ModeName();
    }
  }
  Refresh();
  rex::ui::guide::RegisterListProvider("bo2.mods", [] {
    std::vector<rex::ui::guide::Item> items;
    std::vector<std::string> available;
    {
      std::lock_guard lock(mutex);
      available = mods;
      items.push_back(rex::ui::guide::Info("Status", [] {
        std::lock_guard lock(mutex);
        return status;
      }));
      if (!missing.empty()) {
        const auto label = "Missing mod: " + missing;
        items.push_back(rex::ui::guide::Info(label, [] {
          return std::string("Removed from disk; selection cleared. Restart map to apply.");
        }));
      }
    }
    for (const auto& name : available) {
      items.push_back(rex::ui::guide::Toggle(name, [name] {
        std::lock_guard lock(mutex); return selected == name;
      }, [name](bool on) {
        std::lock_guard lock(mutex);
        const std::string next = on ? name : (selected == name ? "" : selected);
        if (next == selected) return;
        if (!Save(next)) return;
        missing.clear();
        pending_change = true;
        status = "Restart map to apply";
        rex::ui::guide::LogChange(name, on ? "On" : "Off");
      }, "GSC mod. Only one mod can be enabled at a time. Changes apply after Restart Map."));
    }
    items.push_back(rex::ui::guide::Toggle("Disabled", [] {
      std::lock_guard lock(mutex); return selected.empty();
    }, [](bool on) {
      if (!on) return;
      std::lock_guard lock(mutex);
      if (selected.empty() || !Save("")) return;
      missing.clear();
      pending_change = true;
      status = "Restart map to apply";
      rex::ui::guide::LogChange("Mods", "Off");
    }, "Turn off all GSC mods. Restart the map to apply."));
    items.push_back(rex::ui::guide::Action("Restart Map", [] {
      std::lock_guard lock(mutex);
      map_restart = true;
      pending_change = false;
      status = "Restarting map";
      rex::ui::guide::LogChange("Restart Map", "requested");
    }, "Reload the current map with the saved mod selection."));
    items.push_back(rex::ui::guide::Action("Open mods folder", [] {
      const auto folder = Root();
      std::error_code ec;
      std::filesystem::create_directories(folder, ec);
      const std::vector<std::string> args{folder.string()};
      auto result = rex::platform::Relaunch("/usr/bin/open", args);
      if (!result) REXLOG_WARN("[scripts] could not open mods folder {}: {}", folder.string(), result.error().message);
      else REXLOG_INFO("[scripts] opened mods folder {}", folder.string());
      Refresh();
    }, Root().string()));
    return items;
  }, Refresh);
}
void Configured(std::string_view mod) {
  std::lock_guard lock(mutex);
  configured = mod;
  pending_change = false;
  status = mod.empty() ? "Disabled" : std::string("Enabled in ") + ModeName();
}
void Rejected(std::string_view reason) {
  std::lock_guard lock(mutex);
  status = "Not loaded: " + Clean(reason);
}
void SkippedMap(std::string_view maps) {
  std::lock_guard lock(mutex);
  configured.clear();
  status = "Inactive here; only on maps: " + Clean(maps);
}

void EveryFrame(PPCContext& ctx, uint8_t* base) {
  bool do_map_restart;
  {
    std::lock_guard lock(mutex);
    do_map_restart = map_restart;
    map_restart = false;
  }
  if (do_map_restart) {
    REXLOG_INFO("[scripts] restarting map to apply saved selection");
    autoexec::ExecuteCommands(ctx, base, "map_restart");
  }
}
}  // namespace bo2zm::scripts
