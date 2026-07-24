// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "UICommon/Steam/SteamShortcut.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#endif

#include <fmt/format.h>

#include "Common/FileUtil.h"
#include "Common/Hash.h"
#include "Common/Logging/Log.h"
#include "UICommon/Steam/SteamManager.h"

namespace UICommon
{
std::string SteamShortcutManager::FindSteamUserDataPath()
{
#ifdef _WIN32
  HKEY hKey;
  if (RegOpenKeyExA(HKEY_CURRENT_USER, "Software\\Valve\\Steam", 0, KEY_READ, &hKey) == ERROR_SUCCESS)
  {
    char path[MAX_PATH];
    DWORD pathSize = sizeof(path);
    if (RegQueryValueExA(hKey, "SteamPath", nullptr, nullptr, reinterpret_cast<LPBYTE>(path), &pathSize) == ERROR_SUCCESS)
    {
      RegCloseKey(hKey);
      std::string user_data = std::string(path) + "/userdata";
      if (File::Exists(user_data))
        return user_data;
    }
    RegCloseKey(hKey);
  }
#else
  const char* home = getenv("HOME");
  if (home)
  {
    std::string linux_path = std::string(home) + "/.steam/steam/userdata";
    if (File::Exists(linux_path))
      return linux_path;
  }
#endif
  return "";
}

static std::string FindSteamExePath()
{
#ifdef _WIN32
  HKEY hKey;
  if (RegOpenKeyExA(HKEY_CURRENT_USER, "Software\\Valve\\Steam", 0, KEY_READ, &hKey) == ERROR_SUCCESS)
  {
    char path[MAX_PATH];
    DWORD pathSize = sizeof(path);
    if (RegQueryValueExA(hKey, "SteamExe", nullptr, nullptr, reinterpret_cast<LPBYTE>(path), &pathSize) == ERROR_SUCCESS)
    {
      RegCloseKey(hKey);
      return std::string(path);
    }
    RegCloseKey(hKey);
  }
#endif
  return "";
}

static uint32_t CalculateSteamAppId(const std::string& exe, const std::string& app_name)
{
  // Must match Steam's own convention (crc32(exe + appname) | 0x80000000) exactly, not just be
  // internally consistent - confirmed against Steam ROM Manager's generateShortcutId(), which is
  // the same algorithm Steam's own client and every other non-Steam-shortcut tool uses.
  return Common::ComputeCRC32(exe + app_name) | 0x80000000u;
}

void SteamShortcutManager::RestartSteam()
{
#ifdef _WIN32
  INFO_LOG_FMT(COMMON, "Restarting Steam process to reload shortcuts.vdf...");
  system("taskkill /F /IM steam.exe >nul 2>&1");
  
  std::string steam_exe = FindSteamExePath();
  if (!steam_exe.empty() && File::Exists(steam_exe))
  {
    ShellExecuteA(NULL, "open", steam_exe.c_str(), NULL, NULL, SW_SHOW);
  }
#endif
}

bool SteamShortcutManager::AddGameShortcut(const std::string& game_title, const std::string& game_path,
                                           const std::string& icon_path)
{
  std::string user_data_path = FindSteamUserDataPath();
  if (user_data_path.empty())
  {
    ERROR_LOG_FMT(COMMON, "Failed to locate Steam user data directory.");
    return false;
  }

  // Iterate over user directories in userdata/
  std::vector<std::string> target_vdfs;
  for (const auto& entry : std::filesystem::directory_iterator(user_data_path))
  {
    if (entry.is_directory())
    {
      std::string config_dir = entry.path().string() + "/config";
      std::string vdf_file = config_dir + "/shortcuts.vdf";
      target_vdfs.push_back(vdf_file);
    }
  }

  if (target_vdfs.empty())
  {
    ERROR_LOG_FMT(COMMON, "No Steam user configuration directories found.");
    return false;
  }

  std::string exe_path = File::GetExePath();
  std::string exe_dir = std::filesystem::path(exe_path).parent_path().string();

  Shortcut new_shortcut;
  new_shortcut.app_name = game_title;
  new_shortcut.exe_path = exe_path;
  new_shortcut.start_dir = exe_dir;
  new_shortcut.icon_path = icon_path;
  new_shortcut.launch_options =
      fmt::format("-e \"{}\" --steam-mode", game_path);
  new_shortcut.appid = CalculateSteamAppId(exe_path, game_title);

  bool success = false;
  for (const auto& vdf_path : target_vdfs)
  {
    std::vector<Shortcut> shortcuts = ReadShortcutsVDF(vdf_path);

    // Check if already exists
    auto it = std::find_if(shortcuts.begin(), shortcuts.end(), [&](const Shortcut& s) {
      return s.app_name == game_title || s.launch_options == new_shortcut.launch_options;
    });

    if (it != shortcuts.end())
    {
      *it = new_shortcut; // Update existing entry
    }
    else
    {
      shortcuts.push_back(new_shortcut);
    }

    if (WriteShortcutsVDF(vdf_path, shortcuts))
    {
      INFO_LOG_FMT(COMMON, "Successfully added game '{}' to Steam shortcut at '{}'", game_title, vdf_path);
      success = true;
    }
  }

  if (success)
  {
    // Both of these are explicit, user-invoked setup steps for kiosk-mode multiplayer: force
    // Steam Input on for this specific shortcut (rather than leaving it unconfigured, which
    // falls back to unpredictable global defaults - see the SteamManager.cpp identity-mismatch
    // findings for why this matters), and make sure all 4 GC pad slots have a working default
    // regardless of what's already in GCPadNew.ini.
    if (!ForceEnableSteamInputForApp(new_shortcut.appid))
    {
      WARN_LOG_FMT(COMMON, "Could not force-enable Steam Input for app id {}", new_shortcut.appid);
    }
    // The shortcut's own app id above controls Steam Input's *config selection* (which template
    // to bind), but controller *activation* for this running process is keyed to whatever app id
    // our own Steamworks session actually identifies as (SteamManager::STEAM_APP_ID) - confirmed
    // via Steam's own controller.txt log showing "Queueing activation for controller: 0 app:
    // <STEAM_APP_ID>" stuck indefinitely while that app id had no UseSteamControllerConfig entry
    // at all. Force it on here too so both halves of the split agree.
    if (!ForceEnableSteamInputForApp(STEAM_APP_ID))
    {
      WARN_LOG_FMT(COMMON, "Could not force-enable Steam Input for app id {}", STEAM_APP_ID);
    }
    if (!WriteDefaultFourPlayerSteamInputConfig())
    {
      WARN_LOG_FMT(COMMON, "Could not write default 4-player SteamInput GCPad config");
    }
  }

  if (success)
  {
    RestartSteam();
  }

  return success;
}

bool SteamShortcutManager::SetShortcutLaunchOptions(const std::string& app_name,
                                                     const std::string& launch_options)
{
  std::string user_data_path = FindSteamUserDataPath();
  if (user_data_path.empty())
  {
    ERROR_LOG_FMT(COMMON, "Failed to locate Steam user data directory.");
    return false;
  }

  std::vector<std::string> target_vdfs;
  for (const auto& entry : std::filesystem::directory_iterator(user_data_path))
  {
    if (entry.is_directory())
    {
      target_vdfs.push_back(entry.path().string() + "/config/shortcuts.vdf");
    }
  }

  bool success = false;
  for (const auto& vdf_path : target_vdfs)
  {
    std::vector<Shortcut> shortcuts = ReadShortcutsVDF(vdf_path);

    auto it = std::find_if(shortcuts.begin(), shortcuts.end(),
                           [&](const Shortcut& s) { return s.app_name == app_name; });
    if (it == shortcuts.end())
      continue;

    it->launch_options = launch_options;

    if (WriteShortcutsVDF(vdf_path, shortcuts))
    {
      INFO_LOG_FMT(COMMON, "Updated LaunchOptions for Steam shortcut '{}' to '{}' at '{}'",
                  app_name, launch_options, vdf_path);
      success = true;
    }
  }

  if (success)
    RestartSteam();

  return success;
}

std::vector<SteamShortcutManager::Shortcut> SteamShortcutManager::ReadShortcutsVDF(const std::string& vdf_path)
{
  std::vector<Shortcut> shortcuts;
  if (!File::Exists(vdf_path))
    return shortcuts;

  std::ifstream file(vdf_path, std::ios::binary);
  if (!file.is_open())
    return shortcuts;

  std::string content((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
  if (content.size() < 11 || content.find("\x00shortcuts\x00") != 0)
    return shortcuts;

  size_t pos = 11;
  while (pos < content.size())
  {
    if (content[pos] == '\x08')
      break;

    if (content[pos] != '\x00')
    {
      pos++;
      continue;
    }
    pos++;

    size_t key_end = content.find('\x00', pos);
    if (key_end == std::string::npos)
      break;
    pos = key_end + 1;

    Shortcut sc;
    while (pos < content.size())
    {
      uint8_t type = static_cast<uint8_t>(content[pos++]);
      if (type == 0x08)
        break;

      size_t field_key_end = content.find('\x00', pos);
      if (field_key_end == std::string::npos)
        break;

      std::string field_name = content.substr(pos, field_key_end - pos);
      pos = field_key_end + 1;

      if (type == 0x01)
      {
        size_t val_end = content.find('\x00', pos);
        if (val_end == std::string::npos)
          break;
        std::string val = content.substr(pos, val_end - pos);
        pos = val_end + 1;

        if (field_name == "AppName") sc.app_name = val;
        else if (field_name == "Exe") sc.exe_path = val;
        else if (field_name == "StartDir") sc.start_dir = val;
        else if (field_name == "icon") sc.icon_path = val;
        else if (field_name == "LaunchOptions") sc.launch_options = val;
      }
      else if (type == 0x02)
      {
        if (field_name == "appid" && pos + 4 <= content.size())
        {
          int32_t val = 0;
          std::memcpy(&val, content.data() + pos, sizeof(val));
          sc.appid = static_cast<uint32_t>(val);
        }
        pos += 4;
      }
      else if (type == 0x00)
      {
        while (pos < content.size() && static_cast<uint8_t>(content[pos]) != 0x08)
          pos++;
        if (pos < content.size())
          pos++;
      }
    }

    if (!sc.app_name.empty())
      shortcuts.push_back(sc);
  }

  return shortcuts;
}

bool SteamShortcutManager::WriteShortcutsVDF(const std::string& vdf_path, const std::vector<Shortcut>& shortcuts)
{
  std::filesystem::create_directories(std::filesystem::path(vdf_path).parent_path());
  std::ofstream file(vdf_path, std::ios::binary | std::ios::trunc);
  if (!file.is_open())
    return false;

  // Write VDF header: \x00shortcuts\x00
  file.write("\x00shortcuts\x00", 11);

  int index = 0;
  for (const auto& sc : shortcuts)
  {
    file.put('\x00'); // type: map
    std::string key_str = std::to_string(index++);
    file.write(key_str.c_str(), key_str.size() + 1);

    auto write_string_kv = [&](const char* key, const std::string& val) {
      file.put('\x01'); // type: string
      file.write(key, strlen(key) + 1);
      file.write(val.c_str(), val.size() + 1);
    };

    auto write_int_kv = [&](const char* key, int32_t val) {
      file.put('\x02'); // type: int32
      file.write(key, strlen(key) + 1);
      file.write(reinterpret_cast<const char*>(&val), sizeof(val));
    };

    uint32_t appid_val = sc.appid != 0 ? sc.appid : CalculateSteamAppId(sc.exe_path, sc.app_name);
    write_int_kv("appid", static_cast<int32_t>(appid_val));
    write_string_kv("AppName", sc.app_name);
    write_string_kv("Exe", sc.exe_path);
    write_string_kv("StartDir", sc.start_dir);
    write_string_kv("icon", sc.icon_path);
    write_string_kv("ShortcutPath", "");
    write_string_kv("LaunchOptions", sc.launch_options);
    write_int_kv("IsHidden", 0);
    write_int_kv("AllowDesktopConfig", 1);
    write_int_kv("AllowOverlay", 1);
    write_int_kv("OpenVR", 0);
    write_int_kv("Devkit", 0);
    write_string_kv("DevkitGameID", "");
    write_int_kv("DevkitOverrideAppId", 0);
    write_int_kv("LastPlayTime", 0);
    write_string_kv("FlatpakAppID", "");
    write_string_kv("sortas", "");

    // Empty tags section: \x00tags\x00\x08
    file.write("\x00tags\x00\x08", 7);

    file.put('\x08'); // end of map item
  }

  file.write("\x08\x08", 2); // end of shortcuts map
  return true;
}

namespace
{
// Builds one [GCPadN] section bound to SteamInput/<index>/Controller using the control names
// registered by InputCommon/ControllerInterface/SteamInput/SteamInput.cpp.
std::string BuildSteamInputGCPadSection(int pad_number, int steam_index)
{
  // Digital L/R from SteamInput click buttons; Threshold 100% so Dolphin does not
  // re-threshold analog axes (Steam/backend owns analog→click).
  return "[GCPad" + std::to_string(pad_number) + "]\n" +
         "Device = SteamInput/" + std::to_string(steam_index) + "/Controller\n"
         "Buttons/A = A\n"
         "Buttons/B = B\n"
         "Buttons/X = X\n"
         "Buttons/Y = Y\n"
         "Buttons/Z = Z\n"
         "Buttons/Start = Start\n"
         "Main Stick/Up = `Left Y+`\n"
         "Main Stick/Down = `Left Y-`\n"
         "Main Stick/Left = `Left X-`\n"
         "Main Stick/Right = `Left X+`\n"
         "Main Stick/Calibration = 100.00 99.97 99.94 99.98 100.00 99.96 99.98 99.98 100.00 "
         "99.96 99.97 99.97 100.00 99.99 99.99 100.00 100.00 99.99 99.98 100.00 100.00 99.98 "
         "99.96 99.89 100.00 99.95 99.97 99.99 100.00 99.96 99.99 99.99\n"
         "C-Stick/Up = `Right Y+`\n"
         "C-Stick/Down = `Right Y-`\n"
         "C-Stick/Left = `Right X-`\n"
         "C-Stick/Right = `Right X+`\n"
         "C-Stick/Calibration = 100.00 99.86 99.86 99.92 100.00 99.89 100.00 99.99 100.00 "
         "99.92 99.93 99.95 100.00 99.93 100.00 99.99 100.00 99.95 99.99 99.98 100.00 99.72 "
         "99.81 99.93 100.00 99.89 99.82 99.64 100.00 99.99 99.86 99.80\n"
         "Triggers/Dead Zone = 0.\n"
         "Triggers/Threshold = 100.\n"
         "Triggers/L = L\n"
         "Triggers/R = R\n"
         "Triggers/L-Analog = `Trigger L`\n"
         "Triggers/R-Analog = `Trigger R`\n"
         "D-Pad/Up = `D-Pad N`\n"
         "D-Pad/Down = `D-Pad S`\n"
         "D-Pad/Left = `D-Pad W`\n"
         "D-Pad/Right = `D-Pad E`\n";
}

// Returns the index (relative to `from`) of the '}' matching the '{' at position `from`, or
// std::string::npos if unbalanced.
size_t FindMatchingBrace(const std::string& content, size_t open_pos)
{
  int depth = 0;
  for (size_t i = open_pos; i < content.size(); ++i)
  {
    if (content[i] == '{')
      ++depth;
    else if (content[i] == '}')
    {
      --depth;
      if (depth == 0)
        return i;
    }
  }
  return std::string::npos;
}

// Finds `quoted_key` (e.g. "\"apps\"") followed by the next '{', searching within
// [from_pos, end_pos). Returns the position of that '{', or npos.
size_t FindBlockOpenBrace(const std::string& content, const std::string& quoted_key,
                          size_t from_pos, size_t end_pos)
{
  const size_t key_pos = content.find(quoted_key, from_pos);
  if (key_pos == std::string::npos || key_pos >= end_pos)
    return std::string::npos;
  const size_t brace_pos = content.find('{', key_pos);
  if (brace_pos == std::string::npos || brace_pos >= end_pos)
    return std::string::npos;
  return brace_pos;
}
}  // namespace

bool SteamShortcutManager::WriteDefaultFourPlayerSteamInputConfig()
{
  const std::string config_dir = File::GetUserPath(D_CONFIG_IDX);
  File::CreateDir(config_dir);
  const std::string gcpad_path = config_dir + "GCPadNew.ini";

  if (File::Exists(gcpad_path))
    File::Copy(gcpad_path, gcpad_path + ".bak-steam-shortcut", /*overwrite_existing*/ true);

  std::string content;
  for (int i = 0; i < 4; ++i)
    content += BuildSteamInputGCPadSection(i + 1, i);

  if (!File::WriteStringToFile(gcpad_path, content))
  {
    ERROR_LOG_FMT(COMMON, "Failed to write default 4-player SteamInput config to '{}'", gcpad_path);
    return false;
  }

  INFO_LOG_FMT(COMMON, "Wrote default 4-player SteamInput GCPad config to '{}'", gcpad_path);
  return true;
}

bool SteamShortcutManager::ForceEnableSteamInputForApp(uint32_t appid)
{
  const std::string user_data_path = FindSteamUserDataPath();
  if (user_data_path.empty())
  {
    ERROR_LOG_FMT(COMMON, "Failed to locate Steam user data directory.");
    return false;
  }

  // localconfig.vdf's "apps" dictionary keys non-Steam shortcuts by the *signed* 32-bit
  // reinterpretation of the appid (confirmed against Steam ROM Manager's shortcutifyAppId(),
  // which every working non-Steam-shortcut controller tool relies on) - not the unsigned value
  // used everywhere else (shortcuts.vdf's appid field, the rungameid GameID, this file's own log
  // lines). Writing the unsigned string here means Steam's own lookup for this key never finds
  // what we wrote.
  const std::string quoted_appid =
      "\"" + std::to_string(static_cast<int32_t>(appid)) + "\"";
  bool any_success = false;

  for (const auto& entry : std::filesystem::directory_iterator(user_data_path))
  {
    if (!entry.is_directory())
      continue;

    const std::string vdf_path = entry.path().string() + "/config/localconfig.vdf";
    if (!File::Exists(vdf_path))
      continue;

    std::ifstream in(vdf_path, std::ios::binary);
    if (!in.is_open())
      continue;
    std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    in.close();

    const size_t software_brace = FindBlockOpenBrace(content, "\"Software\"", 0, content.size());
    if (software_brace == std::string::npos)
      continue;
    const size_t software_end = FindMatchingBrace(content, software_brace);
    if (software_end == std::string::npos)
      continue;

    const size_t valve_brace = FindBlockOpenBrace(content, "\"Valve\"", software_brace, software_end);
    if (valve_brace == std::string::npos)
      continue;
    const size_t valve_end = FindMatchingBrace(content, valve_brace);
    if (valve_end == std::string::npos)
      continue;

    const size_t steam_brace = FindBlockOpenBrace(content, "\"Steam\"", valve_brace, valve_end);
    if (steam_brace == std::string::npos)
      continue;
    const size_t steam_end = FindMatchingBrace(content, steam_brace);
    if (steam_end == std::string::npos)
      continue;

    const size_t apps_brace = FindBlockOpenBrace(content, "\"apps\"", steam_brace, steam_end);
    if (apps_brace == std::string::npos)
      continue;
    const size_t apps_end = FindMatchingBrace(content, apps_brace);
    if (apps_end == std::string::npos)
      continue;

    // Does an entry for this app id already exist within the apps block?
    size_t app_key_pos = content.find(quoted_appid, apps_brace);
    if (app_key_pos != std::string::npos && app_key_pos >= apps_end)
      app_key_pos = std::string::npos;

    std::string insertion;
    size_t insert_at;

    if (app_key_pos != std::string::npos)
    {
      const size_t app_brace = content.find('{', app_key_pos);
      if (app_brace == std::string::npos || app_brace >= apps_end)
        continue;
      const size_t app_end = FindMatchingBrace(content, app_brace);
      if (app_end == std::string::npos)
        continue;

      const size_t existing_key = content.find("\"UseSteamControllerConfig\"", app_brace);
      if (existing_key != std::string::npos && existing_key < app_end)
      {
        // Replace the existing value in place: key, then the next quoted string is the value.
        const size_t value_open = content.find('"', existing_key + strlen("\"UseSteamControllerConfig\""));
        if (value_open == std::string::npos || value_open >= app_end)
          continue;
        const size_t value_close = content.find('"', value_open + 1);
        if (value_close == std::string::npos || value_close >= app_end)
          continue;

        content.replace(value_open + 1, value_close - value_open - 1, "2");
        insert_at = std::string::npos; // no insertion needed
      }
      else
      {
        // App entry exists but has no UseSteamControllerConfig key yet - insert one right after
        // its opening brace.
        insertion = "\n\t\t\t\t\t\"UseSteamControllerConfig\"\t\t\"2\"";
        insert_at = app_brace + 1;
      }
    }
    else
    {
      // No entry for this app id at all - insert a whole new block right after "apps"'s opening
      // brace.
      insertion = "\n\t\t\t\t\"" + std::to_string(static_cast<int32_t>(appid)) + "\"\n\t\t\t\t{\n"
                 "\t\t\t\t\t\"UseSteamControllerConfig\"\t\t\"2\"\n\t\t\t\t}";
      insert_at = apps_brace + 1;
    }

    if (!insertion.empty())
      content.insert(insert_at, insertion);

    // Sanity check before ever writing back: this file is far more critical than shortcuts.vdf,
    // so refuse to write anything that isn't still brace-balanced.
    int depth = 0;
    bool balanced = true;
    for (char c : content)
    {
      if (c == '{')
        ++depth;
      else if (c == '}')
      {
        --depth;
        if (depth < 0)
        {
          balanced = false;
          break;
        }
      }
    }
    if (!balanced || depth != 0)
    {
      ERROR_LOG_FMT(COMMON, "Refusing to write '{}': brace balance check failed after edit",
                    vdf_path);
      continue;
    }

    File::Copy(vdf_path, vdf_path + ".bak-steam-shortcut", /*overwrite_existing*/ true);

    if (!File::WriteStringToFile(vdf_path, content))
    {
      ERROR_LOG_FMT(COMMON, "Failed to write '{}'", vdf_path);
      continue;
    }

    INFO_LOG_FMT(COMMON, "Forced Steam Input on for app id {} in '{}'", appid, vdf_path);
    any_success = true;
  }

  return any_success;
}
}  // namespace UICommon
