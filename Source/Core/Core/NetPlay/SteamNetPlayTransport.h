// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstdint>
#include <memory>
#include <string>

namespace NetPlay
{
class SteamNetPlayTransport
{
public:
  enum class ConnectionState
  {
    Disconnected,
    Connecting,
    Connected,
    Failed,
  };

  static SteamNetPlayTransport& GetInstance();

  bool HostSession(uint16_t port = 26454);
  bool ConnectToHost(const std::string& steam_id_or_code);
  void Disconnect();

  bool SendData(const void* data, size_t size, bool reliable = true);
  size_t ReceiveData(void* buffer, size_t max_size);

  ConnectionState GetState() const { return m_state; }
  std::string GetConnectionCode() const;

  void PollCallbacks();

private:
  SteamNetPlayTransport() = default;
  ~SteamNetPlayTransport() = default;

  ConnectionState m_state = ConnectionState::Disconnected;
  std::string m_connection_code;
  uint64_t m_active_steam_id = 0;
};
}  // namespace NetPlay
