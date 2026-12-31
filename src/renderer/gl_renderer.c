/*
 * BWD3D16R.DLL – Native Win32 WGL OpenGL Renderer (MRD3DSetupRenderer)
 * Phase 2A Contracts:
 *   - Undecorated __stdcall MRD3DSetupRenderer (via bwd3d16r.def + --kill-at)
 *   - 21-DWORD (0x54-byte) MR_RENDERER_VTABLE, all 17 active functions __cdecl
 *   - 14 non-NULL MR_TEX_PAGE* entries at vtable[+0x00]
 *   - Reads runtime config via BwCore_GetConfig() exported by bw_mp_core.dll
 *   - Never installs GWL_WNDPROC (resident bw_mp_core.dll owns WndProc!)
 *   - Strips WS_EX_TOPMOST (HWND_NOTOPMOST) on InitRenderer
 *   - ShutdownRenderer clears win_ctx->flags (+0x48) & runs glDelete* BEFORE WGL teardown
 */
#include "renderer/bw_mr_types.h"
#include "renderer/gl_gfx_fx.h"
#include "common/bw_config.h"
#include "ui/skirmish_ui.h"
#include <GL/gl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef const BwRuntimeConfig* (__cdecl *BwCoreGetConfigFn)(void);
typedef void (__cdecl *BwCoreLogFn)(const char* fmt, ...);
typedef void (__cdecl *BwOverlayPresentFn)(void);
typedef void (__cdecl *BwOverlayRenderFn)(int w, int h);
typedef void (__cdecl *BwCoreRegOverlayFn)(BwOverlayPresentFn, BwOverlayRenderFn);
typedef void (__cdecl *BwFmvPresentRgbFn)(const uint8_t* rgb24, int w, int h);
typedef void (__cdecl *BwCoreRegFmvFn)(BwFmvPresentRgbFn);
typedef int  (__cdecl *BwCoreIntFn)(void);
typedef void (__cdecl *BwCoreVoidFn)(void);
typedef void (__cdecl *BwCoreUserDumpFn)(const char* json_path, uint32_t frame_count);
typedef const BwSkirmishHudState* (__cdecl *BwCoreGetHudFn)(void);
typedef const BwSettingsMenuState* (__cdecl *BwCoreGetSettingsFn)(void);

static uint8_t*            s_win_ctx = NULL;
static MR_HOST_CALLBACKS   s_host_cb;
static HWND                s_hwnd = NULL;
static HDC                 s_hdc  = NULL;
static HGLRC               s_hglrc = NULL;
static int                 s_logical_w = 640;
static int                 s_logical_h = 480;
static float               s_clear_r = 0.0f;
static float               s_clear_g = 0.0f;
static float               s_clear_b = 0.0f;
static GLuint              s_backdrop_tex = 0;
static int                 s_backdrop_active = 0;
static GLuint              s_persist_tex = 0;
static int                 s_persist_w = 0;
static int                 s_persist_h = 0;
static int                 s_persist_valid = 0;
static GLuint              s_fmv_tex = 0;
static int                 s_fmv_tex_w = 0;
static int                 s_fmv_tex_h = 0;
static uint32_t            s_frame_count = 0;
static uint32_t            s_arena_frame_count = 0;
static const BwRuntimeConfig* s_cfg = NULL;
static BwCoreLogFn         s_log = NULL;
static BwCoreRegOverlayFn  s_reg_overlay = NULL;
static BwCoreIntFn         s_is_arena_active = NULL;
static BwCoreVoidFn        s_flush_telemetry = NULL;
static BwCoreUserDumpFn    s_write_user_dump = NULL;
static BwCoreGetHudFn      s_get_hud_state = NULL;
static BwCoreGetSettingsFn s_get_settings_state = NULL;

static void __cdecl overlay_render_cb(int w, int h) {
    if (!s_get_hud_state) return;
    const BwSkirmishHudState* hud = s_get_hud_state();
    const BwSettingsMenuState* settings = s_get_settings_state ? s_get_settings_state() : NULL;
    if (hud) bw_overlay_render(w, h, hud, settings);
}

static void restore_persist_backbuffer(void);
static void draw_active_backdrop(void);

static void __cdecl overlay_present_cb(void) {
    if (!s_hdc || !s_hglrc || !s_hwnd) return;
    wglMakeCurrent(s_hdc, s_hglrc);
    /* Modal overlays (Multiplayer Hub / Frontend Options) may be entered mid-frame while an MSAA/Scene FBO
     * is bound; always unbind back to FBO 0 before clearing and presenting! */
    bw_gfx_bind_default_fbo();
    RECT rc;
    GetClientRect(s_hwnd, &rc);
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    if (w > 0 && h > 0) {
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        if (s_persist_valid && s_persist_tex != 0) {
            restore_persist_backbuffer();
        } else if (s_backdrop_active && s_backdrop_tex != 0) {
            draw_active_backdrop();
        }
        overlay_render_cb(w, h);
    }
    SwapBuffers(s_hdc);
}

static int init_wgl(HWND hwnd);

static void __cdecl fmv_present_rgb_cb(const uint8_t* rgb24, int fw, int fh) {
    if (!rgb24 || fw <= 0 || fh <= 0) return;
    if (!s_hglrc && s_win_ctx) {
        HWND hw = *(HWND*)(s_win_ctx + 0x04);
        if (hw) init_wgl(hw);
    }
    if (!s_hdc || !s_hglrc || !s_hwnd) return;
    wglMakeCurrent(s_hdc, s_hglrc);
    RECT rc;
    GetClientRect(s_hwnd, &rc);
    int cw = rc.right - rc.left;
    int ch = rc.bottom - rc.top;
    if (cw <= 0 || ch <= 0) return;

    GLint prev_vp[4] = { 0 };
    GLint prev_tex = 0, prev_unpack = 4;
    GLboolean prev_blend = glIsEnabled(GL_BLEND);
    GLboolean prev_depth = glIsEnabled(GL_DEPTH_TEST);
    GLboolean prev_cull  = glIsEnabled(GL_CULL_FACE);
    GLboolean prev_tex2d = glIsEnabled(GL_TEXTURE_2D);
    glGetIntegerv(GL_VIEWPORT, prev_vp);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &prev_tex);
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &prev_unpack);

    if (!s_fmv_tex) {
        glGenTextures(1, &s_fmv_tex);
        s_fmv_tex_w = 0; s_fmv_tex_h = 0;
    }
    glBindTexture(GL_TEXTURE_2D, s_fmv_tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    if (s_fmv_tex_w != fw || s_fmv_tex_h != fh) {
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB8, fw, fh, 0, GL_RGB, GL_UNSIGNED_BYTE, rgb24);
        s_fmv_tex_w = fw; s_fmv_tex_h = fh;
    } else {
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, fw, fh, GL_RGB, GL_UNSIGNED_BYTE, rgb24);
    }

    glViewport(0, 0, cw, ch);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    /* 4:3 pillarboxed presentation inside any aspect ratio window */
    int dst_w = cw, dst_h = ch;
    int dst_x = 0, dst_y = 0;
    if (cw * 3 > ch * 4) {
        dst_w = (ch * 4) / 3;
        dst_x = (cw - dst_w) / 2;
    } else if (ch * 4 > cw * 3) {
        dst_h = (cw * 3) / 4;
        dst_y = (ch - dst_h) / 2;
    }
    glViewport(dst_x, dst_y, dst_w, dst_h);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glEnable(GL_TEXTURE_2D);

    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glLoadIdentity();
    glOrtho(0.0, 1.0, 1.0, 0.0, -1.0, 1.0);
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();

    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    glBegin(GL_QUADS);
    glTexCoord2f(0.0f, 0.0f); glVertex2f(0.0f, 0.0f);
    glTexCoord2f(1.0f, 0.0f); glVertex2f(1.0f, 0.0f);
    glTexCoord2f(1.0f, 1.0f); glVertex2f(1.0f, 1.0f);
    glTexCoord2f(0.0f, 1.0f); glVertex2f(0.0f, 1.0f);
    glEnd();

    glPopMatrix();
    glMatrixMode(GL_PROJECTION);
    glPopMatrix();
    glMatrixMode(GL_MODELVIEW);

    SwapBuffers(s_hdc);

    glPixelStorei(GL_UNPACK_ALIGNMENT, prev_unpack);
    glBindTexture(GL_TEXTURE_2D, (GLuint)prev_tex);
    glViewport(prev_vp[0], prev_vp[1], prev_vp[2], prev_vp[3]);
    if (prev_blend) glEnable(GL_BLEND); else glDisable(GL_BLEND);
    if (prev_depth) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST);
    if (prev_cull)  glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE);
    if (prev_tex2d) glEnable(GL_TEXTURE_2D); else glDisable(GL_TEXTURE_2D);
}

static void resolve_core_api(void) {
    if (s_cfg && s_log) return;
    HMODULE hcore = GetModuleHandleA("bw_mp_core.dll");
    if (!hcore) return;
    BwCoreGetConfigFn get_cfg = (BwCoreGetConfigFn)GetProcAddress(hcore, "BwCore_GetConfig");
    if (get_cfg) s_cfg = get_cfg();
    s_log             = (BwCoreLogFn)GetProcAddress(hcore, "BwCore_Log");
    s_reg_overlay     = (BwCoreRegOverlayFn)GetProcAddress(hcore, "BwCore_RegisterOverlayCallbacks");
    s_is_arena_active = (BwCoreIntFn)GetProcAddress(hcore, "BwCore_IsArenaActive");
    s_flush_telemetry = (BwCoreVoidFn)GetProcAddress(hcore, "BwCore_FlushTelemetry");
    s_write_user_dump = (BwCoreUserDumpFn)GetProcAddress(hcore, "BwCore_WriteUserDump");
    s_get_hud_state      = (BwCoreGetHudFn)GetProcAddress(hcore, "BwCore_GetSkirmishHudState");
    s_get_settings_state = (BwCoreGetSettingsFn)GetProcAddress(hcore, "BwCore_GetSettingsMenuState");
    if (s_reg_overlay) {
        s_reg_overlay(overlay_present_cb, overlay_render_cb);
    }
    BwCoreRegFmvFn reg_fmv = (BwCoreRegFmvFn)GetProcAddress(hcore, "BwCore_RegisterFmvPresenter");
    if (reg_fmv) {
        reg_fmv(fmv_present_rgb_cb);
    }
}

typedef BOOL (WINAPI *PFNWGLSWAPINTERVALEXTPROC)(int interval);
static PFNWGLSWAPINTERVALEXTPROC s_wglSwapIntervalEXT = NULL;
static uint32_t s_applied_display_rev = 0xFFFFFFFFu;
static int      s_applied_vsync       = -1;

typedef struct BwMonEnumCtx {
    int  target_idx;
    int  cur_idx;
    RECT rc;
    int  found;
} BwMonEnumCtx;

static BOOL CALLBACK bw_mon_enum_cb(HMONITOR hmon, HDC hdc, LPRECT lprc, LPARAM lparam) {
    (void)hdc;
    (void)lprc;
    BwMonEnumCtx* ctx = (BwMonEnumCtx*)lparam;
    if (!ctx) return FALSE;
    if (ctx->cur_idx == ctx->target_idx) {
        MONITORINFO mi;
        memset(&mi, 0, sizeof(mi));
        mi.cbSize = sizeof(mi);
        if (GetMonitorInfoA(hmon, &mi)) {
            ctx->rc = mi.rcMonitor;
            ctx->found = 1;
        }
        return FALSE;
    }
    ctx->cur_idx++;
    return TRUE;
}

static void get_target_monitor_rect(HWND hwnd, int mon_idx, RECT* out_rc) {
    BwMonEnumCtx ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.target_idx = (mon_idx >= 0) ? mon_idx : 0;
    EnumDisplayMonitors(NULL, NULL, bw_mon_enum_cb, (LPARAM)&ctx);
    if (ctx.found) {
        *out_rc = ctx.rc;
        return;
    }
    HMONITOR hmon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi;
    memset(&mi, 0, sizeof(mi));
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoA(hmon, &mi)) {
        *out_rc = mi.rcMonitor;
    } else {
        out_rc->left = 0; out_rc->top = 0;
        out_rc->right = 1280; out_rc->bottom = 960;
    }
}

static int s_window_placed = 0;

static void apply_window_style_initial(HWND hwnd) {
    if (!hwnd) return;
    resolve_core_api();

    int mode  = (s_cfg) ? s_cfg->video_mode : BW_VIDEO_BORDERLESS;
    int req_w = (s_cfg && s_cfg->cli_has_size) ? s_cfg->cli_width : (s_cfg ? s_cfg->width : 1280);
    int req_h = (s_cfg && s_cfg->cli_has_size) ? s_cfg->cli_height : (s_cfg ? s_cfg->height : 960);
    int mon_i = (s_cfg && s_cfg->cli_monitor >= 0) ? s_cfg->cli_monitor : (s_cfg ? s_cfg->monitor_idx : 0);

    RECT mrc;
    get_target_monitor_rect(hwnd, mon_i, &mrc);
    int mw = mrc.right - mrc.left;
    int mh = mrc.bottom - mrc.top;

    /* Strip WS_EX_TOPMOST set by retail Win32Init (0x0048aef8) */
    LONG ex = GetWindowLongA(hwnd, GWL_EXSTYLE);
    ex &= ~WS_EX_TOPMOST;
    SetWindowLongA(hwnd, GWL_EXSTYLE, ex);

    const char* env_hl = getenv("BW_HEADLESS");
    int headless = ((s_cfg && s_cfg->cli_verify_frames > 0) ||
                    (env_hl && strcmp(env_hl, "1") == 0)) ? 1 : 0;

    if (mode == BW_VIDEO_WINDOWED || headless) {
        DWORD style = headless ? (WS_OVERLAPPEDWINDOW & ~WS_VISIBLE) : (WS_OVERLAPPEDWINDOW | WS_VISIBLE);
        SetWindowLongA(hwnd, GWL_STYLE, (LONG)style);
        RECT rc = { 0, 0, req_w, req_h };
        AdjustWindowRectEx(&rc, style, FALSE, (DWORD)ex);
        int ww = rc.right - rc.left;
        int wh = rc.bottom - rc.top;
        int x, y;
        RECT cur_wr;
        if (s_cfg && s_cfg->cli_has_pos) {
            x = s_cfg->cli_pos_x;
            y = s_cfg->cli_pos_y;
        } else if (s_window_placed && GetWindowRect(hwnd, &cur_wr)) {
            /* Preserve user's / 2-screen tiled window position across mr_create_display() transitions */
            x = cur_wr.left;
            y = cur_wr.top;
        } else {
            x = mrc.left + (mw - ww) / 2;
            y = mrc.top  + (mh - wh) / 2;
        }
        if (x < mrc.left) x = mrc.left;
        if (y < mrc.top)  y = mrc.top;
        UINT swp_flags = headless ? (SWP_FRAMECHANGED | SWP_NOACTIVATE | SWP_HIDEWINDOW)
                                  : (SWP_FRAMECHANGED | SWP_SHOWWINDOW);
        SetWindowPos(hwnd, HWND_NOTOPMOST, x, y, ww, wh, swp_flags);
        s_window_placed = 1;
    } else {
        /* Borderless / Fullscreen on selected monitor */
        SetWindowLongA(hwnd, GWL_STYLE, (LONG)(WS_POPUP | WS_VISIBLE));
        SetWindowPos(hwnd, HWND_NOTOPMOST,
                     mrc.left, mrc.top, mw, mh,
                     SWP_FRAMECHANGED | SWP_SHOWWINDOW);
        s_window_placed = 1;
    }
}

static void sync_live_display_settings(void) {
    if (!s_cfg || !s_hglrc) return;
    if (s_applied_display_rev == s_cfg->display_revision) return;
    int first_apply = (s_applied_display_rev == 0xFFFFFFFFu) ? 1 : 0;
    s_applied_display_rev = s_cfg->display_revision;

    if (!first_apply && s_hwnd && !s_cfg->cli_video_override) {
        apply_window_style_initial(s_hwnd);
    }
    if (!first_apply) {
        bw_tex_mark_all_dirty();
    }
    if (!s_wglSwapIntervalEXT) {
        s_wglSwapIntervalEXT = (PFNWGLSWAPINTERVALEXTPROC)wglGetProcAddress("wglSwapIntervalEXT");
    }
    if (s_wglSwapIntervalEXT && s_applied_vsync != s_cfg->vsync) {
        s_wglSwapIntervalEXT(s_cfg->vsync ? 1 : 0);
        s_applied_vsync = s_cfg->vsync;
    }
    bw_tex_set_filter(s_cfg->texture_filter);
    bw_tex_set_anisotropy(s_cfg->gfx_aniso);
    bw_gfx_set_config(s_cfg->gfx_msaa, s_cfg->gfx_bloom, s_cfg->gfx_lights);
    bw_ot_set_display_modes(s_cfg->aspect_mode, s_cfg->hud_layout, s_cfg->fog_mode, s_cfg->ps1_hud_contrast);
}

static int init_wgl(HWND hwnd) {
    if (!hwnd) return 0;
    s_hwnd = hwnd;
    apply_window_style_initial(hwnd);

    s_hdc = GetDC(hwnd);
    if (!s_hdc) return 0;

    PIXELFORMATDESCRIPTOR pfd;
    memset(&pfd, 0, sizeof(pfd));
    pfd.nSize        = sizeof(pfd);
    pfd.nVersion     = 1;
    pfd.dwFlags      = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType   = PFD_TYPE_RGBA;
    pfd.cColorBits   = 32;
    pfd.cAlphaBits   = 8;
    pfd.cDepthBits   = 24;
    pfd.iLayerType   = PFD_MAIN_PLANE;

    int pf = ChoosePixelFormat(s_hdc, &pfd);
    if (pf == 0 || !SetPixelFormat(s_hdc, pf, &pfd)) {
        ReleaseDC(hwnd, s_hdc);
        s_hdc = NULL;
        return 0;
    }

    s_hglrc = wglCreateContext(s_hdc);
    if (!s_hglrc || !wglMakeCurrent(s_hdc, s_hglrc)) {
        if (s_hglrc) wglDeleteContext(s_hglrc);
        s_hglrc = NULL;
        ReleaseDC(hwnd, s_hdc);
        s_hdc = NULL;
        return 0;
    }

    bw_ot_init();
    bw_gfx_init();
    s_applied_display_rev = 0xFFFFFFFFu;
    s_applied_vsync = -1;
    sync_live_display_settings();
    if (s_log) s_log("[BWD3D16R] WGL OpenGL context active (%s)\n", (const char*)glGetString(GL_VERSION));
    return 1;
}

/* =============================================================================
 * 17 Active MR_RENDERER_VTABLE Callbacks (All __cdecl)
 * ============================================================================= */
static int __cdecl mr_create_display(void) {
    resolve_core_api();
    if (s_log) s_log("[BWD3D16R] mr_create_display win_ctx=%p hwnd=%p\n",
                     s_win_ctx, s_win_ctx ? *(HWND*)(s_win_ctx + 0x04) : NULL);
    if (!s_win_ctx) return 0;
    /* Set ARGB1555 pixel format masks at win_ctx+0x2c..0x32 so BW.EXE writes color-key alpha */
    *(uint16_t*)(s_win_ctx + 0x2c) = 0x7C00u; /* R */
    *(uint16_t*)(s_win_ctx + 0x2e) = 0x03E0u; /* G */
    *(uint16_t*)(s_win_ctx + 0x30) = 0x001Fu; /* B */
    *(uint16_t*)(s_win_ctx + 0x32) = 0x8000u; /* A */
    *(uint32_t*)(s_win_ctx + 0x48) |= 0x03u;  /* active + ready flags */

    HWND hwnd = *(HWND*)(s_win_ctx + 0x04);
    if (!s_hglrc && hwnd) {
        if (!init_wgl(hwnd)) return 0;
    }
    return 1;
}

static void __cdecl mr_destroy_display(void) {
    if (s_hglrc) {
        wglMakeCurrent(s_hdc, s_hglrc);
        if (s_backdrop_tex != 0) {
            glBindTexture(GL_TEXTURE_2D, 0);
            glDeleteTextures(1, &s_backdrop_tex);
            s_backdrop_tex = 0;
        }
        s_backdrop_active = 0;
        if (s_persist_tex != 0) {
            glBindTexture(GL_TEXTURE_2D, 0);
            glDeleteTextures(1, &s_persist_tex);
            s_persist_tex = 0;
        }
        s_persist_w = 0;
        s_persist_h = 0;
        s_persist_valid = 0;
        if (s_fmv_tex != 0) {
            glBindTexture(GL_TEXTURE_2D, 0);
            glDeleteTextures(1, &s_fmv_tex);
            s_fmv_tex = 0;
            s_fmv_tex_w = 0;
            s_fmv_tex_h = 0;
        }
        bw_tex_shutdown();
        bw_gfx_shutdown();
        bw_ot_shutdown();
        bw_overlay_shutdown();
        wglMakeCurrent(NULL, NULL);
        wglDeleteContext(s_hglrc);
        s_hglrc = NULL;
    }
    if (s_hdc && s_hwnd) {
        ReleaseDC(s_hwnd, s_hdc);
        s_hdc = NULL;
    }
}

static void draw_active_backdrop(void) {
    if (!s_backdrop_active || s_backdrop_tex == 0 || !s_hwnd) return;
    RECT rc;
    GetClientRect(s_hwnd, &rc);
    int win_w = rc.right - rc.left;
    int win_h = rc.bottom - rc.top;
    if (win_w <= 0 || win_h <= 0) return;

    int vp_w = win_w, vp_h = (win_w * 3) / 4;
    if (vp_h > win_h) { vp_h = win_h; vp_w = (win_h * 4) / 3; }
    int vp_x = (win_w - vp_w) / 2;
    int vp_y = (win_h - vp_h) / 2;

    glViewport(vp_x, vp_y, vp_w, vp_h);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0.0, 1.0, 1.0, 0.0, -1.0, 1.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_ALPHA_TEST);
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, s_backdrop_tex);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    glBegin(GL_QUADS);
    glTexCoord2f(0.0f, 0.0f); glVertex2f(0.0f, 0.0f);
    glTexCoord2f(1.0f, 0.0f); glVertex2f(1.0f, 0.0f);
    glTexCoord2f(1.0f, 1.0f); glVertex2f(1.0f, 1.0f);
    glTexCoord2f(0.0f, 1.0f); glVertex2f(0.0f, 1.0f);
    glEnd();
    glBindTexture(GL_TEXTURE_2D, 0);
}

static void capture_persist_backbuffer(int w, int h) {
    if (!s_hglrc || w <= 0 || h <= 0) return;
    if (s_persist_tex == 0) {
        glGenTextures(1, &s_persist_tex);
    }
    glBindTexture(GL_TEXTURE_2D, s_persist_tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glReadBuffer(GL_BACK);
    if (w != s_persist_w || h != s_persist_h) {
        glCopyTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 0, 0, w, h, 0);
        s_persist_w = w;
        s_persist_h = h;
    } else {
        glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, w, h);
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    s_persist_valid = 1;
}

static void restore_persist_backbuffer(void) {
    if (!s_persist_valid || s_persist_tex == 0 || !s_hwnd) return;
    RECT rc;
    GetClientRect(s_hwnd, &rc);
    int win_w = rc.right - rc.left;
    int win_h = rc.bottom - rc.top;
    if (win_w <= 0 || win_h <= 0) return;

    glViewport(0, 0, win_w, win_h);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0.0, 1.0, 0.0, 1.0, -1.0, 1.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_ALPHA_TEST);
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, s_persist_tex);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    glBegin(GL_QUADS);
    glTexCoord2f(0.0f, 0.0f); glVertex2f(0.0f, 0.0f);
    glTexCoord2f(1.0f, 0.0f); glVertex2f(1.0f, 0.0f);
    glTexCoord2f(1.0f, 1.0f); glVertex2f(1.0f, 1.0f);
    glTexCoord2f(0.0f, 1.0f); glVertex2f(0.0f, 1.0f);
    glEnd();
    glBindTexture(GL_TEXTURE_2D, 0);
}

static void __cdecl mr_clear_viewport(void) {
    if (!s_hglrc) return;
    /* Retail BW.EXE MRDisableClearScreen (0x004816d0) sets *(uint32_t*)(win_ctx + 0x60) = 0
     * during LoadingScreenInit (0x004450c0) and FrontendDirtyRectClear (0x0041cfe0) so static
     * Megatron loading art and the Beast Wars Title Logo persist across frames. */
    uint32_t clear_enabled = s_win_ctx ? *(const uint32_t*)(s_win_ctx + 0x60) : 1u;
    if (clear_enabled == 0u && s_persist_valid) {
        glClear(GL_DEPTH_BUFFER_BIT);
        restore_persist_backbuffer();
        return;
    }
    if (clear_enabled != 0u) {
        s_persist_valid = 0;
    }
    int cw = 640, ch = 480;
    if (s_hwnd) {
        RECT rc;
        GetClientRect(s_hwnd, &rc);
        if (rc.right > rc.left && rc.bottom > rc.top) {
            cw = rc.right - rc.left;
            ch = rc.bottom - rc.top;
        }
    }
    int16_t gs = *(volatile int16_t*)0x00508c8cu;
    int in_3d_game = (gs == 2 || gs == 4) ? 1 : 0;
    bw_gfx_begin_frame(cw, ch, s_clear_r, s_clear_g, s_clear_b, in_3d_game, (clear_enabled != 0u) ? 1 : 0);
    if (s_backdrop_active) {
        draw_active_backdrop();
    }
}

static void __cdecl mr_wait_blit(int arg) {
    (void)arg;
}

static void __cdecl mr_flip_present(void) {
    if (!s_hdc || !s_hglrc) return;
    wglMakeCurrent(s_hdc, s_hglrc);
    sync_live_display_settings();
    s_frame_count++;

    if (bw_gfx_is_scene_fbo_active()) {
        bw_gfx_composite_scene();
    }

    /* Render Skirmish HUD / Scoreboard overlay BEFORE glReadPixels & SwapBuffers */
    int w = 0, h = 0;
    if (s_hwnd) {
        RECT rc;
        GetClientRect(s_hwnd, &rc);
        w = rc.right - rc.left;
        h = rc.bottom - rc.top;
    }
    if (w > 0 && h > 0) {
        /* Capture the clean scene backbuffer BEFORE drawing our custom overlay so modal menus
         * (Frontend Options, Pause, Settings Hub) float over the live game frame with zero dimming. */
        if (w > 0 && h > 0) {
            capture_persist_backbuffer(w, h);
        }
        overlay_render_cb(w, h);
    }

    /* Frogger-style F12 Diagnostic Capture: saves lossless PNG + JSON state dump under user_dumps/ */
    static int s_prev_f12 = 0;
    int f12_now = (GetAsyncKeyState(VK_F12) & 0x8000) ? 1 : 0;
    if (f12_now && !s_prev_f12 && w > 0 && h > 0) {
        char dump_dir[600];
        if (s_cfg && s_cfg->runtime_dir[0]) {
            snprintf(dump_dir, sizeof(dump_dir), "%s\\user_dumps", s_cfg->runtime_dir);
        } else {
            snprintf(dump_dir, sizeof(dump_dir), "user_dumps");
        }
        CreateDirectoryA(dump_dir, NULL);
        SYSTEMTIME st;
        GetLocalTime(&st);
        char png_path[640], json_path[640];
        snprintf(png_path, sizeof(png_path), "%s\\dump_%04u%02u%02u_%02u%02u%02u_f%04u.png",
                 dump_dir, st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, (unsigned)s_frame_count);
        snprintf(json_path, sizeof(json_path), "%s\\dump_%04u%02u%02u_%02u%02u%02u_f%04u.json",
                 dump_dir, st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, (unsigned)s_frame_count);
        uint8_t* px = (uint8_t*)malloc((size_t)w * (size_t)h * 4u);
        if (px) {
            glReadBuffer(GL_BACK);
            glPixelStorei(GL_PACK_ALIGNMENT, 1);
            glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px);
            bw_capture_save_png(png_path, w, h, px);
            free(px);
        }
        if (s_write_user_dump) {
            s_write_user_dump(json_path, s_frame_count);
        }
    }
    s_prev_f12 = f12_now;

    int arena_active = (s_is_arena_active && s_is_arena_active()) ? 1 : 0;
    if (arena_active) {
        s_arena_frame_count++;
    }

    /* Under --skirmish, --host, --join, or --sp-level, count in-level 3D frames before exiting */
    int verify_ready = 0;
    if (s_cfg && s_cfg->cli_verify_frames > 0) {
        if (s_cfg->cli_skirmish || s_cfg->cli_net_host || s_cfg->cli_net_join || s_cfg->cli_sp_level >= 0) {
            if ((int)s_arena_frame_count >= s_cfg->cli_verify_frames ||
                (int)s_frame_count >= s_cfg->cli_verify_frames + 1200) {
                verify_ready = 1;
            }
        } else if ((int)s_frame_count >= s_cfg->cli_verify_frames) {
            verify_ready = 1;
        }
    }

    /* Capture BEFORE SwapBuffers so we read the freshly rendered backbuffer! */
    if (verify_ready) {
        if (s_cfg->screenshot_dir[0] && w > 0 && h > 0) {
            uint8_t* px = (uint8_t*)malloc((size_t)w * (size_t)h * 4u);
            if (px) {
                glReadBuffer(GL_BACK);
                glPixelStorei(GL_PACK_ALIGNMENT, 1);
                glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px);
                char out_png[600];
                snprintf(out_png, sizeof(out_png), "%s\\frame_%04u.png",
                         s_cfg->screenshot_dir, (unsigned)s_frame_count);
                bw_capture_save_png(out_png, w, h, px);
                free(px);
            }
        }
        if (s_flush_telemetry) {
            s_flush_telemetry();
        }
        if (s_log) {
            uint32_t ops[256];
            bw_ot_get_stats(ops);
            s_log("[BWD3D16R] --verify-frames %d reached (total=%u, arena=%u); opcode histogram:\n",
                  s_cfg->cli_verify_frames, (unsigned)s_frame_count, (unsigned)s_arena_frame_count);
            for (int i = 0; i < 256; i++) {
                if (ops[i] > 0) s_log("  op 0x%02X: %u\n", i, (unsigned)ops[i]);
            }
        }
        SwapBuffers(s_hdc);
        if (s_hwnd) PostMessageA(s_hwnd, WM_CLOSE, 0, 0);
        return;
    }
    SwapBuffers(s_hdc);
}

static void __cdecl mr_update_textures(void) {
    if (!s_hglrc) return;
    bw_tex_upload_dirty();
}

static void __cdecl mr_slot_1c(void) {}
static void __cdecl mr_slot_20(void) {}
static void __cdecl mr_set_palette_dirty(void* arg) { (void)arg; }
static void __cdecl mr_set_bg_color(uint8_t r, uint8_t g, uint8_t b) {
    s_clear_r = (float)r / 255.0f;
    s_clear_g = (float)g / 255.0f;
    s_clear_b = (float)b / 255.0f;
}

static int __cdecl mr_begin_scene(void) {
    if (!s_hglrc || !s_hwnd) return 0;
    wglMakeCurrent(s_hdc, s_hglrc);
    bw_tex_upload_dirty();
    RECT rc;
    GetClientRect(s_hwnd, &rc);
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    bw_ot_begin_scene(w, h, s_logical_w, s_logical_h);
    if (s_cfg) {
        ((BwRuntimeConfig*)s_cfg)->live_virt_w = bw_ot_get_virtual_width();
    }
    return 1;
}

static int __cdecl mr_end_scene(void) {
    if (!s_hglrc) return 0;
    bw_ot_end_scene();
    return 1;
}

static void __cdecl mr_draw_otag(void* vp, void* ot_end) {
    if (!s_hglrc) return;
    bw_ot_draw(vp, ot_end);
}

static void __cdecl mr_wndproc_hook(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    (void)hwnd; (void)msg; (void)wp; (void)lp;
}

static int __cdecl mr_init_renderer(void* core_cfg) {
    resolve_core_api();
    if (s_log) s_log("[BWD3D16R] mr_init_renderer core_cfg=%p\n", core_cfg);
    if (s_win_ctx && core_cfg) {
        const uint8_t* c = (const uint8_t*)core_cfg;
        *(uint32_t*)(s_win_ctx + 0x48) |= 0x08u;
        if (c[0x08] & 0x04) *(uint32_t*)(s_win_ctx + 0x48) |= 0x10u;
        *(uint32_t*)(s_win_ctx + 0x34) = *(const uint32_t*)(c + 0x0c) & ~0x400u;
        *(uint32_t*)(s_win_ctx + 0x3c) = *(const uint32_t*)(c + 0x10);
        *(uint32_t*)(s_win_ctx + 0x38) = *(const uint32_t*)(c + 0x14);
        uint32_t v18 = *(const uint32_t*)(c + 0x18);
        *(uint32_t*)(s_win_ctx + 0x44) = (v18 << 8) / 100u;

        s_logical_w = (int)*(const uint32_t*)(c + 0x1c);
        s_logical_h = (int)*(const uint32_t*)(c + 0x20);
        if (s_logical_w <= 0) s_logical_w = 640;
        if (s_logical_h <= 0) s_logical_h = 480;

        uint8_t* disp_desc = *(uint8_t**)(s_win_ctx + 0x10);
        if (disp_desc) {
            *(uint16_t*)(disp_desc + 0x00) = (uint16_t)s_logical_w;
            *(uint16_t*)(disp_desc + 0x02) = (uint16_t)s_logical_h;
            *(uint16_t*)(disp_desc + 0x08) = (uint16_t)*(const uint32_t*)(c + 0x24);
            *(uint32_t*)(disp_desc + 0x0c) = *(const uint32_t*)(c + 0x28);
        }
    }
    return 1;
}

static void __cdecl mr_shutdown_renderer(void) {
    /* Clear registered overlay callbacks before WGL teardown so bw_mp_core never holds dangling ptrs */
    if (s_reg_overlay) {
        s_reg_overlay(NULL, NULL);
    }
    /* Mandatory safety invariant: clear win_ctx->flags (+0x48) BEFORE GL/WGL teardown
     * so WndProc (0x0048b13a) never invokes vtable[+0x38] after FUN_00484700 zeroes vtable! */
    if (s_win_ctx) {
        *(uint32_t*)(s_win_ctx + 0x48) = 0;
    }
    mr_destroy_display();
}

static int __cdecl mr_blit_resource_bmp(uint32_t param) {
    uint16_t res_id = (uint16_t)(param & 0xFFFFu);
    if (s_log) s_log("[BWD3D16R] mr_blit_resource_bmp(param=0x%08X, res_id=%u)\n", (unsigned)param, (unsigned)res_id);
    if (res_id == 0u) {
        s_backdrop_active = 0;
        return 1;
    }
    if (!s_win_ctx || !s_hglrc) return 0;
    HMODULE hmod = *(HMODULE*)(s_win_ctx + 0x0c);
    if (!hmod) hmod = GetModuleHandleA(NULL);
    HRSRC hr = FindResourceA(hmod, MAKEINTRESOURCEA(res_id), RT_BITMAP);
    if (!hr) return 0;
    HGLOBAL hg = LoadResource(hmod, hr);
    if (!hg) return 0;
    const uint8_t* dib = (const uint8_t*)LockResource(hg);
    if (!dib) return 0;

    const BITMAPINFOHEADER* bih = (const BITMAPINFOHEADER*)dib;
    int bw = bih->biWidth;
    int bh = bih->biHeight < 0 ? -bih->biHeight : bih->biHeight;
    int top_down = (bih->biHeight < 0) ? 1 : 0;
    if (bw <= 0 || bh <= 0 || bw > 2048 || bh > 2048) return 0;

    uint32_t* rgba = (uint32_t*)malloc((size_t)bw * (size_t)bh * 4u);
    if (!rgba) return 0;

    const uint8_t* palette = dib + bih->biSize;
    uint32_t clr_used = bih->biClrUsed ? bih->biClrUsed : (bih->biBitCount <= 8 ? (1u << bih->biBitCount) : 0u);
    const uint8_t* bits = palette + clr_used * 4u;
    int stride = ((bw * bih->biBitCount + 31) / 32) * 4;

    for (int y = 0; y < bh; y++) {
        int src_y = top_down ? y : (bh - 1 - y);
        const uint8_t* row = bits + src_y * stride;
        uint32_t* dst = rgba + y * bw;
        for (int x = 0; x < bw; x++) {
            uint8_t r = 0, g = 0, b = 0;
            if (bih->biBitCount == 8) {
                uint8_t idx = row[x];
                b = palette[idx * 4 + 0];
                g = palette[idx * 4 + 1];
                r = palette[idx * 4 + 2];
            } else if (bih->biBitCount == 24) {
                b = row[x * 3 + 0];
                g = row[x * 3 + 1];
                r = row[x * 3 + 2];
            } else if (bih->biBitCount == 16) {
                uint16_t px = *(const uint16_t*)(row + x * 2);
                r = (uint8_t)(((px >> 10) & 0x1Fu) * 255u / 31u);
                g = (uint8_t)(((px >>  5) & 0x1Fu) * 255u / 31u);
                b = (uint8_t)(( px        & 0x1Fu) * 255u / 31u);
            }
            dst[x] = 0xFF000000u | ((uint32_t)b << 16) | ((uint32_t)g << 8) | (uint32_t)r;
        }
    }

    wglMakeCurrent(s_hdc, s_hglrc);
    if (s_backdrop_tex == 0) glGenTextures(1, &s_backdrop_tex);
    glBindTexture(GL_TEXTURE_2D, s_backdrop_tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, bw, bh, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    glBindTexture(GL_TEXTURE_2D, 0);
    free(rgba);
    s_backdrop_active = 1;
    draw_active_backdrop();
    SwapBuffers(s_hdc);
    return 1;
}

/* =============================================================================
 * Single DLL Export: __stdcall MRD3DSetupRenderer
 * ============================================================================= */
int __stdcall MRD3DSetupRenderer(void* win_ctx, MR_RENDERER_VTABLE* out_vtable,
                                 MR_HOST_CALLBACKS* host_callbacks) {
    resolve_core_api();
    if (s_log) s_log("[BWD3D16R] MRD3DSetupRenderer(win_ctx=%p, out_vtable=%p, cb=%p)\n",
                     win_ctx, out_vtable, host_callbacks);
    if (!win_ctx || !out_vtable || !host_callbacks) return 0;
    s_win_ctx = (uint8_t*)win_ctx;
    s_host_cb = *host_callbacks;
    bw_tex_init();

    memset(out_vtable, 0, sizeof(*out_vtable));
    out_vtable->tex_pages         = bw_tex_get_pages();
    out_vtable->create_display    = mr_create_display;
    out_vtable->destroy_display   = mr_destroy_display;
    out_vtable->clear_viewport    = mr_clear_viewport;
    out_vtable->wait_blit         = mr_wait_blit;
    out_vtable->flip_present      = mr_flip_present;
    out_vtable->update_textures   = mr_update_textures;
    out_vtable->slot_1c           = mr_slot_1c;
    out_vtable->slot_20           = mr_slot_20;
    out_vtable->set_palette_dirty = mr_set_palette_dirty;
    out_vtable->set_bg_color      = mr_set_bg_color;
    out_vtable->begin_scene       = mr_begin_scene;
    out_vtable->end_scene         = mr_end_scene;
    out_vtable->draw_otag         = mr_draw_otag;
    out_vtable->wndproc_hook      = mr_wndproc_hook;
    out_vtable->init_renderer     = mr_init_renderer;
    out_vtable->shutdown_renderer = mr_shutdown_renderer;
    out_vtable->blit_resource_bmp = mr_blit_resource_bmp;
    return 1;
}

BOOL WINAPI DllMain(HINSTANCE hinst, DWORD reason, LPVOID reserved) {
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hinst);
    }
    return TRUE;
}
