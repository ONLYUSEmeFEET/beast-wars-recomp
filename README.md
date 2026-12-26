# Beast Wars: Transformers (1998 PC) Revival & Recomp

A native Windows 11 modernization and multiplayer revival of Millennium Interactive's 1998 PC *Beast Wars: Transformers*. It adds true widescreen, 60 FPS motion, modern controls, offline 4-player bot skirmish, and LAN or Internet multiplayer.

*AI Disclosure: Developed with AI assistance from Gemini 4 (Gemini 4 Neon) in Google Antigravity.*

<p align="center">
  <a href="https://recomplauncher.com"><picture><source media="(prefers-color-scheme: dark)" srcset="https://recomplauncher.com/assets/press/launcher/badge-light.svg"><img alt="Get it on RecompLauncher" src="https://recomplauncher.com/assets/press/launcher/badge-dark.svg" height="48"></picture></a>
</p>

<p align="center">
  <img src="docs/screenshots/hero_title.png" alt="Beast Wars Transformers 1998 PC Title Screen">
</p>

## Screenshots

| Offline 4-Player Bot Skirmish | Bonus 4-Player Arena (Desert Canyon) |
| :---: | :---: |
| ![Offline Bot Skirmish](docs/screenshots/mp_skirmish.png) | ![Bonus Desert Canyon Arena](docs/screenshots/bonus_arena.png) |

| Single-Player Maximal Campaign | Airazor Flying Rescue Mission |
| :---: | :---: |
| ![Single-Player Campaign](docs/screenshots/sp_campaign.png) | ![Airazor Rescue Mission](docs/screenshots/rescue_mission.png) |

## What's New Over the Original Game

- **Widescreen and 60 FPS Smoothness:** Play in true 16:9 or 21:9 widescreen or classic 4:3 at 1080p, 1440p, or 4K. Switch live between 30 FPS and 60 FPS while keeping original gameplay speed and weapon timers identical.
- **Optional Graphics FX:** All visual effects start off to preserve the original 1998 look. Open **Options -> Graphics** anytime to toggle anti-aliasing, bloom, dynamic lights, anisotropic filtering, and extended draw distance.
- **Offline 4-Player Bot Skirmish:** Select the combined Maximal/Predacon head on the title screen to open the Multiplayer hub. Battle across all 7 retail PC arenas plus 3 bonus campaign arenas (`Desert Canyon`, `Volcano Ridge`, and `Ice Valley`).
- **Tactical AI Bots:** Pick from all 10 playable Transformers and choose Easy, Normal, or Hard bots. Bots navigate arenas, avoid hazards, time pickups, and switch between Beast and Robot modes.
- **Online and LAN Multiplayer:** Replaces the dead DirectPlay and MSN Gaming Zone stack with native TCP/UDP networking. Host or join LAN games automatically, connect by IP, mix human players with AI bots, or click **Launch 2nd Window** for 2-player same-PC play.
- **Full Single-Player Campaign:** Play all 27 Maximal and Predacon missions and all 4 Flying Rescue Missions with working saves. Optional No Energon Drain and Unlock cheats live in **Options -> Gameplay -> Cheats**.
- **Modern Controls and Gamepad Support:** Includes modern WASD + Mouse-Look, Classic 1998 controls, full 12-action keybind remapping, and dual-analog SDL2 gamepad support with hotplug.
- **PC and Optional PS1 Disc Media:** Plays original 1998 PC music and cutscenes straight from your PC disc image. Drop an optional PlayStation 1 disc image (USA, Europe, or Japan) into your folder to switch between PC and PS1 soundtracks and cutscenes in Options.
- **Multi-Pack Mod Manager:** Drop custom voice, music, HD texture, or 3D model packs into `mods/` and toggle them in **Options -> Mods**. Built-in tools can dump stock voices and textures for modding.

## How to Play

*Note: No copyrighted game files or retail binaries are included here. You must supply your own legally owned English 1998 Windows PC copy of Beast Wars: Transformers (disc image or extracted folder with `BW.EXE` and `BEASTRES.MWD`).*

### Option 1: RecompLauncher
1. Download the release archive from the Releases page or import via `recomplauncher.json`.
2. Select your retail English 1998 PC disc image (`.cue`, `.bin`, `.iso`, `.mdf`, `.mds`) or extracted game folder when prompted.
3. Click **Play**. Disc images auto-extract into `runtime/` on first launch for instant repeat launches.

### Option 2: Standalone Windows 11
1. Extract the Windows release archive to any folder.
2. Run `bw_launcher.exe` and choose your retail PC disc image or `BW.EXE` on first launch.
3. Settings save to `beastwars.ini` and game progress saves in `runtime/SAVES`.

## Controls & Hotkeys

All 12 gameplay actions can be rebound in **Options -> Controls -> Keybinds**.

| Action | Modern Default | Classic 1998 |
| :--- | :--- | :--- |
| Move / Strafe | `W/A/S/D` | `Arrow Keys` |
| Turn / Look | Free Mouse-Look (or `Left` / `Right` Arrows; auto-pauses when Windows OSK is open) | `Left` / `Right` Arrows |
| Fire / Lock-On | `LMB` or `Left Ctrl` | `Left Ctrl` |
| Special Weapon | `RMB` or `C` | `C` |
| Jump / Hover | `Space` | `Space` |
| Transform (Beast / Robot) | `T` | `Tab` |
| Camera Reset | `V` (or `R3` / `Back` on gamepad) | `V` |
| Pause / Options | `Esc` (or `Start` on gamepad) | `Esc` |
| Lossless Screenshot + Dump | `F12` | `F12` |

## Command-Line Options

| Flag | Description |
| :--- | :--- |
| `--game-dir <path>` / `--pc-disc <path>` | Point to a retail PC disc image or extracted folder with `BW.EXE` and `BEASTRES.MWD` |
| `--ps1-disc <path>` | Load an optional PlayStation 1 `.bin` disc image for PS1 audio and FMVs |
| `--skirmish --map <1..10> --char <0..9> --bots <1..3> --diff <easy\|normal\|hard> --frags <5..50>` | Jump directly into an offline Bot Skirmish |
| `--host [port]` / `--join <ip[:port]>` | Launch directly into LAN or Online host or client mode |
| `--msaa <0\|2\|4\|8>` / `--bloom <0\|1\|2>` / `--lights <0\|1>` / `--aniso <0\|4\|8\|16>` | Override Graphics FX presets |

## Building from Source

Requires 32-bit MinGW-w64 (`i686-w64-mingw32`), CMake, Ninja, 32-bit SDL2, and 32-bit OpenAL Soft.

```powershell
cmake -G Ninja -B build
cmake --build build
powershell -ExecutionPolicy Bypass -File tools\package_release.ps1 -Version "0.2.2"
```

## Good to Know

- Currently requires the English 1998 Windows PC version of `BW.EXE`. European `bw_fg.exe` and standalone PS1-only play are not supported yet.
- Hosting an Internet match uses TCP/UDP port `27960` (LAN auto-discovery uses UDP port `27961`).
- If you report a bug on GitHub Issues, attach `runtime/beastwars_crash.log` and `runtime/bw_mp_core_*.log`.

## Technical Details

For OpenGL `BWD3D16R.DLL` shim architecture, retail binary verification, `BMW0` bot navigation graphs, Winsock2 netcode, and mod pack specs, read [`docs/internals.md`](docs/internals.md).

---

Created by [ONLYUSEmeFEET](https://github.com/ONLYUSEmeFEET) with AI assistance from Gemini 4 (Gemini 4 Neon) in Google Antigravity. Original source code is licensed under [LICENSE](LICENSE); see [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) for third-party licenses.
