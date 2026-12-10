/*
 * bw_mp_core.dll – Resident Core Module (Phase 2A)
 * Static imports strictly KERNEL32.dll + msvcrt.dll!
 * Zero LoadLibraryA / CoInitialize / WSAStartup inside DllMain.
 */
#include "core/bw_mp_core.h"
#include "bots/bw_bots.h"
#include "ui/settings_menu.h"
#include "common/bw_crash.h"
#include "media/bw_fmv.h"
#include "mods/bw_mod_manager.h"
#include "mods/bw_mod_audio.h"
#include "mods/bw_mod_mwd.h"
#include <stdio.h>
#include <stdarg.h>
#include <string.h>

static BwRuntimeConfig s_cfg;
static FILE*           s_log_file = NULL;
static int             s_renderer_active = 0;

/* Early CreateWindowExA IAT hook to set 4K Per-Monitor V2 DPI awareness before MRAPIWindow creation */
typedef HWND (WINAPI *CreateWindowExAFn)(DWORD, LPCSTR, LPCSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID);
typedef LONG (WINAPI *RegQueryValueExAFn)(HKEY, LPCSTR, LPDWORD, LPDWORD, LPBYTE, LPDWORD);
static CreateWindowExAFn  s_orig_CreateWindowExA  = NULL;
static RegQueryValueExAFn s_orig_RegQueryValueExA = NULL;

void __cdecl BwCore_Log(const char* fmt, ...) {
    if (!s_log_file) return;
    va_list ap;
    va_start(ap, fmt);
    vfprintf(s_log_file, fmt, ap);
    va_end(ap);
    fflush(s_log_file);
}

const BwRuntimeConfig* __cdecl BwCore_GetConfig(void) {
    return &s_cfg;
}

BwRuntimeConfig* __cdecl BwCore_GetConfigMut(void) {
    return &s_cfg;
}

const void* __cdecl BwCore_GetSettingsMenuState(void) {
    return (const void*)bw_settings_menu_get_state();
}

void __cdecl BwCore_NotifyRendererState(int active) {
    s_renderer_active = active;
}

void __cdecl BwCore_RegisterFmvPresenter(BwFmvPresentRgbFn present_rgb_cb) {
    bw_fmv_register_presenter(present_rgb_cb);
}

int __cdecl BwCore_PlayFmv(const char* bw_movie_path) {
    return bw_fmv_play(bw_movie_path);
}

int bw_patch_verified_jmp(uintptr_t va, const uint8_t* expected, size_t len, void* dst) {
    if (len < 5) return 0;
    const uint8_t* cur = (const uint8_t*)va;
    if (memcmp(cur, expected, len) != 0) {
        BwCore_Log("[HOOK FAIL] Byte mismatch at VA 0x%08X\n", (unsigned)va);
        return 0;
    }
    DWORD old_prot = 0;
    if (!VirtualProtect((LPVOID)va, len, PAGE_EXECUTE_READWRITE, &old_prot)) {
        return 0;
    }
    uint8_t* p = (uint8_t*)va;
    int32_t rel = (int32_t)((uintptr_t)dst - (va + 5u));
    p[0] = 0xE9;
    memcpy(p + 1, &rel, 4);
    for (size_t i = 5; i < len; i++) p[i] = 0x90;
    DWORD dummy = 0;
    VirtualProtect((LPVOID)va, len, old_prot, &dummy);
    FlushInstructionCache(GetCurrentProcess(), (LPCVOID)va, len);
    BwCore_Log("[HOOK OK] JMP VA 0x%08X -> 0x%08X\n", (unsigned)va, (unsigned)(uintptr_t)dst);
    return 1;
}

int bw_patch_verified_call(uintptr_t va, const uint8_t* expected, size_t len, void* dst) {
    if (!expected || len < 5) return 0;
    const uint8_t* cur = (const uint8_t*)va;
    if (memcmp(cur, expected, len) != 0) {
        BwCore_Log("[HOOK FAIL] Byte mismatch at CALL VA 0x%08X\n", (unsigned)va);
        return 0;
    }
    DWORD old_prot = 0;
    if (!VirtualProtect((LPVOID)va, len, PAGE_EXECUTE_READWRITE, &old_prot)) {
        return 0;
    }
    uint8_t* p = (uint8_t*)va;
    int32_t rel = (int32_t)((uintptr_t)dst - (va + 5u));
    p[0] = 0xE8;
    memcpy(p + 1, &rel, 4);
    for (size_t i = 5; i < len; i++) p[i] = 0x90;
    DWORD dummy = 0;
    VirtualProtect((LPVOID)va, len, old_prot, &dummy);
    FlushInstructionCache(GetCurrentProcess(), (LPCVOID)va, len);
    BwCore_Log("[HOOK OK] CALL VA 0x%08X -> 0x%08X\n", (unsigned)va, (unsigned)(uintptr_t)dst);
    return 1;
}

int bw_patch_iat(uintptr_t iat_va, void* replacement, void** out_orig) {
    DWORD old_prot = 0;
    if (!VirtualProtect((LPVOID)iat_va, sizeof(void*), PAGE_READWRITE, &old_prot)) {
        return 0;
    }
    void** slot = (void**)iat_va;
    if (out_orig) *out_orig = *slot;
    *slot = replacement;
    DWORD dummy = 0;
    VirtualProtect((LPVOID)iat_va, sizeof(void*), old_prot, &dummy);
    FlushInstructionCache(GetCurrentProcess(), (LPCVOID)iat_va, sizeof(void*));
    BwCore_Log("[HOOK OK] IAT 0x%08X -> 0x%08X\n", (unsigned)iat_va, (unsigned)(uintptr_t)replacement);
    return 1;
}

static HWND WINAPI hook_CreateWindowExA(DWORD ex, LPCSTR cls, LPCSTR title, DWORD style,
                                        int x, int y, int w, int h, HWND parent,
                                        HMENU menu, HINSTANCE inst, LPVOID param) {
    bw_input_enable_dpi_once();
    /* Strip WS_EX_TOPMOST from MRAPIWindow on creation */
    if (cls && ((uintptr_t)cls > 0xFFFFu) && strcmp(cls, "MRAPIWindow") == 0) {
        ex &= ~WS_EX_TOPMOST;
    }
    HWND hwnd = s_orig_CreateWindowExA(ex, cls, title, style, x, y, w, h, parent, menu, inst, param);
    if (hwnd && cls && ((uintptr_t)cls > 0xFFFFu) && strcmp(cls, "MRAPIWindow") == 0) {
        bw_input_attach_wndproc(hwnd);
    }
    return hwnd;
}

static LONG WINAPI hook_RegQueryValueExA(HKEY hKey, LPCSTR lpValueName, LPDWORD lpReserved,
                                         LPDWORD lpType, LPBYTE lpData, LPDWORD lpcbData) {
    if (lpValueName && _stricmp(lpValueName, "MR_RENDERER_CORE") == 0) {
        uint8_t core[0xc0];
        memset(core, 0, sizeof(core));
        core[0x00] = 0x05; core[0x02] = 0x01;
        core[0x04] = 0xc0;
        core[0x08] = 0x01;
        *(uint32_t*)(core + 0x0c) = 0x000ddbffu;
        *(uint32_t*)(core + 0x10) = 0x0001c000u;
        *(uint32_t*)(core + 0x14) = 0x0001c201u;
        core[0x18] = 0x32;
        *(uint32_t*)(core + 0x1c) = 640;
        *(uint32_t*)(core + 0x20) = 480;
        *(uint32_t*)(core + 0x24) = 16;
        memcpy(core + 0x2c, "BWD3D16R.DLL", 13);
        memcpy(core + 0x3c, "MRD3DSetupRenderer", 19);
        memcpy(core + 0x5c, "OpenGL 3.3 Revival Renderer", 28);
        if (lpType) *lpType = REG_BINARY;
        if (lpcbData) {
            if (lpData && *lpcbData >= sizeof(core)) {
                memcpy(lpData, core, sizeof(core));
            }
            *lpcbData = (DWORD)sizeof(core);
        }
        return ERROR_SUCCESS;
    }
    return s_orig_RegQueryValueExA ? s_orig_RegQueryValueExA(hKey, lpValueName, lpReserved, lpType, lpData, lpcbData)
                                   : ERROR_FILE_NOT_FOUND;
}

static void hook_create_window_iat(void) {
    /* Scan BW.EXE IAT for USER32.dll!CreateWindowExA and ADVAPI32.dll!RegQueryValueExA */
    HMODULE exe = GetModuleHandleA(NULL);
    if (!exe) return;
    uint8_t* base = (uint8_t*)exe;
    IMAGE_DOS_HEADER* dos = (IMAGE_DOS_HEADER*)base;
    IMAGE_NT_HEADERS* nt  = (IMAGE_NT_HEADERS*)(base + dos->e_lfanew);
    DWORD imp_rva = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;
    if (!imp_rva) return;

    IMAGE_IMPORT_DESCRIPTOR* imp = (IMAGE_IMPORT_DESCRIPTOR*)(base + imp_rva);
    for (; imp->Name; imp++) {
        const char* dll = (const char*)(base + imp->Name);
        int is_u32 = (_stricmp(dll, "USER32.dll") == 0);
        int is_adv = (_stricmp(dll, "ADVAPI32.dll") == 0);
        if (!is_u32 && !is_adv) continue;
        IMAGE_THUNK_DATA* ilt = (IMAGE_THUNK_DATA*)(base + (imp->OriginalFirstThunk ? imp->OriginalFirstThunk : imp->FirstThunk));
        IMAGE_THUNK_DATA* iat = (IMAGE_THUNK_DATA*)(base + imp->FirstThunk);
        for (; ilt->u1.AddressOfData; ilt++, iat++) {
            if (IMAGE_SNAP_BY_ORDINAL(ilt->u1.Ordinal)) continue;
            IMAGE_IMPORT_BY_NAME* ibn = (IMAGE_IMPORT_BY_NAME*)(base + ilt->u1.AddressOfData);
            if (is_u32 && strcmp((const char*)ibn->Name, "CreateWindowExA") == 0) {
                bw_patch_iat((uintptr_t)&iat->u1.Function, (void*)hook_CreateWindowExA,
                             (void**)&s_orig_CreateWindowExA);
            } else if (is_adv && strcmp((const char*)ibn->Name, "RegQueryValueExA") == 0) {
                bw_patch_iat((uintptr_t)&iat->u1.Function, (void*)hook_RegQueryValueExA,
                             (void**)&s_orig_RegQueryValueExA);
            }
        }
    }
}

static int patch_exact_local(uintptr_t va, const uint8_t* expected,
                             const uint8_t* replacement, size_t len, const char* label) {
    const uint8_t* cur = (const uint8_t*)va;
    if (memcmp(cur, replacement, len) == 0) {
        BwCore_Log("[WIN11 OK] %s at VA 0x%08X (already patched)\n", label, (unsigned)va);
        return 1;
    }
    if (memcmp(cur, expected, len) != 0) {
        BwCore_Log("[WIN11 FAIL] %s at VA 0x%08X (got %02X %02X, exp %02X %02X)\n",
                   label, (unsigned)va, cur[0], len > 1 ? cur[1] : 0, expected[0], len > 1 ? expected[1] : 0);
        return 0;
    }
    DWORD old_prot = 0;
    if (!VirtualProtect((LPVOID)va, len, PAGE_EXECUTE_READWRITE, &old_prot)) {
        return 0;
    }
    memcpy((void*)va, replacement, len);
    DWORD dummy = 0;
    VirtualProtect((LPVOID)va, len, old_prot, &dummy);
    FlushInstructionCache(GetCurrentProcess(), (LPCVOID)va, len);
    BwCore_Log("[WIN11 OK] %s at VA 0x%08X (%u bytes)\n", label, (unsigned)va, (unsigned)len);
    return 1;
}

static void apply_win11_patches_local(void) {
    /* 1. HKLM -> HKCU (0x004843d7, Raw 0x0837d7): 02 -> 01 */
    const uint8_t e1[1] = { 0x02 }, p1[1] = { 0x01 };
    patch_exact_local(0x004843d7u, e1, p1, 1, "HKLM->HKCU");

    /* 2. Win95 dwPlatformId check (0x0048ade1..0x0048adf0, Raw 0x08a1e1..0x08a1f0) */
    const uint8_t e2[16] = {
        0x8b, 0x44, 0x24, 0x44, 0x85, 0xc0, 0x0f, 0x84,
        0x52, 0x01, 0x00, 0x00, 0x83, 0xf8, 0x01, 0x74
    };
    const uint8_t p2[16] = {
        0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90,
        0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0xeb
    };
    patch_exact_local(0x0048ade1u, e2, p2, 16, "Win95 dwPlatformId");

    /* 3. Win32Shutdown ShowCursor hang (0x0048afbd, Raw 0x08a3bd): 7c f8 -> 90 90 */
    const uint8_t e3[2] = { 0x7c, 0xf8 }, p3[2] = { 0x90, 0x90 };
    patch_exact_local(0x0048afbdu, e3, p3, 2, "Win32Shutdown ShowCursor");

    /* 4-6. WndProc ShowCursor hangs (0x0048b158, 0x0048b190, 0x0048b235): 0f 84 -> 90 e9 */
    const uint8_t e4[2] = { 0x0f, 0x84 }, p4[2] = { 0x90, 0xe9 };
    patch_exact_local(0x0048b158u, e4, p4, 2, "WndProc ShowCursor 1");
    patch_exact_local(0x0048b190u, e4, p4, 2, "WndProc ShowCursor 2");
    patch_exact_local(0x0048b235u, e4, p4, 2, "WndProc ShowCursor 3");

    /* 7. Multi-instance ERROR_ALREADY_EXISTS branch (0x0048ae38, Raw 0x08a238): 75 0c -> eb 0c */
    const uint8_t e7[2] = { 0x75, 0x0c }, p7[2] = { 0xeb, 0x0c };
    patch_exact_local(0x0048ae38u, e7, p7, 2, "Multi-Instance Semaphore");

    /* 8. Retail CD-ROM drive check bypass for clean DATA1.CAB BW.EXE (SHA 16A371FC...):
     *    Already patched on EN RIP (76341434) & Beast_Wars_fix (D66C3C6D).
     *    VA 0x00476319 (Raw 0x075719): 74 0c -> 90 90
     *    VA 0x0047632e (Raw 0x07572e): 74 04 -> 90 90
     *    VA 0x00476332 (Raw 0x075732): 75    -> eb */
    const uint8_t e8a[2] = { 0x74, 0x0c }, p8a[2] = { 0x90, 0x90 };
    const uint8_t e8b[2] = { 0x74, 0x04 }, p8b[2] = { 0x90, 0x90 };
    const uint8_t e8c[1] = { 0x75 },       p8c[1] = { 0xeb };
    patch_exact_local(0x00476319u, e8a, p8a, 2, "Retail CD Check 1");
    patch_exact_local(0x0047632eu, e8b, p8b, 2, "Retail CD Check 2");
    patch_exact_local(0x00476332u, e8c, p8c, 1, "Retail CD Check 3");
}

static void load_launch_config(void) {
    bw_config_defaults(&s_cfg);
    char cfg_path[600];
    cfg_path[0] = '\0';
    DWORD n = GetEnvironmentVariableA("BW_RECOMP_CFG", cfg_path, (DWORD)sizeof(cfg_path));
    if (n > 0 && n < sizeof(cfg_path)) {
        FILE* f = fopen(cfg_path, "rb");
        if (f) {
            BwRuntimeConfig tmp;
            if (fread(&tmp, 1, sizeof(tmp), f) == sizeof(tmp) &&
                tmp.magic == BW_CONFIG_MAGIC &&
                tmp.version == BW_CONFIG_VERSION &&
                tmp.struct_size == sizeof(BwRuntimeConfig)) {
                s_cfg = tmp;
            }
            fclose(f);
        }
    }
}

BOOL WINAPI DllMain(HINSTANCE hinst, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hinst);
        load_launch_config();

        char log_path[600];
        if (s_cfg.runtime_dir[0]) {
            snprintf(log_path, sizeof(log_path), "%s\\bw_mp_core_%lu.log",
                     s_cfg.runtime_dir, (unsigned long)GetCurrentProcessId());
        } else {
            snprintf(log_path, sizeof(log_path), "bw_mp_core.log");
        }
        s_log_file = fopen(log_path, "w");
        bw_crash_install(s_cfg.runtime_dir[0] ? s_cfg.runtime_dir : NULL);

        BwCore_Log("[bw_mp_core] Attached PID=%lu mode=%s multi=%d pad=%d mute_bgm=%d\n",
                   (unsigned long)GetCurrentProcessId(),
                   s_cfg.video_mode == BW_VIDEO_WINDOWED ? "windowed" : "borderless",
                   s_cfg.cli_multi_instance, s_cfg.cli_pad, s_cfg.cli_mute_bgm);

        apply_win11_patches_local();
        hook_create_window_iat();
        bw_cdda_init_hook();
        bw_input_install_hooks();
        bw_bots_install_hooks();
        bw_mods_init();
        bw_mod_audio_install_hooks();
        bw_mod_mwd_install_hooks();
    } else if (reason == DLL_PROCESS_DETACH) {
        /* Guard teardown when process is terminating (reserved != NULL) */
        if (reserved == NULL) {
            bw_bots_shutdown();
            bw_cdda_shutdown();
            bw_input_shutdown();
            if (s_log_file) {
                BwCore_Log("[bw_mp_core] Clean detach.\n");
                fclose(s_log_file);
                s_log_file = NULL;
            }
        }
    }
    return TRUE;
}
