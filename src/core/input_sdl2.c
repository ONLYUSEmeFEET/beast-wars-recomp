/*
 * DirectInput5 Replacement, 4K DPI, Resident WndProc, Raw Input & SDL2 GameController (Phase 2A)
 * Verified BW.EXE addresses:
 *   - DirectInputInit:  VA 0x0048b5d0 (Raw 0x08a9d0) – MUST call InitializeCriticalSection(0x5134c0)
 *                       and store ds:0x4c4ab0 = 0x5134c0 (leaving COM ptrs 0x4c4ab4/abc/ac0 NULL).
 *   - DirectInputPoll:  VA 0x0048bea0 (Raw 0x08b2a0, __stdcall ret 0x14, nop-split at 0x0048beaa) –
 *                       writes 256-byte DIK keyboard state at 0x5132c0 / 0x512b40.
 *   - 30 Hz game timer: VA 0x0048b500 (Raw 0x08a900) – NEVER disabled!
 * Static imports stay strictly KERNEL32.dll + msvcrt.dll (user32.dll & SDL2.dll loaded lazily).
 */
#include "core/bw_mp_core.h"
#include "bots/bw_bots.h"
#include "net/bw_net.h"
#include <string.h>
#include <math.h>

/* DirectInput DIK scan codes */
#define DIK_ESCAPE  0x01
#define DIK_RETURN  0x1C
#define DIK_SPACE   0x39
#define DIK_LCTRL   0x1D
#define DIK_LALT    0x38
#define DIK_LSHIFT  0x2A
#define DIK_TAB     0x0F
#define DIK_UP      0xC8
#define DIK_DOWN    0xD0
#define DIK_LEFT    0xCB
#define DIK_RIGHT   0xCD
#define DIK_W       0x11
#define DIK_A       0x1E
#define DIK_S       0x1F
#define DIK_D       0x20
#define DIK_Q       0x10
#define DIK_E       0x12
#define DIK_R       0x13
#define DIK_T       0x14
#define DIK_Z       0x2C
#define DIK_X       0x2D
#define DIK_C       0x2E
#define DIK_RSHIFT  0x36

/* Lazy user32.dll function pointers */
typedef BOOL (WINAPI *SetProcessDpiAwarenessContextFn)(HANDLE);
typedef BOOL (WINAPI *SetProcessDPIAwareFn)(void);
typedef LONG (WINAPI *SetWindowLongAFn)(HWND, int, LONG);
typedef LONG (WINAPI *GetWindowLongAFn)(HWND, int);
typedef LRESULT (WINAPI *CallWindowProcAFn)(WNDPROC, HWND, UINT, WPARAM, LPARAM);
typedef BOOL (WINAPI *SetWindowPosFn)(HWND, HWND, int, int, int, int, UINT);
typedef BOOL (WINAPI *GetClientRectFn)(HWND, LPRECT);
typedef BOOL (WINAPI *ClientToScreenFn)(HWND, LPPOINT);
typedef BOOL (WINAPI *ClipCursorFn)(const RECT*);
typedef BOOL (WINAPI *AdjustWindowRectExFn)(LPRECT, DWORD, BOOL, DWORD);
typedef HMONITOR (WINAPI *MonitorFromWindowFn)(HWND, DWORD);
typedef BOOL (WINAPI *GetMonitorInfoAFn)(HMONITOR, LPMONITORINFO);
typedef SHORT (WINAPI *GetAsyncKeyStateFn)(int);
typedef HWND (WINAPI *GetForegroundWindowFn)(void);
typedef int  (WINAPI *GetClassNameAFn)(HWND, LPSTR, int);
typedef BOOL (WINAPI *RegisterRawInputDevicesFn)(PCRAWINPUTDEVICE, UINT, UINT);
typedef UINT (WINAPI *GetRawInputDataFn)(HRAWINPUT, UINT, LPVOID, PUINT, UINT);

static HMODULE s_user32 = NULL;
static SetWindowLongAFn          p_SetWindowLongA;
static GetWindowLongAFn          p_GetWindowLongA;
static CallWindowProcAFn         p_CallWindowProcA;
static SetWindowPosFn            p_SetWindowPos;
static GetClientRectFn           p_GetClientRect;
static ClientToScreenFn          p_ClientToScreen;
static ClipCursorFn              p_ClipCursor;
static AdjustWindowRectExFn      p_AdjustWindowRectEx;
static MonitorFromWindowFn       p_MonitorFromWindow;
static GetMonitorInfoAFn         p_GetMonitorInfoA;
static GetAsyncKeyStateFn        p_GetAsyncKeyState;
static GetForegroundWindowFn     p_GetForegroundWindow;
static GetClassNameAFn           p_GetClassNameA;
static RegisterRawInputDevicesFn p_RegisterRawInputDevices;
static GetRawInputDataFn         p_GetRawInputData;

/* Lazy SDL2.dll GameController pointers (polled strictly on main thread!) */
typedef int         (__cdecl *SDL_SetHintFn)(const char*, const char*);
typedef int         (__cdecl *SDL_InitFn)(uint32_t);
typedef void        (__cdecl *SDL_QuitSubSystemFn)(uint32_t);
typedef int         (__cdecl *SDL_NumJoysticksFn)(void);
typedef int         (__cdecl *SDL_IsGameControllerFn)(int);
typedef void*       (__cdecl *SDL_GameControllerOpenFn)(int);
typedef void        (__cdecl *SDL_GameControllerCloseFn)(void*);
typedef int         (__cdecl *SDL_GameControllerGetAttachedFn)(void*);
typedef const char* (__cdecl *SDL_GameControllerNameFn)(void*);
typedef void        (__cdecl *SDL_GameControllerUpdateFn)(void);
typedef int16_t     (__cdecl *SDL_GameControllerGetAxisFn)(void*, int);
typedef uint8_t     (__cdecl *SDL_GameControllerGetButtonFn)(void*, int);

#define SDL_INIT_JOYSTICK       0x00000200u
#define SDL_INIT_GAMECONTROLLER 0x00002000u

static HMODULE s_sdl2 = NULL;
static int     s_sdl2_inited = 0;
static SDL_NumJoysticksFn              p_SDL_NumJoysticks;
static SDL_IsGameControllerFn          p_SDL_IsGameController;
static SDL_GameControllerOpenFn        p_SDL_GameControllerOpen;
static SDL_GameControllerCloseFn       p_SDL_GameControllerClose;
static SDL_GameControllerGetAttachedFn p_SDL_GameControllerGetAttached;
static SDL_GameControllerNameFn        p_SDL_GameControllerName;
static SDL_GameControllerUpdateFn      p_SDL_GameControllerUpdate;
static SDL_GameControllerGetAxisFn     p_SDL_GameControllerGetAxis;
static SDL_GameControllerGetButtonFn   p_SDL_GameControllerGetButton;
static SDL_QuitSubSystemFn             p_SDL_QuitSubSystem;
static void*    s_pad_handle = NULL;
static uint32_t s_pad_rescan_tick = 0;

/* Thread-safe gamepad snapshot written ONLY on the main thread and read by the WinMM timer thread */
typedef struct {
    volatile LONG active;
    int16_t  lx, ly, rx, ry;
    int16_t  lt, rt;
    uint32_t buttons; /* bit i = SDL_GameControllerButton i */
    uint32_t ui_mask; /* BW_PAD_UI_* bitmask for menus & pause */
} BwGamepadSnapshot;

static BwGamepadSnapshot s_pad_snap;

static HWND    s_hwnd = NULL;
static WNDPROC s_orig_wndproc = NULL;
static int     s_dpi_done = 0;
static int     s_is_windowed = 0;
static int     s_mouse_captured = 0;
static volatile LONG s_raw_dx = 0;
static volatile LONG s_raw_dy = 0;

static void ensure_user32(void) {
    if (s_user32) return;
    s_user32 = LoadLibraryA("user32.dll");
    if (!s_user32) return;
    p_SetWindowLongA          = (SetWindowLongAFn)GetProcAddress(s_user32, "SetWindowLongA");
    p_GetWindowLongA          = (GetWindowLongAFn)GetProcAddress(s_user32, "GetWindowLongA");
    p_CallWindowProcA         = (CallWindowProcAFn)GetProcAddress(s_user32, "CallWindowProcA");
    p_SetWindowPos            = (SetWindowPosFn)GetProcAddress(s_user32, "SetWindowPos");
    p_GetClientRect           = (GetClientRectFn)GetProcAddress(s_user32, "GetClientRect");
    p_ClientToScreen          = (ClientToScreenFn)GetProcAddress(s_user32, "ClientToScreen");
    p_ClipCursor              = (ClipCursorFn)GetProcAddress(s_user32, "ClipCursor");
    p_AdjustWindowRectEx      = (AdjustWindowRectExFn)GetProcAddress(s_user32, "AdjustWindowRectEx");
    p_MonitorFromWindow       = (MonitorFromWindowFn)GetProcAddress(s_user32, "MonitorFromWindow");
    p_GetMonitorInfoA         = (GetMonitorInfoAFn)GetProcAddress(s_user32, "GetMonitorInfoA");
    p_GetAsyncKeyState        = (GetAsyncKeyStateFn)GetProcAddress(s_user32, "GetAsyncKeyState");
    p_GetForegroundWindow     = (GetForegroundWindowFn)GetProcAddress(s_user32, "GetForegroundWindow");
    p_GetClassNameA           = (GetClassNameAFn)GetProcAddress(s_user32, "GetClassNameA");
    p_RegisterRawInputDevices = (RegisterRawInputDevicesFn)GetProcAddress(s_user32, "RegisterRawInputDevices");
    p_GetRawInputData         = (GetRawInputDataFn)GetProcAddress(s_user32, "GetRawInputData");
}

void bw_input_enable_dpi_once(void) {
    if (s_dpi_done) return;
    s_dpi_done = 1;
    ensure_user32();
    if (!s_user32) return;
    SetProcessDpiAwarenessContextFn pSetCtx =
        (SetProcessDpiAwarenessContextFn)GetProcAddress(s_user32, "SetProcessDpiAwarenessContext");
    if (pSetCtx && pSetCtx((HANDLE)(intptr_t)-4)) { /* DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 */
        BwCore_Log("[DPI] Per-Monitor V2 DPI awareness enabled.\n");
        return;
    }
    SetProcessDPIAwareFn pAware = (SetProcessDPIAwareFn)GetProcAddress(s_user32, "SetProcessDPIAware");
    if (pAware) {
        pAware();
        BwCore_Log("[DPI] Fallback SetProcessDPIAware enabled.\n");
    }
}

static void update_clip_cursor(void) {
    if (!s_hwnd || !p_ClipCursor || !p_GetClientRect || !p_ClientToScreen) return;
    if (!s_mouse_captured) {
        p_ClipCursor(NULL);
        return;
    }
    RECT rc;
    p_GetClientRect(s_hwnd, &rc);
    POINT tl = { rc.left, rc.top };
    POINT br = { rc.right, rc.bottom };
    p_ClientToScreen(s_hwnd, &tl);
    p_ClientToScreen(s_hwnd, &br);
    RECT scr = { tl.x, tl.y, br.x, br.y };
    p_ClipCursor(&scr);
}

static void toggle_window_mode(void) {
    if (!s_hwnd || !p_SetWindowLongA || !p_GetWindowLongA || !p_SetWindowPos) return;
    const BwRuntimeConfig* cfg = BwCore_GetConfig();
    s_is_windowed = !s_is_windowed;

    LONG ex = p_GetWindowLongA(s_hwnd, GWL_EXSTYLE);
    ex &= ~WS_EX_TOPMOST;
    p_SetWindowLongA(s_hwnd, GWL_EXSTYLE, ex);

    if (s_is_windowed) {
        int w = cfg ? cfg->width : 1280;
        int h = cfg ? cfg->height : 960;
        DWORD style = WS_OVERLAPPEDWINDOW | WS_VISIBLE;
        p_SetWindowLongA(s_hwnd, GWL_STYLE, (LONG)style);
        RECT rc = { 0, 0, w, h };
        if (p_AdjustWindowRectEx) p_AdjustWindowRectEx(&rc, style, FALSE, (DWORD)ex);
        p_SetWindowPos(s_hwnd, HWND_NOTOPMOST, 80, 60, rc.right - rc.left, rc.bottom - rc.top,
                       SWP_FRAMECHANGED | SWP_SHOWWINDOW);
    } else if (p_MonitorFromWindow && p_GetMonitorInfoA) {
        HMONITOR hmon = p_MonitorFromWindow(s_hwnd, MONITOR_DEFAULTTOPRIMARY);
        MONITORINFO mi;
        memset(&mi, 0, sizeof(mi));
        mi.cbSize = sizeof(mi);
        p_GetMonitorInfoA(hmon, &mi);
        p_SetWindowLongA(s_hwnd, GWL_STYLE, (LONG)(WS_POPUP | WS_VISIBLE));
        p_SetWindowPos(s_hwnd, HWND_NOTOPMOST,
                       mi.rcMonitor.left, mi.rcMonitor.top,
                       mi.rcMonitor.right - mi.rcMonitor.left,
                       mi.rcMonitor.bottom - mi.rcMonitor.top,
                       SWP_FRAMECHANGED | SWP_SHOWWINDOW);
    }
    if (s_mouse_captured) update_clip_cursor();

    /* Never write beastwars.ini in --multi-instance mode */
    if (cfg && !cfg->cli_multi_instance && !cfg->cli_video_override && cfg->ini_path[0]) {
        BwRuntimeConfig updated = *cfg;
        updated.video_mode = s_is_windowed ? BW_VIDEO_WINDOWED : BW_VIDEO_BORDERLESS;
        bw_config_save(&updated, cfg->ini_path);
    }
}

static LRESULT CALLBACK bw_resident_wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_KEYDOWN:
            if (wp == VK_F11) {
                toggle_window_mode();
                return 0;
            }
            if (wp >= VK_F2 && wp <= VK_F8 && !(lp & 0x40000000)) {
                bw_bots_latch_debug_vk((uint32_t)wp);
            }
            break;
        case WM_SYSKEYDOWN:
            if (wp == VK_RETURN && (lp & (1 << 29))) {
                toggle_window_mode();
                return 0; /* Consume Enter so menus never activate on Alt+Enter */
            }
            if (wp == VK_MENU) return 0; /* Prevent Alt from trapping focus in Windows system menu */
            break;
        case WM_INPUT:
            if (p_GetRawInputData) {
                UINT sz = 0;
                p_GetRawInputData((HRAWINPUT)lp, RID_INPUT, NULL, &sz, sizeof(RAWINPUTHEADER));
                if (sz > 0 && sz <= 256) {
                    uint8_t buf[256];
                    if (p_GetRawInputData((HRAWINPUT)lp, RID_INPUT, buf, &sz, sizeof(RAWINPUTHEADER)) == sz) {
                        RAWINPUT* ri = (RAWINPUT*)buf;
                        if (ri->header.dwType == RIM_TYPEMOUSE) {
                            InterlockedExchangeAdd(&s_raw_dx, (LONG)ri->data.mouse.lLastX);
                            InterlockedExchangeAdd(&s_raw_dy, (LONG)ri->data.mouse.lLastY);
                        }
                    }
                }
            }
            break;
        case WM_ACTIVATE:
            if (LOWORD(wp) == WA_INACTIVE) {
                s_mouse_captured = 0;
                InterlockedExchange(&s_raw_dx, 0);
                InterlockedExchange(&s_raw_dy, 0);
                if (p_ClipCursor) p_ClipCursor(NULL);
            }
            break;
        case WM_ACTIVATEAPP:
            if (wp == 0) {
                s_mouse_captured = 0;
                InterlockedExchange(&s_raw_dx, 0);
                InterlockedExchange(&s_raw_dy, 0);
                if (p_ClipCursor) p_ClipCursor(NULL);
                /* Keep g_AppActive (0x00513524) = 1 so Win32PumpMessages (0x0048b300) NEVER freezes
                 * the unfocused window in WaitMessage() during 2-screen side-by-side LAN play or osk.exe use! */
                if (s_is_windowed || BwCore_IsArenaActive() || bw_net_is_active()) {
                    *(volatile uint32_t*)0x00513524u = 1u;
                    return 0;
                }
            }
            break;
        case WM_KILLFOCUS:
            s_mouse_captured = 0;
            InterlockedExchange(&s_raw_dx, 0);
            InterlockedExchange(&s_raw_dy, 0);
            if (p_ClipCursor) p_ClipCursor(NULL);
            break;
        case WM_SIZE:
        case WM_MOVE:
            if (s_mouse_captured) update_clip_cursor();
            break;
        default:
            break;
    }
    return p_CallWindowProcA ? p_CallWindowProcA(s_orig_wndproc, hwnd, msg, wp, lp) : 0;
}

void bw_input_attach_wndproc(HWND hwnd) {
    ensure_user32();
    if (!hwnd || !p_SetWindowLongA || s_hwnd == hwnd) return;
    s_hwnd = hwnd;
    const BwRuntimeConfig* cfg = BwCore_GetConfig();
    s_is_windowed = (cfg && cfg->video_mode == BW_VIDEO_WINDOWED) ? 1 : 0;
    s_orig_wndproc = (WNDPROC)(uintptr_t)p_SetWindowLongA(hwnd, GWL_WNDPROC, (LONG)(uintptr_t)bw_resident_wndproc);

    if (p_RegisterRawInputDevices) {
        RAWINPUTDEVICE rid;
        rid.usUsagePage = 0x01; /* HID_USAGE_PAGE_GENERIC */
        rid.usUsage     = 0x02; /* HID_USAGE_GENERIC_MOUSE */
        rid.dwFlags     = 0;
        rid.hwndTarget  = hwnd;
        p_RegisterRawInputDevices(&rid, 1, sizeof(rid));
    }
    BwCore_Log("[Input] Resident WndProc + Raw Input attached to HWND 0x%08X\n", (unsigned)(uintptr_t)hwnd);
}

static void try_open_sdl2_gamepad(void) {
    if (!s_sdl2_inited || !p_SDL_NumJoysticks || !p_SDL_IsGameController || !p_SDL_GameControllerOpen) return;
    if (s_pad_handle) return;

    const BwRuntimeConfig* cfg = BwCore_GetConfig();
    int forced = cfg ? cfg->cli_pad : -1;
    int count = p_SDL_NumJoysticks();
    for (int i = 0; i < count; i++) {
        if (!p_SDL_IsGameController(i)) continue;
        if (forced >= 0 && i != forced) continue;
        s_pad_handle = p_SDL_GameControllerOpen(i);
        if (s_pad_handle) {
            const char* name = p_SDL_GameControllerName ? p_SDL_GameControllerName(s_pad_handle) : "Unknown";
            BwCore_Log("[Input] SDL2 GameController opened: '%s' (index %d, forced=%d)\n",
                       name ? name : "Unknown", i, forced);
            break;
        }
    }
}

static void ensure_sdl2_gamepad(void) {
    if (s_sdl2) return;
    s_sdl2 = LoadLibraryA("SDL2.dll");
    if (!s_sdl2) return;

    SDL_SetHintFn pSetHint          = (SDL_SetHintFn)GetProcAddress(s_sdl2, "SDL_SetHint");
    SDL_InitFn    pInit             = (SDL_InitFn)GetProcAddress(s_sdl2, "SDL_Init");
    p_SDL_NumJoysticks              = (SDL_NumJoysticksFn)GetProcAddress(s_sdl2, "SDL_NumJoysticks");
    p_SDL_IsGameController          = (SDL_IsGameControllerFn)GetProcAddress(s_sdl2, "SDL_IsGameController");
    p_SDL_GameControllerOpen        = (SDL_GameControllerOpenFn)GetProcAddress(s_sdl2, "SDL_GameControllerOpen");
    p_SDL_GameControllerClose       = (SDL_GameControllerCloseFn)GetProcAddress(s_sdl2, "SDL_GameControllerClose");
    p_SDL_GameControllerGetAttached = (SDL_GameControllerGetAttachedFn)GetProcAddress(s_sdl2, "SDL_GameControllerGetAttached");
    p_SDL_GameControllerName        = (SDL_GameControllerNameFn)GetProcAddress(s_sdl2, "SDL_GameControllerName");
    p_SDL_GameControllerUpdate      = (SDL_GameControllerUpdateFn)GetProcAddress(s_sdl2, "SDL_GameControllerUpdate");
    p_SDL_GameControllerGetAxis     = (SDL_GameControllerGetAxisFn)GetProcAddress(s_sdl2, "SDL_GameControllerGetAxis");
    p_SDL_GameControllerGetButton   = (SDL_GameControllerGetButtonFn)GetProcAddress(s_sdl2, "SDL_GameControllerGetButton");
    p_SDL_QuitSubSystem             = (SDL_QuitSubSystemFn)GetProcAddress(s_sdl2, "SDL_QuitSubSystem");

    /* Essential when using BW.EXE's native Win32 HWND (no SDL_Window): allow joystick events without SDL focus */
    if (pSetHint) {
        pSetHint("SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS", "1");
    }
    if (!pInit || pInit(SDL_INIT_JOYSTICK | SDL_INIT_GAMECONTROLLER) != 0) return;
    s_sdl2_inited = 1;
    try_open_sdl2_gamepad();
}

/* Called every frame strictly on the MAIN THREAD (never on the WinMM timer thread!) */
void bw_input_poll_gamepad_main_thread(void) {
    if (!s_sdl2_inited || !p_SDL_GameControllerUpdate) return;
    p_SDL_GameControllerUpdate();

    if (s_pad_handle && p_SDL_GameControllerGetAttached && !p_SDL_GameControllerGetAttached(s_pad_handle)) {
        BwCore_Log("[Input] SDL2 GameController disconnected – closing handle.\n");
        if (p_SDL_GameControllerClose) p_SDL_GameControllerClose(s_pad_handle);
        s_pad_handle = NULL;
    }

    if (!s_pad_handle) {
        s_pad_rescan_tick++;
        if ((s_pad_rescan_tick % 30u) == 1u) {
            try_open_sdl2_gamepad();
        }
    }

    if (!s_pad_handle || !p_SDL_GameControllerGetAxis || !p_SDL_GameControllerGetButton) {
        InterlockedExchange(&s_pad_snap.active, 0);
        s_pad_snap.ui_mask = 0u;
        return;
    }

    const BwRuntimeConfig* cfg = BwCore_GetConfig();
    float dz = (cfg && cfg->gamepad_deadzone >= 0.05f && cfg->gamepad_deadzone <= 0.60f)
             ? cfg->gamepad_deadzone : 0.20f;
    if (dz < 0.15f) dz = 0.15f;
    int16_t thresh = (int16_t)(dz * 32767.0f);

    int16_t lx = p_SDL_GameControllerGetAxis(s_pad_handle, 0);
    int16_t ly = p_SDL_GameControllerGetAxis(s_pad_handle, 1);
    int16_t rx = p_SDL_GameControllerGetAxis(s_pad_handle, 2);
    int16_t ry = p_SDL_GameControllerGetAxis(s_pad_handle, 3);
    int16_t lt = p_SDL_GameControllerGetAxis(s_pad_handle, 4);
    int16_t rt = p_SDL_GameControllerGetAxis(s_pad_handle, 5);

    uint32_t btns = 0u;
    for (int b = 0; b < 15; b++) {
        if (p_SDL_GameControllerGetButton(s_pad_handle, b)) {
            btns |= (1u << b);
        }
    }

    uint32_t ui = 0u;
    if (ly < -thresh || (btns & (1u << 11))) ui |= BW_PAD_UI_UP;
    if (ly >  thresh || (btns & (1u << 12))) ui |= BW_PAD_UI_DOWN;
    if (lx < -thresh || (btns & (1u << 13))) ui |= BW_PAD_UI_LEFT;
    if (lx >  thresh || (btns & (1u << 14))) ui |= BW_PAD_UI_RIGHT;
    if (btns & (1u << 0)) ui |= BW_PAD_UI_A;
    if (btns & (1u << 1)) ui |= BW_PAD_UI_B;
    if (btns & (1u << 6)) ui |= BW_PAD_UI_START;
    if (btns & (1u << 9)) ui |= BW_PAD_UI_TAB_L;
    if (btns & (1u << 10)) ui |= BW_PAD_UI_TAB_R;

    s_pad_snap.lx      = lx;
    s_pad_snap.ly      = ly;
    s_pad_snap.rx      = rx;
    s_pad_snap.ry      = ry;
    s_pad_snap.lt      = lt;
    s_pad_snap.rt      = rt;
    s_pad_snap.buttons = btns;
    s_pad_snap.ui_mask = ui;
    InterlockedExchange(&s_pad_snap.active, 1);
}

uint32_t bw_input_get_gamepad_ui_mask(void) {
    return s_pad_snap.active ? s_pad_snap.ui_mask : 0u;
}

/* =============================================================================
 * Hooked BW.EXE DirectInputInit (VA 0x0048b5d0) & DirectInputPoll (VA 0x0048bea0)
 * ============================================================================= */
static int __cdecl bw_hook_dinput_init(void) {
    /* Verified BSS init required by BW.EXE 0x0048c540 & DirectInputShutdown 0x0048b680 */
    int32_t* p1 = (int32_t*)0x00512c50;
    int32_t* p2 = (int32_t*)0x00512b10;
    for (int i = 0; i < 4; i++) { p1[i] = -1; p2[i] = -1; }

    CRITICAL_SECTION* cs = (CRITICAL_SECTION*)0x005134c0;
    InitializeCriticalSection(cs);
    *(void**)0x004c4ab0 = (void*)cs; /* CRITICAL_SECTION* gate for 0x0048c540 */

    /* Leave DirectInput COM pointers NULL so DirectInputShutdown safely skips COM Release */
    *(void**)0x004c4ab4 = NULL;
    *(void**)0x004c4abc = NULL;
    *(void**)0x004c4ac0 = NULL;

    memset((void*)0x00512c70, 0, 0x640);
    /* Mirror retail 0x0048b7a5..0x0048b7d8: register Keyboard (type=4, flags=4, keymap=0x4ba830)
     * in all 4 MRInput device slots (stride 0x190). Note: MRInputUpdate (0x0048c540) automatically
     * reads 0x004c4b18 for global bits 32..63; slot+0x64 MUST be gameplay keymap 0x004ba830! */
    for (int i = 0; i < 4; i++) {
        uint8_t* slot = (uint8_t*)(0x00512c70u + (uint32_t)i * 0x190u);
        *(uint16_t*)(slot + 0x00) = 4u;
        *(uint16_t*)(slot + 0x02) = 4u;
        *(uint32_t*)(slot + 0x64) = 0x004ba830u;
    }
    memset((void*)0x005132c0, 0, 0x100);
    memset((void*)0x00512b40, 0, 0x100);

    ensure_user32();
    ensure_sdl2_gamepad();
    BwCore_Log("[Input] DirectInputInit bypassed cleanly (CS @ 0x5134c0 initialized).\n");
    return 1;
}

static int key_down(int vk) {
    return (p_GetAsyncKeyState && (p_GetAsyncKeyState(vk) & 0x8000)) ? 1 : 0;
}

/* Read BW.EXE's live action bitmask at mask_va (e.g. 0x004ba7a8 for Special Weapon, which FUN_004765f0
 * remaps at runtime from 0x100 -> 0x40!) and set the corresponding DIK code from the active keymap (slot0+0x64). */
static void set_action_by_mask_va(uint8_t* dik, uintptr_t mask_va) {
    uint32_t mask = *(volatile uint32_t*)mask_va;
    if (mask == 0u) return;
    int bit = 0;
    while (((mask >> bit) & 1u) == 0u && bit < 16) bit++;
    if (bit >= 14) return;
    const int32_t* km = *(const int32_t* const*)(0x00512c70u + 0x64u);
    if (!km || (uintptr_t)km < 0x00400000u || (uintptr_t)km >= 0x00530000u) return;
    int32_t code = km[bit];
    if (code >= 0 && code < 256) {
        dik[code] = 0x80;
    }
}

static void __stdcall bw_hook_dinput_poll(UINT uTimerID, UINT uMsg, DWORD_PTR dwUser,
                                          DWORD_PTR dw1, DWORD_PTR dw2) {
    (void)uTimerID; (void)uMsg; (void)dwUser; (void)dw1; (void)dw2;
    uint8_t* dik = (uint8_t*)0x005132c0;
    memset(dik, 0, 0x100);

    const BwRuntimeConfig* cfg = BwCore_GetConfig();

    /* Gate DIK pass-through and release mouse capture while modal Skirmish Hub / Esc overlay is open */
    if (BwCore_IsOverlayModal()) {
        if (p_ClipCursor) p_ClipCursor(NULL);
        memcpy((void*)0x00512b40, dik, 0x100);
        return;
    }

    /* Freeze movement/weapon inputs during MP 3-2-1 pre-match countdown or 3-second human respawn timer */
    if (*(volatile int16_t*)0x00508c8cu == 2 && BwCore_IsGameplayFrozen()) {
        memcpy((void*)0x00512b40, dik, 0x100);
        return;
    }

    /* CLI --skirmish / --host / --join auto-advance strictly past initial splash (0x00000000 / 0x00415E50),
     * NEVER mashing Enter on the Main Menu (0x00415380) where it could accidentally launch SP Level 1! */
    uint32_t main_fn = *(volatile uint32_t*)0x00510a18u;
    if (cfg && (cfg->cli_skirmish || cfg->cli_net_host || cfg->cli_net_join) &&
        !BwCore_IsArenaActive() && (main_fn == 0x00000000u || main_fn == 0x00415E50u)) {
        static uint32_t s_auto_tick = 0;
        s_auto_tick++;
        if ((s_auto_tick % 12u) < 3u) {
            dik[DIK_RETURN] = 0x80;
            dik[DIK_SPACE]  = 0x80;
        }
        memcpy((void*)0x00512b40, dik, 0x100);
        return;
    }

    HWND fg = p_GetForegroundWindow ? p_GetForegroundWindow() : s_hwnd;
    int focused = (!s_hwnd || !fg || fg == s_hwnd);
    /* Suppress keyboard bleed into a background Beast Wars window during 2-screen side-by-side play,
     * while keeping keyboard polling active when Windows On-Screen Keyboard (osk.exe) has focus! */
    int other_bw_focused = 0;
    if (!focused && s_hwnd && fg && p_GetClassNameA) {
        char self_cls[64], fg_cls[64];
        self_cls[0] = '\0'; fg_cls[0] = '\0';
        if (p_GetClassNameA(s_hwnd, self_cls, sizeof(self_cls)) > 0 &&
            p_GetClassNameA(fg, fg_cls, sizeof(fg_cls)) > 0 &&
            strcmp(self_cls, fg_cls) == 0) {
            other_bw_focused = 1;
        }
    }
    int pad_only = (cfg && cfg->cli_pad >= 0 && cfg->cli_multi_instance);
    int16_t gs_now = *(volatile int16_t*)0x00508c8cu;
    int in_game = (gs_now == 2 || gs_now == 4);

    /* Drain raw mouse deltas; ONLY apply mouse camera look while explicitly holding MMB or the CAMERA key
     * (prevents any passive look drift for On-Screen Keyboard osk.exe users!). */
    LONG raw_dx = InterlockedExchange(&s_raw_dx, 0);
    LONG raw_dy = InterlockedExchange(&s_raw_dy, 0);
    if (in_game && focused && !pad_only && !other_bw_focused) {
        int cam_vk = (cfg && cfg->keybinds[BW_ACT_CAMERA] > 0) ? cfg->keybinds[BW_ACT_CAMERA] : 'V';
        if (key_down(VK_MBUTTON) || key_down(cam_vk)) {
            float sens = (cfg && cfg->mouse_sens > 0.05f) ? cfg->mouse_sens : 1.0f;
            int inv_y  = (cfg && cfg->invert_y) ? -1 : 1;
            if (raw_dx < -2) set_action_by_mask_va(dik, 0x004ba788u); /* Turn Left */
            if (raw_dx >  2) set_action_by_mask_va(dik, 0x004ba78cu); /* Turn Right */
            if (raw_dy != 0) {
                int32_t pitch = (int32_t)*(volatile int16_t*)0x0050a2d0u;
                pitch += (int32_t)((float)raw_dy * 3.0f * sens * (float)inv_y);
                if (pitch < -400) pitch = -400;
                if (pitch >  600) pitch =  600;
                *(volatile int16_t*)0x0050a2d0u = (int16_t)pitch;
                *(volatile int16_t*)0x0050a2d4u = 3; /* Active camera pitch state in FUN_0045f830 */
                *(volatile int16_t*)0x0050a2b8u = 1;
                *(volatile int16_t*)0x0050a2b0u = 1;
            }
        }
    }

    /* Poll keyboard even when On-Screen Keyboard (osk.exe) is active, unless another BW window has focus;
     * gate LMB/RMB strictly on game focus. */
    if (!pad_only && !other_bw_focused) {
        if (!in_game) {
            /* Menus / Title Screen: clean 1:1 arrow/Enter/Esc/Space navigation */
            if (key_down(VK_ESCAPE)) dik[DIK_ESCAPE] = 0x80;
            if (key_down(VK_RETURN)) dik[DIK_RETURN] = 0x80;
            if (key_down(VK_SPACE))  dik[DIK_SPACE]  = 0x80;
            if (key_down(VK_UP))     dik[DIK_UP]     = 0x80;
            if (key_down(VK_DOWN))   dik[DIK_DOWN]   = 0x80;
            if (key_down(VK_LEFT))   dik[DIK_LEFT]   = 0x80;
            if (key_down(VK_RIGHT))  dik[DIK_RIGHT]  = 0x80;
        } else {
            /* In-Game 3D Controls: read user-configured keybinds from cfg->keybinds[] and map to BW.EXE's
             * live runtime action bitmasks (0x004ba788..0x004ba7bc) + active keymap (slot0+0x64). */
            static const uintptr_t k_act_mask[BW_ACTION_COUNT] = {
                0x004ba790u, /* BW_ACT_FORWARD   */
                0x004ba794u, /* BW_ACT_BACKWARD  */
                0x004ba788u, /* BW_ACT_TURN_L    */
                0x004ba78cu, /* BW_ACT_TURN_R    */
                0x004ba7b4u, /* BW_ACT_STRAFE_L  */
                0x004ba7bcu, /* BW_ACT_STRAFE_R  */
                0x004ba798u, /* BW_ACT_FIRE      */
                0x004ba7a8u, /* BW_ACT_SPECIAL   */
                0x004ba7a4u, /* BW_ACT_JUMP      */
                0x004ba7acu, /* BW_ACT_TRANSFORM */
                0x004ba7b0u, /* BW_ACT_CAMERA    */
                0x004ba7b8u  /* BW_ACT_SIDESTEP  */
            };
            static const int32_t k_def_vk[BW_ACTION_COUNT] = {
                'W', 'S', VK_LEFT, VK_RIGHT, 'A', 'D', VK_LCONTROL, 'C', VK_SPACE, 'T', 'V', VK_LSHIFT
            };
            for (int a = 0; a < BW_ACTION_COUNT; a++) {
                int vk = (cfg && cfg->keybinds[a] > 0) ? cfg->keybinds[a] : k_def_vk[a];
                int is_mouse = (vk == VK_LBUTTON || vk == VK_RBUTTON || vk == VK_MBUTTON ||
                                vk == VK_XBUTTON1 || vk == VK_XBUTTON2) ? 1 : 0;
                if (is_mouse && !focused) continue;
                if (key_down(vk)) {
                    set_action_by_mask_va(dik, k_act_mask[a]);
                }
            }
            /* Convenience secondary defaults (Arrows Up/Down, LMB/RMB fire/special when focused) */
            if (key_down(VK_UP))                     set_action_by_mask_va(dik, 0x004ba790u);
            if (key_down(VK_DOWN))                   set_action_by_mask_va(dik, 0x004ba794u);
            if (key_down(VK_RETURN))                 set_action_by_mask_va(dik, 0x004ba798u);
            if (focused && key_down(VK_LBUTTON))     set_action_by_mask_va(dik, 0x004ba798u);
            if (focused && key_down(VK_RBUTTON))     set_action_by_mask_va(dik, 0x004ba7a8u);
        }
    }

    /* SDL2 GameController (reads thread-safe main-thread snapshot; never calls SDL2 from timer thread!) */
    if (s_pad_snap.active && (focused || pad_only) && !other_bw_focused) {
        float dz = (cfg && cfg->gamepad_deadzone >= 0.05f && cfg->gamepad_deadzone <= 0.60f)
                 ? cfg->gamepad_deadzone : 0.20f;
        if (dz < 0.15f) dz = 0.15f;
        int16_t thresh = (int16_t)(dz * 32767.0f);

        int16_t  lx   = s_pad_snap.lx;
        int16_t  ly   = s_pad_snap.ly;
        int16_t  rx   = s_pad_snap.rx;
        int16_t  ry   = s_pad_snap.ry;
        int16_t  lt   = s_pad_snap.lt;
        int16_t  rt   = s_pad_snap.rt;
        uint32_t btns = s_pad_snap.buttons;

        if (!in_game) {
            /* Native Title / Frontend Menus: clean 1:1 D-Pad / Left Stick + A/Start + B/Back */
            if (ly < -thresh || (btns & (1u << 11))) dik[DIK_UP]     = 0x80;
            if (ly >  thresh || (btns & (1u << 12))) dik[DIK_DOWN]   = 0x80;
            if (lx < -thresh || (btns & (1u << 13))) dik[DIK_LEFT]   = 0x80;
            if (lx >  thresh || (btns & (1u << 14))) dik[DIK_RIGHT]  = 0x80;
            if (btns & ((1u << 0) | (1u << 6)))      dik[DIK_RETURN] = 0x80; /* A or Start */
            if (btns & ((1u << 1) | (1u << 4)))      dik[DIK_ESCAPE] = 0x80; /* B or Back */
        } else {
            /* In-Game 3D Controls (Dual-Analog + D-Pad + Triggers + Bumpers) */
            if (ly < -thresh || (btns & (1u << 11))) set_action_by_mask_va(dik, 0x004ba790u); /* Forward */
            if (ly >  thresh || (btns & (1u << 12))) set_action_by_mask_va(dik, 0x004ba794u); /* Backward */
            if (lx < -thresh)                        set_action_by_mask_va(dik, 0x004ba7b4u); /* Strafe Left */
            if (lx >  thresh)                        set_action_by_mask_va(dik, 0x004ba7bcu); /* Strafe Right */
            if (rx < -thresh || (btns & (1u << 13))) set_action_by_mask_va(dik, 0x004ba788u); /* Turn Left */
            if (rx >  thresh || (btns & (1u << 14))) set_action_by_mask_va(dik, 0x004ba78cu); /* Turn Right */

            if (rt > 8000 || (btns & ((1u << 2) | (1u << 10)))) set_action_by_mask_va(dik, 0x004ba798u); /* RT/X/RB = Fire */
            if (lt > 8000 || (btns & ((1u << 1) | (1u << 9))))  set_action_by_mask_va(dik, 0x004ba7a8u); /* LT/B/LB = Special */
            if (btns & (1u << 0))                               set_action_by_mask_va(dik, 0x004ba7a4u); /* A = Jump / Hover */
            if (btns & (1u << 3))                               set_action_by_mask_va(dik, 0x004ba7acu); /* Y = Transform */
            if (btns & ((1u << 4) | (1u << 8)))                 set_action_by_mask_va(dik, 0x004ba7b0u); /* Back/R3 = Camera */

            /* Right Stick Y -> smooth camera pitch */
            if (ry < -thresh || ry > thresh) {
                float sens  = (cfg && cfg->mouse_sens > 0.05f) ? cfg->mouse_sens : 1.0f;
                int   inv_y = (cfg && cfg->invert_y) ? -1 : 1;
                float norm  = (float)ry / 32767.0f;
                int32_t pitch = (int32_t)*(volatile int16_t*)0x0050a2d0u;
                pitch += (int32_t)(norm * 14.0f * sens * (float)inv_y);
                if (pitch < -400) pitch = -400;
                if (pitch >  600) pitch =  600;
                *(volatile int16_t*)0x0050a2d0u = (int16_t)pitch;
                *(volatile int16_t*)0x0050a2d4u = 3;
                *(volatile int16_t*)0x0050a2b8u = 1;
                *(volatile int16_t*)0x0050a2b0u = 1;
            }
        }
    }

    memcpy((void*)0x00512b40, dik, 0x100);
}

void bw_input_install_hooks(void) {
    /* DirectInputInit VA 0x0048b5d0: 53 b8 50 2c 51 00 57 b9 */
    const uint8_t exp_init[8] = { 0x53, 0xb8, 0x50, 0x2c, 0x51, 0x00, 0x57, 0xb9 };
    bw_patch_verified_jmp(0x0048b5d0u, exp_init, 8, (void*)bw_hook_dinput_init);

    /* DirectInputPoll VA 0x0048bea0: 83 ec 30 a1 24 35 51 00 */
    const uint8_t exp_poll[8] = { 0x83, 0xec, 0x30, 0xa1, 0x24, 0x35, 0x51, 0x00 };
    bw_patch_verified_jmp(0x0048bea0u, exp_poll, 8, (void*)bw_hook_dinput_poll);
}

void bw_input_shutdown(void) {
    if (p_ClipCursor) p_ClipCursor(NULL);
    if (s_pad_handle && p_SDL_GameControllerClose) {
        p_SDL_GameControllerClose(s_pad_handle);
        s_pad_handle = NULL;
    }
    if (s_sdl2) {
        if (p_SDL_QuitSubSystem) p_SDL_QuitSubSystem(SDL_INIT_JOYSTICK | SDL_INIT_GAMECONTROLLER);
        FreeLibrary(s_sdl2);
        s_sdl2 = NULL;
    }
    if (s_user32) {
        FreeLibrary(s_user32);
        s_user32 = NULL;
    }
}
