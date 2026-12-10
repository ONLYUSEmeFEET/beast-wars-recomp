cmake_minimum_required(VERSION 3.20)
project(beast_wars_recomp C)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# 32-bit x86 Windows PE flags (DEP, ASLR, Release -O2, stripped symbols, zero warnings)
add_compile_options(-Wall -Wextra -Wno-unused-parameter -Wno-cast-function-type -Wno-format-truncation)
add_link_options(-Wl,--dynamicbase -Wl,--nxcompat $<$<CONFIG:Release>:-s>)

set(SDL2_ROOT "${CMAKE_SOURCE_DIR}/third_party/SDL2/i686-w64-mingw32")
set(OPENAL_ROOT "${CMAKE_SOURCE_DIR}/third_party/openal-soft")

# =============================================================================
# 1. WINPLAY.DLL & WINSTR.DLL – Non-Blocking __cdecl Escape 130 .RPL Shims
# =============================================================================
add_library(WINPLAY SHARED
    src/media/winplay_shim.c
    src/media/winplay.def
    src/common/bw_dll_version.rc
)
set_target_properties(WINPLAY PROPERTIES
    PREFIX ""
    OUTPUT_NAME "WINPLAY"
    SUFFIX ".DLL"
)
target_link_libraries(WINPLAY PRIVATE bw_mp_core)
target_link_options(WINPLAY PRIVATE -static-libgcc -Wl,--enable-stdcall-fixup)

add_library(WINSTR SHARED
    src/media/winstr_shim.c
    src/media/winstr.def
    src/common/bw_dll_version.rc
)
set_target_properties(WINSTR PROPERTIES
    PREFIX ""
    OUTPUT_NAME "WINSTR"
    SUFFIX ".DLL"
)
target_link_options(WINSTR PRIVATE -static-libgcc -Wl,--enable-stdcall-fixup)

# =============================================================================
# 2. BWD3D16R.DLL – Native Win32 WGL OpenGL 3.3 Renderer (MRD3DSetupRenderer)
# =============================================================================
add_library(BWD3D16R SHARED
    src/renderer/gl_renderer.c
    src/renderer/gl_gfx_fx.c
    src/renderer/gl_ot.c
    src/renderer/gl_textures.c
    src/renderer/gl_capture.c
    src/ui/skirmish_ui.c
    src/renderer/bwd3d16r.def
    src/common/bw_dll_version.rc
)
set_target_properties(BWD3D16R PROPERTIES
    PREFIX ""
    OUTPUT_NAME "BWD3D16R"
    SUFFIX ".DLL"
)
target_include_directories(BWD3D16R PRIVATE src)
target_link_libraries(BWD3D16R PRIVATE opengl32 gdi32 user32)
target_link_options(BWD3D16R PRIVATE -static-libgcc -Wl,--kill-at -Wl,--enable-stdcall-fixup)

# =============================================================================
# 3. bw_mp_core.dll – Resident Core (DPI, WndProc, OpenAL CD-DA, Input)
#    Static imports strictly KERNEL32.dll + msvcrt.dll (lazy LoadLibraryA)
# =============================================================================
add_library(bw_mp_core SHARED
    src/core/bw_mp_core.c
    src/core/cdda_openal.c
    src/core/input_sdl2.c
    src/ps1/ps1_disc.c
    src/ps1/ps1_xa_audio.c
    src/media/bw_fmv.c
    src/mods/bw_mod_manager.c
    src/mods/bw_mod_audio.c
    src/mods/bw_mod_mwd.c
    src/bots/bot_session.c
    src/bots/bot_nav.c
    src/bots/bot_brain.c
    src/bots/bot_combat.c
    src/bots/bot_modes.c
    src/bots/bot_telemetry.c
    src/net/bw_net.c
    src/ui/settings_menu.c
    src/common/bw_config.c
    src/common/bw_crash.c
    src/core/bw_mp_core.def
    src/common/bw_dll_version.rc
)
set_target_properties(bw_mp_core PROPERTIES
    PREFIX ""
    OUTPUT_NAME "bw_mp_core"
    SUFFIX ".dll"
)
target_include_directories(bw_mp_core PRIVATE
    src
    "${SDL2_ROOT}/include/SDL2"
    "${OPENAL_ROOT}/include"
)
target_link_options(bw_mp_core PRIVATE -static-libgcc)

# =============================================================================
# 4. bw_launcher.exe – Win11 Runtime Stager, Memory Patcher & Injector
# =============================================================================
add_executable(bw_launcher WIN32
    src/launcher/bw_launcher.c
    src/launcher/pc_disc_extract.c
    src/launcher/min_inflate.c
    src/common/bw_config.c
    src/launcher/bw_launcher.rc
)
target_include_directories(bw_launcher PRIVATE src "${CMAKE_SOURCE_DIR}/src/launcher" "${CMAKE_BINARY_DIR}")
if(EXISTS "${CMAKE_BINARY_DIR}/bw_retail.ico")
    target_compile_definitions(bw_launcher PRIVATE HAVE_BW_ICON=1)
endif()
target_compile_options(bw_launcher PRIVATE -O2)
target_link_libraries(bw_launcher PRIVATE shell32 user32 gdi32 comdlg32)
target_link_options(bw_launcher PRIVATE -static-libgcc)

# Stage SDL2.dll and soft_oal.dll -> OpenAL32.dll into build/
add_custom_command(TARGET bw_launcher POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${SDL2_ROOT}/bin/SDL2.dll"
        "$<TARGET_FILE_DIR:bw_launcher>/SDL2.dll"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${OPENAL_ROOT}/bin/Win32/soft_oal.dll"
        "$<TARGET_FILE_DIR:bw_launcher>/OpenAL32.dll"
)
