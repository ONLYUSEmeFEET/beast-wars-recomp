/*
 * DirectInput5 Replacement, 4K DPI, Resident WndProc, Raw Input Mouse-Look &
 * Multi-Controller SDL2 / Raw Joystick / XInput Gamepad Engine.
 *
 * Verified BW.EXE addresses:
 *   - DirectInputInit:  VA 0x0048b5d0 (Raw 0x08a9d0) - initializes CS 0x5134c0,
 *                       sets ds:0x4c4ab0 = 0x5134c0, leaves COM ptrs NULL.
 *   - DirectInputPoll:  VA 0x0048bea0 (Raw 0x08b2a0, __stdcall ret 0x14, nop-split at 0x0048beaa) -
 *                       called synchronously on main thread by MRInputUpdate (0x0048c540 -> 0x0048c22f).
 *   - Player 0 Yaw:     *(int16_t*)(0x0050abe0 + 0xFA) (verified at 0x0045038d / 0x004503a2, + = right, - = left).
 *   - Camera Pitch:     *(int16_t*)0x0050a2d0, state *(int16_t*)0x0050a2d4,
 *                       auto-pitch inhibit *(int32_t*)0x0050a2b8, move-freeze flag *(int32_t*)0x0050a2b0
 *                       (verified at 0x0045f830 & 0x004617d6: keep 0x50a2d4=1, 0x50a2b0=0, 0x50a2b8=1).
 *   - Rescue Flight:    0x00468c95 reads Turn Left/Right (0x4ba788/0x4ba78c), NOT Strafe.
 *
 * Static imports stay strictly KERNEL32.dll + msvcrt.dll (user32, SDL2, XInput loaded lazily).
 */
#include "core/bw_mp_core.h"
#include "bots/bw_bots.h"
#include "net/bw_net.h"
#include <stdio.h>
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

/* Lazy user32.dll function pointers */
typedef BOOL    (WINAPI *SetProcessDpiAwarenessContextFn)(HANDLE);
typedef BOOL    (WINAPI *SetProcessDPIAwareFn)(void);
typedef LONG    (WINAPI *SetWindowLongAFn)(HWND, int, LONG);
typedef LONG    (WINAPI *GetWindowLongAFn)(HWND, int);
typedef LRESULT (WINAPI *CallWindowProcAFn)(WNDPROC, HWND, UINT, WPARAM, LPARAM);
typedef LRESULT (WINAPI *DefWindowProcAFn)(HWND, UINT, WPARAM, LPARAM);
typedef BOOL    (WINAPI *SetWindowPosFn)(HWND, HWND, int, int, int, int, UINT);
typedef BOOL    (WINAPI *GetClientRectFn)(HWND, LPRECT);
typedef BOOL    (WINAPI *ClientToScreenFn)(HWND, LPPOINT);
typedef BOOL    (WINAPI *ClipCursorFn)(const RECT*);
typedef BOOL    (WINAPI *AdjustWindowRectExFn)(LPRECT, DWORD, BOOL, DWORD);
typedef HMONITOR (WINAPI *MonitorFromWindowFn)(HWND, DWORD);
typedef BOOL    (WINAPI *GetMonitorInfoAFn)(HMONITOR, LPMONITORINFO);
typedef SHORT   (WINAPI *GetAsyncKeyStateFn)(int);
typedef HWND    (WINAPI *GetForegroundWindowFn)(void);
typedef int     (WINAPI *GetClassNameAFn)(HWND, LPSTR, int);
typedef BOOL    (WINAPI *RegisterRawInputDevicesFn)(PCRAWINPUTDEVICE, UINT, UINT);
typedef UINT    (WINAPI *GetRawInputDataFn)(HRAWINPUT, UINT, LPVOID, PUINT, UINT);
typedef HCURSOR (WINAPI *SetCursorFn)(HCURSOR);
typedef HCURSOR (WINAPI *LoadCursorAFn)(HINSTANCE, LPCSTR);
typedef BOOL    (WINAPI *SetCursorPosFn)(int, int);
typedef BOOL    (WINAPI *GetCursorPosFn)(LPPOINT);
typedef HWND    (WINAPI *FindWindowAFn)(LPCSTR, LPCSTR);
typedef BOOL    (WINAPI *IsWindowVisibleFn)(HWND);
typedef BOOL    (WINAPI *IsIconicFn)(HWND);
typedef HWND    (WINAPI *WindowFromPointFn)(POINT);

static HMODULE s_user32 = NULL;
static SetWindowLongAFn          p_SetWindowLongA;
static GetWindowLongAFn          p_GetWindowLongA;
static CallWindowProcAFn         p_CallWindowProcA;
static DefWindowProcAFn          p_DefWindowProcA;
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
static SetCursorFn               p_SetCursor;
static LoadCursorAFn             p_LoadCursorA;
static SetCursorPosFn            p_SetCursorPos;
static GetCursorPosFn            p_GetCursorPos;
static FindWindowAFn             p_FindWindowA;
static IsWindowVisibleFn         p_IsWindowVisible;
static IsIconicFn                p_IsIconic;
static WindowFromPointFn         p_WindowFromPoint;

/* Lazy SDL2.dll GameController + Raw Joystick pointers (polled strictly on main thread) */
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
typedef int         (__cdecl *SDL_GameControllerEventStateFn)(int);
typedef int16_t     (__cdecl *SDL_GameControllerGetAxisFn)(void*, int);
typedef uint8_t     (__cdecl *SDL_GameControllerGetButtonFn)(void*, int);
typedef void*       (__cdecl *SDL_GameControllerGetJoystickFn)(void*);
typedef int         (__cdecl *SDL_GameControllerAddMappingsFromRWFn)(void*, int);
typedef void*       (__cdecl *SDL_RWFromFileFn)(const char*, const char*);
typedef void*       (__cdecl *SDL_JoystickOpenFn)(int);
typedef void        (__cdecl *SDL_JoystickCloseFn)(void*);
typedef int         (__cdecl *SDL_JoystickGetAttachedFn)(void*);
typedef const char* (__cdecl *SDL_JoystickNameFn)(void*);
typedef int32_t     (__cdecl *SDL_JoystickInstanceIDFn)(void*);
typedef int32_t     (__cdecl *SDL_JoystickGetDeviceInstanceIDFn)(int);
typedef int         (__cdecl *SDL_JoystickEventStateFn)(int);
typedef int         (__cdecl *SDL_JoystickNumAxesFn)(void*);
typedef int         (__cdecl *SDL_JoystickNumButtonsFn)(void*);
typedef int         (__cdecl *SDL_JoystickNumHatsFn)(void*);
typedef int16_t     (__cdecl *SDL_JoystickGetAxisFn)(void*, int);
typedef uint8_t     (__cdecl *SDL_JoystickGetButtonFn)(void*, int);
typedef uint8_t     (__cdecl *SDL_JoystickGetHatFn)(void*, int);

#define SDL_INIT_JOYSTICK       0x00000200u
#define SDL_INIT_GAMECONTROLLER 0x00002000u
#define SDL_HAT_UP              0x01u
#define SDL_HAT_RIGHT           0x02u
#define SDL_HAT_DOWN            0x04u
#define SDL_HAT_LEFT            0x08u

#define BW_MAX_PADS 8

typedef struct {
    int     in_use;
    int     is_gc;       /* 1 = SDL_GameController*, 0 = fallback SDL_Joystick* */
    int     dev_index;
    int32_t instance_id;
    int     seen_neg_lt; /* RawJoystick trigger calibration: 1 if axis rests near -32768 */
    int     seen_neg_rt;
    void*   handle;
    char    name[64];
} BwPadSlot;

static HMODULE s_sdl2 = NULL;
static int     s_sdl2_inited = 0;
static SDL_NumJoysticksFn                   p_SDL_NumJoysticks;
static SDL_IsGameControllerFn               p_SDL_IsGameController;
static SDL_GameControllerOpenFn             p_SDL_GameControllerOpen;
static SDL_GameControllerCloseFn            p_SDL_GameControllerClose;
static SDL_GameControllerGetAttachedFn      p_SDL_GameControllerGetAttached;
static SDL_GameControllerNameFn             p_SDL_GameControllerName;
static SDL_GameControllerUpdateFn           p_SDL_GameControllerUpdate;
static SDL_GameControllerEventStateFn       p_SDL_GameControllerEventState;
static SDL_GameControllerGetAxisFn          p_SDL_GameControllerGetAxis;
static SDL_GameControllerGetButtonFn        p_SDL_GameControllerGetButton;
static SDL_GameControllerGetJoystickFn      p_SDL_GameControllerGetJoystick;
static SDL_GameControllerAddMappingsFromRWFn p_SDL_GameControllerAddMappingsFromRW;
static SDL_RWFromFileFn                     p_SDL_RWFromFile;
static SDL_JoystickOpenFn                   p_SDL_JoystickOpen;
static SDL_JoystickCloseFn                  p_SDL_JoystickClose;
static SDL_JoystickGetAttachedFn            p_SDL_JoystickGetAttached;
static SDL_JoystickNameFn                   p_SDL_JoystickName;
static SDL_JoystickInstanceIDFn             p_SDL_JoystickInstanceID;
static SDL_JoystickGetDeviceInstanceIDFn    p_SDL_JoystickGetDeviceInstanceID;
static SDL_JoystickEventStateFn             p_SDL_JoystickEventState;
static SDL_JoystickNumAxesFn                p_SDL_JoystickNumAxes;
static SDL_JoystickNumButtonsFn             p_SDL_JoystickNumButtons;
static SDL_JoystickNumHatsFn                p_SDL_JoystickNumHats;
static SDL_JoystickGetAxisFn                p_SDL_JoystickGetAxis;
static SDL_JoystickGetButtonFn              p_SDL_JoystickGetButton;
static SDL_JoystickGetHatFn                 p_SDL_JoystickGetHat;
static SDL_QuitSubSystemFn                  p_SDL_QuitSubSystem;

static BwPadSlot s_pads[BW_MAX_PADS];
static int       s_last_joy_count = -1;
static uint32_t  s_pad_rescan_tick = 0;
static char      s_active_pad_name[64] = "";

/* Lazy XInput fallback (xinput1_4 -> xinput1_3 -> xinput9_1_0) when SDL2 sees 0 pads */
typedef struct {
    uint16_t wButtons;
    uint8_t  bLeftTrigger;
    uint8_t  bRightTrigger;
    int16_t  sThumbLX;
    int16_t  sThumbLY;
    int16_t  sThumbRX;
    int16_t  sThumbRY;
} BwXInputGamepad;

typedef struct {
    uint32_t        dwPacketNumber;
    BwXInputGamepad Gamepad;
} BwXInputState;

typedef DWORD (WINAPI *XInputGetStateFn)(DWORD, BwXInputState*);

static HMODULE          s_xinput_mod = NULL;
static int              s_xinput_probed = 0;
static XInputGetStateFn p_XInputGetState = NULL;
static int              s_xinput_logged_mask = 0;

/* Thread-safe gamepad snapshot written ONLY on main thread */
typedef struct {
    volatile LONG active;
    int16_t  lx, ly, rx, ry;
    int16_t  lt, rt;
    uint32_t buttons; /* bit i = SDL_GameControllerButton i */
    uint32_t ui_mask; /* BW_PAD_UI_* bitmask for menus & pause */
} BwGamepadSnapshot;

static BwGamepadSnapshot s_pad_snap;

/* Stick hysteresis latches for menus & Ground 3D strafe (prevents dodge-roll spam near deadzone) */
static int s_ui_lat_up = 0, s_ui_lat_dn = 0, s_ui_lat_lt = 0, s_ui_lat_rt = 0;
static int s_strafe_lat_l = 0, s_strafe_lat_r = 0;

/* Fractional accumulators so small mouse or analog stick deltas never truncate to zero */
static float s_yaw_accum = 0.0f;
static float s_pitch_accum = 0.0f;

static HWND    s_hwnd = NULL;
static WNDPROC s_orig_wndproc = NULL;
static int     s_dpi_done = 0;
static int     s_is_windowed = 0;
static int     s_mouse_captured = 0;
static volatile LONG s_raw_dx = 0;
static volatile LONG s_raw_dy = 0;

/* Cached On-Screen Keyboard (osk.exe) visibility check (refreshed every 500 ms) */
static DWORD s_osk_check_ms = 0;
static int   s_osk_visible_cache = 0;

static void ensure_user32(void) {
    if (s_user32) return;
    s_user32 = LoadLibraryA("user32.dll");
    if (!s_user32) return;
    p_SetWindowLongA          = (SetWindowLongAFn)GetProcAddress(s_user32, "SetWindowLongA");
    p_GetWindowLongA          = (GetWindowLongAFn)GetProcAddress(s_user32, "GetWindowLongA");
    p_CallWindowProcA         = (CallWindowProcAFn)GetProcAddress(s_user32, "CallWindowProcA");
    p_DefWindowProcA          = (DefWindowProcAFn)GetProcAddress(s_user32, "DefWindowProcA");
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
    p_SetCursor               = (SetCursorFn)GetProcAddress(s_user32, "SetCursor");
    p_LoadCursorA             = (LoadCursorAFn)GetProcAddress(s_user32, "LoadCursorA");
    p_SetCursorPos            = (SetCursorPosFn)GetProcAddress(s_user32, "SetCursorPos");
    p_GetCursorPos            = (GetCursorPosFn)GetProcAddress(s_user32, "GetCursorPos");
    p_FindWindowA             = (FindWindowAFn)GetProcAddress(s_user32, "FindWindowA");
    p_IsWindowVisible         = (IsWindowVisibleFn)GetProcAddress(s_user32, "IsWindowVisible");
    p_IsIconic                = (IsIconicFn)GetProcAddress(s_user32, "IsIconic");
    p_WindowFromPoint         = (WindowFromPointFn)GetProcAddress(s_user32, "WindowFromPoint");
}

static int is_osk_visible_cached(void) {
    if (!p_FindWindowA || !p_IsWindowVisible) return 0;
    DWORD now = GetTickCount();
    if (s_osk_check_ms == 0u || (uint32_t)(now - s_osk_check_ms) >= 100u) {
        s_osk_check_ms = now ? now : 1u;
        HWND osk = p_FindWindowA("OSKMainClass", NULL);
        int vis = (osk && p_IsWindowVisible(osk)) ? 1 : 0;
        if (!vis) {
            HWND tip = p_FindWindowA("IPTip_Main_Window", NULL);
            if (tip && p_IsWindowVisible(tip)) vis = 1;
        }
        s_osk_visible_cache = vis;
    }
    return s_osk_visible_cache;
}

static int cursor_over_game_window(void) {
    if (!s_hwnd || !p_GetCursorPos || !p_WindowFromPoint) return 1;
    POINT pt;
    if (!p_GetCursorPos(&pt)) return 0;
    return (p_WindowFromPoint(pt) == s_hwnd) ? 1 : 0;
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
    if (!p_GetClientRect(s_hwnd, &rc)) return;
    if ((rc.right - rc.left) < 64 || (rc.bottom - rc.top) < 64) return;
    POINT tl = { rc.left, rc.top };
    POINT br = { rc.right, rc.bottom };
    p_ClientToScreen(s_hwnd, &tl);
    p_ClientToScreen(s_hwnd, &br);
    RECT scr = { tl.x, tl.y, br.x, br.y };
    p_ClipCursor(&scr);
}

static void recenter_cursor_if_needed(void) {
    if (!s_mouse_captured || !s_hwnd || !p_GetClientRect || !p_ClientToScreen || !p_SetCursorPos || !p_GetCursorPos) return;
    RECT rc;
    if (!p_GetClientRect(s_hwnd, &rc)) return;
    int cw = rc.right - rc.left;
    int ch = rc.bottom - rc.top;
    if (cw < 64 || ch < 64) return;
    POINT center = { rc.left + cw / 2, rc.top + ch / 2 };
    p_ClientToScreen(s_hwnd, &center);
    POINT cur;
    if (p_GetCursorPos(&cur)) {
        int dx = cur.x - center.x;
        int dy = cur.y - center.y;
        if (dx < -cw / 4 || dx > cw / 4 || dy < -ch / 4 || dy > ch / 4) {
            p_SetCursorPos(center.x, center.y);
        }
    }
}

static void set_mouse_captured(int capture) {
    capture = capture ? 1 : 0;
    if (capture == s_mouse_captured) {
        if (capture) recenter_cursor_if_needed();
        return;
    }
    s_mouse_captured = capture;
    if (capture) {
        InterlockedExchange(&s_raw_dx, 0);
        InterlockedExchange(&s_raw_dy, 0);
        s_yaw_accum = 0.0f;
        s_pitch_accum = 0.0f;
        update_clip_cursor();
        if (p_SetCursor) p_SetCursor(NULL);
    } else {
        if (p_ClipCursor) p_ClipCursor(NULL);
        if (p_SetCursor && p_LoadCursorA) {
            p_SetCursor(p_LoadCursorA(NULL, IDC_ARROW));
        }
        InterlockedExchange(&s_raw_dx, 0);
        InterlockedExchange(&s_raw_dy, 0);
    }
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
        case WM_SETCURSOR:
            if (s_mouse_captured && LOWORD(lp) == HTCLIENT) {
                if (p_SetCursor) p_SetCursor(NULL);
                return TRUE;
            }
            break;
        case WM_INPUT:
            if (p_GetRawInputData) {
                UINT sz = 0;
                p_GetRawInputData((HRAWINPUT)lp, RID_INPUT, NULL, &sz, sizeof(RAWINPUTHEADER));
                if (sz >= (UINT)(sizeof(RAWINPUTHEADER) + sizeof(RAWMOUSE)) && sz <= 256u) {
                    union {
                        RAWINPUT ri;
                        uint8_t  raw[256];
                    } u;
                    if (p_GetRawInputData((HRAWINPUT)lp, RID_INPUT, u.raw, &sz, sizeof(RAWINPUTHEADER)) == sz) {
                        if (u.ri.header.dwType == RIM_TYPEMOUSE &&
                            !(u.ri.data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE)) {
                            InterlockedExchangeAdd(&s_raw_dx, (LONG)u.ri.data.mouse.lLastX);
                            InterlockedExchangeAdd(&s_raw_dy, (LONG)u.ri.data.mouse.lLastY);
                        }
                    }
                }
            }
            break;
        case WM_ACTIVATE:
            if (LOWORD(wp) == WA_INACTIVE) {
                set_mouse_captured(0);
            }
            /* Guard BW.EXE WndProc (0x0048b142) against NULL renderer vtable during teardown */
            if (*(volatile uintptr_t*)0x004c45bcu == 0u) {
                return p_DefWindowProcA ? p_DefWindowProcA(hwnd, msg, wp, lp) : 0;
            }
            break;
        case WM_ACTIVATEAPP:
            if (wp == 0) {
                set_mouse_captured(0);
                /* Keep g_AppActive (0x00513524) = 1 while running (including Borderless multi-monitor,
                 * 2-screen LAN play, and osk.exe) so Win32PumpMessages never freezes in WaitMessage()
                 * and 0x0048b210 never calls MRClearOTs() mid-frame! */
                if (*(volatile uint32_t*)0x00513520u == 0u) {
                    *(volatile uint32_t*)0x00513524u = 1u;
                    return 0;
                }
            }
            if (*(volatile uintptr_t*)0x004c45bcu == 0u) {
                return p_DefWindowProcA ? p_DefWindowProcA(hwnd, msg, wp, lp) : 0;
            }
            break;
        case WM_KILLFOCUS:
            set_mouse_captured(0);
            break;
        case WM_NCDESTROY:
            set_mouse_captured(0);
            s_hwnd = NULL;
            break;
        case WM_SIZE:
        case WM_MOVE:
            if (s_mouse_captured) update_clip_cursor();
            break;
        default:
            break;
    }
    if (p_CallWindowProcA && s_orig_wndproc) {
        return p_CallWindowProcA(s_orig_wndproc, hwnd, msg, wp, lp);
    }
    return p_DefWindowProcA ? p_DefWindowProcA(hwnd, msg, wp, lp) : 0;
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

/* =============================================================================
 * Multi-Controller SDL2 + Raw Joystick + XInput Fallback (Main Thread Only)
 * ============================================================================= */
static void ensure_xinput(void) {
    if (s_xinput_probed) return;
    s_xinput_probed = 1;
    static const char* const k_dlls[] = { "xinput1_4.dll", "xinput1_3.dll", "xinput9_1_0.dll" };
    for (int i = 0; i < 3; i++) {
        s_xinput_mod = LoadLibraryA(k_dlls[i]);
        if (s_xinput_mod) {
            p_XInputGetState = (XInputGetStateFn)GetProcAddress(s_xinput_mod, "XInputGetState");
            if (p_XInputGetState) {
                BwCore_Log("[Input] XInput fallback ready (%s)\n", k_dlls[i]);
                return;
            }
            FreeLibrary(s_xinput_mod);
            s_xinput_mod = NULL;
        }
    }
}

static int get_effective_forced_pad(void) {
    const BwRuntimeConfig* cfg = BwCore_GetConfig();
    if (cfg && cfg->cli_pad >= 0) return cfg->cli_pad;
    /* In 2-screen Host mode with 2 GAMEPADS selected (Window 2 uses --pad 1), isolate Window 1 to pad 0 */
    if (bw_net_get_role() == BW_NET_HOST && g_bw_hud.net_p2_pad_mode == 2) return 0;
    return -1;
}

static int pad_already_open(int32_t inst_id, int dev_idx) {
    for (int i = 0; i < BW_MAX_PADS; i++) {
        if (!s_pads[i].in_use) continue;
        if (inst_id >= 0 && s_pads[i].instance_id >= 0) {
            if (s_pads[i].instance_id == inst_id) return 1;
        } else if (s_pads[i].dev_index == dev_idx) {
            return 1;
        }
    }
    return 0;
}

static void close_pad_slot(int slot) {
    if (slot < 0 || slot >= BW_MAX_PADS || !s_pads[slot].in_use) return;
    BwCore_Log("[Input] Controller disconnected: '%s' (slot %d)\n", s_pads[slot].name, slot);
    if (s_pads[slot].is_gc) {
        if (p_SDL_GameControllerClose) p_SDL_GameControllerClose(s_pads[slot].handle);
    } else {
        if (p_SDL_JoystickClose) p_SDL_JoystickClose(s_pads[slot].handle);
    }
    memset(&s_pads[slot], 0, sizeof(s_pads[slot]));
}

static void sync_sdl2_controllers(void) {
    if (!s_sdl2_inited || !p_SDL_NumJoysticks) return;

    int forced = get_effective_forced_pad();

    /* 1. Prune disconnected handles (and non-matching pads if forced isolation changed) */
    int open_count = 0;
    int pruned = 0;
    for (int i = 0; i < BW_MAX_PADS; i++) {
        if (!s_pads[i].in_use) continue;
        int attached = 0;
        if (s_pads[i].is_gc) {
            attached = (p_SDL_GameControllerGetAttached && p_SDL_GameControllerGetAttached(s_pads[i].handle)) ? 1 : 0;
        } else {
            attached = (p_SDL_JoystickGetAttached && p_SDL_JoystickGetAttached(s_pads[i].handle)) ? 1 : 0;
        }
        if (!attached || (forced >= 0 && s_pads[i].dev_index != forced)) {
            close_pad_slot(i);
            pruned = 1;
        } else {
            open_count++;
        }
    }

    int count = p_SDL_NumJoysticks();
    s_pad_rescan_tick++;
    int need_more = (forced < 0 && open_count < count && open_count < BW_MAX_PADS) ||
                    (forced >= 0 && open_count == 0 && forced < count);
    if (!pruned && !need_more && count == s_last_joy_count && (open_count > 0 || (s_pad_rescan_tick % 30u) != 1u)) {
        return;
    }
    s_last_joy_count = count;

    /* 2. Open ALL attached GameControllers and fallback Raw Joysticks (never stop at index 0!) */
    for (int idx = 0; idx < count; idx++) {
        if (forced >= 0 && idx != forced) continue;
        int32_t dev_inst = p_SDL_JoystickGetDeviceInstanceID ? p_SDL_JoystickGetDeviceInstanceID(idx) : -1;
        if (pad_already_open(dev_inst, idx)) continue;

        int free_slot = -1;
        for (int s = 0; s < BW_MAX_PADS; s++) {
            if (!s_pads[s].in_use) { free_slot = s; break; }
        }
        if (free_slot < 0) break;

        int is_gc = (p_SDL_IsGameController && p_SDL_IsGameController(idx)) ? 1 : 0;
        void* h = NULL;
        const char* name = NULL;
        int32_t inst = dev_inst;

        if (is_gc && p_SDL_GameControllerOpen) {
            h = p_SDL_GameControllerOpen(idx);
            if (h) {
                name = p_SDL_GameControllerName ? p_SDL_GameControllerName(h) : "GameController";
                if (inst < 0 && p_SDL_GameControllerGetJoystick && p_SDL_JoystickInstanceID) {
                    void* j = p_SDL_GameControllerGetJoystick(h);
                    if (j) inst = p_SDL_JoystickInstanceID(j);
                }
            }
        } else if (p_SDL_JoystickOpen) {
            h = p_SDL_JoystickOpen(idx);
            if (h) {
                name = p_SDL_JoystickName ? p_SDL_JoystickName(h) : "Generic Joystick";
                if (inst < 0 && p_SDL_JoystickInstanceID) {
                    inst = p_SDL_JoystickInstanceID(h);
                }
            }
        }

        if (h) {
            s_pads[free_slot].in_use      = 1;
            s_pads[free_slot].is_gc       = is_gc;
            s_pads[free_slot].dev_index   = idx;
            s_pads[free_slot].instance_id = inst;
            s_pads[free_slot].seen_neg_lt = 0;
            s_pads[free_slot].seen_neg_rt = 0;
            s_pads[free_slot].handle      = h;
            snprintf(s_pads[free_slot].name, sizeof(s_pads[free_slot].name), "%s",
                     (name && name[0]) ? name : (is_gc ? "GameController" : "Joystick"));
            if (!s_active_pad_name[0]) {
                snprintf(s_active_pad_name, sizeof(s_active_pad_name), "%s", s_pads[free_slot].name);
            }
            BwCore_Log("[Input] Opened %s [%d] -> slot %d: '%s' (inst=%d, forced=%d)\n",
                       is_gc ? "SDL2 GameController" : "SDL2 RawJoystick",
                       idx, free_slot, s_pads[free_slot].name, (int)inst, forced);
        }
    }
}

static void ensure_sdl2_gamepad(void) {
    if (s_sdl2) return;
    ensure_xinput();

    s_sdl2 = LoadLibraryA("SDL2.dll");
    if (!s_sdl2) {
        BwCore_Log("[Input] SDL2.dll not found; using XInput fallback only.\n");
        return;
    }

    SDL_SetHintFn pSetHint                = (SDL_SetHintFn)GetProcAddress(s_sdl2, "SDL_SetHint");
    SDL_InitFn    pInit                   = (SDL_InitFn)GetProcAddress(s_sdl2, "SDL_Init");
    p_SDL_NumJoysticks                    = (SDL_NumJoysticksFn)GetProcAddress(s_sdl2, "SDL_NumJoysticks");
    p_SDL_IsGameController                = (SDL_IsGameControllerFn)GetProcAddress(s_sdl2, "SDL_IsGameController");
    p_SDL_GameControllerOpen              = (SDL_GameControllerOpenFn)GetProcAddress(s_sdl2, "SDL_GameControllerOpen");
    p_SDL_GameControllerClose             = (SDL_GameControllerCloseFn)GetProcAddress(s_sdl2, "SDL_GameControllerClose");
    p_SDL_GameControllerGetAttached       = (SDL_GameControllerGetAttachedFn)GetProcAddress(s_sdl2, "SDL_GameControllerGetAttached");
    p_SDL_GameControllerName              = (SDL_GameControllerNameFn)GetProcAddress(s_sdl2, "SDL_GameControllerName");
    p_SDL_GameControllerUpdate            = (SDL_GameControllerUpdateFn)GetProcAddress(s_sdl2, "SDL_GameControllerUpdate");
    p_SDL_GameControllerEventState        = (SDL_GameControllerEventStateFn)GetProcAddress(s_sdl2, "SDL_GameControllerEventState");
    p_SDL_GameControllerGetAxis           = (SDL_GameControllerGetAxisFn)GetProcAddress(s_sdl2, "SDL_GameControllerGetAxis");
    p_SDL_GameControllerGetButton         = (SDL_GameControllerGetButtonFn)GetProcAddress(s_sdl2, "SDL_GameControllerGetButton");
    p_SDL_GameControllerGetJoystick       = (SDL_GameControllerGetJoystickFn)GetProcAddress(s_sdl2, "SDL_GameControllerGetJoystick");
    p_SDL_GameControllerAddMappingsFromRW = (SDL_GameControllerAddMappingsFromRWFn)GetProcAddress(s_sdl2, "SDL_GameControllerAddMappingsFromRW");
    p_SDL_RWFromFile                      = (SDL_RWFromFileFn)GetProcAddress(s_sdl2, "SDL_RWFromFile");
    p_SDL_JoystickOpen                    = (SDL_JoystickOpenFn)GetProcAddress(s_sdl2, "SDL_JoystickOpen");
    p_SDL_JoystickClose                   = (SDL_JoystickCloseFn)GetProcAddress(s_sdl2, "SDL_JoystickClose");
    p_SDL_JoystickGetAttached             = (SDL_JoystickGetAttachedFn)GetProcAddress(s_sdl2, "SDL_JoystickGetAttached");
    p_SDL_JoystickName                    = (SDL_JoystickNameFn)GetProcAddress(s_sdl2, "SDL_JoystickName");
    p_SDL_JoystickInstanceID              = (SDL_JoystickInstanceIDFn)GetProcAddress(s_sdl2, "SDL_JoystickInstanceID");
    p_SDL_JoystickGetDeviceInstanceID     = (SDL_JoystickGetDeviceInstanceIDFn)GetProcAddress(s_sdl2, "SDL_JoystickGetDeviceInstanceID");
    p_SDL_JoystickEventState              = (SDL_JoystickEventStateFn)GetProcAddress(s_sdl2, "SDL_JoystickEventState");
    p_SDL_JoystickNumAxes                 = (SDL_JoystickNumAxesFn)GetProcAddress(s_sdl2, "SDL_JoystickNumAxes");
    p_SDL_JoystickNumButtons              = (SDL_JoystickNumButtonsFn)GetProcAddress(s_sdl2, "SDL_JoystickNumButtons");
    p_SDL_JoystickNumHats                 = (SDL_JoystickNumHatsFn)GetProcAddress(s_sdl2, "SDL_JoystickNumHats");
    p_SDL_JoystickGetAxis                 = (SDL_JoystickGetAxisFn)GetProcAddress(s_sdl2, "SDL_JoystickGetAxis");
    p_SDL_JoystickGetButton               = (SDL_JoystickGetButtonFn)GetProcAddress(s_sdl2, "SDL_JoystickGetButton");
    p_SDL_JoystickGetHat                  = (SDL_JoystickGetHatFn)GetProcAddress(s_sdl2, "SDL_JoystickGetHat");
    p_SDL_QuitSubSystem                   = (SDL_QuitSubSystemFn)GetProcAddress(s_sdl2, "SDL_QuitSubSystem");

    /* Essential on BW.EXE's native Win32 HWND (no SDL_Window): allow controller polling without SDL focus */
    if (pSetHint) {
        pSetHint("SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS", "1");
        pSetHint("SDL_ACCELEROMETER_AS_JOYSTICK", "0");
    }
    if (!pInit || pInit(SDL_INIT_JOYSTICK | SDL_INIT_GAMECONTROLLER) != 0) {
        BwCore_Log("[Input] SDL_Init(JOYSTICK|GAMECONTROLLER) failed; falling back to XInput.\n");
        return;
    }
    s_sdl2_inited = 1;

    /* Prevent unbounded SDL internal event queue growth since we poll state directly */
    if (p_SDL_GameControllerEventState) p_SDL_GameControllerEventState(0); /* SDL_IGNORE */
    if (p_SDL_JoystickEventState)       p_SDL_JoystickEventState(0);       /* SDL_IGNORE */

    /* Load optional community gamecontrollerdb.txt if placed next to executable or runtime */
    if (p_SDL_GameControllerAddMappingsFromRW && p_SDL_RWFromFile) {
        void* rw = p_SDL_RWFromFile("gamecontrollerdb.txt", "rb");
        if (rw) {
            int added = p_SDL_GameControllerAddMappingsFromRW(rw, 1);
            BwCore_Log("[Input] Loaded %d mapping(s) from gamecontrollerdb.txt\n", added);
        }
    }

    sync_sdl2_controllers();
}

static int16_t pick_stronger_axis(int16_t cur, int16_t cand) {
    int ac = (cur  < 0) ? -(int)cur  : (int)cur;
    int an = (cand < 0) ? -(int)cand : (int)cand;
    return (an > ac) ? cand : cur;
}

static int update_hysteresis(int cur_state, int val, int enter_thresh, int exit_thresh) {
    if (cur_state) return (val >= exit_thresh) ? 1 : 0;
    return (val >= enter_thresh) ? 1 : 0;
}

/* Called every rendered frame strictly on the MAIN THREAD */
void bw_input_poll_gamepad_main_thread(void) {
    int16_t  lx = 0, ly = 0, rx = 0, ry = 0, lt = 0, rt = 0;
    uint32_t btns = 0u;
    int      any_pad = 0;
    const char* active_name = NULL;
    int      strongest_act = 0;

    if (s_sdl2_inited && p_SDL_GameControllerUpdate) {
        p_SDL_GameControllerUpdate();
        sync_sdl2_controllers();

        for (int i = 0; i < BW_MAX_PADS; i++) {
            if (!s_pads[i].in_use || !s_pads[i].handle) continue;
            any_pad = 1;
            if (!active_name) active_name = s_pads[i].name;

            int16_t plx = 0, ply = 0, prx = 0, pry = 0, plt = 0, prt = 0;
            uint32_t pbtns = 0u;

            if (s_pads[i].is_gc && p_SDL_GameControllerGetAxis && p_SDL_GameControllerGetButton) {
                plx = p_SDL_GameControllerGetAxis(s_pads[i].handle, 0);
                ply = p_SDL_GameControllerGetAxis(s_pads[i].handle, 1);
                prx = p_SDL_GameControllerGetAxis(s_pads[i].handle, 2);
                pry = p_SDL_GameControllerGetAxis(s_pads[i].handle, 3);
                plt = p_SDL_GameControllerGetAxis(s_pads[i].handle, 4);
                prt = p_SDL_GameControllerGetAxis(s_pads[i].handle, 5);
                for (int b = 0; b < 15; b++) {
                    if (p_SDL_GameControllerGetButton(s_pads[i].handle, b)) {
                        pbtns |= (1u << b);
                    }
                }
            } else if (!s_pads[i].is_gc && p_SDL_JoystickGetAxis && p_SDL_JoystickGetButton) {
                int naxes = p_SDL_JoystickNumAxes ? p_SDL_JoystickNumAxes(s_pads[i].handle) : 0;
                int nbtns = p_SDL_JoystickNumButtons ? p_SDL_JoystickNumButtons(s_pads[i].handle) : 0;
                int nhats = p_SDL_JoystickNumHats ? p_SDL_JoystickNumHats(s_pads[i].handle) : 0;
                if (naxes > 0) plx = p_SDL_JoystickGetAxis(s_pads[i].handle, 0);
                if (naxes > 1) ply = p_SDL_JoystickGetAxis(s_pads[i].handle, 1);
                if (naxes > 2) prx = p_SDL_JoystickGetAxis(s_pads[i].handle, 2);
                if (naxes > 3) pry = p_SDL_JoystickGetAxis(s_pads[i].handle, 3);
                if (naxes > 4) {
                    int16_t raw_lt = p_SDL_JoystickGetAxis(s_pads[i].handle, 4);
                    if (raw_lt < -16000) s_pads[i].seen_neg_lt = 1;
                    plt = s_pads[i].seen_neg_lt ? (int16_t)(((int)raw_lt + 32768) >> 1)
                                                : (raw_lt > 8000 ? raw_lt : 0);
                }
                if (naxes > 5) {
                    int16_t raw_rt = p_SDL_JoystickGetAxis(s_pads[i].handle, 5);
                    if (raw_rt < -16000) s_pads[i].seen_neg_rt = 1;
                    prt = s_pads[i].seen_neg_rt ? (int16_t)(((int)raw_rt + 32768) >> 1)
                                                : (raw_rt > 8000 ? raw_rt : 0);
                }
                /* Generic DirectInput button mapping: 0=A, 1=B, 2=X, 3=Y, 4=LB, 5=RB, 6=Back, 7=Start, 8=L3, 9=R3 */
                static const int k_raw_to_gc[10] = { 0, 1, 2, 3, 9, 10, 4, 6, 7, 8 };
                for (int b = 0; b < 10 && b < nbtns; b++) {
                    if (p_SDL_JoystickGetButton(s_pads[i].handle, b)) {
                        pbtns |= (1u << k_raw_to_gc[b]);
                    }
                }
                if (nhats > 0 && p_SDL_JoystickGetHat) {
                    uint8_t hat = p_SDL_JoystickGetHat(s_pads[i].handle, 0);
                    if (hat & SDL_HAT_UP)    pbtns |= (1u << 11);
                    if (hat & SDL_HAT_DOWN)  pbtns |= (1u << 12);
                    if (hat & SDL_HAT_LEFT)  pbtns |= (1u << 13);
                    if (hat & SDL_HAT_RIGHT) pbtns |= (1u << 14);
                }
            }

            lx   = pick_stronger_axis(lx, plx);
            ly   = pick_stronger_axis(ly, ply);
            rx   = pick_stronger_axis(rx, prx);
            ry   = pick_stronger_axis(ry, pry);
            if (plt > lt) lt = plt;
            if (prt > rt) rt = prt;
            btns |= pbtns;

            int act = (pbtns ? 32767 : 0);
            int alx = plx < 0 ? -(int)plx : (int)plx;
            int aly = ply < 0 ? -(int)ply : (int)ply;
            int arx = prx < 0 ? -(int)prx : (int)prx;
            int ary = pry < 0 ? -(int)pry : (int)pry;
            if (alx > act) act = alx;
            if (aly > act) act = aly;
            if (arx > act) act = arx;
            if (ary > act) act = ary;
            if (act > 6000 && act > strongest_act) {
                strongest_act = act;
                active_name = s_pads[i].name;
            }
        }
    }

    /* Fallback to direct Windows XInput if SDL2 detected 0 active controllers */
    if (!any_pad && p_XInputGetState) {
        int forced = get_effective_forced_pad();
        for (DWORD u = 0; u < 4; u++) {
            if (forced >= 0 && (int)u != forced) continue;
            BwXInputState xs;
            memset(&xs, 0, sizeof(xs));
            if (p_XInputGetState(u, &xs) != ERROR_SUCCESS) continue;
            any_pad = 1;
            if (!(s_xinput_logged_mask & (1 << u))) {
                s_xinput_logged_mask |= (1 << u);
                BwCore_Log("[Input] XInput Controller %lu active (fallback).\n", (unsigned long)u);
            }
            if (!active_name) active_name = "XInput Controller";
            /* XInput Y axes are +Up; negate to match SDL2 (+Down) */
            int16_t xlx = xs.Gamepad.sThumbLX;
            int16_t xly = (xs.Gamepad.sThumbLY == -32768) ? 32767 : (int16_t)(-xs.Gamepad.sThumbLY);
            int16_t xrx = xs.Gamepad.sThumbRX;
            int16_t xry = (xs.Gamepad.sThumbRY == -32768) ? 32767 : (int16_t)(-xs.Gamepad.sThumbRY);
            int16_t xlt = (int16_t)((int)xs.Gamepad.bLeftTrigger * 128);
            int16_t xrt = (int16_t)((int)xs.Gamepad.bRightTrigger * 128);
            uint16_t xb = xs.Gamepad.wButtons;
            uint32_t pbtns = 0u;
            if (xb & 0x1000u) pbtns |= (1u << 0);  /* A */
            if (xb & 0x2000u) pbtns |= (1u << 1);  /* B */
            if (xb & 0x4000u) pbtns |= (1u << 2);  /* X */
            if (xb & 0x8000u) pbtns |= (1u << 3);  /* Y */
            if (xb & 0x0020u) pbtns |= (1u << 4);  /* Back */
            if (xb & 0x0010u) pbtns |= (1u << 6);  /* Start */
            if (xb & 0x0040u) pbtns |= (1u << 7);  /* L3 */
            if (xb & 0x0080u) pbtns |= (1u << 8);  /* R3 */
            if (xb & 0x0100u) pbtns |= (1u << 9);  /* LB */
            if (xb & 0x0200u) pbtns |= (1u << 10); /* RB */
            if (xb & 0x0001u) pbtns |= (1u << 11); /* D-Pad Up */
            if (xb & 0x0002u) pbtns |= (1u << 12); /* D-Pad Down */
            if (xb & 0x0004u) pbtns |= (1u << 13); /* D-Pad Left */
            if (xb & 0x0008u) pbtns |= (1u << 14); /* D-Pad Right */

            lx = pick_stronger_axis(lx, xlx);
            ly = pick_stronger_axis(ly, xly);
            rx = pick_stronger_axis(rx, xrx);
            ry = pick_stronger_axis(ry, xry);
            if (xlt > lt) lt = xlt;
            if (xrt > rt) rt = xrt;
            btns |= pbtns;
        }
    }

    if (!any_pad) {
        s_active_pad_name[0] = '\0';
        s_ui_lat_up = s_ui_lat_dn = s_ui_lat_lt = s_ui_lat_rt = 0;
        s_strafe_lat_l = s_strafe_lat_r = 0;
        InterlockedExchange(&s_pad_snap.active, 0);
        s_pad_snap.ui_mask = 0u;
        return;
    }

    if (active_name && active_name[0]) {
        snprintf(s_active_pad_name, sizeof(s_active_pad_name), "%s", active_name);
    }

    const BwRuntimeConfig* cfg = BwCore_GetConfig();
    float dz = (cfg && cfg->gamepad_deadzone >= 0.05f && cfg->gamepad_deadzone <= 0.60f)
             ? cfg->gamepad_deadzone : 0.18f;
    int enter_t = (int)(dz * 32767.0f);
    if (enter_t < 1638) enter_t = 1638;

    /* Menu navigation stick hysteresis so slightly noisy sticks never double-skip */
    int ui_enter = enter_t < 9000 ? 9000 : enter_t;
    int ui_exit  = (int)(ui_enter * 0.72f);
    s_ui_lat_up = update_hysteresis(s_ui_lat_up, -(int)ly, ui_enter, ui_exit);
    s_ui_lat_dn = update_hysteresis(s_ui_lat_dn,  (int)ly, ui_enter, ui_exit);
    s_ui_lat_lt = update_hysteresis(s_ui_lat_lt, -(int)lx, ui_enter, ui_exit);
    s_ui_lat_rt = update_hysteresis(s_ui_lat_rt,  (int)lx, ui_enter, ui_exit);

    uint32_t ui = 0u;
    if (s_ui_lat_up || (btns & (1u << 11))) ui |= BW_PAD_UI_UP;
    if (s_ui_lat_dn || (btns & (1u << 12))) ui |= BW_PAD_UI_DOWN;
    if (s_ui_lat_lt || (btns & (1u << 13))) ui |= BW_PAD_UI_LEFT;
    if (s_ui_lat_rt || (btns & (1u << 14))) ui |= BW_PAD_UI_RIGHT;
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

const char* bw_input_get_active_pad_name(void) {
    return s_active_pad_name;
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
     * in all 4 MRInput device slots (stride 0x190). */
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

/* Safely apply proportional yaw (12-bit MR angle, + = right, - = left) to Player 0 in Ground 3D */
static void apply_player0_yaw_delta(float dyaw_f) {
    if (*(volatile int16_t*)0x00508c8cu != 2) return;
    if (*(volatile uint32_t*)0x004f8934u != 0u) return; /* SP paused */
    if (*(volatile uint32_t*)(0x0050abe0u + 0x1d4u) == 0u) return; /* Not spawned yet */
    if (*(volatile int16_t*)(0x0050abe0u + 0x168u) <= 0) return;   /* Dead */

    s_yaw_accum += dyaw_f;
    int32_t step = (int32_t)s_yaw_accum;
    if (step != 0) {
        s_yaw_accum -= (float)step;
        if (step >  512) step =  512;
        if (step < -512) step = -512;
        volatile int16_t* p_yaw = (volatile int16_t*)(0x0050abe0u + 0xFAu);
        *p_yaw = (int16_t)((int32_t)(*p_yaw) + step);
    }
}

/* Safely apply smooth camera pitch (0x0050a2d0) without freezing walking or fighting 0x0045f830! */
static void apply_camera_pitch_delta(float dpitch_f) {
    if (*(volatile int16_t*)0x00508c8cu != 2) return;
    if (*(volatile uint32_t*)0x004f8934u != 0u) return;
    if (*(volatile uint32_t*)0x0050a2dcu == 0u) return; /* Camera target ptr not ready */

    s_pitch_accum += dpitch_f;
    int32_t step = (int32_t)s_pitch_accum;
    if (step != 0) {
        s_pitch_accum -= (float)step;
        int32_t pitch = (int32_t)*(volatile int16_t*)0x0050a2d0u + step;
        if (pitch < -400) pitch = -400;
        if (pitch >  600) pitch =  600;
        *(volatile int16_t*)0x0050a2d0u = (int16_t)pitch;
        /* Keep 0x0045f830 in state 1 (normal follow) with 0x50a2b8=1 (inhibit slope auto-reset)
         * and 0x50a2b0=0 (NEVER hijack W/S walking into pitch!) */
        if (*(volatile int16_t*)0x0050a2d4u == 0) {
            *(volatile int16_t*)0x0050a2d4u = 1;
        }
        *(volatile int32_t*)0x0050a2b8u = 1;
        *(volatile int32_t*)0x0050a2b0u = 0;
    }
}

static void __stdcall bw_hook_dinput_poll(UINT uTimerID, UINT uMsg, DWORD_PTR dwUser,
                                          DWORD_PTR dw1, DWORD_PTR dw2) {
    (void)uTimerID; (void)uMsg; (void)dwUser; (void)dw1; (void)dw2;
    uint8_t* dik = (uint8_t*)0x005132c0;
    memset(dik, 0, 0x100);

    const BwRuntimeConfig* cfg = BwCore_GetConfig();

    /* Gate DIK pass-through and release mouse capture while modal Skirmish Hub / Options / Esc overlay is open */
    if (BwCore_IsOverlayModal()) {
        set_mouse_captured(0);
        memcpy((void*)0x00512b40, dik, 0x100);
        return;
    }

    /* Freeze movement/weapon inputs during MP 3-2-1 pre-match countdown or 3-second human respawn timer */
    if (*(volatile int16_t*)0x00508c8cu == 2 && BwCore_IsGameplayFrozen()) {
        set_mouse_captured(0);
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
        set_mouse_captured(0);
        memcpy((void*)0x00512b40, dik, 0x100);
        return;
    }

    HWND fg = p_GetForegroundWindow ? p_GetForegroundWindow() : s_hwnd;
    int focused = (!s_hwnd || !fg || fg == s_hwnd);
    int minimized = (s_hwnd && p_IsIconic && p_IsIconic(s_hwnd)) ? 1 : 0;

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
    int sp_paused = (*(volatile uint32_t*)0x004f8934u != 0u) ? 1 : 0;
    int osk_open = is_osk_visible_cached();
    int over_game = cursor_over_game_window();
    int modern = (!cfg || cfg->modern_controls != 0) ? 1 : 0;
    int mlook = cfg ? cfg->mouse_look_mode : BW_MOUSE_LOOK_FREE;

    /* Manage Free Mouse-Look capture: ONLY during live 3D gameplay when focused, not minimized,
     * cursor over the game window (never yanking off taskbar/2nd monitor), not in pad-only 2nd window,
     * not verify-frames headless, and NEVER when osk.exe / Touch Keyboard is visible! */
    int want_capture = (in_game && !sp_paused && focused && !minimized &&
                        !pad_only && !other_bw_focused && !osk_open &&
                        mlook == BW_MOUSE_LOOK_FREE &&
                        (s_mouse_captured || over_game) &&
                        (!cfg || cfg->cli_verify_frames == 0)) ? 1 : 0;
    set_mouse_captured(want_capture);

    /* Drain raw mouse deltas and apply proportional yaw + smooth pitch */
    LONG raw_dx = InterlockedExchange(&s_raw_dx, 0);
    LONG raw_dy = InterlockedExchange(&s_raw_dy, 0);
    int cam_vk = (cfg && cfg->keybinds[BW_ACT_CAMERA] > 0) ? cfg->keybinds[BW_ACT_CAMERA] : 'V';
    int hold_look_suppress_cam = (in_game && !sp_paused && focused && !minimized &&
                                  mlook == BW_MOUSE_LOOK_HOLD && key_down(cam_vk)) ? 1 : 0;
    if (in_game && !sp_paused && focused && !minimized && !pad_only && !other_bw_focused &&
        mlook != BW_MOUSE_LOOK_OFF) {
        int look_active = s_mouse_captured ||
                          (mlook == BW_MOUSE_LOOK_HOLD && (key_down(VK_MBUTTON) || key_down(cam_vk))) ||
                          (osk_open && key_down(VK_MBUTTON));
        if (look_active && (raw_dx != 0 || raw_dy != 0)) {
            if (raw_dx >  250) raw_dx =  250;
            if (raw_dx < -250) raw_dx = -250;
            if (raw_dy >  250) raw_dy =  250;
            if (raw_dy < -250) raw_dy = -250;
            float sens = (cfg && cfg->mouse_sens > 0.05f) ? cfg->mouse_sens : 1.0f;
            int inv_y  = (cfg && cfg->invert_y) ? -1 : 1;

            if (gs_now == 2) {
                /* Ground 3D: true proportional 360-degree yaw + smooth camera pitch.
                 * Verified BW.EXE 0x00461770 / 0x004803a0: increasing 0x50a2d0 pitches UP (-Y in MR coords),
                 * so mouse UP (raw_dy < 0) adds positive delta when invert_y == 0. */
                if (raw_dx != 0) apply_player0_yaw_delta((float)raw_dx * 2.4f * sens);
                if (raw_dy != 0) apply_camera_pitch_delta(-(float)raw_dy * 1.8f * sens * (float)inv_y);
            } else if (gs_now == 4) {
                /* Rescue Stage flight: map mouse movement to flight banking & altitude */
                if (raw_dx < -1) set_action_by_mask_va(dik, 0x004ba788u);
                if (raw_dx >  1) set_action_by_mask_va(dik, 0x004ba78cu);
                LONG eff_dy = raw_dy * inv_y;
                if (eff_dy < -1) set_action_by_mask_va(dik, 0x004ba790u);
                if (eff_dy >  1) set_action_by_mask_va(dik, 0x004ba794u);
            }
        }
    }

    /* Poll keyboard even when On-Screen Keyboard (osk.exe) is active, unless another BW window has focus;
     * gate LMB/RMB strictly on game focus. */
    if (!pad_only && !other_bw_focused && !minimized) {
        if (!in_game) {
            /* Menus / Title Screen: clean 1:1 arrow/Enter/Esc/Space navigation */
            if (key_down(VK_ESCAPE)) dik[DIK_ESCAPE] = 0x80;
            if (key_down(VK_RETURN)) dik[DIK_RETURN] = 0x80;
            if (key_down(VK_SPACE))  dik[DIK_SPACE]  = 0x80;
            if (key_down(VK_UP))     dik[DIK_UP]     = 0x80;
            if (key_down(VK_DOWN))   dik[DIK_DOWN]   = 0x80;
            if (key_down(VK_LEFT))   dik[DIK_LEFT]   = 0x80;
            if (key_down(VK_RIGHT))  dik[DIK_RIGHT]  = 0x80;
        } else if (!modern) {
            /* Authentic Classic 1998 Controls (Arrow keys, Left Ctrl Fire, C Special, Space Jump, Tab Transform) */
            if (key_down(VK_UP))       set_action_by_mask_va(dik, 0x004ba790u);
            if (key_down(VK_DOWN))     set_action_by_mask_va(dik, 0x004ba794u);
            if (key_down(VK_LEFT))     set_action_by_mask_va(dik, 0x004ba788u);
            if (key_down(VK_RIGHT))    set_action_by_mask_va(dik, 0x004ba78cu);
            if (key_down(VK_LCONTROL) || key_down(VK_RCONTROL) || key_down(VK_RETURN))
                                       set_action_by_mask_va(dik, 0x004ba798u);
            if (key_down('C'))         set_action_by_mask_va(dik, 0x004ba7a8u);
            if (key_down(VK_SPACE))    set_action_by_mask_va(dik, 0x004ba7a4u);
            if (key_down(VK_TAB) || key_down('T'))
                                       set_action_by_mask_va(dik, 0x004ba7acu);
            if (key_down('V'))         set_action_by_mask_va(dik, 0x004ba7b0u);
            if (key_down(VK_LSHIFT) || key_down(VK_RSHIFT))
                                       set_action_by_mask_va(dik, 0x004ba7b8u);
            if (key_down('Z'))         set_action_by_mask_va(dik, gs_now == 4 ? 0x004ba788u : 0x004ba7b4u);
            if (key_down('X'))         set_action_by_mask_va(dik, gs_now == 4 ? 0x004ba78cu : 0x004ba7bcu);
        } else {
            /* Modern In-Game 3D Controls: user-configured keybinds mapped to BW.EXE live bitmasks */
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
            int mouse_btn_ok = (focused && (s_mouse_captured || over_game)) ? 1 : 0;
            for (int a = 0; a < BW_ACTION_COUNT; a++) {
                if (a == BW_ACT_CAMERA && hold_look_suppress_cam) continue;
                int vk = (cfg && cfg->keybinds[a] > 0) ? cfg->keybinds[a] : k_def_vk[a];
                int is_mouse = (vk == VK_LBUTTON || vk == VK_RBUTTON || vk == VK_MBUTTON ||
                                vk == VK_XBUTTON1 || vk == VK_XBUTTON2) ? 1 : 0;
                if (is_mouse && !mouse_btn_ok) continue;
                if (key_down(vk)) {
                    /* Rescue Stage (gs==4) steers via Turn Left/Right (0x4ba788/0x4ba78c), not Strafe! */
                    uintptr_t mva = k_act_mask[a];
                    if (gs_now == 4) {
                        if (a == BW_ACT_STRAFE_L) mva = 0x004ba788u;
                        else if (a == BW_ACT_STRAFE_R) mva = 0x004ba78cu;
                    }
                    set_action_by_mask_va(dik, mva);
                }
            }
            /* Convenience secondary defaults (Arrows Up/Down, LMB/RMB fire/special when over game window) */
            if (key_down(VK_UP))                       set_action_by_mask_va(dik, 0x004ba790u);
            if (key_down(VK_DOWN))                     set_action_by_mask_va(dik, 0x004ba794u);
            if (key_down(VK_RETURN))                   set_action_by_mask_va(dik, 0x004ba798u);
            if (mouse_btn_ok && key_down(VK_LBUTTON))  set_action_by_mask_va(dik, 0x004ba798u);
            if (mouse_btn_ok && key_down(VK_RBUTTON))  set_action_by_mask_va(dik, 0x004ba7a8u);
        }
    }

    /* Gamepad Input (thread-safe main-thread snapshot; active whenever not minimized and not another BW window) */
    if (s_pad_snap.active && !minimized && (!other_bw_focused || pad_only)) {
        float dz = (cfg && cfg->gamepad_deadzone >= 0.05f && cfg->gamepad_deadzone <= 0.60f)
                 ? cfg->gamepad_deadzone : 0.18f;
        int thresh = (int)(dz * 32767.0f);
        if (thresh < 1638) thresh = 1638;
        int exit_t = (int)(dz * 0.72f * 32767.0f);

        int16_t  lx   = s_pad_snap.lx;
        int16_t  ly   = s_pad_snap.ly;
        int16_t  rx   = s_pad_snap.rx;
        int16_t  ry   = s_pad_snap.ry;
        int16_t  lt   = s_pad_snap.lt;
        int16_t  rt   = s_pad_snap.rt;
        uint32_t btns = s_pad_snap.buttons;

        if (!in_game) {
            /* Native Title / Frontend Menus: hysteresis-filtered Left Stick + D-Pad + A/Start + B/Back */
            if (s_ui_lat_up || (btns & (1u << 11))) dik[DIK_UP]     = 0x80;
            if (s_ui_lat_dn || (btns & (1u << 12))) dik[DIK_DOWN]   = 0x80;
            if (s_ui_lat_lt || (btns & (1u << 13))) dik[DIK_LEFT]   = 0x80;
            if (s_ui_lat_rt || (btns & (1u << 14))) dik[DIK_RIGHT]  = 0x80;
            if (btns & ((1u << 0) | (1u << 6)))     dik[DIK_RETURN] = 0x80; /* A or Start */
            if (btns & ((1u << 1) | (1u << 4)))     dik[DIK_ESCAPE] = 0x80; /* B or Back */
        } else {
            float sens  = (cfg && cfg->mouse_sens > 0.05f) ? cfg->mouse_sens : 1.0f;
            int   inv_y = (cfg && cfg->invert_y) ? -1 : 1;

            /* Left Stick Y + D-Pad Up/Down -> Forward / Backward (or Climb / Dive in Rescue Stage) */
            if (ly < -thresh || (btns & (1u << 11))) set_action_by_mask_va(dik, 0x004ba790u);
            if (ly >  thresh || (btns & (1u << 12))) set_action_by_mask_va(dik, 0x004ba794u);

            /* Left Stick X: hysteresis-filtered Strafe in Ground 3D (prevents dodge-roll spam!),
             * and Turn Left/Right in Rescue Stage (0x00468c95). */
            s_strafe_lat_l = update_hysteresis(s_strafe_lat_l, -(int)lx, thresh, exit_t);
            s_strafe_lat_r = update_hysteresis(s_strafe_lat_r,  (int)lx, thresh, exit_t);
            if (gs_now == 4) {
                if (s_strafe_lat_l || rx < -thresh || (btns & (1u << 13))) set_action_by_mask_va(dik, 0x004ba788u);
                if (s_strafe_lat_r || rx >  thresh || (btns & (1u << 14))) set_action_by_mask_va(dik, 0x004ba78cu);
                int eff_ry = (int)ry * inv_y;
                if (eff_ry < -thresh) set_action_by_mask_va(dik, 0x004ba790u);
                if (eff_ry >  thresh) set_action_by_mask_va(dik, 0x004ba794u);
            } else {
                if (s_strafe_lat_l) set_action_by_mask_va(dik, 0x004ba7b4u);
                if (s_strafe_lat_r) set_action_by_mask_va(dik, 0x004ba7bcu);

                /* D-Pad Left/Right -> classic digital Turn Left/Right */
                if (btns & (1u << 13)) set_action_by_mask_va(dik, 0x004ba788u);
                if (btns & (1u << 14)) set_action_by_mask_va(dik, 0x004ba78cu);

                /* Right Stick X -> smooth proportional analog yaw curve on Player 0 */
                int arx = (rx < 0) ? -(int)rx : (int)rx;
                if (arx > thresh) {
                    float norm = (float)(arx - thresh) / (float)(32767 - thresh);
                    if (norm > 1.0f) norm = 1.0f;
                    float curved = norm * (0.45f + 0.55f * norm);
                    float sign = (rx < 0) ? -1.0f : 1.0f;
                    apply_player0_yaw_delta(sign * curved * 56.0f * sens);
                }

                /* Right Stick Y -> smooth camera pitch without freezing walking
                 * (Stick UP ry < 0 increases 0x50a2d0 to look UP when invert_y == 0) */
                int ary = (ry < 0) ? -(int)ry : (int)ry;
                if (ary > thresh) {
                    float norm = (float)(ary - thresh) / (float)(32767 - thresh);
                    if (norm > 1.0f) norm = 1.0f;
                    float curved = norm * (0.45f + 0.55f * norm);
                    float sign = (ry < 0) ? -1.0f : 1.0f;
                    apply_camera_pitch_delta(-sign * curved * 16.0f * sens * (float)inv_y);
                }
            }

            /* Triggers & Face/Shoulder Buttons (lowered trigger threshold 4000 for crisp response) */
            if (rt > 4000 || (btns & ((1u << 2) | (1u << 10)))) set_action_by_mask_va(dik, 0x004ba798u); /* RT/X/RB = Fire */
            if (lt > 4000 || (btns & ((1u << 1) | (1u << 9))))  set_action_by_mask_va(dik, 0x004ba7a8u); /* LT/B/LB = Special */
            if (btns & (1u << 0))                               set_action_by_mask_va(dik, 0x004ba7a4u); /* A = Jump / Hover */
            if (btns & (1u << 3))                               set_action_by_mask_va(dik, 0x004ba7acu); /* Y = Transform */
            if (btns & ((1u << 4) | (1u << 8)))                 set_action_by_mask_va(dik, 0x004ba7b0u); /* Back/R3 = Camera */
            if (btns & (1u << 7))                               set_action_by_mask_va(dik, 0x004ba7b8u); /* L3 = Sidestep */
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
    set_mouse_captured(0);
    if (s_hwnd && s_orig_wndproc && p_SetWindowLongA) {
        p_SetWindowLongA(s_hwnd, GWL_WNDPROC, (LONG)(uintptr_t)s_orig_wndproc);
        s_orig_wndproc = NULL;
    }
    s_hwnd = NULL;
    InterlockedExchange(&s_pad_snap.active, 0);
    s_pad_snap.ui_mask = 0u;
    s_active_pad_name[0] = '\0';
    for (int i = 0; i < BW_MAX_PADS; i++) {
        if (s_pads[i].in_use) close_pad_slot(i);
    }
    if (s_sdl2 && s_sdl2_inited && p_SDL_QuitSubSystem) {
        p_SDL_QuitSubSystem(SDL_INIT_JOYSTICK | SDL_INIT_GAMECONTROLLER);
        s_sdl2_inited = 0;
    }
}
