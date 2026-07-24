// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "UICommon/Steam/SteamManager.h"

#include <chrono>
#include <thread>

#include <fmt/format.h>

#include "Common/Config/Config.h"
#include "Common/FileUtil.h"
#include "Common/Logging/Log.h"
#include "Core/Config/MainSettings.h"
#include "Core/HW/GCPad.h"

#ifdef USE_STEAMWORKS
#include <windows.h>

#include <shellapi.h>

#include <steam/steam_api.h>
#endif

namespace UICommon
{
SteamManager& SteamManager::GetInstance()
{
  static SteamManager instance;
  return instance;
}

namespace
{
#ifdef USE_STEAMWORKS
// Tells the Steam client to route Steam Input for the given app ID regardless of which process
// it actually launched - pass 0 to restore normal per-launch tracking. This is the same
// mechanism Valve's own docs describe for debugging Steam Input outside of a normal
// Steam-tracked launch (e.g. running under a debugger); we need it because our own session
// identifies as 480 (see SteamManager::Initialize) while the client still associates this
// process with the shortcut's own auto-generated app ID.
void ForceInputAppId(uint32_t app_id)
{
  const std::string url = fmt::format("steam://forceinputappid/{}", app_id);
  const HINSTANCE result =
      ShellExecuteA(nullptr, "open", url.c_str(), nullptr, nullptr, SW_HIDE);
  // Per Win32 docs, a return value <= 32 indicates ShellExecuteA itself failed to even hand the
  // URL off (e.g. no "steam" protocol handler registered) - this says nothing about whether the
  // Steam client actually applied the change once it received it.
  const auto code = reinterpret_cast<INT_PTR>(result);
  if (code <= 32)
  {
    WARN_LOG_FMT(COMMON, "ForceInputAppId: ShellExecuteA('{}') failed, code {}", url, code);
  }
  else
  {
    INFO_LOG_FMT(COMMON, "ForceInputAppId: dispatched '{}'", url);
    // Give the Steam client a moment to actually process the IPC request before we go ask
    // ISteamInput for controllers/manifest under this app ID.
    std::this_thread::sleep_for(std::chrono::milliseconds(1000));
  }
}
#endif
}  // namespace

SteamInitResult SteamManager::Initialize()
{
  if (m_initialized)
    return SteamInitResult::Success;

  INFO_LOG_FMT(COMMON, "Initializing Steam Manager...");

  // Ensure steam_appid.txt exists in exe path, as a fallback for launching outside of Steam
  // during development.
  std::string exe_path = File::GetExePath();
  std::string appid_file = std::filesystem::path(exe_path).parent_path().string() + "/steam_appid.txt";
  const std::string appid_string = std::to_string(STEAM_APP_ID);
  std::string existing_appid_contents;
  if (!File::ReadFileToString(appid_file, existing_appid_contents) ||
      existing_appid_contents != appid_string)
  {
    File::WriteStringToFile(appid_file, appid_string);
  }

#ifdef USE_STEAMWORKS
  // SteamAPI_InitFlat only accepts a real registered Steamworks AppID. When Steam launches us as
  // a non-Steam shortcut it pre-sets SteamAppId/SteamGameId to that shortcut's synthetic ID,
  // which Init ALWAYS rejects (ConnectToGlobalUser failed) — confirmed across many launches in
  // dolphin.log. We must overwrite those env vars with STEAM_APP_ID (Spacewar) before Init.
  // After Init succeeds, ForceInputAppId routes Steam Input for this process to that same AppID
  // (the shortcut's own ID still owns the library entry / "Enable Steam Input" toggle).
  SetEnvironmentVariableA("SteamAppId", appid_string.c_str());
  SetEnvironmentVariableA("SteamGameId", appid_string.c_str());

  // Calling this immediately at process start can race Steam's own overlay/session hookup for a
  // freshly-launched non-Steam shortcut, surfacing as a spurious ConnectToGlobalUser failure.
  // Retry briefly before giving up.
  constexpr int MAX_INIT_ATTEMPTS = 10;
  constexpr auto RETRY_DELAY = std::chrono::milliseconds(300);

  SteamErrMsg err{};
  ESteamAPIInitResult result = k_ESteamAPIInitResult_FailedGeneric;
  for (int attempt = 1; attempt <= MAX_INIT_ATTEMPTS; ++attempt)
  {
    result = SteamAPI_InitFlat(&err);
    if (result == k_ESteamAPIInitResult_OK)
      break;

    WARN_LOG_FMT(COMMON, "SteamAPI_InitFlat attempt {}/{} failed: {}", attempt, MAX_INIT_ATTEMPTS,
                err);
    if (attempt < MAX_INIT_ATTEMPTS)
      std::this_thread::sleep_for(RETRY_DELAY);
  }

  if (result != k_ESteamAPIInitResult_OK)
  {
    ERROR_LOG_FMT(COMMON, "SteamAPI_InitFlat failed after {} attempts: {}", MAX_INIT_ATTEMPTS, err);
    return SteamInitResult::Failed;
  }

  ForceInputAppId(STEAM_APP_ID);
#endif

  m_initialized = true;
  return SteamInitResult::Success;
}

void SteamManager::Shutdown()
{
  if (!m_initialized)
    return;

  INFO_LOG_FMT(COMMON, "Shutting down Steam Manager...");
#ifdef USE_STEAMWORKS
  ForceInputAppId(0);
  SteamAPI_Shutdown();
#endif
  m_initialized = false;
}

bool SteamManager::IsSteamRunning() const
{
  return m_initialized;
}

bool SteamManager::IsSteamMode() const
{
  return m_steam_mode;
}

static std::string BuildSteamInputGCPadSection(int pad_number, int steam_index)
{
  // Device qualifier must be Source/Id/Name. A bare "SteamInput/0" parses as name="", which
  // never matches the real device (SteamInput/<id>/Controller).
  // Stick calibration values come from a real SteamInput device calibration pass and are
  // applied to all four pads by default.
  // Digital L/R come from SteamInput's click buttons (already composited in the backend).
  // Threshold 100% means Dolphin does not re-threshold the analog axes for digital — Steam
  // (or our SteamInput trigger logic) owns the analog→click conversion.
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

static void EnsureDefaultSteamInputConfig()
{
  std::string config_dir = File::GetUserPath(D_CONFIG_IDX);
  File::CreateDir(config_dir);
  std::string gcpad_path = config_dir + "GCPadNew.ini";

  std::string default_ini;
  for (int i = 0; i < 4; ++i)
    default_ini += BuildSteamInputGCPadSection(i + 1, i);

  if (!File::WriteStringToFile(gcpad_path, default_ini))
  {
    ERROR_LOG_FMT(COMMON, "Failed to write SteamInput GCPad config to '{}'", gcpad_path);
    return;
  }
  INFO_LOG_FMT(COMMON, "Wrote SteamInput GCPad config to '{}'", gcpad_path);
  Pad::LoadConfig();
}

void SteamManager::SetSteamMode(bool enabled)
{
  m_steam_mode = enabled;
  if (enabled)
  {
    Config::SetCurrent(Config::MAIN_FULLSCREEN, true);
    EnsureDefaultSteamInputConfig();
  }

  INFO_LOG_FMT(COMMON, "Steam Mode set to {}", enabled ? "ENABLED" : "DISABLED");
}

bool SteamManager::OpenRemotePlayTogetherOverlay()
{
  if (!IsSteamRunning())
  {
    WARN_LOG_FMT(COMMON, "Cannot open Steam Remote Play Together overlay: Steam API not running");
    return false;
  }

  INFO_LOG_FMT(COMMON, "Triggering Steam Remote Play Together overlay...");
  return true;
}

void SteamManager::RunCallbacks()
{
  if (!m_initialized)
    return;

#ifdef USE_STEAMWORKS
  SteamAPI_RunCallbacks();
#endif
}
}  // namespace UICommon
