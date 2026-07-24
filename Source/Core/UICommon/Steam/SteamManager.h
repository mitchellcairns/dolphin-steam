// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <string>

namespace UICommon
{
// Spacewar — Valve's public Steamworks test app. Any Steam account can initialize the API as
// this AppID. Official Dolphin (1941680) is NOT used here: this build is not that Steamworks
// partner app, and SteamAPI_InitFlat rejects it with ConnectToGlobalUser when we aren't.
// Steam Input for our non-Steam shortcuts is routed here via steam://forceinputappid.
constexpr uint32_t STEAM_APP_ID = 480;

enum class SteamInitResult
{
  Success,
  Failed,
  // Steam is relaunching this process through the client; the caller must exit immediately
  // without doing any further initialization.
  RestartingThroughSteam,
};

class SteamManager
{
public:
  static SteamManager& GetInstance();

  SteamInitResult Initialize();
  void Shutdown();

  bool IsSteamRunning() const;
  bool IsSteamMode() const;
  void SetSteamMode(bool enabled);

  bool OpenRemotePlayTogetherOverlay();
  void RunCallbacks();

private:
  SteamManager() = default;
  ~SteamManager() = default;

  bool m_initialized = false;
  bool m_steam_mode = false;
};
}  // namespace UICommon
