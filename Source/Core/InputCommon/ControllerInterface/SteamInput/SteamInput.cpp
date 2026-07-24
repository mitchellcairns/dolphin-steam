// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "InputCommon/ControllerInterface/SteamInput/SteamInput.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include <steam/steam_api.h>

#include "Common/FileUtil.h"
#include "Common/Logging/Log.h"
#include "InputCommon/ControllerInterface/ControllerInterface.h"
#include "InputCommon/ControllerInterface/CoreDevice.h"
#include "UICommon/Steam/SteamManager.h"

namespace ciface::SteamInput
{
constexpr std::string_view STEAM_INPUT_SOURCE_NAME = "SteamInput";
constexpr const char* ACTION_SET_NAME = "GCPadController";

// Switch-style digital shoulder (L/R bumper): partial analog pull, no GC digital click.
constexpr float TRIGGER_BUMPER_VALUE = 0.75f;
// Analog-only pads (Xbox/PS): software click near end of travel. Steam Full_Press is too early.
constexpr float TRIGGER_ANALOG_CLICK_THRESHOLD = 0.97f;
// Dual-stage without dedicated M2/M3: honor soft full only once pull is already near the end.
constexpr float TRIGGER_DUAL_STAGE_FULL_MIN = 0.90f;
// Cap analog reported to Dolphin while the GC digital click is not active. Prevents MixedTriggers
// (or any 100% axis→digital path) from firing a click on soft/full pull before we decide.
constexpr float TRIGGER_ANALOG_MAX_WITHOUT_CLICK = 0.99f;

namespace
{
struct ActionHandles
{
  InputActionSetHandle_t action_set = 0;

  InputDigitalActionHandle_t button_a = 0;
  InputDigitalActionHandle_t button_b = 0;
  InputDigitalActionHandle_t button_x = 0;
  InputDigitalActionHandle_t button_y = 0;
  InputDigitalActionHandle_t button_start = 0;
  InputDigitalActionHandle_t button_z = 0;
  InputDigitalActionHandle_t dpad_up = 0;
  InputDigitalActionHandle_t dpad_down = 0;
  InputDigitalActionHandle_t dpad_left = 0;
  InputDigitalActionHandle_t dpad_right = 0;
  InputDigitalActionHandle_t trigger_l_full = 0;
  InputDigitalActionHandle_t trigger_r_full = 0;
  InputDigitalActionHandle_t trigger_l_bumper = 0;
  InputDigitalActionHandle_t trigger_r_bumper = 0;

  InputAnalogActionHandle_t left_stick = 0;
  InputAnalogActionHandle_t right_stick = 0;
  InputAnalogActionHandle_t trigger_l_analog = 0;
  InputAnalogActionHandle_t trigger_r_analog = 0;
};

// Guards every access to the state below and every ::SteamInput() call in this file. Dolphin
// polls input from more than one thread at once (the CPU thread via SI.cpp, and - once a Qt
// frontend is in the mix - HotkeyScheduler on the UI thread also calls
// ControllerInterface::UpdateInput() concurrently with emulation running), and Valve's API isn't
// documented as safe to call concurrently from multiple threads. Entry points reachable from
// outside this file (PopulateDevices, the two UpdateInput overrides, the destructor) take this
// lock once at the top; everything below them assumes it's already held.
std::mutex s_mutex;
ActionHandles s_actions;
std::vector<InputHandle_t> s_connected_controllers;
bool s_steam_input_active = false;
// Separate from s_steam_input_active: SetInputActionManifestFilePath() has been observed to
// fail for several seconds right after a successful Init() (the same kind of warm-up delay
// Init() itself needs after a fresh Steam-tracked launch), then start succeeding on a later
// PopulateDevices() call without anything else changing. If we cached action handles from a
// manifest load that failed, every handle is invalid and the device silently reads zero for
// everything forever - so retry the manifest (and only then cache handles) on every
// PopulateDevices() call until it actually succeeds, without re-calling Init() again.
bool s_actions_ready = false;

void CacheActionHandles()
{
  s_actions.action_set = ::SteamInput()->GetActionSetHandle(ACTION_SET_NAME);

  s_actions.button_a = ::SteamInput()->GetDigitalActionHandle("button_a");
  s_actions.button_b = ::SteamInput()->GetDigitalActionHandle("button_b");
  s_actions.button_x = ::SteamInput()->GetDigitalActionHandle("button_x");
  s_actions.button_y = ::SteamInput()->GetDigitalActionHandle("button_y");
  s_actions.button_start = ::SteamInput()->GetDigitalActionHandle("button_start");
  s_actions.button_z = ::SteamInput()->GetDigitalActionHandle("button_z");
  s_actions.dpad_up = ::SteamInput()->GetDigitalActionHandle("dpad_up");
  s_actions.dpad_down = ::SteamInput()->GetDigitalActionHandle("dpad_down");
  s_actions.dpad_left = ::SteamInput()->GetDigitalActionHandle("dpad_left");
  s_actions.dpad_right = ::SteamInput()->GetDigitalActionHandle("dpad_right");
  s_actions.trigger_l_full = ::SteamInput()->GetDigitalActionHandle("trigger_l_full");
  s_actions.trigger_r_full = ::SteamInput()->GetDigitalActionHandle("trigger_r_full");
  s_actions.trigger_l_bumper = ::SteamInput()->GetDigitalActionHandle("trigger_l_bumper");
  s_actions.trigger_r_bumper = ::SteamInput()->GetDigitalActionHandle("trigger_r_bumper");

  s_actions.left_stick = ::SteamInput()->GetAnalogActionHandle("left_stick");
  s_actions.right_stick = ::SteamInput()->GetAnalogActionHandle("right_stick");
  s_actions.trigger_l_analog = ::SteamInput()->GetAnalogActionHandle("trigger_l_analog");
  s_actions.trigger_r_analog = ::SteamInput()->GetAnalogActionHandle("trigger_r_analog");
}

void RefreshConnectedControllers()
{
  std::array<InputHandle_t, STEAM_INPUT_MAX_COUNT> handles{};
  const int count = ::SteamInput()->GetConnectedControllers(handles.data());
  s_connected_controllers.assign(handles.begin(), handles.begin() + count);
}
}  // namespace

class SteamInputDevice final : public Core::Device
{
public:
  SteamInputDevice(InputHandle_t handle, std::size_t controller_index)
      : m_handle(handle), m_index(controller_index)
  {
    // Register Virtual Gamepad buttons
    AddInput(new Button("A", m_buttons[0]));
    AddInput(new Button("B", m_buttons[1]));
    AddInput(new Button("X", m_buttons[2]));
    AddInput(new Button("Y", m_buttons[3]));
    AddInput(new Button("D-Pad N", m_buttons[4]));
    AddInput(new Button("D-Pad S", m_buttons[5]));
    AddInput(new Button("D-Pad W", m_buttons[6]));
    AddInput(new Button("D-Pad E", m_buttons[7]));
    AddInput(new Button("Start", m_buttons[8]));
    // The real GameCube controller's Z button. On controllers with no analog trigger travel,
    // both physical shoulder positions per side are already spoken for by the trigger split
    // below, so Z's default binding lives on the Back/Select/Minus button instead.
    AddInput(new Button("Z", m_buttons[9]));
    // Digital "click" half of the analog trigger, matching the real GameCube pad's L/R buttons.
    AddInput(new Button("L", m_buttons[10]));
    AddInput(new Button("R", m_buttons[11]));

    // Split stick axes into +/- like XInput/SDL so GCPad bindings (`Left X+`, etc.) resolve.
    AddInput(new Axis("Left X+", m_left_stick_x, true));
    AddInput(new Axis("Left X-", m_left_stick_x, false));
    AddInput(new Axis("Left Y+", m_left_stick_y, true));
    AddInput(new Axis("Left Y-", m_left_stick_y, false));
    AddInput(new Axis("Right X+", m_right_stick_x, true));
    AddInput(new Axis("Right X-", m_right_stick_x, false));
    AddInput(new Axis("Right Y+", m_right_stick_y, true));
    AddInput(new Axis("Right Y-", m_right_stick_y, false));
    // Triggers are already 0..1.
    AddInput(new Axis("Trigger L", m_trigger_l, true));
    AddInput(new Axis("Trigger R", m_trigger_r, true));
  }

  std::string GetName() const override { return "Controller"; }

  std::string GetSource() const override
  {
    return std::string(STEAM_INPUT_SOURCE_NAME);
  }

  std::optional<int> GetPreferredId() const override
  {
    return static_cast<int>(m_index);
  }

  ciface::Core::DeviceRemoval UpdateInput() override
  {
    std::lock_guard lock(s_mutex);

    if (s_actions.action_set == 0)
    {
      CacheActionHandles();
    }

    if (m_index < s_connected_controllers.size())
    {
      m_handle = s_connected_controllers[m_index];
    }
    else
    {
      m_handle = 0;
    }

    if (m_handle == 0)
    {
      std::fill(std::begin(m_buttons), std::end(m_buttons), false);
      m_left_stick_x = m_left_stick_y = m_right_stick_x = m_right_stick_y = m_trigger_l = m_trigger_r = 0.0f;
      return ciface::Core::DeviceRemoval::Keep;
    }

    if (s_actions.action_set != 0)
      ::SteamInput()->ActivateActionSet(m_handle, s_actions.action_set);

    m_buttons[0] = GetDigital(s_actions.button_a);
    m_buttons[1] = GetDigital(s_actions.button_b);
    m_buttons[2] = GetDigital(s_actions.button_x);
    m_buttons[3] = GetDigital(s_actions.button_y);
    m_buttons[4] = GetDigital(s_actions.dpad_up);
    m_buttons[5] = GetDigital(s_actions.dpad_down);
    m_buttons[6] = GetDigital(s_actions.dpad_left);
    m_buttons[7] = GetDigital(s_actions.dpad_right);
    m_buttons[8] = GetDigital(s_actions.button_start);
    m_buttons[9] = GetDigital(s_actions.button_z);

    UpdateTrigger(s_actions.trigger_l_full, s_actions.trigger_l_bumper, s_actions.trigger_l_analog,
                  m_trigger_l, m_buttons[10]);
    UpdateTrigger(s_actions.trigger_r_full, s_actions.trigger_r_bumper, s_actions.trigger_r_analog,
                  m_trigger_r, m_buttons[11]);

    const auto left_stick = ::SteamInput()->GetAnalogActionData(m_handle, s_actions.left_stick);
    m_left_stick_x = left_stick.x;
    m_left_stick_y = left_stick.y;

    const auto right_stick = ::SteamInput()->GetAnalogActionData(m_handle, s_actions.right_stick);
    m_right_stick_x = right_stick.x;
    m_right_stick_y = right_stick.y;

    return ciface::Core::DeviceRemoval::Keep;
  }

private:
  bool GetDigital(InputDigitalActionHandle_t action) const
  {
    return ::SteamInput()->GetDigitalActionData(m_handle, action).bState;
  }

  // Classify how this physical pad should composite GC L/R triggers. Uses Steam Input's device
  // type plus whether an analog trigger action actually has origins bound.
  enum class TriggerStyle
  {
    // Xbox / PlayStation / Deck / most pads: analog pull + high software click threshold.
    AnalogThreshold,
    // Generic / GC adapters: analog pull + dual-stage digital click near end of travel.
    DualStage,
    // Switch Pro / Joy-Con: ZL/ZR = full+click, L/R bumpers = partial analog, no click.
    DigitalSplit,
  };

  TriggerStyle ClassifyTriggerStyle(InputAnalogActionHandle_t analog_handle) const
  {
    const ESteamInputType type = ::SteamInput()->GetInputTypeForHandle(m_handle);
    switch (type)
    {
    case k_ESteamInputType_SwitchProController:
    case k_ESteamInputType_SwitchJoyConPair:
    case k_ESteamInputType_SwitchJoyConSingle:
      return TriggerStyle::DigitalSplit;

    case k_ESteamInputType_XBox360Controller:
    case k_ESteamInputType_XBoxOneController:
    case k_ESteamInputType_PS3Controller:
    case k_ESteamInputType_PS4Controller:
    case k_ESteamInputType_PS5Controller:
    case k_ESteamInputType_SteamDeckController:
    case k_ESteamInputType_SteamController:
      return TriggerStyle::AnalogThreshold;

    default:
      break;
    }

    // GenericGamepad / Unknown: prefer dual-stage if Steam bound an analog trigger origin
    // (typical for GC adapters and other HID pads with travel); otherwise digital split.
    if (s_actions.action_set != 0 && analog_handle != 0)
    {
      EInputActionOrigin origins[STEAM_INPUT_MAX_ORIGINS]{};
      const int n = ::SteamInput()->GetAnalogActionOrigins(m_handle, s_actions.action_set,
                                                           analog_handle, origins);
      if (n > 0)
        return TriggerStyle::DualStage;
    }
    return TriggerStyle::DigitalSplit;
  }

  // True separate digital-click hardware (GC adapter M2/M3 → Generic MISC2/MISC3, grips,
  // paddles, Horipad M-buttons). NOT Steam's soft Full_Press on the same analog trigger
  // (*Trigger_Click / *Trigger_Pull), which fires mid-travel.
  static bool IsDedicatedDigitalClickOrigin(EInputActionOrigin origin)
  {
    switch (origin)
    {
    case k_EInputActionOrigin_Generic_MISC1:
    case k_EInputActionOrigin_Generic_MISC2:
    case k_EInputActionOrigin_Generic_MISC3:
    case k_EInputActionOrigin_Generic_MISC4:
    case k_EInputActionOrigin_Generic_MISC5:
    case k_EInputActionOrigin_Generic_MISC6:
    case k_EInputActionOrigin_Generic_MISC7:
    case k_EInputActionOrigin_Generic_MISC8:
    case k_EInputActionOrigin_Generic_L4:
    case k_EInputActionOrigin_Generic_R4:
    case k_EInputActionOrigin_Generic_L5:
    case k_EInputActionOrigin_Generic_R5:
    case k_EInputActionOrigin_Generic_PL:
    case k_EInputActionOrigin_Generic_PR:
    case k_EInputActionOrigin_Horipad_M1:
    case k_EInputActionOrigin_Horipad_M2:
    case k_EInputActionOrigin_SteamController_LeftGrip:
    case k_EInputActionOrigin_SteamController_RightGrip:
    case k_EInputActionOrigin_XBoxOne_LeftGrip_Lower:
    case k_EInputActionOrigin_XBoxOne_LeftGrip_Upper:
    case k_EInputActionOrigin_XBoxOne_RightGrip_Lower:
    case k_EInputActionOrigin_XBoxOne_RightGrip_Upper:
    case k_EInputActionOrigin_PS5_LeftGrip:
    case k_EInputActionOrigin_PS5_RightGrip:
    case k_EInputActionOrigin_Switch_LeftGrip_Lower:
    case k_EInputActionOrigin_Switch_LeftGrip_Upper:
    case k_EInputActionOrigin_Switch_RightGrip_Lower:
    case k_EInputActionOrigin_Switch_RightGrip_Upper:
      return true;
    default:
      return false;
    }
  }

  bool FullActionHasDedicatedOrigin(InputDigitalActionHandle_t full_handle) const
  {
    if (s_actions.action_set == 0 || full_handle == 0)
      return false;

    EInputActionOrigin origins[STEAM_INPUT_MAX_ORIGINS]{};
    const int n = ::SteamInput()->GetDigitalActionOrigins(m_handle, s_actions.action_set,
                                                          full_handle, origins);
    for (int i = 0; i < n; ++i)
    {
      if (IsDedicatedDigitalClickOrigin(origins[i]))
        return true;
    }
    return false;
  }

  void UpdateTrigger(InputDigitalActionHandle_t full_handle,
                      InputDigitalActionHandle_t bumper_handle,
                      InputAnalogActionHandle_t analog_handle, float& out_value, bool& out_click)
  {
    const InputDigitalActionData_t full =
        ::SteamInput()->GetDigitalActionData(m_handle, full_handle);
    const InputDigitalActionData_t bumper =
        ::SteamInput()->GetDigitalActionData(m_handle, bumper_handle);
    const InputAnalogActionData_t analog =
        ::SteamInput()->GetAnalogActionData(m_handle, analog_handle);
    const TriggerStyle style = ClassifyTriggerStyle(analog_handle);
    // Bound dedicated click hardware (MISC2/M3, grips, …) — not merely pressed this frame.
    const bool has_dedicated_click = FullActionHasDedicatedOrigin(full_handle);
    const bool dedicated_full = full.bState && has_dedicated_click;

    // M2/M3 (etc.) held: full analog + digital click.
    if (dedicated_full)
    {
      out_value = 1.0f;
      out_click = true;
      return;
    }

    // If the layout binds dedicated click buttons, analog pull must never synthesize digital.
    // Soft Full_Press / end-of-travel thresholds are ignored; only M2/M3 (etc.) click.
    if (has_dedicated_click)
    {
      float raw = std::clamp(analog.x, 0.0f, 1.0f);
      if (!analog.bActive && raw <= 0.0f && bumper.bState)
        raw = TRIGGER_BUMPER_VALUE;
      out_value = std::min(raw, TRIGGER_ANALOG_MAX_WITHOUT_CLICK);
      out_click = false;
      return;
    }

    if (style == TriggerStyle::DigitalSplit)
    {
      // Switch-style: ignore analog (often 0/1 noise); ZL/ZR full, L/R bumper partial.
      if (full.bState)
      {
        out_value = 1.0f;
        out_click = true;
      }
      else if (bumper.bState)
      {
        out_value = TRIGGER_BUMPER_VALUE;
        out_click = false;
      }
      else
      {
        out_value = 0.0f;
        out_click = false;
      }
      return;
    }

    // AnalogThreshold / DualStage without dedicated click buttons.
    const float raw = std::clamp(analog.x, 0.0f, 1.0f);

    if (style == TriggerStyle::DualStage)
    {
      out_click = raw >= TRIGGER_ANALOG_CLICK_THRESHOLD ||
                  (full.bState && raw >= TRIGGER_DUAL_STAGE_FULL_MIN);
    }
    else
    {
      out_click = raw >= TRIGGER_ANALOG_CLICK_THRESHOLD;
    }

    // Digital-only pad fallback (no analog travel).
    if (!analog.bActive && raw <= 0.0f)
    {
      if (full.bState)
      {
        out_value = 1.0f;
        out_click = true;
        return;
      }
      if (bumper.bState)
      {
        out_value = TRIGGER_BUMPER_VALUE;
        out_click = false;
        return;
      }
    }

    // Cap at 99% until we assert digital click (then report 1.0). Stops Dolphin seeing a full
    // analog press and converting it ahead of our click decision.
    out_value = out_click ? 1.0f : std::min(raw, TRIGGER_ANALOG_MAX_WITHOUT_CLICK);
  }

  class Button final : public Input
  {
  public:
    Button(const char* name, const bool& state) : m_name(name), m_state(state) {}
    std::string GetName() const override { return m_name; }
    ControlState GetState() const override { return m_state ? 1.0 : 0.0; }

  private:
    const char* m_name;
    const bool& m_state;
  };

  class Axis final : public Input
  {
  public:
    // positive=true → max(0, value); positive=false → max(0, -value). Matches XInput/SDL.
    Axis(const char* name, const float& state, bool positive)
        : m_name(name), m_state(state), m_positive(positive)
    {
    }
    std::string GetName() const override { return m_name; }
    ControlState GetState() const override
    {
      return m_positive ? std::max(0.0f, m_state) : std::max(0.0f, -m_state);
    }

  private:
    const char* m_name;
    const float& m_state;
    bool m_positive;
  };

  InputHandle_t m_handle;
  std::size_t m_index;
  bool m_buttons[12] = {false};
  float m_left_stick_x = 0.0f;
  float m_left_stick_y = 0.0f;
  float m_right_stick_x = 0.0f;
  float m_right_stick_y = 0.0f;
  float m_trigger_l = 0.0f;
  float m_trigger_r = 0.0f;
};

class SteamInputBackend final : public InputBackend
{
public:
  explicit SteamInputBackend(ControllerInterface* controller_interface)
      : InputBackend(controller_interface)
  {
  }

  ~SteamInputBackend() override
  {
    std::lock_guard lock(s_mutex);

    if (s_steam_input_active)
    {
      ::SteamInput()->Shutdown();
      s_steam_input_active = false;
    }
  }

  void PopulateDevices() override
  {
    if (!UICommon::SteamManager::GetInstance().IsSteamRunning())
      return;

    // AddDevice() below acquires ControllerInterface's own locks, which UpdateInput() also holds
    // while calling back into this file's UpdateInput() overrides on another thread - holding
    // s_mutex across that call would be a lock-order inversion (classic AB-BA deadlock) against
    // that other thread trying to acquire s_mutex while holding ControllerInterface's lock. So
    // everything that touches shared state happens under s_mutex first, and we snapshot the
    // controller list to iterate over once it's released.
    std::vector<InputHandle_t> controllers;
    {
      std::lock_guard lock(s_mutex);

      // ControllerInterface::RefreshDevices() clears every backend's devices and calls
      // PopulateDevices() again on any full (non-window-change) refresh - not just at startup.
      // Only the one-time ISteamInput setup below needs to be skipped on those later calls;
      // device (re-)enumeration further down still needs to run every time.
      if (!s_steam_input_active)
      {
        std::string manifest_path = File::GetSysDirectory() + "Steam/game_actions_" +
                                     std::to_string(UICommon::STEAM_APP_ID) + ".vdf";
        std::ranges::replace(manifest_path, '/', '\\');
        std::string abs_manifest = std::filesystem::absolute(manifest_path).string();
        if (!File::Exists(abs_manifest))
        {
          abs_manifest =
              std::filesystem::absolute(File::GetSysDirectory() + "Steam/game_actions_480.vdf")
                  .string();
        }

        // Must be set before Init per Steamworks examples. Retry on later PopulateDevices if
        // Steam rejects it during the post-launch warm-up window.
        if (::SteamInput()->SetInputActionManifestFilePath(abs_manifest.c_str()))
        {
          INFO_LOG_FMT(CONTROLLERINTERFACE, "SteamInput: Set action manifest path '{}'",
                       abs_manifest);
        }
        else
        {
          WARN_LOG_FMT(CONTROLLERINTERFACE,
                       "SteamInput: failed to set action manifest path '{}' (will retry)",
                       abs_manifest);
        }

        if (!::SteamInput()->Init(true))
        {
          WARN_LOG_FMT(CONTROLLERINTERFACE, "SteamInput: Init failed");
          return;
        }
        s_steam_input_active = true;
      }

      if (!s_actions_ready)
      {
        std::string manifest_path = File::GetSysDirectory() + "Steam/game_actions_" +
                                     std::to_string(UICommon::STEAM_APP_ID) + ".vdf";
        std::ranges::replace(manifest_path, '/', '\\');
        std::string abs_manifest = std::filesystem::absolute(manifest_path).string();
        if (!File::Exists(abs_manifest))
        {
          abs_manifest =
              std::filesystem::absolute(File::GetSysDirectory() + "Steam/game_actions_480.vdf")
                  .string();
        }

        // Retry Set after Init — Steam has been observed to accept the path only after a short
        // delay on non-Steam-shortcut launches.
        if (::SteamInput()->SetInputActionManifestFilePath(abs_manifest.c_str()))
        {
          INFO_LOG_FMT(CONTROLLERINTERFACE, "SteamInput: action manifest ready at '{}'",
                       abs_manifest);
        }

        CacheActionHandles();
        s_actions_ready = (s_actions.action_set != 0);
        if (!s_actions_ready)
        {
          WARN_LOG_FMT(CONTROLLERINTERFACE,
                       "SteamInput: action set '{}' handle is 0 (manifest/IGA not loaded yet)",
                       ACTION_SET_NAME);
        }
        else
        {
          INFO_LOG_FMT(CONTROLLERINTERFACE, "SteamInput: action set '{}' handle={}", ACTION_SET_NAME,
                       s_actions.action_set);
        }
      }

      // ISteamInput::RunFrame docs: must be called before GetConnectedControllers returns handles.
      UICommon::SteamManager::GetInstance().RunCallbacks();
      ::SteamInput()->RunFrame();
      RefreshConnectedControllers();
      controllers = s_connected_controllers;

      INFO_LOG_FMT(CONTROLLERINTERFACE, "Populating SteamInput devices... ({} connected, actions={})",
                   controllers.size(), s_actions_ready ? "ready" : "pending");
    }

    for (std::size_t i = 0; i < 4; ++i)
    {
      InputHandle_t handle = (i < controllers.size()) ? controllers[i] : 0;
      if (handle != 0 && s_actions.action_set != 0)
      {
        std::lock_guard lock(s_mutex);
        ::SteamInput()->ActivateActionSet(handle, s_actions.action_set);
      }
      GetControllerInterface().AddDevice(std::make_shared<SteamInputDevice>(handle, i));
    }
  }

  void UpdateInput(std::vector<std::weak_ptr<ciface::Core::Device>>&) override
  {
    std::lock_guard lock(s_mutex);

    if (!s_steam_input_active)
      return;

    UICommon::SteamManager::GetInstance().RunCallbacks();
    ::SteamInput()->RunFrame();
    RefreshConnectedControllers();
  }
};

std::unique_ptr<ciface::InputBackend> CreateInputBackend(ControllerInterface* controller_interface)
{
  return std::make_unique<SteamInputBackend>(controller_interface);
}
}  // namespace ciface::SteamInput
