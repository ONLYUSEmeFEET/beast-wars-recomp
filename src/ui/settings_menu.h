#ifndef BW_SETTINGS_MENU_H
#define BW_SETTINGS_MENU_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum BwSettingsUiMode {
    BW_UI_NONE = 0,
    BW_UI_PAUSE,
    BW_UI_HUB,
    BW_UI_DISPLAY,
    BW_UI_DISPLAY_WORLD,
    BW_UI_GFX_FX,
    BW_UI_AUDIO,
    BW_UI_CONTROLS,
    BW_UI_KEYBINDS_1,
    BW_UI_KEYBINDS_2,
    BW_UI_GAMEPLAY,
    BW_UI_CHEATS,
    BW_UI_MODS
} BwSettingsUiMode;

/* Shared POD state exposed from bw_mp_core.dll to BWD3D16R.DLL for rendering */
typedef struct BwSettingsMenuState {
    int32_t mode;           /* BwSettingsUiMode */
    int32_t cursor;         /* Active row index */
    int32_t gp_tab;         /* 0 = Gameplay, 1 = Cheats */
    int32_t ctrl_tab;       /* 0 = Settings, 1 = Keybinds */
    int32_t listening_act;  /* -1 = normal, 0..9 = waiting for key press to bind BW_ACT_* */
    int32_t sp_level_idx;   /* 0..26 verified playable SP campaign levels */
    int32_t from_frontend;  /* 1 = opened from native Frontend Options (0x00417750) */
    int32_t in_mp_arena;    /* 1 = active MP bot skirmish, 0 = SP / Frontend */
    int32_t in_game_3d;     /* 1 = GameState == 2 */
    int32_t monitor_count;  /* Detected Win32 displays (1..8) */
    int32_t cdda_tracks;    /* Loaded Redbook audio tracks (0 if none, 12 if loaded) */

    /* Live display/audio/controls/gameplay mirror for crisp UI rendering */
    int32_t video_mode;
    int32_t width;
    int32_t height;
    int32_t monitor_idx;
    int32_t vsync;
    int32_t texture_filter;
    int32_t aspect_mode;
    int32_t hud_layout;
    int32_t fps_mode;
    int32_t fog_mode;
    int32_t ps1_hud_contrast;
    int32_t gfx_msaa;
    int32_t gfx_bloom;
    int32_t gfx_lights;
    int32_t gfx_aniso;

    int32_t bgm_volume;
    int32_t sfx_volume;
    int32_t audio_source;
    char    ps1_region_label[24];

    int32_t modern_controls;
    int32_t mouse_look_mode;
    float   mouse_sens;
    int32_t invert_y;
    float   gamepad_deadzone;
    char    gamepad_name[48];
    int32_t keybinds[12];   /* Live mirror of cfg->keybinds[BW_ACTION_COUNT] */

    int32_t skip_fmv;
    int32_t fmv_source;
    int32_t no_energon_drain;
    int32_t hud_kill_feed;
    int32_t hud_hit_feedback;
    int32_t default_bot_count;
    int32_t default_bot_diff;

    int32_t god_mode;
    int32_t dbg_hud_open;

    /* [Mods] mirror */
    char    mod_pack_label[48];
    int32_t mod_pack_count;
    int32_t mod_audio_enabled;
    int32_t mod_textures_enabled;
    int32_t mod_mwd_enabled;
    int32_t mod_dump_textures;

    /* Virtual 640x480 mouse cursor position for hover/click feedback */
    float   mouse_x;
    float   mouse_y;
    int32_t mouse_valid;
} BwSettingsMenuState;

/* Core-side lifecycle & input tick (called from bot_session.c on main thread) */
void bw_settings_menu_open_frontend(void);
void bw_settings_menu_open_pause(int in_mp_arena);
void bw_settings_menu_open_page(BwSettingsUiMode mode);
void bw_settings_menu_close_all(void);
int  bw_settings_menu_is_open(void);
void bw_settings_menu_tick(void);
const BwSettingsMenuState* bw_settings_menu_get_state(void);

/* Renderer-side overlay draw (called from skirmish_ui.c inside BWD3D16R.DLL) */
void bw_settings_menu_render(const BwSettingsMenuState* st);

#ifdef __cplusplus
}
#endif

#endif /* BW_SETTINGS_MENU_H */
