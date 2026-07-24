# dolphin-steam

A [Dolphin Emulator](https://github.com/dolphin-emu/dolphin) fork focused on **native Steam Input** for GameCube-style play (local and [Remote Play Together](https://store.steampowered.com/remoteplay_together)).

Upstream Dolphin remains the source of emulator fixes. This branch adds Steamworks integration so controllers are driven through Steam’s action system instead of per-device Dolphin remaps.

## What you get

- Steam Input backend (`SteamInput/N/Controller`) mapped to GCPad defaults
- Official Steam layouts under `Data/Sys/Steam/` (Xbox / PlayStation / Switch / Deck / generic)
- Trigger compositing: analog pull, digital L/R clicks, GC-adapter M2/M3 when bound
- `--steam-mode` launch path and helper to add a Steam shortcut (`Add_Game_To_Steam.bat`)
- Uses Steam AppID **480** (Spacewar) for Steamworks / Steam Input identity during development

## Build notes

1. Follow normal Dolphin build instructions for your platform.
2. Download the [Steamworks SDK](https://partner.steamgames.com/) (Valve account required) and extract it to:

   ```text
   Externals/SteamworksSDK/
   ```

   That path is gitignored — **do not commit the SDK** (proprietary).
3. Configure and build as usual (e.g. CMake + Visual Studio on Windows). Steam support is compiled when the SDK is present.
4. Run through Steam with `--steam-mode`, or use `Add_Game_To_Steam.bat` to create a shortcut that forces Steam Input for AppID 480.

See also `Data/Sys/Steam/README.md` for action manifest / layout details.

## Branching / staying maintainable

| Remote     | URL                                      | Role                          |
|------------|------------------------------------------|-------------------------------|
| `upstream` | `https://github.com/dolphin-emu/dolphin` | Official Dolphin              |
| `origin`   | `https://github.com/mitchellcairns/dolphin-steam` | This fork            |

- `master` tracks upstream Dolphin.
- Feature work lives on **`steam-input`** (this branch).
- To refresh from upstream:

  ```bash
  git fetch upstream
  git checkout steam-input
  git merge upstream/master
  ```

## Status

Steam Input for local play is the primary goal and is under active use. Remote Play Together guest pads use the same Steam Input path once a session is started from Steam; host-side RPT UI helpers may still be incomplete.
