#ifndef BW_CONFIG_H
#define BW_CONFIG_H

#include <stdint.h>

#define BW_CONFIG_MAGIC   0x57425239u /* "9RBW" */
#define BW_CONFIG_VERSION 9u

#define BW_ACT_FORWARD   0
#define BW_ACT_BACKWARD  1
#define BW_ACT_TURN_L    2
#define BW_ACT_TURN_R    3
#define BW_ACT_STRAFE_L  4
#define BW_ACT_STRAFE_R  5
#define BW_ACT_FIRE      6
#define BW_ACT_SPECIAL   7
#define BW_ACT_JUMP      8
#define BW_ACT_TRANSFORM 9
#define BW_ACT_CAMERA    10
#define BW_ACT_SIDESTEP  11
#define BW_ACTION_COUNT  12

#define BW_VIDEO_BORDERLESS 0
#define BW_VIDEO_WINDOWED   1
#define BW_VIDEO_FULLSCREEN 2

#define BW_FILTER_NEAREST   0
#define BW_FILTER_BILINEAR  1

#define BW_ASPECT_4_3       0
#define BW_ASPECT_HOR_PLUS  1
#define BW_ASPECT_STRETCH   2
#define BW_ASPECT_WIDE      BW_ASPECT_HOR_PLUS

#define BW_HUD_EDGE         0
#define BW_HUD_SAFE_4_3     1

#define BW_FPS_30           0
#define BW_FPS_60           1
#define BW_FPS_UNLOCKED     2

#define BW_FOG_CLASSIC      0
#define BW_FOG_EXTENDED     1
#define BW_FOG_CLEAR        2

#define BW_BLOOM_OFF        0
#define BW_BLOOM_SUBTLE     1
#define BW_BLOOM_HIGH       2

#define BW_AUDIO_AUTO       0
#define BW_AUDIO_PC_CDDA    1
#define BW_AUDIO_PS1_XA     2

#define BW_FMV_AUTO         0
#define BW_FMV_PC_RPL       1
#define BW_FMV_PS1_STR      2

#define BW_MODE_FFA 0
#define BW_MODE_TDM 1

#define BW_DIFF_EASY   0
#define BW_DIFF_NORMAL 1
#define BW_DIFF_HARD   2

#define BW_MOUSE_LOOK_OFF   0
#define BW_MOUSE_LOOK_HOLD  1
#define BW_MOUSE_LOOK_FREE  2

#ifdef __cplusplus
extern "C" {
#endif

typedef struct BwRuntimeConfig {
    uint32_t magic;
    uint32_t version;
    uint32_t struct_size;

    /* Paths (UTF-8 / ANSI Win32 paths) */
    char game_dir[512];
    char pc_disc_image[512]; /* Resolved .iso/.bin/.mdf when launched from a PC disc image */
    char cdda_cue[512];
    char ps1_disc[512];
    char ini_path[512];
    char runtime_dir[512];
    char screenshot_dir[512];
    char launcher_path[512]; /* Full path to bw_launcher.exe for LAUNCH 2ND SCREEN */
    char mods_root[512];     /* Full path to <exe_dir>\mods */

    /* [Video] */
    int32_t video_mode;      /* 0 = Borderless, 1 = Windowed, 2 = Fullscreen */
    int32_t width;           /* default 1280, clamped 640..7680 */
    int32_t height;          /* default 960,  clamped 480..4320 */
    int32_t monitor_idx;     /* 0..7 target monitor index */
    int32_t vsync;           /* default 1 */
    int32_t texture_filter;  /* 0 = Sharp (GL_NEAREST, default), 1 = Bilinear (GL_LINEAR) */
    int32_t aspect_mode;     /* 0 = Classic 4:3, 1 = Hor+ Widescreen, 2 = Stretch 16:9 */
    int32_t hud_layout;      /* 0 = Edge-Anchored (default), 1 = 4:3 Safe-Zone */
    int32_t fps_mode;        /* 0 = 30 FPS (1998), 1 = 60 FPS (default), 2 = Unlocked / VSync */
    int32_t fog_mode;        /* 0 = Classic 1998, 1 = Extended, 2 = Clear */
    int32_t ps1_hud_contrast;/* 0 = Classic 1998 PC HUD, 1 = Opaque PS1 HUD Contrast */
    int32_t gfx_msaa;        /* 0 = Off (default), 2, 4, 8 */
    int32_t gfx_bloom;       /* 0 = Off (default), 1 = Subtle, 2 = High */
    int32_t gfx_lights;      /* 0 = Off (default), 1 = On */
    int32_t gfx_aniso;       /* 0 = Off (default), 4, 8, 16 */
    int32_t live_virt_w;     /* Runtime virtual canvas width (640..1280), not persisted to INI */

    /* [Audio] */
    int32_t bgm_volume;      /* 0..100, default 100 */
    int32_t sfx_volume;      /* 0..100, default 100 */
    int32_t audio_source;    /* 0 = Auto (PC CD-DA -> PS1 XA), 1 = PC CD-DA, 2 = PS1 XA */

    /* [Controls] */
    int32_t modern_controls; /* 1 = WASD + Mouse-Look + Dual-Analog, 0 = Classic 1998 */
    int32_t mouse_look_mode; /* 0 = Off, 1 = Hold MMB/V, 2 = Free Look (auto-disabled if osk.exe open) */
    float   mouse_sens;      /* 0.1..10.0, default 1.0 */
    int32_t invert_y;        /* 0 or 1 */
    float   gamepad_deadzone;/* 0.05..0.60, default 0.18 */
    int32_t keybinds[BW_ACTION_COUNT]; /* Win32 VK_* codes per BW_ACT_* */

    /* [Gameplay] */
    int32_t skip_fmv;        /* 1 = Skip intro FMVs (default), 0 = Play */
    int32_t fmv_source;      /* 0 = Auto (PC .RPL -> PS1 .STR), 1 = PC .RPL, 2 = PS1 .STR */
    int32_t no_energon_drain;/* 0 = Authentic SP Energon drain (default), 1 = Disable Energon drain */
    int32_t hud_kill_feed;   /* 1 = Show compact 3-line kill feed (default), 0 = Off */
    int32_t hud_hit_feedback;/* 1 = Show hitmarker & directional damage flash (default), 0 = Off */
    int32_t default_bot_count;/* 1..3 (default 3) */
    int32_t default_bot_diff; /* 0 = Easy, 1 = Normal (default), 2 = Hard */
    int32_t language;        /* 2 = English (default) */

    /* [Mods] */
    char    active_mod_pack[128]; /* "" = Stock (Off), or folder name under mods/ */
    int32_t mod_audio_enabled;    /* 1 = On (default), 0 = Off */
    int32_t mod_textures_enabled; /* 1 = On (default), 0 = Off */
    int32_t mod_mwd_enabled;      /* 1 = On (default), 0 = Off */
    int32_t mod_dump_textures;    /* 0 = Off (default), 1 = Dump encountered pages to mods/_dumped_textures/ */
    int32_t mod_log_sfx;          /* 0 = Off (default), 1 = Log triggered SFX IDs to mods/_dumped_sfx/ */

    /* Live revision counter bumped whenever Display settings change at runtime */
    uint32_t display_revision;

    /* Transient CLI overrides (never saved to beastwars.ini) */
    int32_t cli_has_pos;
    int32_t cli_pos_x;
    int32_t cli_pos_y;
    int32_t cli_has_size;
    int32_t cli_width;
    int32_t cli_height;
    int32_t cli_monitor;     /* -1 = default */
    int32_t cli_video_override; /* 0 = none, 1 = transient override active */
    int32_t cli_pad;         /* -1 = any, 0..3 = forced pad index */
    int32_t cli_mute_bgm;    /* 0 or 1 */
    int32_t cli_multi_instance; /* 1 = never write beastwars.ini */
    int32_t cli_verify_frames;  /* 0 = normal, >0 = capture & exit after N frames */
    char    cli_verify_menu[32]; /* Optional menu page to open during --verify-frames */

    /* Phase 2B transient Skirmish / Bot CLI overrides (never saved to beastwars.ini) */
    int32_t cli_skirmish;       /* 1 = auto-launch offline skirmish */
    int32_t cli_map;            /* 1..8 (MPLAYER1..8.MAP), default 1 */
    int32_t cli_char;           /* 0..9 UI index (0..4 Maximals, 5..9 Predacons), default 0 */
    int32_t cli_bots;           /* 1..3 (coerced to 3 if TDM & 2), default 3 */
    int32_t cli_mode;           /* BW_MODE_FFA (0) or BW_MODE_TDM (1) */
    int32_t cli_diff;           /* BW_DIFF_EASY (0), NORMAL (1), HARD (2) */
    int32_t cli_frags;          /* 5..50, default 15 */
    int32_t cli_sp_level;       /* -1 = disabled, 0..55 = direct SP campaign/rescue level */
    int32_t cli_has_char;       /* 1 if --char was explicitly passed on CLI */
    int32_t cli_net_host;       /* 1 if --host [port] was passed */
    int32_t cli_net_join;       /* 1 if --join <ip[:port]> was passed */
    int32_t cli_net_port;       /* TCP/UDP port (default 27960) */
    char    cli_net_ip[64];     /* Target IP for --join */
    char    cli_telemetry_out[512];
} BwRuntimeConfig;

void bw_config_defaults(BwRuntimeConfig* cfg);
void bw_config_clamp(BwRuntimeConfig* cfg);
int  bw_config_load(BwRuntimeConfig* cfg, const char* ini_path);
int  bw_config_save(const BwRuntimeConfig* cfg, const char* ini_path);

#ifdef __cplusplus
}
#endif

#endif /* BW_CONFIG_H */
