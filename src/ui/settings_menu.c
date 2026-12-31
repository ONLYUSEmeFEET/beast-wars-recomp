#include "ui/settings_menu.h"
#include "core/bw_mp_core.h"
#include "bots/bw_bots.h"
#include "net/bw_net.h"
#include "ps1/ps1_disc.h"
#include "mods/bw_mod_manager.h"
#include "mods/bw_mod_audio.h"
#include <windows.h>
#include <stdio.h>
#include <string.h>

/* Lazy USER32.dll imports (bw_mp_core.dll strictly avoids static USER32.dll imports) */
typedef SHORT (WINAPI *pfn_GetAsyncKeyState_t)(int vKey);
typedef BOOL  (WINAPI *pfn_GetCursorPos_t)(LPPOINT lpPoint);
typedef BOOL  (WINAPI *pfn_ScreenToClient_t)(HWND hWnd, LPPOINT lpPoint);
typedef BOOL  (WINAPI *pfn_GetClientRect_t)(HWND hWnd, LPRECT lpRect);
typedef BOOL  (WINAPI *pfn_ClipCursor_t)(const RECT* lpRect);
typedef BOOL  (WINAPI *pfn_PostMessageA_t)(HWND hWnd, UINT Msg, WPARAM wParam, LPARAM lParam);
typedef int   (WINAPI *pfn_GetSystemMetrics_t)(int nIndex);

static pfn_GetAsyncKeyState_t s_GetAsyncKeyState = NULL;
static pfn_GetCursorPos_t     s_GetCursorPos     = NULL;
static pfn_ScreenToClient_t   s_ScreenToClient   = NULL;
static pfn_GetClientRect_t    s_GetClientRect    = NULL;
static pfn_ClipCursor_t       s_ClipCursor       = NULL;
static pfn_PostMessageA_t     s_PostMessageA     = NULL;
static pfn_GetSystemMetrics_t s_GetSystemMetrics = NULL;
static int s_u32_ready = 0;

static void ensure_u32(void) {
    if (s_u32_ready) return;
    s_u32_ready = 1;
    HMODULE u32 = GetModuleHandleA("USER32.dll");
    if (!u32) u32 = LoadLibraryA("USER32.dll");
    if (!u32) return;
    s_GetAsyncKeyState = (pfn_GetAsyncKeyState_t)GetProcAddress(u32, "GetAsyncKeyState");
    s_GetCursorPos     = (pfn_GetCursorPos_t)GetProcAddress(u32, "GetCursorPos");
    s_ScreenToClient   = (pfn_ScreenToClient_t)GetProcAddress(u32, "ScreenToClient");
    s_GetClientRect    = (pfn_GetClientRect_t)GetProcAddress(u32, "GetClientRect");
    s_ClipCursor       = (pfn_ClipCursor_t)GetProcAddress(u32, "ClipCursor");
    s_PostMessageA     = (pfn_PostMessageA_t)GetProcAddress(u32, "PostMessageA");
    s_GetSystemMetrics = (pfn_GetSystemMetrics_t)GetProcAddress(u32, "GetSystemMetrics");
}

/* Verified retail BW.EXE SFX volume & sample playback functions */
typedef void (__cdecl *fn_set_audio_vol_t)(int channel, uint32_t vol_0_100);
typedef void (__cdecl *fn_play_menu_sfx_t)(uint32_t sfx_id, int16_t* pos, int a3, int a4);

static const int k_res_presets[][2] = {
    {  800,  600 },
    { 1024,  768 },
    { 1280,  720 },
    { 1280,  960 },
    { 1600,  900 },
    { 1920, 1080 },
    { 2560, 1440 },
    { 3840, 2160 }
};
static const int k_res_preset_count = (int)(sizeof(k_res_presets) / sizeof(k_res_presets[0]));

static BwSettingsMenuState s_st;
static int s_audio_preview_active = 0;

/* Wall-clock debounced repeat state */
static uint32_t s_last_nav_ms = 0;
static uint8_t  s_prev_up = 0, s_prev_dn = 0, s_prev_lt = 0, s_prev_rt = 0;
static uint8_t  s_prev_enter = 0, s_prev_esc = 0, s_prev_lmb = 0, s_prev_rmb = 0;

static int key_down(int vk) {
    return (s_GetAsyncKeyState && (s_GetAsyncKeyState(vk) & 0x8000)) ? 1 : 0;
}

static int bool_edge(int now, uint8_t* prev) {
    int hit = (now && !(*prev)) ? 1 : 0;
    *prev = (uint8_t)(now ? 1 : 0);
    return hit;
}

static int bool_repeat(int now, uint8_t* prev, uint32_t now_ms) {
    if (!now) {
        *prev = 0;
        return 0;
    }
    if (!(*prev)) {
        *prev = 1;
        s_last_nav_ms = now_ms + 180u;
        return 1;
    }
    if ((int32_t)(now_ms - s_last_nav_ms) >= 0) {
        s_last_nav_ms = now_ms + 85u;
        return 1;
    }
    return 0;
}

static int key_edge(int vk, uint8_t* prev) {
    return bool_edge(key_down(vk), prev);
}

static void show_toast(const char* msg) {
    snprintf(g_bw_hud.toast_text, sizeof(g_bw_hud.toast_text), "%s", msg ? msg : "");
    g_bw_hud.toast_ticks = 90;
}

static void stop_audio_preview(void) {
    if (s_audio_preview_active) {
        if (!s_st.in_mp_arena && !s_st.in_game_3d) {
            bw_cdda_stop_bgm();
        }
        s_audio_preview_active = 0;
    }
}

static void sync_from_config(void) {
    const BwRuntimeConfig* cfg = BwCore_GetConfig();
    if (!cfg) return;
    s_st.video_mode        = cfg->video_mode;
    s_st.width             = cfg->width;
    s_st.height            = cfg->height;
    s_st.monitor_idx       = cfg->monitor_idx;
    s_st.vsync             = cfg->vsync;
    s_st.texture_filter    = cfg->texture_filter;
    s_st.aspect_mode       = cfg->aspect_mode;
    s_st.hud_layout        = cfg->hud_layout;
    s_st.fps_mode          = cfg->fps_mode;
    s_st.fog_mode          = cfg->fog_mode;
    s_st.ps1_hud_contrast  = cfg->ps1_hud_contrast;
    s_st.gfx_msaa          = cfg->gfx_msaa;
    s_st.gfx_bloom         = cfg->gfx_bloom;
    s_st.gfx_lights        = cfg->gfx_lights;
    s_st.gfx_aniso         = cfg->gfx_aniso;
    s_st.bgm_volume        = bw_cdda_get_volume();
    s_st.sfx_volume        = cfg->sfx_volume;
    s_st.audio_source      = cfg->audio_source;
    {
        const BwPs1Disc* pd = bw_cdda_get_ps1_disc();
        snprintf(s_st.ps1_region_label, sizeof(s_st.ps1_region_label), "%s",
                 pd ? bw_ps1_region_name(pd->region) : "NOT FOUND");
    }
    s_st.modern_controls   = cfg->modern_controls;
    s_st.mouse_look_mode   = cfg->mouse_look_mode;
    s_st.mouse_sens        = cfg->mouse_sens;
    s_st.invert_y          = cfg->invert_y;
    s_st.gamepad_deadzone  = cfg->gamepad_deadzone;
    snprintf(s_st.gamepad_name, sizeof(s_st.gamepad_name), "%s", bw_input_get_active_pad_name());
    for (int i = 0; i < BW_ACTION_COUNT; i++) {
        s_st.keybinds[i] = cfg->keybinds[i];
    }
    s_st.skip_fmv          = cfg->skip_fmv;
    s_st.fmv_source        = cfg->fmv_source;
    s_st.no_energon_drain  = cfg->no_energon_drain;
    s_st.hud_kill_feed     = cfg->hud_kill_feed;
    s_st.hud_hit_feedback  = cfg->hud_hit_feedback;
    s_st.default_bot_count = cfg->default_bot_count;
    s_st.default_bot_diff  = cfg->default_bot_diff;
    s_st.god_mode          = g_bw_hud.dbg_god_mode;
    s_st.dbg_hud_open      = g_bw_hud.dbg_hud_open;
    s_st.mod_pack_count    = bw_mods_get_pack_count();
    snprintf(s_st.mod_pack_label, sizeof(s_st.mod_pack_label), "%s",
             bw_mods_get_pack_display_name(bw_mods_get_active_index()));
    s_st.mod_audio_enabled    = cfg->mod_audio_enabled;
    s_st.mod_textures_enabled = cfg->mod_textures_enabled;
    s_st.mod_mwd_enabled      = cfg->mod_mwd_enabled;
    s_st.mod_dump_textures    = cfg->mod_dump_textures;
    s_st.cdda_tracks       = bw_cdda_get_track_count();
    s_st.in_game_3d        = (*(volatile int16_t*)0x00508c8cu == 2) ? 1 : 0;
    ensure_u32();
    int mc = s_GetSystemMetrics ? s_GetSystemMetrics(80 /* SM_CMONITORS */) : 1;
    if (mc < 1) mc = 1;
    if (mc > 8) mc = 8;
    s_st.monitor_count = mc;
}

static void commit_config_persist(BwRuntimeConfig* cfg, int bump_display) {
    if (!cfg) return;
    bw_config_clamp(cfg);
    if (bump_display) {
        cfg->display_revision++;
    }
    if (!cfg->cli_multi_instance && cfg->cli_verify_frames == 0) {
        bw_config_save(cfg, NULL);
    }
    sync_from_config();
}

static void apply_sfx_volume(int vol_0_100, int play_preview) {
    if (vol_0_100 < 0) vol_0_100 = 0;
    if (vol_0_100 > 100) vol_0_100 = 100;
    BwRuntimeConfig* cfg = BwCore_GetConfigMut();
    if (cfg) {
        cfg->sfx_volume = vol_0_100;
        commit_config_persist(cfg, 0);
    }
    /* Sync BW.EXE DAT_004badec (0..200) and live DirectSound master SFX volume */
    *(volatile uint8_t*)0x004badecu = (uint8_t)(vol_0_100 * 2);
    ((fn_set_audio_vol_t)0x00487e90u)(2, (uint32_t)vol_0_100);
    if (play_preview && vol_0_100 > 0) {
        /* Guard against unloaded VAB buffer */
        uintptr_t vab_arr = *(volatile uintptr_t*)0x00513ac8u;
        if (vab_arr != 0u && *(volatile uintptr_t*)(vab_arr + 0xc4u * 0x20u + 0x18u) != 0u) {
            ((fn_play_menu_sfx_t)0x00487420u)(0xc4u, NULL, 0, 0);
        }
    }
}

static int find_res_preset_idx(int w, int h) {
    for (int i = 0; i < k_res_preset_count; i++) {
        if (k_res_presets[i][0] == w && k_res_presets[i][1] == h) return i;
    }
    return 3; /* 1280x960 */
}

static int get_row_count(int mode, int gp_tab, int ctrl_tab) {
    (void)gp_tab;
    (void)ctrl_tab;
    switch (mode) {
        case BW_UI_PAUSE:         return 4; /* Resume, Options, Main Menu, Exit Game */
        case BW_UI_HUB:           return 7; /* Video, Graphics, Audio, Controls, Gameplay, Mods, Back */
        case BW_UI_DISPLAY:       return 7; /* Window, Resolution, Display, V-Sync, Frame Rate, Camera & HUD, Back */
        case BW_UI_DISPLAY_WORLD: return 7; /* Aspect, Textures, HUD Bounds, Draw Dist, HUD Style, Reset, Back */
        case BW_UI_GFX_FX:        return 6; /* Anti-Aliasing, Bloom, Dynamic Lights, Anisotropic, Reset, Back */
        case BW_UI_AUDIO:         return 4; /* Music, SFX, Soundtrack, Back */
        case BW_UI_CONTROLS:      return 8; /* Preset, Mouse Look, Look Sens, Invert Y, Deadzone, Keybinds, Reset, Back */
        case BW_UI_KEYBINDS_1:    return 8; /* Actions 0..5, Next Page, Back */
        case BW_UI_KEYBINDS_2:    return 8; /* Actions 6..11, Reset, Back */
        case BW_UI_GAMEPLAY:      return 8; /* Skip Intros, Cutscenes, Kill Feed, Hit Markers, Bots, Skill, Cheats, Back */
        case BW_UI_CHEATS:        return 7; /* God Mode, No Energon, Heal, Unlock Maps, Unlock Cast, Debug HUD, Back */
        case BW_UI_MODS:          return 7; /* Active Pack, Audio, Textures, Models, Dump Voices, Dump Textures, Back */
        default:                  return 0;
    }
}

static void get_menu_layout(int mode, float* out_y0, float* out_step) {
    if (mode == BW_UI_PAUSE || mode == BW_UI_AUDIO) {
        *out_y0 = 148.0f; *out_step = 54.0f;
    } else if (mode == BW_UI_GFX_FX) {
        *out_y0 = 122.0f; *out_step = 48.0f;
    } else if (mode == BW_UI_CONTROLS || mode == BW_UI_KEYBINDS_1 ||
               mode == BW_UI_KEYBINDS_2 || mode == BW_UI_GAMEPLAY) {
        *out_y0 = 104.0f; *out_step = 42.0f;
    } else {
        *out_y0 = 110.0f; *out_step = 46.0f;
    }
}

void bw_settings_menu_open_frontend(void) {
    ensure_u32();
    memset(&s_st, 0, sizeof(s_st));
    s_st.mode = BW_UI_HUB;
    s_st.listening_act = -1;
    s_st.from_frontend = 1;
    s_st.in_mp_arena = 0;
    s_st.cursor = 0;
    sync_from_config();
    BwCore_SetOverlayModal(1);
    if (s_ClipCursor) s_ClipCursor(NULL);
    s_prev_esc = 1;
    s_prev_enter = 1;
    s_prev_lmb = 1;
    BwCore_Log("[SettingsUI] Opened Settings Hub from Frontend Options (0x00417750).\n");
}

void bw_settings_menu_open_pause(int in_mp_arena) {
    ensure_u32();
    s_st.mode = BW_UI_PAUSE;
    s_st.listening_act = -1;
    s_st.from_frontend = 0;
    s_st.in_mp_arena = in_mp_arena ? 1 : 0;
    s_st.cursor = 0;
    sync_from_config();
    g_bw_hud.esc_open = 1;
    BwCore_SetOverlayModal(1);
    if (s_ClipCursor) s_ClipCursor(NULL);
    s_prev_esc = 1;
    s_prev_enter = 1;
    s_prev_lmb = 1;
}

void bw_settings_menu_open_page(BwSettingsUiMode mode) {
    ensure_u32();
    s_st.mode = mode;
    s_st.listening_act = -1;
    s_st.from_frontend = 0;
    s_st.in_mp_arena = g_bw_match.active ? 1 : 0;
    s_st.cursor = 0;
    sync_from_config();
    g_bw_hud.esc_open = 1;
    BwCore_SetOverlayModal(1);
    if (s_ClipCursor) s_ClipCursor(NULL);
    s_prev_esc = 1;
    s_prev_enter = 1;
    s_prev_lmb = 1;
}

void bw_settings_menu_close_all(void) {
    stop_audio_preview();
    int was_frontend = s_st.from_frontend;
    s_st.mode = BW_UI_NONE;
    s_st.listening_act = -1;
    s_st.from_frontend = 0;
    g_bw_hud.esc_open = 0;
    *(volatile uint32_t*)0x004f8934u = 0u; /* Clear BW.EXE's native SP pause flag */
    *(volatile uint16_t*)0x0050a7a0u = 0u; /* Clear BW.EXE's native pause-box damage blocker! */
    BwCore_SetOverlayModal(0);
    if (was_frontend) {
        /* Return cleanly to native Main Menu state (0x00415380) */
        *(volatile uint32_t*)0x00510a18u = 0x00415380u;
    }
}

int bw_settings_menu_is_open(void) {
    return (s_st.mode != BW_UI_NONE) ? 1 : 0;
}

const BwSettingsMenuState* bw_settings_menu_get_state(void) {
    static int s_init_synced = 0;
    if (!s_init_synced) {
        s_init_synced = 1;
        sync_from_config();
    }
    return &s_st;
}

static void go_back(void) {
    stop_audio_preview();
    if (s_st.mode == BW_UI_PAUSE) {
        bw_settings_menu_close_all();
    } else if (s_st.mode == BW_UI_HUB) {
        if (s_st.from_frontend) {
            bw_settings_menu_close_all();
        } else {
            s_st.mode = BW_UI_PAUSE;
            s_st.cursor = 1;
        }
    } else if (s_st.mode == BW_UI_DISPLAY_WORLD) {
        s_st.mode = BW_UI_DISPLAY;
        s_st.cursor = 5;
    } else if (s_st.mode == BW_UI_KEYBINDS_2) {
        s_st.mode = BW_UI_KEYBINDS_1;
        s_st.cursor = 6;
    } else if (s_st.mode == BW_UI_KEYBINDS_1) {
        s_st.mode = BW_UI_CONTROLS;
        s_st.cursor = 5;
    } else if (s_st.mode == BW_UI_CHEATS) {
        s_st.mode = BW_UI_GAMEPLAY;
        s_st.cursor = 6;
    } else {
        int prev_hub_row = 0;
        if (s_st.mode == BW_UI_GFX_FX)   prev_hub_row = 1;
        if (s_st.mode == BW_UI_AUDIO)    prev_hub_row = 2;
        if (s_st.mode == BW_UI_CONTROLS) prev_hub_row = 3;
        if (s_st.mode == BW_UI_GAMEPLAY) prev_hub_row = 4;
        if (s_st.mode == BW_UI_MODS)     prev_hub_row = 5;
        s_st.mode = BW_UI_HUB;
        s_st.cursor = prev_hub_row;
    }
}

static void adjust_or_activate(int row, int dir, int activated) {
    BwRuntimeConfig* cfg = BwCore_GetConfigMut();
    if (!cfg) return;

    if (s_st.mode == BW_UI_PAUSE) {
        if (!activated) return;
        if (row == 0) {
            bw_settings_menu_close_all();
        } else if (row == 1) {
            s_st.mode = BW_UI_HUB;
            s_st.cursor = 0;
            sync_from_config();
        } else if (row == 2) {
            bw_settings_menu_close_all();
            if (bw_net_is_active()) bw_net_shutdown();
            /* Restore saved ground char if exiting a Rescue Stage (flying char 12..15) */
            if (*(volatile uint8_t*)0x004bade2u >= 12u) {
                *(volatile uint8_t*)0x004bade2u = *(volatile uint8_t*)0x004bade3u;
            }
            /* Clean return to Title/Main Menu without mutating g_LocalCharId in normal stages */
            *(volatile int16_t*)0x00508c8cu = 1;
            show_toast("RETURNING TO TITLE");
        } else if (row == 3) {
            HWND hwnd = *(HWND*)0x00524334u;
            bw_settings_menu_close_all();
            if (hwnd && s_PostMessageA) s_PostMessageA(hwnd, WM_CLOSE, 0, 0);
        }
        return;
    }

    if (s_st.mode == BW_UI_HUB) {
        if (!activated) return;
        if (row == 0)      { s_st.mode = BW_UI_DISPLAY;  s_st.cursor = 0; sync_from_config(); }
        else if (row == 1) { s_st.mode = BW_UI_GFX_FX;   s_st.cursor = 0; sync_from_config(); }
        else if (row == 2) { s_st.mode = BW_UI_AUDIO;    s_st.cursor = 0; sync_from_config(); }
        else if (row == 3) { s_st.mode = BW_UI_CONTROLS; s_st.cursor = 0; sync_from_config(); }
        else if (row == 4) { s_st.mode = BW_UI_GAMEPLAY; s_st.cursor = 0; sync_from_config(); }
        else if (row == 5) { bw_mods_rescan(); s_st.mode = BW_UI_MODS; s_st.cursor = 0; sync_from_config(); }
        else               { go_back(); }
        return;
    }

    if (s_st.mode == BW_UI_MODS) {
        int step = (dir != 0) ? dir : (activated ? 1 : 0);
        if (step == 0) return;
        if (row == 0) {
            int total = bw_mods_get_pack_count() + 1;
            int next = (bw_mods_get_active_index() + step + total) % total;
            bw_mods_set_active_index(next);
            bw_mod_audio_reload_pack();
            commit_config_persist(cfg, 1);
            char msg[80];
            snprintf(msg, sizeof(msg), "MOD PACK: %s", bw_mods_get_pack_display_name(next));
            show_toast(msg);
        } else if (row == 1) {
            cfg->mod_audio_enabled = !cfg->mod_audio_enabled;
            bw_mod_audio_reload_pack();
            commit_config_persist(cfg, 0);
        } else if (row == 2) {
            cfg->mod_textures_enabled = !cfg->mod_textures_enabled;
            commit_config_persist(cfg, 1);
        } else if (row == 3) {
            cfg->mod_mwd_enabled = !cfg->mod_mwd_enabled;
            commit_config_persist(cfg, 0);
        } else if (row == 4 && activated) {
            int n = bw_mod_audio_dump_stock_sfx();
            char msg[80];
            snprintf(msg, sizeof(msg), n > 0 ? "EXPORTED %d STOCK WAV FILES" : "LOAD INTO GAME TO DUMP SFX", n);
            show_toast(msg);
        } else if (row == 5) {
            cfg->mod_dump_textures = !cfg->mod_dump_textures;
            commit_config_persist(cfg, 1);
            show_toast(cfg->mod_dump_textures ? "DUMPING TEXTURES TO mods/_dumped_textures" : "TEXTURE DUMP OFF");
        } else if (row == 6 && activated) {
            go_back();
        }
        return;
    }

    if (s_st.mode == BW_UI_DISPLAY) {
        int step = (dir != 0) ? dir : (activated ? 1 : 0);
        if (step == 0) return;
        if (row == 0) {
            cfg->video_mode = (cfg->video_mode + step + 3) % 3;
            commit_config_persist(cfg, 1);
        } else if (row == 1) {
            int idx = (find_res_preset_idx(cfg->width, cfg->height) + step + k_res_preset_count) % k_res_preset_count;
            cfg->width  = k_res_presets[idx][0];
            cfg->height = k_res_presets[idx][1];
            commit_config_persist(cfg, 1);
        } else if (row == 2) {
            int mc = s_st.monitor_count > 0 ? s_st.monitor_count : 1;
            cfg->monitor_idx = (cfg->monitor_idx + step + mc) % mc;
            commit_config_persist(cfg, 1);
        } else if (row == 3) {
            cfg->vsync = !cfg->vsync;
            commit_config_persist(cfg, 1);
        } else if (row == 4) {
            cfg->fps_mode = (cfg->fps_mode == BW_FPS_30) ? BW_FPS_60 : BW_FPS_30;
            commit_config_persist(cfg, 1);
        } else if (row == 5 && activated) {
            s_st.mode = BW_UI_DISPLAY_WORLD;
            s_st.cursor = 0;
            sync_from_config();
        } else if (row == 6 && activated) {
            go_back();
        }
        return;
    }

    if (s_st.mode == BW_UI_DISPLAY_WORLD) {
        int step = (dir != 0) ? dir : (activated ? 1 : 0);
        if (step == 0) return;
        if (row == 0) {
            cfg->aspect_mode = (cfg->aspect_mode + step + 3) % 3;
            commit_config_persist(cfg, 1);
        } else if (row == 1) {
            cfg->texture_filter = (cfg->texture_filter == BW_FILTER_NEAREST) ? BW_FILTER_BILINEAR : BW_FILTER_NEAREST;
            commit_config_persist(cfg, 1);
        } else if (row == 2) {
            cfg->hud_layout = (cfg->hud_layout == BW_HUD_EDGE) ? BW_HUD_SAFE_4_3 : BW_HUD_EDGE;
            commit_config_persist(cfg, 1);
        } else if (row == 3) {
            cfg->fog_mode = (cfg->fog_mode + step + 3) % 3;
            commit_config_persist(cfg, 1);
        } else if (row == 4) {
            cfg->ps1_hud_contrast = !cfg->ps1_hud_contrast;
            commit_config_persist(cfg, 1);
        } else if (row == 5 && activated) {
            cfg->video_mode       = BW_VIDEO_BORDERLESS;
            cfg->width            = 1280;
            cfg->height           = 960;
            cfg->monitor_idx      = 0;
            cfg->vsync            = 1;
            cfg->texture_filter   = BW_FILTER_NEAREST;
            cfg->aspect_mode      = BW_ASPECT_4_3;
            cfg->hud_layout       = BW_HUD_EDGE;
            cfg->fps_mode         = BW_FPS_60;
            cfg->fog_mode         = BW_FOG_CLASSIC;
            cfg->ps1_hud_contrast = 0;
            commit_config_persist(cfg, 1);
            show_toast("DISPLAY DEFAULTS RESTORED");
        } else if (row == 6 && activated) {
            go_back();
        }
        return;
    }

    if (s_st.mode == BW_UI_GFX_FX) {
        static const int32_t k_msaa_vals[4]  = { 0, 2, 4, 8 };
        static const int32_t k_aniso_vals[4] = { 0, 4, 8, 16 };
        int step = (dir != 0) ? dir : (activated ? 1 : 0);
        if (step == 0) return;
        if (row == 0) {
            int idx = 0;
            for (int i = 0; i < 4; i++) if (k_msaa_vals[i] == cfg->gfx_msaa) idx = i;
            cfg->gfx_msaa = k_msaa_vals[(idx + step + 4) % 4];
            commit_config_persist(cfg, 1);
        } else if (row == 1) {
            cfg->gfx_bloom = (cfg->gfx_bloom + step + 3) % 3;
            commit_config_persist(cfg, 1);
        } else if (row == 2) {
            cfg->gfx_lights = !cfg->gfx_lights;
            commit_config_persist(cfg, 1);
        } else if (row == 3) {
            int idx = 0;
            for (int i = 0; i < 4; i++) if (k_aniso_vals[i] == cfg->gfx_aniso) idx = i;
            cfg->gfx_aniso = k_aniso_vals[(idx + step + 4) % 4];
            commit_config_persist(cfg, 1);
        } else if (row == 4 && activated) {
            cfg->gfx_msaa   = 0;
            cfg->gfx_bloom  = BW_BLOOM_OFF;
            cfg->gfx_lights = 0;
            cfg->gfx_aniso  = 0;
            commit_config_persist(cfg, 1);
            show_toast("GRAPHICS FX DEFAULTS RESTORED");
        } else if (row == 5 && activated) {
            go_back();
        }
        return;
    }

    if (s_st.mode == BW_UI_AUDIO) {
        int step = (dir != 0) ? dir : (activated ? 1 : 0);
        if (row == 0 && step != 0) {
            int nv = bw_cdda_get_volume() + step * 10;
            if (nv < 0) nv = 0;
            if (nv > 100) nv = 100;
            bw_cdda_set_volume(nv);
            if (nv > 0) {
                bw_cdda_ensure_arena_bgm(0);
                s_audio_preview_active = 1;
            }
            sync_from_config();
        } else if (row == 1 && step != 0) {
            int nv = cfg->sfx_volume + step * 10;
            if (nv < 0) nv = 0;
            if (nv > 100) nv = 100;
            apply_sfx_volume(nv, 1);
        } else if (row == 2 && step != 0) {
            cfg->audio_source = (cfg->audio_source + step + 3) % 3;
            commit_config_persist(cfg, 0);
            bw_cdda_on_source_changed();
        } else if (row == 3 && activated) {
            go_back();
        }
        return;
    }

    if (s_st.mode == BW_UI_CONTROLS) {
        int step = (dir != 0) ? dir : (activated ? 1 : 0);
        if (row == 0 && step != 0) {
            cfg->modern_controls = !cfg->modern_controls;
            cfg->mouse_look_mode = cfg->modern_controls ? BW_MOUSE_LOOK_FREE : BW_MOUSE_LOOK_OFF;
            commit_config_persist(cfg, 0);
        } else if (row == 1 && step != 0) {
            cfg->mouse_look_mode = (cfg->mouse_look_mode + step + 3) % 3;
            commit_config_persist(cfg, 0);
        } else if (row == 2 && step != 0) {
            cfg->mouse_sens += (float)step * 0.2f;
            if (cfg->mouse_sens < 0.2f) cfg->mouse_sens = 0.2f;
            if (cfg->mouse_sens > 4.0f) cfg->mouse_sens = 4.0f;
            commit_config_persist(cfg, 0);
        } else if (row == 3 && step != 0) {
            cfg->invert_y = !cfg->invert_y;
            commit_config_persist(cfg, 0);
        } else if (row == 4 && step != 0) {
            cfg->gamepad_deadzone += (float)step * 0.05f;
            if (cfg->gamepad_deadzone < 0.05f) cfg->gamepad_deadzone = 0.05f;
            if (cfg->gamepad_deadzone > 0.50f) cfg->gamepad_deadzone = 0.50f;
            commit_config_persist(cfg, 0);
        } else if (row == 5 && activated) {
            s_st.mode = BW_UI_KEYBINDS_1;
            s_st.cursor = 0;
            sync_from_config();
        } else if (row == 6 && activated) {
            cfg->modern_controls  = 1;
            cfg->mouse_look_mode  = BW_MOUSE_LOOK_FREE;
            cfg->mouse_sens       = 1.0f;
            cfg->invert_y         = 0;
            cfg->gamepad_deadzone = 0.18f;
            commit_config_persist(cfg, 0);
            show_toast("CONTROL SETTINGS RESET");
        } else if (row == 7 && activated) {
            go_back();
        }
        return;
    }

    if (s_st.mode == BW_UI_KEYBINDS_1) {
        if (row >= 0 && row < 6 && activated) {
            s_st.listening_act = row;
            s_prev_enter = 1;
            s_prev_lmb = 1;
            s_prev_esc = 1;
            show_toast("PRESS ANY KEY OR MOUSE BUTTON");
        } else if (row == 6 && activated) {
            s_st.mode = BW_UI_KEYBINDS_2;
            s_st.cursor = 0;
            sync_from_config();
        } else if (row == 7 && activated) {
            go_back();
        }
        return;
    }

    if (s_st.mode == BW_UI_KEYBINDS_2) {
        if (row >= 0 && row < 6 && activated) {
            s_st.listening_act = row + 6;
            s_prev_enter = 1;
            s_prev_lmb = 1;
            s_prev_esc = 1;
            show_toast("PRESS ANY KEY OR MOUSE BUTTON");
        } else if (row == 6 && activated) {
            static const int32_t k_def_vk[BW_ACTION_COUNT] = {
                'W', 'S', 0x25, 0x27, 'A', 'D', 0xA2, 'C', 0x20, 'T', 'V', 0xA0
            };
            for (int i = 0; i < BW_ACTION_COUNT; i++) cfg->keybinds[i] = k_def_vk[i];
            commit_config_persist(cfg, 0);
            show_toast("KEYBINDS RESET");
        } else if (row == 7 && activated) {
            go_back();
        }
        return;
    }

    if (s_st.mode == BW_UI_GAMEPLAY) {
        int step = (dir != 0) ? dir : (activated ? 1 : 0);
        if (row == 0 && step != 0) {
            cfg->skip_fmv = !cfg->skip_fmv;
            commit_config_persist(cfg, 0);
        } else if (row == 1 && step != 0) {
            cfg->fmv_source = (cfg->fmv_source + step + 3) % 3;
            commit_config_persist(cfg, 0);
        } else if (row == 2 && step != 0) {
            cfg->hud_kill_feed = !cfg->hud_kill_feed;
            commit_config_persist(cfg, 0);
        } else if (row == 3 && step != 0) {
            cfg->hud_hit_feedback = !cfg->hud_hit_feedback;
            commit_config_persist(cfg, 0);
        } else if (row == 4 && step != 0) {
            cfg->default_bot_count = ((cfg->default_bot_count - 1 + step + 3) % 3) + 1;
            g_bw_hud.num_bots = cfg->default_bot_count;
            commit_config_persist(cfg, 0);
        } else if (row == 5 && step != 0) {
            cfg->default_bot_diff = (cfg->default_bot_diff + step + 3) % 3;
            g_bw_hud.difficulty = cfg->default_bot_diff;
            commit_config_persist(cfg, 0);
        } else if (row == 6 && activated) {
            s_st.mode = BW_UI_CHEATS;
            s_st.cursor = 0;
            sync_from_config();
        } else if (row == 7 && activated) {
            go_back();
        }
        return;
    }

    if (s_st.mode == BW_UI_CHEATS) {
        int step = (dir != 0) ? dir : (activated ? 1 : 0);
        if (row == 0 && step != 0) {
            g_bw_hud.dbg_god_mode = !g_bw_hud.dbg_god_mode;
            if (g_bw_hud.dbg_god_mode) {
                *(volatile uint8_t*)0x004badeeu |= 0x03u;
                show_toast("INFINITE HP: ON");
            } else {
                *(volatile uint8_t*)0x004badeeu &= (uint8_t)~0x03u;
                *(volatile uint32_t*)(0x0050abe0u + 0x164u) &= ~0x40u;
                show_toast("INFINITE HP: OFF");
            }
            sync_from_config();
        } else if (row == 1 && step != 0) {
            cfg->no_energon_drain = !cfg->no_energon_drain;
            commit_config_persist(cfg, 0);
            show_toast(cfg->no_energon_drain ? "NO ENERGON DRAIN: ON" : "NO ENERGON DRAIN: OFF");
        } else if (row == 2 && activated) {
            int16_t gs = *(volatile int16_t*)0x00508c8cu;
            uint32_t cstats = *(volatile uint32_t*)(0x0050abe0u + 0x1d4u);
            if (gs == 2 && cstats != 0u) {
                uint16_t max_hp = *(volatile uint16_t*)(cstats + 0xd4u);
                if (max_hp == 0u) max_hp = 1000u;
                *(volatile int16_t*)(0x0050abe0u + 0x168u) = (int16_t)max_hp;
                *(volatile int32_t*)(0x0050abe0u + 0x304u) = 0;
                *(volatile uint32_t*)0x0050b248u = 0x12u;
                *(volatile int32_t*)0x0050b24cu  = 10;
                show_toast("HEALED + 10 ROCKETS");
            } else {
                show_toast("ENTER A LEVEL TO HEAL");
            }
        } else if (row == 3 && activated) {
            bw_cheats_unlock_all_missions();
            show_toast("ALL MISSIONS UNLOCKED");
        } else if (row == 4 && activated) {
            bw_cheats_unlock_all_fighters();
            show_toast("ALL FIGHTERS UNLOCKED");
        } else if (row == 5 && step != 0) {
            g_bw_hud.dbg_hud_open = !g_bw_hud.dbg_hud_open;
            sync_from_config();
        } else if (row == 6 && activated) {
            go_back();
        }
        return;
    }
}

void bw_settings_menu_tick(void) {
    if (s_st.mode == BW_UI_NONE) return;
    ensure_u32();
    sync_from_config();

    /* Interactive key-capture mode when rebinding an action on Controls -> Keybinds */
    if (s_st.listening_act >= 0 && s_st.listening_act < BW_ACTION_COUNT) {
        static uint8_t s_wait_release = 1;
        if (s_wait_release) {
            if (!key_down(VK_RETURN) && !key_down(VK_LBUTTON) && !key_down(VK_ESCAPE)) {
                s_wait_release = 0;
            }
            return;
        }
        if (key_down(VK_ESCAPE)) {
            s_st.listening_act = -1;
            s_wait_release = 1;
            s_prev_esc = 1;
            show_toast("KEYBIND CANCELLED");
            return;
        }
        /* Scan standard keyboard + mouse VKs (skip generic Shift/Ctrl/Alt duplicates in favor of L/R or standard) */
        for (int vk = 1; vk <= 254; vk++) {
            if (vk == VK_ESCAPE || vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU) continue;
            if (vk == VK_LWIN || vk == VK_RWIN || vk == VK_F12) continue;
            if (key_down(vk)) {
                BwRuntimeConfig* cfg = BwCore_GetConfigMut();
                if (cfg) {
                    cfg->keybinds[s_st.listening_act] = vk;
                    commit_config_persist(cfg, 0);
                }
                s_st.listening_act = -1;
                s_wait_release = 1;
                s_prev_enter = 1;
                s_prev_lmb = 1;
                s_prev_rmb = 1;
                s_prev_up = 1;
                s_prev_dn = 1;
                s_prev_lt = 1;
                s_prev_rt = 1;
                show_toast("KEYBIND SAVED TO BEASTWARS.INI");
                return;
            }
        }
        return;
    }

    uint32_t now = GetTickCount();
    int rows = get_row_count(s_st.mode, s_st.gp_tab, s_st.ctrl_tab);
    if (rows <= 0) return;
    if (s_st.cursor < 0) s_st.cursor = 0;
    if (s_st.cursor >= rows) s_st.cursor = rows - 1;

    /* 1. Keyboard + Gamepad navigation (wall-clock debounced + OSK-safe) */
    uint32_t pad = bw_input_get_gamepad_ui_mask();
    if (bool_repeat(key_down(VK_UP)    || (pad & BW_PAD_UI_UP),    &s_prev_up, now)) {
        s_st.cursor = (s_st.cursor + rows - 1) % rows;
    }
    if (bool_repeat(key_down(VK_DOWN)  || (pad & BW_PAD_UI_DOWN),  &s_prev_dn, now)) {
        s_st.cursor = (s_st.cursor + 1) % rows;
    }
    if (bool_repeat(key_down(VK_LEFT)  || (pad & BW_PAD_UI_LEFT),  &s_prev_lt, now)) {
        adjust_or_activate(s_st.cursor, -1, 0);
    }
    if (bool_repeat(key_down(VK_RIGHT) || (pad & BW_PAD_UI_RIGHT), &s_prev_rt, now)) {
        adjust_or_activate(s_st.cursor, +1, 0);
    }
    if (bool_edge(key_down(VK_RETURN)  || (pad & BW_PAD_UI_A),     &s_prev_enter)) {
        adjust_or_activate(s_st.cursor, 0, 1);
    }
    if (bool_edge(key_down(VK_ESCAPE)  || (pad & (BW_PAD_UI_B | BW_PAD_UI_START)), &s_prev_esc)) {
        go_back();
        return;
    }

    /* 2. Mouse hover & click hit-testing in centered 4:3 virtual 640x480 space */
    HWND hwnd = *(HWND*)0x00524334u;
    s_st.mouse_valid = 0;
    if (hwnd && s_GetCursorPos && s_ScreenToClient && s_GetClientRect) {
        POINT pt;
        RECT rc;
        if (s_GetCursorPos(&pt) && s_ScreenToClient(hwnd, &pt) && s_GetClientRect(hwnd, &rc)) {
            int cw = rc.right - rc.left;
            int ch = rc.bottom - rc.top;
            if (cw > 0 && ch > 0 && pt.x >= 0 && pt.y >= 0 && pt.x < cw && pt.y < ch) {
                int ov_x = 0, ov_y = 0, ov_w = cw, ov_h = ch;
                if (cw * 3 > ch * 4) {
                    ov_w = (ch * 4) / 3;
                    ov_x = (cw - ov_w) / 2;
                } else if (cw * 3 < ch * 4) {
                    ov_h = (cw * 3) / 4;
                    ov_y = (ch - ov_h) / 2;
                }
                float vx = (float)(pt.x - ov_x) * 640.0f / (float)ov_w;
                float vy = (float)(pt.y - ov_y) * 480.0f / (float)ov_h;
                s_st.mouse_x = vx;
                s_st.mouse_y = vy;
                s_st.mouse_valid = 1;

                float row_y0 = 110.0f, row_step = 46.0f;
                get_menu_layout(s_st.mode, &row_y0, &row_step);

                int lmb_click = key_edge(VK_LBUTTON, &s_prev_lmb);
                int rmb_click = key_edge(VK_RBUTTON, &s_prev_rmb);

                if (rmb_click) {
                    go_back();
                    return;
                }

                if (vx >= 50.0f && vx <= 590.0f) {
                    for (int r = 0; r < rows; r++) {
                        float ry = row_y0 + (float)r * row_step;
                        if (vy >= ry - 4.0f && vy <= ry + row_step - 4.0f) {
                            s_st.cursor = r;
                            if (lmb_click) {
                                int allow_left_dec = (s_st.mode != BW_UI_PAUSE && s_st.mode != BW_UI_HUB &&
                                                      s_st.mode != BW_UI_KEYBINDS_1 && s_st.mode != BW_UI_KEYBINDS_2) ? 1 : 0;
                                if (allow_left_dec && vx >= 340.0f && vx <= 460.0f) {
                                    adjust_or_activate(r, -1, 0);
                                } else {
                                    adjust_or_activate(r, 0, 1);
                                }
                            }
                            break;
                        }
                    }
                }
            }
        }
    }
}
