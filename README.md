# CrabeLoader Splitscreen

Local (couch) 2-player splitscreen for **Disney Infinity 3.0 (PC Gold Edition)**, built as a
[CrabeLoader](https://github.com/LucasLhomme/CrabeLoader) mod (`>= 1.2.0`).

Brings back the console drop-in path compiled out of the PC build:
- **2 Controllers:** P1 uses Controller 1, P2 presses **Start** on Controller 2 to join.
- **Keyboard + Controller:** switch **Controls** to **KB + Controller** so P1 uses keyboard/mouse and P2 uses your single XInput controller.
- Keyboard and mouse stay bound to **Player 1** only.
- Pick any character for Player 2 independently on antenna 1 via the virtual reader or **CrabeMenu -> Mods -> Splitscreen**.

## Requirements

- Disney Infinity 3.0 Gold Edition (Steam PC).
- [CrabeLoader](https://github.com/LucasLhomme/CrabeLoader) `1.2.0` or newer.
- Visual Studio 2022 (Win32) + CMake 3.21+ to build `splitscreen.asi`.

## Build & Deploy

```powershell
# Configure, build (Release Win32), and deploy to mods\splitscreen\
.\deploy.ps1 -Build

# Or deploy an already built .asi (optional custom game path)
.\deploy.ps1 -GamePath "D:\SteamLibrary\steamapps\common\Disney Infinity 3.0 Gold Edition"
```

## Usage In-Game

Open **CrabeMenu** (`F5` or `RB + D-pad Left`) -> **Mods** -> **Splitscreen**:

- **Join Player 2 / Remove Player 2:** adds Player 2 using the connected controller for the active mode, or removes Player 2 when active.
- **Controls:** cycle between `2 Controllers` (P1 = Pad 1, P2 = Pad 2) and `KB + Controller` (P1 = Keyboard & Mouse, P2 = Controller 1).
- **Player 2 character:** pick any unlocked hero (from `Game.ListCharacters`).
- **Split layout:** toggle `Horizontal` / `Vertical`.

## Architecture

- `native/src/offsets.hpp`: verified RVAs, vtable offsets, and constants for `DisneyInfinity3.exe`.
- `native/src/raii_guards.hpp`: RAII wrappers (`MemoryProtectGuard`, `IatPatch`, `PluginHooks`, `ValueSubscription`).
- `native/src/virtual_pad.hpp`: thread-safe virtual test pad and XInput slot routing.
- `native/src/plugin.cpp`: `SplitscreenPlugin` (Rule of 0), `CrabePluginInit`, and `CrabePluginShutdown`.
- `mod/main.lua`: Lua side (antenna 1 tag management, loadout patch, drop-out watcher, CrabeMenu integration).
- `docs/splitscreen.md`: original reverse-engineering notes and memory layout investigation.

## Release & Nexus Mods CI/CD

The workflow [`.github/workflows/release.yml`](.github/workflows/release.yml) runs on every **published GitHub Release** (or manually via `workflow_dispatch` with a `dry_run` toggle):

1. Validates the release tag (`vX.Y.Z`) against `mod/mod.json` (`version`).
2. Builds `splitscreen.asi` (Win32 Release via CMake).
3. Packages `mods/splitscreen/` (`splitscreen.asi`, `main.lua`, `mod.json`) + `README.md` + `LICENSE` into `Splitscreen-<tag>.zip` with `SHA256SUMS.txt`.
4. Attaches the archive and checksums to the GitHub Release.
5. Publishes the new file version to Nexus Mods via `Nexus-Mods/upload-action@v1.0.0-beta.11` (archiving the previous version and updating the mod page version).

### Required GitHub configuration

In **Settings -> Secrets and variables -> Actions**:
- **Secret:** `NEXUSMODS_API_KEY` — your Nexus Mods API key.
- **Variable:** `NEXUSMODS_MOD_ID` — numeric mod ID from your Nexus Mods page URL.
- **Variable:** `NEXUSMODS_FILE_ID` — existing file slot ID to update (found under your mod's **Files -> Manage Files / Advanced**).

> Note: `Nexus-Mods/upload-action` updates an existing file slot, so the mod page and initial file upload must be created once manually on Nexus Mods first.

## License

GPLv3, matching CrabeLoader — see [LICENSE](LICENSE).

---

## Support & Sponsor

If you find this project helpful and want to support ongoing tools and mods:

**[Buy Me a Coffee](https://buymeacoffee.com/crabecrabe)** (`buymeacoffee.com/crabecrabe`)
