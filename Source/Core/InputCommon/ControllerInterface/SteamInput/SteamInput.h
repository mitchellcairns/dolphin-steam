// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <memory>

#include "InputCommon/ControllerInterface/InputBackend.h"

class ControllerInterface;

namespace ciface::SteamInput
{
std::unique_ptr<ciface::InputBackend> CreateInputBackend(ControllerInterface* controller_interface);
}  // namespace ciface::SteamInput
