# Beast Wars: Transformers (1998 PC) Recomp: Technical Internals

This document covers retail binary verification, renderer/audio/FMV shims, bot navigation architecture, Winsock2 multiplayer, and mod pack structure for `beast-wars-recomp`.

## Retail Binary & Disc Support

- **Required PC Binary:** English 1998 Windows 95/98 `BW.EXE` (`962,048` bytes: retail CD, No-CD rip, or `Beast_Wars_fix`) + `BEASTRES.MWD`. European `bw_fg.exe` (`973,312` bytes) is not supported.
- **Pure C99 Disc Extractor:** Handles `.cue`/`.bin`, `.iso`, and `.mdf`/`.mds` images, including InstallShield 5 `DATA1.CAB` extraction into `runtime/` on first run.
- **Optional Media Discs:**
  - PC CD-ROM `.cue` + `.bin` (`Paths/cdda_cue`): 12 Redbook CD-DA tracks via OpenAL Soft + Escape 130 `.RPL` FMVs.
  - PS1 `.bin` (`--ps1-disc` / `Paths/ps1_disc`): USA `SLUS-00508`, PAL Europe `SLES-00709`, or Japan `SLPS-01076` for 37.8 kHz stereo XA-ADPCM music (`AUDIO1-4.STR`) and MDEC `.STR` FMVs.

## Rendering, Interpolation & Input Shims

- **OpenGL Renderer (`BWD3D16R.DLL`):** Custom OpenGL replacement with lifted C99 terrain frustum culler (zero edge pop-out in 16:9 / 21:9), selectable HUD Bounds (`EDGE` vs `4:3 SAFE`) and HUD Style (`PC CLASSIC` vs `PS1 SOLID`), MSAA (`2x`/`4x`/`8x`), pre-HUD 2-pass Gaussian Emissive Bloom, screen-space Dynamic Lights, and Anisotropic Filtering (`4x`/`8x`/`16x`).
- **60 FPS Interpolation:** Decouples presentation from the 30 Hz gameplay tick, interpolating camera, Transformers, and projectiles without changing cooldowns or pickup timers.
- **SDL2 Input:** Thread-safe Dual-Analog gamepad polling with hotplug, background-focus handling, Windows On-Screen Keyboard (`osk.exe`) support, and 12-action rebinding.

## Bot AI & Winsock2 Multiplayer

- **Offline Arena Skirmish (`MPLAYER1-7.MAP` + 3 Bonus Campaign Arenas):** Tactical AI bots navigate `BMW0` nav-graphs with hazard avoidance, 40-second power-up timing, Beast/Robot form switching, pre-match 3-2-1-FIGHT countdown, 3-second respawn with anti-camp spawning and 1-second spawn protection, kill feed, and 5-layer enemy health bars.
- **Winsock2 TCP + UDP Stack:** Replaces DirectPlay 3 and MSN Gaming Zone. Default game port `27960`, UDP LAN broadcast discovery port `27961`. Supports Hybrid Human + AI Bot matches and `LAUNCH 2ND WINDOW` local loopback (`--multi-instance`, `--mute-bgm`).

## Multi-Pack Mod Manager (`mods/<pack_name>/`)

- `mod.ini`: Pack metadata and load settings.
- `audio/sfx_XXXX.{wav,ogg}` or `voices.ini`: Custom voiceover replacements.
- `music/track_XX.{wav,ogg}`: Custom music tracks.
- `textures/page_XXXXXXXX.png`: Arbitrary-resolution HD texture replacements.
- `mwd/XXXX.{xar,xmr,vlo}`: FrogLord-exported 3D model and texture overrides.
- Includes in-game **Dump Stock Voices** (`.wav`) and **Dump Textures** (`.png`) helpers; `F12` saves diagnostic dumps into `runtime/user_dumps/`.

## CI & Packaging

See [`.github/workflows/release.yml`](../.github/workflows/release.yml) for the exact MSYS2 `MINGW32` CI build recipe.
