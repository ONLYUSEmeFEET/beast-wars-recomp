# Beast Wars: Transformers (1998 PC) – Windows 11 Revival & Recomp (`v0.2.0`)

**True Hor+ Widescreen • 60 FPS Interpolation • OpenGL Graphics FX • Offline 4-Player Bot Skirmish • Winsock2 LAN & Online Multiplayer • PC CD-DA & PS1 Disc Media Support**

A native Windows 11 modernization and multiplayer revival of **Beast Wars: Transformers** (Millennium Interactive / SCE Cambridge Studio / Hasbro Interactive, 1998 PC), powered by a custom OpenGL renderer (`BWD3D16R.DLL`), OpenAL-soft Redbook/PS1 audio & Escape 130/MDEC FMV shims, SDL2 Dual-Analog & modern WASD/mouse-look input, tactical Arena Bot AI, and a non-blocking Winsock2 TCP+UDP replacement for the original DirectPlay / MSN Gaming Zone multiplayer stack.

> **Early Feedback Release (`v0.2.0`):** Adds direct **PC disc image auto-extraction** (`.cue`/`.bin`, `.iso`, `.mdf`/`.mds`) with automatic Redbook CD-DA music & `.RPL` FMVs, `Beast_Wars_fix` `BW.EXE` compatibility, and the **Multi-Pack Mod Manager (`Options -> Mods`)** supporting custom voiceovers/SFX (`.wav`/`.ogg` + stock voice dumper), custom music tracks, HD PNG texture packs (+ texture dumper), and FrogLord-exported `BEASTRES.MWD` 3D model overrides (`.xar`/`.xmr`/`.vlo`).
>
> **Legal Notice:** This repository and its releases contain **zero copyrighted game assets or retail binaries**. You **must** supply your own legally owned copy of the retail **1998 Windows PC release of Beast Wars: Transformers** (see [Supported Retail Builds](#supported-retail-builds) below).

---

## Screenshots

| Offline 4-Player Bot Skirmish (`MPLAYER1`) | Bonus 4-Player FFA Arena (`Desert Canyon`) |
| :---: | :---: |
| ![Offline Bot Skirmish](docs/screenshots/mp_skirmish.png) | ![Bonus Desert Canyon Arena](docs/screenshots/bonus_arena.png) |
| **Single-Player Maximal Campaign** | **Airazor Flying Rescue Mission** |
| ![Single-Player Campaign](docs/screenshots/sp_campaign.png) | ![Airazor Rescue Mission](docs/screenshots/rescue_mission.png) |

---

## Supported Retail Builds

To play this build, you need the following legally owned game files:

| Component | Required? | Exact Supported Version | Notes |
| :--- | :---: | :--- | :--- |
| **1998 Windows 95/98 PC Release (English)** | **Required** | **Any** retail English PC disc image (`.cue`/`.bin`, `.iso`, `.mdf`/`.mds`) **OR** an installed/extracted folder containing `BW.EXE` (`962,048` bytes – retail CD, No-CD rip, or `Beast_Wars_fix`) + `BEASTRES.MWD` | Point RecompLauncher or `bw_launcher.exe` directly at your PC disc image or extracted folder. InstallShield 5 `DATA1.CAB` extraction, CD-DA Redbook audio (`.cue`/`.bin` & `.mds`/`.mdf`), `.RPL` FMVs, and Win11 patches are handled automatically in pure C99. European `bw_fg.exe` (`973,312` B) is not supported. |
| **PC CD-ROM Disc Image (`.cue` + `.bin`)** | Optional | Retail PC CD-ROM image (placed in game folder or set via `Paths/cdda_cue`) | Restores all 12 original PC Redbook CD-DA music tracks via OpenAL-soft and PC Escape 130 `.RPL` cutscenes. |
| **PlayStation 1 Disc Image (`.bin`)** | Optional | **USA (`SLUS-00508`)**, **Europe PAL (`SLES-00709`)**, or **Japan (`SLPS-01076`)** | Auto-detected when placed in the game folder (or via `--ps1-disc` / `Paths/ps1_disc`). Unlocks PS1 37.8 kHz stereo XA-ADPCM music (`AUDIO1–4.STR`) and PS1 MDEC `.STR` cutscenes, live-switchable in **Options -> Audio / Gameplay**. |

---

## Key Features

### Visuals, Widescreen & Optional Graphics FX
- **Native 1080p / 1440p / 4K OpenGL Rendering (`BWD3D16R.DLL`)** – Borderless, Windowed, and Exclusive Fullscreen modes, multi-monitor selection, V-Sync, and crisp 4:3 pillarboxed menus.
- **True Hor+ Widescreen (`16:9` / `21:9`) & Classic `4:3`** – Lifted C99 terrain frustum culler with zero edge pop-out, plus selectable **HUD Bounds** (`EDGE` vs. `4:3 SAFE`) and **HUD Style** (`PC CLASSIC` vs. `PS1 SOLID`).
- **Smooth 60 FPS Decoupled Interpolation** – Switch live between `30 FPS` (1998 authentic) and `60 FPS` (smooth interpolated camera, Transformers, and projectiles) with identical 30 Hz gameplay, weapon cooldowns, and pickup timers.
- **Opt-In Graphics FX Suite (`Options -> Graphics`)** – All off by default to preserve the crisp 1998 look out of the box, live-toggleable anytime:
  - **Anti-Aliasing:** Hardware MSAA (`OFF` / `2X` / `4X` / `8X`)
  - **Emissive Bloom:** Pre-HUD 2-pass Gaussian glow on lasers, explosions, Energon, and lava/acid (`OFF` / `LOW` / `HIGH`)
  - **Dynamic Lights:** Screen-space illumination from shots, explosions, pickups, and hazards (`OFF` / `ON`)
  - **Anisotropic Filtering:** `OFF` / `4X` / `8X` / `16X` (works with both `SHARP` and `SMOOTH` textures)
- **Draw Distance / Fog Control** – `CLASSIC`, `EXTENDED`, or `MAX`.

### Offline Bot Skirmish & Online / LAN Multiplayer
- **4-Player Free-For-All Offline Bot Skirmish** – Select the **Combined Maximal/Predacon Head** on the Title Screen to open the **Multiplayer** hub:
  - All **7 playable retail PC arenas (`MPLAYER1–7.MAP`)** plus **3 Bonus 4P FFA Campaign Arenas** (`Desert Canyon`, `Volcano Ridge`, `Ice Valley`).
  - All **10 playable Transformers** with customizable per-slot Bot selection (`RANDOM` or any specific character, duplicates allowed).
  - **Easy / Normal / Hard** tactical AI bots using `BMW0` nav-graphs, hazard avoidance, 40-second power-up timing, and Beast/Robot form switching.
  - Pre-match **3–2–1–FIGHT!** countdown, unified **3-second respawn timer** with anti-camp spawning & 1-second spawn protection, clean dead-model despawn, kill feed, directional hit feedback, 5-layer enemy health bars, and instant post-match **Rematch**.
- **Online & LAN Multiplayer (Winsock2 TCP+UDP)** – Replaces dead DirectPlay 3 and MSN Gaming Zone:
  - **Host LAN / Join LAN** tabs with UDP LAN auto-discovery (port `27961`), Direct IP (`host:port`, default `27960`), and **Hybrid Human + AI Bot** co-op matches.
  - **`LAUNCH 2ND WINDOW`** button for instant side-by-side local 2-player loopback testing with configurable Player 2 gamepad assignment.

### Single-Player Campaign, Audio, FMVs & Controls
- **Full Single-Player Campaign & Rescue Missions** – All 27 Maximal & Predacon campaign stages, all 4 Flying Rescue Missions (Primal, Airazor, Waspinator, Terrorsaur), working `SAVES` persistence, optional **No Energon Drain**, and **Unlock Missions / Unlock Fighters** cheats in `Options -> Gameplay -> Cheats`.
- **Modern Controls & Accessibility** – Modern WASD + Mouse-Look, Classic 1998 controls, full **12-action Keybind remapping** with human-readable key names, SDL2 Dual-Analog Gamepad support, and Windows On-Screen Keyboard (`osk.exe`) compatibility.
- **Audio & Cutscenes** – OpenAL-soft PC Redbook CD-DA + PS1 XA-ADPCM soundtrack playback, plus pure C99 PC Escape 130 `.RPL` and PS1 MDEC `.STR` FMV playback (skippable anytime).
- **Multi-Pack Mod Manager (`Options -> Mods`)** – Drop mod packs into `mods/<pack_name>/` (`mod.ini`, `audio/sfx_XXXX.{wav,ogg}` or `voices.ini` aliases for custom US/JP cartoon voiceovers, `music/track_XX.{wav,ogg}`, `textures/page_XXXXXXXX.png` for arbitrary-resolution HD textures, and `mwd/XXXX.{xar,xmr,vlo}` for FrogLord-exported 3D models), with built-in **Dump Stock Voices** (`.wav`) and **Dump Textures** (`.png`) tools.

---

## Quick Start

### Option 1: RecompLauncher (Recommended)
1. Download `beast-wars-recomp-0.2.0-windows-x86.zip` from the Releases page (or import via `recomplauncher.json`).
2. When prompted, select your retail **1998 PC Beast Wars** disc image (`.cue`, `.bin`, `.iso`, `.mdf`, `.mds`) **or** an extracted folder containing `BW.EXE` and `BEASTRES.MWD`.
3. Click **Play**! On first launch with a disc image, `BW.EXE` and `BEASTRES.MWD` auto-extract into `runtime/` and cache for instant repeat launches.

### Option 2: Standalone Windows 11
1. Extract `beast-wars-recomp-0.2.0-windows-x86.zip` to a folder of your choice.
2. Run `bw_launcher.exe` and select your retail PC disc image (`.cue`/`.bin`/`.iso`/`.mdf`/`.mds`) or `BW.EXE` on first launch.
3. Settings auto-save to `beastwars.ini` and game saves persist in `runtime/SAVES`.

---

## Default Controls & Hotkeys

| Action | Modern Preset (Default) | Classic 1998 |
| :--- | :--- | :--- |
| Move / Strafe | `W` / `S` / `A` / `D` | Arrow Keys |
| Turn | `Left` / `Right` Arrows (or hold `MMB` / `V` to Mouse-Look) | `Left` / `Right` Arrows |
| Fire / Lock-On | `LMB` or `Left Ctrl` | `Left Ctrl` |
| Special Weapon | `RMB` or `C` | `C` |
| Jump / Hover | `Space` | `Space` |
| Transform (Beast <-> Robot) | `T` | `Tab` |
| Pause / Options Menu | `Esc` | `Esc` |
| Lossless Screenshot + State Dump | `F12` | `F12` |

All 12 gameplay actions can be rebound in **Options -> Controls -> Keybinds**.

---

## CLI Launch Flags (Optional)

- `--game-dir <path>` – Retail PC game folder containing `BW.EXE` and `BEASTRES.MWD`
- `--ps1-disc <path>` – Optional PS1 `.bin` disc image (`SLUS-00508`, `SLES-00709`, or `SLPS-01076`)
- `--skirmish --map <1..10> --char <0..9> --bots <1..3> --diff <easy|normal|hard> --frags <5..50>` – Jump directly into an offline Bot Skirmish
- `--host [port]` / `--join <ip[:port]>` – Direct LAN/Online host or client launch
- `--msaa <0|2|4|8>`, `--bloom <0|1|2>`, `--lights <0|1>`, `--aniso <0|4|8|16>` – Override Graphics FX

---

## Known Limitations & Feedback Wanted (`v0.1.0`)

- **Retail Base Requirement:** Currently requires the English 1998 Windows PC `BW.EXE` (`962,048` bytes). Standalone PS1-disc-only execution is planned for a future milestone.
- **LAN / Online Playtesting:** Multi-PC WAN/LAN matches and high-latency edge cases would benefit greatly from community testing reports.
- **Feedback:** Please report crashes (attach `runtime/beastwars_crash.log` and `runtime/bw_mp_core_*.log`), visual quirks (`F12` dumps in `runtime/user_dumps/`), or gameplay/AI feedback on GitHub Issues!

---

## Building from Source (Windows, 32-Bit x86)

Requires 32-bit MinGW-w64 (`i686-w64-mingw32`), CMake, Ninja, 32-bit SDL2, and 32-bit OpenAL-soft (see [.github/workflows/release.yml](.github/workflows/release.yml) for the exact MSYS2 `MINGW32` CI recipe):

```powershell
cmake -G Ninja -B build
cmake --build build
powershell -ExecutionPolicy Bypass -File tools\package_release.ps1 -Version "0.1.0"
```

---

## License & Credits

- Recomp/revival source code is licensed under [LICENSE](LICENSE); bundled third-party notices (SDL2, OpenAL-soft) are in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
- *Beast Wars: Transformers* is © Hasbro / Takara / Millennium Interactive / SCE Cambridge Studio. This is an unofficial, non-commercial fan preservation project containing zero copyrighted assets.
