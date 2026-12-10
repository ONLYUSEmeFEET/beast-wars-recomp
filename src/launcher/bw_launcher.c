/*
 * bw_launcher.exe – Windows 11 Runtime Stager, In-Memory Patcher & DLL Injector
 * Phase 2A – Strictly guarded patch_exact() against clean retail BW.EXE (962,048 bytes).
 */
#define COBJMACROS
#include <windows.h>
#include <shobjidl.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include "common/bw_config.h"
#include "launcher/pc_disc_extract.h"

/* Inline COM GUIDs for IFileOpenDialog (avoid -luuid import bloat) */
static const GUID kCLSID_FileOpenDialog = {
    0xDC1C5A9C, 0xE88A, 0x4DDE, { 0xA5, 0xA1, 0x60, 0xF8, 0x2A, 0x20, 0xAE, 0xF7 }
};
static const GUID kIID_IFileOpenDialog = {
    0xD57C7288, 0xD4AD, 0x4768, { 0xBE, 0x02, 0x9D, 0x96, 0x95, 0x32, 0xD9, 0x60 }
};

static FILE* s_llog = NULL;
static int   s_headless = 0;

static void llog(const char* fmt, ...) {
    if (!s_llog) return;
    va_list ap;
    va_start(ap, fmt);
    vfprintf(s_llog, fmt, ap);
    va_end(ap);
    fflush(s_llog);
}

static void show_err(const char* msg) {
    llog("[ERROR] %s (GetLastError=%lu)\n", msg, (unsigned long)GetLastError());
    if (!s_headless) {
        MessageBoxA(NULL, msg, "Beast Wars Revival Launcher", MB_ICONERROR | MB_OK);
    }
}

static int file_exists(const char* p) {
    DWORD a = GetFileAttributesA(p);
    return (a != INVALID_FILE_ATTRIBUTES) && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

static int dir_exists(const char* p) {
    DWORD a = GetFileAttributesA(p);
    return (a != INVALID_FILE_ATTRIBUTES) && (a & FILE_ATTRIBUTE_DIRECTORY);
}

static void get_exe_dir(char* out, size_t out_sz) {
    char buf[512];
    DWORD n = GetModuleFileNameA(NULL, buf, (DWORD)sizeof(buf));
    if (n == 0 || n >= sizeof(buf)) {
        snprintf(out, out_sz, ".");
        return;
    }
    char* slash = strrchr(buf, '\\');
    if (slash) *slash = '\0';
    snprintf(out, out_sz, "%s", buf);
}

static int files_match_size_and_mtime(const char* src, const char* dst) {
    WIN32_FILE_ATTRIBUTE_DATA sa, da;
    if (!GetFileAttributesExA(src, GetFileExInfoStandard, &sa)) return 0;
    if (!GetFileAttributesExA(dst, GetFileExInfoStandard, &da)) return 0;
    return (sa.nFileSizeHigh == da.nFileSizeHigh &&
            sa.nFileSizeLow == da.nFileSizeLow &&
            sa.ftLastWriteTime.dwHighDateTime == da.ftLastWriteTime.dwHighDateTime &&
            sa.ftLastWriteTime.dwLowDateTime == da.ftLastWriteTime.dwLowDateTime);
}

static int stage_file_idempotent(const char* src, const char* dst, int multi_instance) {
    if (!file_exists(src)) return 0;
    if (files_match_size_and_mtime(src, dst)) return 1;
    if (CopyFileA(src, dst, FALSE)) return 1;
    DWORD err = GetLastError();
    if (multi_instance && (err == ERROR_SHARING_VIOLATION || err == ERROR_ACCESS_DENIED)) {
        /* Another instance holds the image mapped; accept if destination exists with same size */
        WIN32_FILE_ATTRIBUTE_DATA sa, da;
        if (GetFileAttributesExA(src, GetFileExInfoStandard, &sa) &&
            GetFileAttributesExA(dst, GetFileExInfoStandard, &da) &&
            sa.nFileSizeHigh == da.nFileSizeHigh && sa.nFileSizeLow == da.nFileSizeLow) {
            return 1;
        }
    }
    return 0;
}

static int pick_game_source_dialog(char* out_path, size_t out_sz) {
    HRESULT hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    int did_init = SUCCEEDED(hr);
    IFileOpenDialog* dlg = NULL;
    hr = CoCreateInstance(&kCLSID_FileOpenDialog, NULL, CLSCTX_ALL, &kIID_IFileOpenDialog, (void**)&dlg);
    int ok = 0;
    if (SUCCEEDED(hr) && dlg) {
        static const COMDLG_FILTERSPEC k_filters[] = {
            { L"Beast Wars PC Disc Image or BW.EXE", L"*.cue;*.bin;*.iso;*.mdf;*.mds;BW.EXE" },
            { L"PC Disc Images (*.cue;*.bin;*.iso;*.mdf;*.mds)", L"*.cue;*.bin;*.iso;*.mdf;*.mds" },
            { L"Retail Executable (BW.EXE)", L"BW.EXE" },
            { L"All Files (*.*)", L"*.*" }
        };
        DWORD opts = 0;
        if (SUCCEEDED(IFileOpenDialog_GetOptions(dlg, &opts))) {
            IFileOpenDialog_SetOptions(dlg, opts | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST);
        }
        IFileOpenDialog_SetFileTypes(dlg, (UINT)(sizeof(k_filters) / sizeof(k_filters[0])), k_filters);
        IFileOpenDialog_SetFileTypeIndex(dlg, 1);
        IFileOpenDialog_SetTitle(dlg, L"Select Beast Wars PC Disc (.cue/.bin/.iso/.mdf/.mds) or BW.EXE");
        if (SUCCEEDED(IFileOpenDialog_Show(dlg, NULL))) {
            IShellItem* item = NULL;
            if (SUCCEEDED(IFileOpenDialog_GetResult(dlg, &item)) && item) {
                PWSTR wpath = NULL;
                if (SUCCEEDED(IShellItem_GetDisplayName(item, SIGDN_FILESYSPATH, &wpath)) && wpath) {
                    WideCharToMultiByte(CP_ACP, 0, wpath, -1, out_path, (int)out_sz, NULL, NULL);
                    CoTaskMemFree(wpath);
                    /* If user selected BW.EXE inside a folder, store the parent folder */
                    if (!bw_is_disc_image_path(out_path)) {
                        char* slash = strrchr(out_path, '\\');
                        if (slash) *slash = '\0';
                    }
                    ok = 1;
                }
                IShellItem_Release(item);
            }
        }
        IFileOpenDialog_Release(dlg);
    }
    if (did_init) CoUninitialize();
    return ok;
}

static int write_hkcu_renderer_core(void) {
    /* Exact 0xc0-byte REG_BINARY MR_RENDERER_CORE struct (verified from BWARS.REG & 0x004843a0) */
    uint8_t core[0xc0];
    memset(core, 0, sizeof(core));
    /* Version / header fields matching retail BWARS.REG */
    core[0x00] = 0x05; core[0x02] = 0x01;
    core[0x04] = 0xc0; /* struct size = 0xc0 */
    core[0x08] = 0x01; /* flags: hardware 3D */
    /* Retail BWARS.REG 3D hardware caps + bit 0 (High-Detail 3D frontend: full-clear Title Screen
     * with both flame layers, 3D Main Menu background heads, and colored Faction Select lighting) */
    *(uint32_t*)(core + 0x0c) = 0x000ddbffu;
    *(uint32_t*)(core + 0x10) = 0x0001c000u;
    *(uint32_t*)(core + 0x14) = 0x0001c201u;
    core[0x18] = 0x32;
    /* Default 640x480x16 logical viewport hint (scaled to native res by OpenGL 3.3 BWD3D16R.DLL) */
    *(uint32_t*)(core + 0x1c) = 640;
    *(uint32_t*)(core + 0x20) = 480;
    *(uint32_t*)(core + 0x24) = 16;
    /* +0x2c..+0x3b: strictly 16-byte bare DLL name */
    memcpy(core + 0x2c, "BWD3D16R.DLL", 13);
    /* +0x3c: GetProcAddress export name */
    memcpy(core + 0x3c, "MRD3DSetupRenderer", 19);
    /* +0x5c: human-readable device name */
    memcpy(core + 0x5c, "OpenGL 3.3 Revival Renderer", 28);
    /* +0x9c = 0 (no DDRAW device GUID fixup) */

    HKEY hk = NULL;
    LONG rc = RegCreateKeyExA(HKEY_CURRENT_USER, "SOFTWARE\\Hasbro\\BeastWars",
                              0, NULL, 0, KEY_WRITE, NULL, &hk, NULL);
    if (rc != ERROR_SUCCESS) return 0;
    rc = RegSetValueExA(hk, "MR_RENDERER_CORE", 0, REG_BINARY, core, (DWORD)sizeof(core));
    RegCloseKey(hk);
    return rc == ERROR_SUCCESS;
}

/* Clean PE-loader chaining via WINPLAY.DLL -> bw_mp_core.dll (zero cross-process memory APIs!) */

int WINAPI WinMain(HINSTANCE hinst, HINSTANCE hprev, LPSTR cmdline, int show) {
    (void)hinst; (void)hprev; (void)cmdline; (void)show;

    char exe_dir[512];
    get_exe_dir(exe_dir, sizeof(exe_dir));

    char ini_path[512];
    snprintf(ini_path, sizeof(ini_path), "%s\\beastwars.ini", exe_dir);

    BwRuntimeConfig cfg;
    bw_config_load(&cfg, ini_path);

    /* Parse CLI arguments */
    int argc = __argc;
    char** argv = __argv;
    for (int i = 1; i < argc; i++) {
        if ((strcmp(argv[i], "--game-dir") == 0 || strcmp(argv[i], "--pc-disc") == 0) && i + 1 < argc) {
            snprintf(cfg.game_dir, sizeof(cfg.game_dir), "%s", argv[++i]);
        } else if (strcmp(argv[i], "--cdda-cue") == 0 && i + 1 < argc) {
            snprintf(cfg.cdda_cue, sizeof(cfg.cdda_cue), "%s", argv[++i]);
        } else if (strcmp(argv[i], "--windowed") == 0) {
            cfg.video_mode = BW_VIDEO_WINDOWED;
            cfg.cli_video_override = 1;
        } else if (strcmp(argv[i], "--borderless") == 0) {
            cfg.video_mode = BW_VIDEO_BORDERLESS;
            cfg.cli_video_override = 1;
        } else if (strcmp(argv[i], "--pos") == 0 && i + 2 < argc) {
            cfg.cli_has_pos = 1;
            cfg.cli_pos_x = atoi(argv[++i]);
            cfg.cli_pos_y = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--size") == 0 && i + 2 < argc) {
            cfg.cli_has_size = 1;
            cfg.cli_width = atoi(argv[++i]);
            cfg.cli_height = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--monitor") == 0 && i + 1 < argc) {
            cfg.cli_monitor = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--pad") == 0 && i + 1 < argc) {
            cfg.cli_pad = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--mute-bgm") == 0) {
            cfg.cli_mute_bgm = 1;
        } else if (strcmp(argv[i], "--multi-instance") == 0) {
            cfg.cli_multi_instance = 1;
        } else if (strcmp(argv[i], "--verify-frames") == 0 && i + 1 < argc) {
            cfg.cli_verify_frames = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--screenshot-dir") == 0 && i + 1 < argc) {
            snprintf(cfg.screenshot_dir, sizeof(cfg.screenshot_dir), "%s", argv[++i]);
        } else if (strcmp(argv[i], "--msaa") == 0 && i + 1 < argc) {
            cfg.gfx_msaa = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--bloom") == 0 && i + 1 < argc) {
            cfg.gfx_bloom = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--lights") == 0 && i + 1 < argc) {
            cfg.gfx_lights = atoi(argv[++i]) != 0 ? 1 : 0;
        } else if (strcmp(argv[i], "--aniso") == 0 && i + 1 < argc) {
            cfg.gfx_aniso = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--skirmish") == 0) {
            cfg.cli_skirmish = 1;
        } else if (strcmp(argv[i], "--host") == 0) {
            cfg.cli_net_host = 1;
            if (i + 1 < argc && argv[i + 1][0] >= '0' && argv[i + 1][0] <= '9') {
                cfg.cli_net_port = atoi(argv[++i]);
            }
        } else if (strcmp(argv[i], "--join") == 0 && i + 1 < argc) {
            cfg.cli_net_join = 1;
            const char* arg = argv[++i];
            const char* colon = strchr(arg, ':');
            if (colon) {
                size_t len = (size_t)(colon - arg);
                if (len >= sizeof(cfg.cli_net_ip)) len = sizeof(cfg.cli_net_ip) - 1;
                memcpy(cfg.cli_net_ip, arg, len);
                cfg.cli_net_ip[len] = '\0';
                cfg.cli_net_port = atoi(colon + 1);
            } else {
                snprintf(cfg.cli_net_ip, sizeof(cfg.cli_net_ip), "%s", arg);
            }
        } else if (strcmp(argv[i], "--map") == 0 && i + 1 < argc) {
            cfg.cli_map = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--char") == 0 && i + 1 < argc) {
            cfg.cli_char = atoi(argv[++i]);
            cfg.cli_has_char = 1;
        } else if (strcmp(argv[i], "--sp-level") == 0 && i + 1 < argc) {
            cfg.cli_sp_level = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--bots") == 0 && i + 1 < argc) {
            cfg.cli_bots = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--mode") == 0 && i + 1 < argc) {
            const char* m = argv[++i];
            cfg.cli_mode = (_stricmp(m, "tdm") == 0) ? BW_MODE_TDM : BW_MODE_FFA;
        } else if (strcmp(argv[i], "--diff") == 0 && i + 1 < argc) {
            const char* d = argv[++i];
            if (_stricmp(d, "easy") == 0) cfg.cli_diff = BW_DIFF_EASY;
            else if (_stricmp(d, "hard") == 0) cfg.cli_diff = BW_DIFF_HARD;
            else cfg.cli_diff = BW_DIFF_NORMAL;
        } else if (strcmp(argv[i], "--frags") == 0 && i + 1 < argc) {
            cfg.cli_frags = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--telemetry-out") == 0 && i + 1 < argc) {
            snprintf(cfg.cli_telemetry_out, sizeof(cfg.cli_telemetry_out), "%s", argv[++i]);
        } else if (strcmp(argv[i], "--ps1-disc") == 0 && i + 1 < argc) {
            snprintf(cfg.ps1_disc, sizeof(cfg.ps1_disc), "%s", argv[++i]);
        } else if (strcmp(argv[i], "--mod") == 0 && i + 1 < argc) {
            snprintf(cfg.active_mod_pack, sizeof(cfg.active_mod_pack), "%s", argv[++i]);
        } else if (strcmp(argv[i], "--dump-textures") == 0) {
            cfg.mod_dump_textures = 1;
        } else if (strcmp(argv[i], "--log-sfx") == 0) {
            cfg.mod_log_sfx = 1;
        } else if (strcmp(argv[i], "--audio-source") == 0 && i + 1 < argc) {
            const char* a = argv[++i];
            if (_stricmp(a, "cdda") == 0) cfg.audio_source = BW_AUDIO_PC_CDDA;
            else if (_stricmp(a, "xa") == 0 || _stricmp(a, "ps1") == 0) cfg.audio_source = BW_AUDIO_PS1_XA;
            else cfg.audio_source = BW_AUDIO_AUTO;
        }
    }
    bw_config_clamp(&cfg);
    s_headless = (cfg.cli_verify_frames > 0) ? 1 : 0;

    char rt_init[600];
    snprintf(rt_init, sizeof(rt_init), "%s\\runtime", exe_dir);
    CreateDirectoryA(rt_init, NULL);
    char llog_path[640];
    snprintf(llog_path, sizeof(llog_path), "%s\\bw_launcher.log", rt_init);
    s_llog = fopen(llog_path, "w");
    llog("[Launcher] Start game_dir='%s' verify=%d\n", cfg.game_dir, cfg.cli_verify_frames);

    /* Store full path to bw_launcher.exe so LAUNCH 2ND SCREEN works from runtime/ CWD */
    GetModuleFileNameA(NULL, cfg.launcher_path, sizeof(cfg.launcher_path));
    snprintf(cfg.mods_root, sizeof(cfg.mods_root), "%s\\mods", exe_dir);

    /* Idempotent writable runtime staging directory (<exe_dir>\runtime) */
    snprintf(cfg.runtime_dir, sizeof(cfg.runtime_dir), "%s\\runtime", exe_dir);
    if (!dir_exists(cfg.runtime_dir)) {
        CreateDirectoryA(cfg.runtime_dir, NULL);
    }

    char dst_exe[600], dst_mwd[600];
    snprintf(dst_exe, sizeof(dst_exe), "%s\\BW.EXE", cfg.runtime_dir);
    snprintf(dst_mwd, sizeof(dst_mwd), "%s\\BEASTRES.MWD", cfg.runtime_dir);

    /* Locate retail game source: either a PC disc image (.cue/.bin/.iso/.mdf/.mds)
     * or an extracted folder containing BW.EXE + BEASTRES.MWD */
    int is_disc = (cfg.game_dir[0] && bw_is_disc_image_path(cfg.game_dir) && file_exists(cfg.game_dir)) ? 1 : 0;
    char src_exe[600], src_mwd[600];
    snprintf(src_exe, sizeof(src_exe), "%s\\BW.EXE", cfg.game_dir);
    snprintf(src_mwd, sizeof(src_mwd), "%s\\BEASTRES.MWD", cfg.game_dir);

    if (!is_disc && (!cfg.game_dir[0] || !file_exists(src_exe) || !file_exists(src_mwd))) {
        /* Try local exe_dir first */
        snprintf(src_exe, sizeof(src_exe), "%s\\BW.EXE", exe_dir);
        snprintf(src_mwd, sizeof(src_mwd), "%s\\BEASTRES.MWD", exe_dir);
        if (file_exists(src_exe) && file_exists(src_mwd)) {
            snprintf(cfg.game_dir, sizeof(cfg.game_dir), "%s", exe_dir);
        } else if (s_headless || !pick_game_source_dialog(cfg.game_dir, sizeof(cfg.game_dir))) {
            return 1;
        }
        is_disc = (cfg.game_dir[0] && bw_is_disc_image_path(cfg.game_dir) && file_exists(cfg.game_dir)) ? 1 : 0;
        snprintf(src_exe, sizeof(src_exe), "%s\\BW.EXE", cfg.game_dir);
        snprintf(src_mwd, sizeof(src_mwd), "%s\\BEASTRES.MWD", cfg.game_dir);
        if (!is_disc && (!file_exists(src_exe) || !file_exists(src_mwd))) {
            show_err("Selected path is not a valid Beast Wars PC disc image or folder containing BW.EXE and BEASTRES.MWD.");
            return 2;
        }
        if (!cfg.cli_multi_instance && !cfg.cli_video_override && !cfg.cli_skirmish &&
            !cfg.cli_net_host && !cfg.cli_net_join && cfg.cli_sp_level < 0) {
            bw_config_save(&cfg, ini_path);
        }
    }

    if (is_disc) {
        char data_path[512] = "";
        char cue_path[512]  = "";
        if (!bw_resolve_disc_data_path(cfg.game_dir, data_path, sizeof(data_path), cue_path, sizeof(cue_path))) {
            show_err("Could not locate the disc data image (.bin/.iso/.mdf) for the selected PC disc.");
            return 3;
        }
        char err[512] = "";
        llog("[Launcher] Extracting/verifying PC disc image '%s'...\n", data_path);
        if (!bw_extract_pc_disc(data_path, cfg.runtime_dir, err, sizeof(err))) {
            show_err(err[0] ? err : "Failed to extract BW.EXE and BEASTRES.MWD from PC disc image.");
            return 3;
        }
        snprintf(cfg.pc_disc_image, sizeof(cfg.pc_disc_image), "%s", data_path);
        if (cue_path[0] && !cfg.cdda_cue[0]) {
            snprintf(cfg.cdda_cue, sizeof(cfg.cdda_cue), "%s", cue_path);
        }
        llog("[Launcher] PC disc ready: data='%s' cdda='%s'\n", cfg.pc_disc_image, cfg.cdda_cue);
    } else {
        if (!stage_file_idempotent(src_exe, dst_exe, cfg.cli_multi_instance)) {
            show_err("Failed to stage BW.EXE into runtime directory.");
            return 3;
        }
        if (!file_exists(dst_mwd)) {
            if (!CreateHardLinkA(dst_mwd, src_mwd, NULL)) {
                if (!CopyFileA(src_mwd, dst_mwd, FALSE)) {
                    show_err("Failed to stage BEASTRES.MWD into runtime directory.");
                    return 4;
                }
            }
        }

        /* Stage SAVES as a flat file (never a directory) if absent in runtime_dir */
        char src_saves[600], dst_saves[600];
        snprintf(src_saves, sizeof(src_saves), "%s\\SAVES", cfg.game_dir);
        snprintf(dst_saves, sizeof(dst_saves), "%s\\SAVES", cfg.runtime_dir);
        if (file_exists(src_saves) && !file_exists(dst_saves)) {
            CopyFileA(src_saves, dst_saves, TRUE);
        }
        if (file_exists(dst_saves)) {
            SetFileAttributesA(dst_saves, FILE_ATTRIBUTE_NORMAL);
        }
    }

    /* Verify staged/extracted BW.EXE is the supported retail English 962,048-byte build */
    {
        WIN32_FILE_ATTRIBUTE_DATA exe_info;
        if (!GetFileAttributesExA(dst_exe, GetFileExInfoStandard, &exe_info) ||
            exe_info.nFileSizeHigh != 0 || exe_info.nFileSizeLow != 962048u) {
            char msg[512];
            unsigned long sz = (GetFileAttributesExA(dst_exe, GetFileExInfoStandard, &exe_info) && exe_info.nFileSizeHigh == 0)
                             ? (unsigned long)exe_info.nFileSizeLow : 0ul;
            snprintf(msg, sizeof(msg),
                     "Unsupported BW.EXE size (%lu bytes).\n"
                     "Expected the retail English 1998 PC build (962,048 bytes).\n"
                     "European 973,312-byte builds (bw_fg / bw_is) are not supported.",
                     sz);
            show_err(msg);
            return 2;
        }
    }

    /* Stage custom DLLs & runtime dependencies next to staged BW.EXE */
    const char* dlls[] = {
        "BWD3D16R.DLL", "WINPLAY.DLL", "WINSTR.DLL",
        "bw_mp_core.dll", "SDL2.dll", "OpenAL32.dll"
    };
    for (size_t i = 0; i < sizeof(dlls) / sizeof(dlls[0]); i++) {
        char s[600], d[600];
        snprintf(s, sizeof(s), "%s\\%s", exe_dir, dlls[i]);
        snprintf(d, sizeof(d), "%s\\%s", cfg.runtime_dir, dlls[i]);
        if (!stage_file_idempotent(s, d, cfg.cli_multi_instance)) {
            char msg[700];
            snprintf(msg, sizeof(msg), "Missing or locked required runtime DLL:\n%s", s);
            MessageBoxA(NULL, msg, "Beast Wars Revival Launcher", MB_ICONERROR | MB_OK);
            return 5;
        }
    }

    if (!write_hkcu_renderer_core()) {
        MessageBoxA(NULL, "Failed to write HKCU\\SOFTWARE\\Hasbro\\BeastWars\\MR_RENDERER_CORE.",
                    "Beast Wars Revival Launcher", MB_ICONERROR | MB_OK);
        return 6;
    }

    /* Pass runtime config via a clean per-launch temp file + environment variable (zero cross-process APIs) */
    char launch_cfg_path[640];
    snprintf(launch_cfg_path, sizeof(launch_cfg_path), "%s\\bw_launch_%lu.cfg",
             cfg.runtime_dir, (unsigned long)GetCurrentProcessId());
    {
        FILE* cf = fopen(launch_cfg_path, "wb");
        if (cf) {
            fwrite(&cfg, 1, sizeof(cfg), cf);
            fclose(cf);
        }
    }
    SetEnvironmentVariableA("BW_RECOMP_CFG", launch_cfg_path);

    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    memset(&pi, 0, sizeof(pi));
    si.cb = sizeof(si);

    if (!CreateProcessA(dst_exe, NULL, NULL, NULL, FALSE,
                        0, NULL, cfg.runtime_dir, &si, &pi)) {
        DeleteFileA(launch_cfg_path);
        MessageBoxA(NULL, "Failed to launch staged BW.EXE.",
                    "Beast Wars Revival Launcher", MB_ICONERROR | MB_OK);
        return 7;
    }

    llog("[Launcher] Launched BW.EXE PID=%lu (native PE load -> WINPLAY.DLL -> bw_mp_core.dll)\n",
         (unsigned long)pi.dwProcessId);

    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD exit_code = 0;
    GetExitCodeProcess(pi.hProcess, &exit_code);
    DeleteFileA(launch_cfg_path);
    llog("[Launcher] BW.EXE exited with code %lu\n", (unsigned long)exit_code);

    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    if (s_llog) fclose(s_llog);
    return (int)exit_code;
}
