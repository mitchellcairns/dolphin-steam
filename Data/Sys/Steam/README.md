# Steam Input for DolMod

DolMod reads GameCube-pad actions from Steam Input (`GCPadController` action set) via
`Source/Core/InputCommon/ControllerInterface/SteamInput/SteamInput.cpp`.

## Files

| File | Role |
|------|------|
| `game_actions_480.vdf` | Action Manifest (actions + official config list). AppID **480** (Spacewar) is the Steamworks identity DolMod initializes as. |
| `controller_*_gcpad.vdf` | Default official layouts per controller family (Xbox / PlayStation / Switch Pro / Deck / generic). |
| `game_actions_iga_480.vdf` | Optional IGA copy for `Steam/controller_config/game_actions_480.vdf` during local Steam client testing. |

## Expected runtime behavior

1. Launch through a Steam shortcut with `--steam-mode` (see `Add_Game_To_Steam.bat`).
2. DolMod overwrites `SteamAppId` to `480`, calls `SteamAPI_InitFlat`, then `steam://forceinputappid/480`.
3. Steam Input loads the action manifest + matching official config for the connected pad.
4. `GCPadNew.ini` is pointed at `SteamInput/0/Controller` … `SteamInput/3/Controller`.

No per-controller remapping inside Dolphin is required for standard layouts. Customize bindings in Steam’s Input Configurator (Guide button / overlay) if you want something different; export and drop the VDF into this folder, then reference it under `"configurations"` in `game_actions_480.vdf`.

## Intended defaults

Runtime trigger compositing uses `ISteamInput::GetInputTypeForHandle` (plus analog-origin
detection for generic/GC adapters):

- **Analog** (Xbox / PlayStation / Deck): pull → `trigger_l_analog` / `trigger_r_analog`
  capped at **99%** until software click (~97% pull), then 1.0 + digital. Official configs
  do **not** bind Steam `Full_Press` (it fires far too early).
- **Dual-stage / GC adapters** with M2/M3 (MISC2/MISC3) bound to `trigger_*_full`: analog
  pull is capped at **99%** and **never** synthesizes digital L/R — only the dedicated
  buttons do (then 1.0 + click). If those origins are not bound, same-trigger soft full /
  end-of-travel click still applies. Z defaults to Back + both bumpers on analog-trigger pads.
- **Steam-mode GCPad defaults**: `Triggers/L`/`R` bind to SteamInput digital `L`/`R` buttons
  (not the analog axes), with `Triggers/Threshold = 100` so Dolphin does not re-threshold
  analog travel — click conversion stays in the SteamInput backend.
- **Digital shoulders** (Switch Pro / Joy-Con): ZL/ZR → `trigger_l_full` / `trigger_r_full`
  (value 1 + click); L/R bumpers → `trigger_l_bumper` / `trigger_r_bumper` (~75% analog, no
  click); Z on Minus/Select.
