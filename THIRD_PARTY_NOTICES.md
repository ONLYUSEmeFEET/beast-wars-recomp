# Credits & Third-Party Notices

This project is an independent, clean-room Windows 11 compatibility, multiplayer revival, and modernization layer for *Beast Wars: Transformers* (1997/1998 PC). No copyrighted game assets or retail executables are distributed with this project.

## Original Game Creators (1997/1998)
- **Millennium Interactive / SCE Cambridge Studio** – Original *Beast Wars: Transformers* PS1/PC design, `MR_*` engine, art, audio, and programming.
- **Hasbro Interactive** – Original 1997/1998 publisher.

## Preservation & Reverse-Engineering Community
- **Highway Frogs / FrogLord (Kneesnap & contributors)** – Documentation of Millennium Interactive's `MR_*` / `BMW0` `.MAP`, `.TEX`, `.PLT`, `.BPP`, `.VLO`, and `BEASTRES.MWD` archive formats.
- **frogger-1997-recomp** – Shared Millennium Interactive `MR_*` OpenGL 3.3, Escape 130 `.RPL`, PS1 MDEC `.STR`, and XA-ADPCM audio architecture references.

## Bundled Open-Source Runtime Libraries

### SDL2 (Simple DirectMedia Layer)
- **Copyright (c) Sam Lantinga and SDL contributors**
- **License:** zlib License (<https://www.libsdl.org/license.php>)
- Dynamically linked (`SDL2.dll`, 32-bit Win32) for dual-analog gamepad input and multi-instance controller isolation.

### OpenAL Soft
- **Copyright (c) Chris Robinson and OpenAL Soft contributors**
- **License:** GNU Lesser General Public License v2.0+ (LGPL-2.0-or-later, <https://github.com/kcat/openal-soft>)
- Dynamically linked (`OpenAL32.dll`, staged from official 32-bit `soft_oal.dll`) for Redbook CD-DA, PS1 XA-ADPCM, and FMV audio playback.

### MinGW-w64 / GCC / CMake / Ninja
- Used to compile the 32-bit x86 (`i686-w64-mingw32`) native Windows launcher (`bw_launcher.exe`) and runtime DLLs (`BWD3D16R.DLL`, `bw_mp_core.dll`, `WINPLAY.DLL`, `WINSTR.DLL`).
