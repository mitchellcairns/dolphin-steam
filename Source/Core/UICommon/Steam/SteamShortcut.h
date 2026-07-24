// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <string>
#include <vector>

namespace UICommon
{
class SteamShortcutManager
{
public:
  struct Shortcut
  {
    uint32_t appid = 0;
    std::string app_name;
    std::string exe_path;
    std::string start_dir;
    std::string icon_path;
    std::string launch_options;
  };

  static std::string FindSteamUserDataPath();
  static bool AddGameShortcut(const std::string& game_title, const std::string& game_path,
                              const std::string& icon_path = "");
  // Updates only the LaunchOptions of an existing shortcut matched by app_name - leaves Exe,
  // StartDir, and everything else untouched. Returns false (no-op, no restart) if no shortcut
  // with that app_name exists; this never creates new entries.
  static bool SetShortcutLaunchOptions(const std::string& app_name,
                                       const std::string& launch_options);
  static bool WriteShortcutsVDF(const std::string& vdf_path, const std::vector<Shortcut>& shortcuts);
  static std::vector<Shortcut> ReadShortcutsVDF(const std::string& vdf_path);
  static void RestartSteam();

  // Forces Steam Input on (UseSteamControllerConfig) for the given app ID in every Steam user's
  // localconfig.vdf, inserting a new "apps"/<appid> entry if one doesn't already exist. Backs up
  // each localconfig.vdf before touching it. Called automatically by AddGameShortcut().
  static bool ForceEnableSteamInputForApp(uint32_t appid);

  // Writes GCPad1-GCPad4 bound to SteamInput/0/Controller .. SteamInput/3/Controller with the
  // SteamInput backend's control names. Backs up any existing GCPadNew.ini first. Called by
  // AddGameShortcut() so shortcut installs don't leave pads on XInput (which Steam Input hides).
  static bool WriteDefaultFourPlayerSteamInputConfig();
};
}  // namespace UICommon
