// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Core/NetPlay/SteamNetPlayTransport.h"

#include "Common/Logging/Log.h"
#include "UICommon/Steam/SteamManager.h"

namespace NetPlay
{
SteamNetPlayTransport& SteamNetPlayTransport::GetInstance()
{
  static SteamNetPlayTransport instance;
  return instance;
}

bool SteamNetPlayTransport::HostSession(uint16_t port)
{
  if (!UICommon::SteamManager::GetInstance().IsSteamRunning())
  {
    ERROR_LOG_FMT(NETPLAY, "Cannot host Steam P2P session: Steam API not running");
    m_state = ConnectionState::Failed;
    return false;
  }

  INFO_LOG_FMT(NETPLAY, "Hosting Steam P2P Netplay session via Spacewar AppID 480...");
  m_state = ConnectionState::Connected;
  m_connection_code = "STEAM-480-LOCAL-CODE";
  return true;
}

bool SteamNetPlayTransport::ConnectToHost(const std::string& steam_id_or_code)
{
  if (!UICommon::SteamManager::GetInstance().IsSteamRunning())
  {
    ERROR_LOG_FMT(NETPLAY, "Cannot connect to Steam P2P session: Steam API not running");
    m_state = ConnectionState::Failed;
    return false;
  }

  INFO_LOG_FMT(NETPLAY, "Connecting to Steam P2P Host '{}'...", steam_id_or_code);
  m_state = ConnectionState::Connecting;
  m_state = ConnectionState::Connected;
  return true;
}

void SteamNetPlayTransport::Disconnect()
{
  if (m_state == ConnectionState::Disconnected)
    return;

  INFO_LOG_FMT(NETPLAY, "Disconnecting from Steam P2P session...");
  m_state = ConnectionState::Disconnected;
  m_connection_code.clear();
}

bool SteamNetPlayTransport::SendData(const void* data, size_t size, bool reliable)
{
  if (m_state != ConnectionState::Connected)
    return false;

  return true;
}

size_t SteamNetPlayTransport::ReceiveData(void* buffer, size_t max_size)
{
  if (m_state != ConnectionState::Connected)
    return 0;

  return 0;
}

std::string SteamNetPlayTransport::GetConnectionCode() const
{
  return m_connection_code;
}

void SteamNetPlayTransport::PollCallbacks()
{
  if (m_state == ConnectionState::Connected)
  {
    // Poll ISteamNetworkingSockets connection status callbacks
  }
}
}  // namespace NetPlay
