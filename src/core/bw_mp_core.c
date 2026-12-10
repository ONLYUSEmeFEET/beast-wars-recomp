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
#include <stdio.h>
#include <stdarg.h>
#include <string.h>

static BwRuntimeConfig s_cfg;
static FILE*           s_log_file = NULL;
static int             s_renderer_active = 0;

/* Early CreateWindowExA IAT hook to set 4K Per-Monitor V2 DPI awareness before MRAPIWindow creation */
typedef HWND (WINAPI *CreateWindowExAFn)(DWORD, LPCSTR, LPCSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID);
static CreateWindowExAFn s_orig_CreateWindowExA = NULL;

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

static void hook_create_window_iat(void) {
    /* Scan BW.EXE IAT in USER32.dll for CreateWindowExA without hardcoding an unverified IAT slot */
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
        if (_stricmp(dll, "USER32.dll") != 0) continue;
        IMAGE_THUNK_DATA* ilt = (IMAGE_THUNK_DATA*)(base + (imp->OriginalFirstThunk ? imp->OriginalFirstThunk : imp->FirstThunk));
        IMAGE_THUNK_DATA* iat = (IMAGE_THUNK_DATA*)(base + imp->FirstThunk);
        for (; ilt->u1.AddressOfData; ilt++, iat++) {
            if (IMAGE_SNAP_BY_ORDINAL(ilt->u1.Ordinal)) continue;
            IMAGE_IMPORT_BY_NAME* ibn = (IMAGE_IMPORT_BY_NAME*)(base + ilt->u1.AddressOfData);
            if (strcmp((const char*)ibn->Name, "CreateWindowExA") == 0) {
                bw_patch_iat((uintptr_t)&iat->u1.Function, (void*)hook_CreateWindowExA,
                             (void**)&s_orig_CreateWindowExA);
                return;
            }
        }
    }
}

static void load_shared_config(void) {
    bw_config_defaults(&s_cfg);
    DWORD pid = GetCurrentProcessId();
    char shm_name[128], evt_name[128];
    snprintf(shm_name, sizeof(shm_name), "Local\\BW_Recomp_Config_%lu", (unsigned long)pid);
    snprintf(evt_name, sizeof(evt_name), "Local\\BW_Recomp_Ready_%lu", (unsigned long)pid);

    HANDLE hmap = OpenFileMappingA(FILE_MAP_READ, FALSE, shm_name);
    if (hmap) {
        const BwRuntimeConfig* view = (const BwRuntimeConfig*)MapViewOfFile(hmap, FILE_MAP_READ, 0, 0, sizeof(BwRuntimeConfig));
        if (view && view->magic == BW_CONFIG_MAGIC &&
            view->version == BW_CONFIG_VERSION &&
            view->struct_size == sizeof(BwRuntimeConfig)) {
            s_cfg = *view;
        }
        if (view) UnmapViewOfFile(view);
        CloseHandle(hmap);
    }
    HANDLE hevt = OpenEventA(EVENT_MODIFY_STATE, FALSE, evt_name);
    if (hevt) {
        SetEvent(hevt);
        CloseHandle(hevt);
    }
}

BOOL WINAPI DllMain(HINSTANCE hinst, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hinst);
        load_shared_config();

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

        hook_create_window_iat();
        bw_cdda_init_hook();
        bw_input_install_hooks();
        bw_bots_install_hooks();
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
