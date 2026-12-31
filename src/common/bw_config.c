#include "common/bw_config.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int clamp_i32(int v, int lo, int hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static float clamp_f32(float v, float lo, float hi) {
    if (!(v >= lo)) return lo; /* also catches NaN */
    if (v > hi) return hi;
    return v;
}

static void trim_inplace(char* s) {
    char* p = s;
    while (*p && isspace((unsigned char)*p)) p++;
    if (p != s) memmove(s, p, strlen(p) + 1);
    size_t n = strlen(s);
    while (n > 0 && isspace((unsigned char)s[n - 1])) {
        s[--n] = '\0';
    }
}

static int ieq_str(const char* a, const char* b) {
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return 0;
        a++;
        b++;
    }
    return (*a == '\0' && *b == '\0');
}

void bw_config_defaults(BwRuntimeConfig* cfg) {
    memset(cfg, 0, sizeof(*cfg));
    cfg->magic            = BW_CONFIG_MAGIC;
    cfg->version          = BW_CONFIG_VERSION;
    cfg->struct_size      = (uint32_t)sizeof(BwRuntimeConfig);
    cfg->video_mode        = BW_VIDEO_BORDERLESS;
    cfg->width             = 1280;
    cfg->height            = 960;
    cfg->monitor_idx       = 0;
    cfg->vsync             = 1;
    cfg->texture_filter    = BW_FILTER_NEAREST;
    cfg->aspect_mode       = BW_ASPECT_4_3;
    cfg->hud_layout        = BW_HUD_EDGE;
    cfg->fps_mode          = BW_FPS_60;
    cfg->fog_mode          = BW_FOG_CLASSIC;
    cfg->gfx_msaa          = 0;
    cfg->gfx_bloom         = BW_BLOOM_OFF;
    cfg->gfx_lights        = 0;
    cfg->gfx_aniso         = 0;
    cfg->live_virt_w       = 640;
    cfg->bgm_volume        = 100;
    cfg->sfx_volume        = 100;
    cfg->modern_controls   = 1;
    cfg->mouse_look_mode   = BW_MOUSE_LOOK_FREE;
    cfg->mouse_sens        = 1.0f;
    cfg->invert_y          = 0;
    cfg->gamepad_deadzone  = 0.18f;
    cfg->keybinds[BW_ACT_FORWARD]   = 'W';
    cfg->keybinds[BW_ACT_BACKWARD]  = 'S';
    cfg->keybinds[BW_ACT_TURN_L]    = 0x25; /* VK_LEFT */
    cfg->keybinds[BW_ACT_TURN_R]    = 0x27; /* VK_RIGHT */
    cfg->keybinds[BW_ACT_STRAFE_L]  = 'A';
    cfg->keybinds[BW_ACT_STRAFE_R]  = 'D';
    cfg->keybinds[BW_ACT_FIRE]      = 0xA2; /* VK_LCONTROL */
    cfg->keybinds[BW_ACT_SPECIAL]   = 'C';
    cfg->keybinds[BW_ACT_JUMP]      = 0x20; /* VK_SPACE */
    cfg->keybinds[BW_ACT_TRANSFORM] = 'T';
    cfg->keybinds[BW_ACT_CAMERA]    = 'V';
    cfg->keybinds[BW_ACT_SIDESTEP]  = 0xA0; /* VK_LSHIFT */
    cfg->skip_fmv          = 1;
    cfg->hud_kill_feed     = 1;
    cfg->hud_hit_feedback  = 1;
    cfg->default_bot_count = 3;
    cfg->default_bot_diff  = BW_DIFF_NORMAL;
    cfg->language          = 2;
    cfg->active_mod_pack[0]= '\0';
    cfg->mod_audio_enabled = 1;
    cfg->mod_textures_enabled = 1;
    cfg->mod_mwd_enabled   = 1;
    cfg->mod_dump_textures = 0;
    cfg->mod_log_sfx       = 0;
    cfg->display_revision  = 0u;
    cfg->cli_monitor      = -1;
    cfg->cli_pad          = -1;
    cfg->cli_skirmish     = 0;
    cfg->cli_map          = 1;
    cfg->cli_char         = 5; /* Default UI 5 = Optimus Primal (internal 6) */
    cfg->cli_bots         = 3;
    cfg->cli_mode         = BW_MODE_FFA;
    cfg->cli_diff         = BW_DIFF_NORMAL;
    cfg->cli_frags        = 15;
    cfg->cli_sp_level     = -1;
    cfg->cli_has_char     = 0;
    cfg->cli_net_host     = 0;
    cfg->cli_net_join     = 0;
    cfg->cli_net_port     = 27960;
    cfg->cli_verify_menu[0] = '\0';
    snprintf(cfg->cli_net_ip, sizeof(cfg->cli_net_ip), "127.0.0.1");
}

void bw_config_clamp(BwRuntimeConfig* cfg) {
    if (cfg->video_mode < BW_VIDEO_BORDERLESS || cfg->video_mode > BW_VIDEO_FULLSCREEN) {
        cfg->video_mode = BW_VIDEO_BORDERLESS;
    }
    cfg->width             = clamp_i32(cfg->width, 640, 7680);
    cfg->height            = clamp_i32(cfg->height, 480, 4320);
    cfg->monitor_idx       = clamp_i32(cfg->monitor_idx, 0, 7);
    cfg->vsync             = cfg->vsync ? 1 : 0;
    cfg->texture_filter    = (cfg->texture_filter == BW_FILTER_BILINEAR) ? BW_FILTER_BILINEAR : BW_FILTER_NEAREST;
    cfg->aspect_mode       = clamp_i32(cfg->aspect_mode, BW_ASPECT_4_3, BW_ASPECT_STRETCH);
    cfg->hud_layout        = (cfg->hud_layout == BW_HUD_SAFE_4_3) ? BW_HUD_SAFE_4_3 : BW_HUD_EDGE;
    cfg->fps_mode          = clamp_i32(cfg->fps_mode, BW_FPS_30, BW_FPS_60);
    cfg->fog_mode          = clamp_i32(cfg->fog_mode, BW_FOG_CLASSIC, BW_FOG_CLEAR);
    cfg->ps1_hud_contrast  = cfg->ps1_hud_contrast ? 1 : 0;
    if (cfg->gfx_msaa != 2 && cfg->gfx_msaa != 4 && cfg->gfx_msaa != 8) cfg->gfx_msaa = 0;
    cfg->gfx_bloom         = clamp_i32(cfg->gfx_bloom, BW_BLOOM_OFF, BW_BLOOM_HIGH);
    cfg->gfx_lights        = cfg->gfx_lights ? 1 : 0;
    if (cfg->gfx_aniso != 4 && cfg->gfx_aniso != 8 && cfg->gfx_aniso != 16) cfg->gfx_aniso = 0;
    cfg->live_virt_w       = clamp_i32(cfg->live_virt_w ? cfg->live_virt_w : 640, 640, 1280);
    cfg->bgm_volume        = clamp_i32(cfg->bgm_volume, 0, 100);
    cfg->sfx_volume        = clamp_i32(cfg->sfx_volume, 0, 100);
    cfg->audio_source      = clamp_i32(cfg->audio_source, BW_AUDIO_AUTO, BW_AUDIO_PS1_XA);
    cfg->fmv_source        = clamp_i32(cfg->fmv_source, BW_FMV_AUTO, BW_FMV_PS1_STR);
    cfg->no_energon_drain  = cfg->no_energon_drain ? 1 : 0;
    cfg->modern_controls   = cfg->modern_controls ? 1 : 0;
    cfg->mouse_look_mode   = clamp_i32(cfg->mouse_look_mode, BW_MOUSE_LOOK_OFF, BW_MOUSE_LOOK_FREE);
    cfg->mouse_sens        = clamp_f32(cfg->mouse_sens, 0.1f, 10.0f);
    cfg->invert_y          = cfg->invert_y ? 1 : 0;
    cfg->gamepad_deadzone  = clamp_f32(cfg->gamepad_deadzone, 0.05f, 0.60f);
    for (int i = 0; i < BW_ACTION_COUNT; i++) {
        if (cfg->keybinds[i] <= 0 || cfg->keybinds[i] > 254) {
            static const int32_t k_def_vk[BW_ACTION_COUNT] = {
                'W', 'S', 0x25, 0x27, 'A', 'D', 0xA2, 'C', 0x20, 'T', 'V', 0xA0
            };
            cfg->keybinds[i] = k_def_vk[i];
        }
    }
    cfg->skip_fmv          = cfg->skip_fmv ? 1 : 0;
    cfg->hud_kill_feed     = cfg->hud_kill_feed ? 1 : 0;
    cfg->hud_hit_feedback  = cfg->hud_hit_feedback ? 1 : 0;
    cfg->default_bot_count = clamp_i32(cfg->default_bot_count, 1, 3);
    cfg->default_bot_diff  = clamp_i32(cfg->default_bot_diff, BW_DIFF_EASY, BW_DIFF_HARD);
    cfg->language          = clamp_i32(cfg->language, 0, 5);
    if (cfg->cli_pad < -1 || cfg->cli_pad > 3) cfg->cli_pad = -1;
    cfg->cli_skirmish     = cfg->cli_skirmish ? 1 : 0;
    cfg->cli_map          = clamp_i32(cfg->cli_map, 1, 10); /* 1..7 retail MP + 8..10 Bonus Boss Arenas */
    cfg->cli_char         = clamp_i32(cfg->cli_char, 0, 9);
    cfg->cli_bots         = clamp_i32(cfg->cli_bots, cfg->cli_net_host ? 0 : 1, 3);
    cfg->cli_mode         = BW_MODE_FFA;
    cfg->cli_diff         = clamp_i32(cfg->cli_diff, BW_DIFF_EASY, BW_DIFF_HARD);
    cfg->cli_frags        = clamp_i32(cfg->cli_frags, 5, 50);
    if (cfg->cli_sp_level < -1 || cfg->cli_sp_level > 55) cfg->cli_sp_level = -1;
    cfg->cli_has_char     = cfg->cli_has_char ? 1 : 0;
    cfg->cli_net_host     = cfg->cli_net_host ? 1 : 0;
    cfg->cli_net_join     = cfg->cli_net_join ? 1 : 0;
    cfg->cli_net_port     = clamp_i32(cfg->cli_net_port, 1024, 65535);
}

int bw_config_load(BwRuntimeConfig* cfg, const char* ini_path) {
    bw_config_defaults(cfg);
    if (ini_path && ini_path[0]) {
        snprintf(cfg->ini_path, sizeof(cfg->ini_path), "%s", ini_path);
    }
    if (!ini_path || !ini_path[0]) return 0;

    FILE* f = fopen(ini_path, "r");
    if (!f) return 0;

    char section[64] = "";
    char line[1024];
    int seen_mouse_look = 0;
    while (fgets(line, sizeof(line), f)) {
        trim_inplace(line);
        if (!line[0] || line[0] == ';' || line[0] == '#') continue;
        if (line[0] == '[') {
            char* end = strchr(line, ']');
            if (end) {
                *end = '\0';
                snprintf(section, sizeof(section), "%s", line + 1);
                trim_inplace(section);
            }
            continue;
        }
        char* eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        char* key = line;
        char* val = eq + 1;
        trim_inplace(key);
        trim_inplace(val);

        if (ieq_str(section, "Paths")) {
            if (ieq_str(key, "game_dir")) {
                snprintf(cfg->game_dir, sizeof(cfg->game_dir), "%s", val);
            } else if (ieq_str(key, "cdda_cue")) {
                snprintf(cfg->cdda_cue, sizeof(cfg->cdda_cue), "%s", val);
            } else if (ieq_str(key, "ps1_disc")) {
                snprintf(cfg->ps1_disc, sizeof(cfg->ps1_disc), "%s", val);
            }
        } else if (ieq_str(section, "Video")) {
            if (ieq_str(key, "mode")) {
                if (ieq_str(val, "windowed")) cfg->video_mode = BW_VIDEO_WINDOWED;
                else if (ieq_str(val, "fullscreen")) cfg->video_mode = BW_VIDEO_FULLSCREEN;
                else cfg->video_mode = BW_VIDEO_BORDERLESS;
            } else if (ieq_str(key, "width")) {
                cfg->width = atoi(val);
            } else if (ieq_str(key, "height")) {
                cfg->height = atoi(val);
            } else if (ieq_str(key, "monitor")) {
                cfg->monitor_idx = atoi(val);
            } else if (ieq_str(key, "vsync")) {
                cfg->vsync = atoi(val) != 0 ? 1 : 0;
            } else if (ieq_str(key, "texture_filter")) {
                cfg->texture_filter = (ieq_str(val, "bilinear") || atoi(val) == 1) ? BW_FILTER_BILINEAR : BW_FILTER_NEAREST;
            } else if (ieq_str(key, "aspect_mode")) {
                if (ieq_str(val, "stretch") || atoi(val) == 2) cfg->aspect_mode = BW_ASPECT_STRETCH;
                else if (ieq_str(val, "hor+") || ieq_str(val, "widescreen") || atoi(val) == 1) cfg->aspect_mode = BW_ASPECT_HOR_PLUS;
                else cfg->aspect_mode = BW_ASPECT_4_3;
            } else if (ieq_str(key, "hud_layout")) {
                cfg->hud_layout = (ieq_str(val, "safe43") || atoi(val) == 1) ? BW_HUD_SAFE_4_3 : BW_HUD_EDGE;
            } else if (ieq_str(key, "fps_mode")) {
                if (ieq_str(val, "30") || atoi(val) == 0) cfg->fps_mode = BW_FPS_30;
                else if (ieq_str(val, "unlocked") || atoi(val) == 2) cfg->fps_mode = BW_FPS_UNLOCKED;
                else cfg->fps_mode = BW_FPS_60;
            } else if (ieq_str(key, "fog_mode")) {
                if (ieq_str(val, "extended") || atoi(val) == 1) cfg->fog_mode = BW_FOG_EXTENDED;
                else if (ieq_str(val, "clear") || atoi(val) == 2) cfg->fog_mode = BW_FOG_CLEAR;
                else cfg->fog_mode = BW_FOG_CLASSIC;
            } else if (ieq_str(key, "ps1_hud_contrast")) {
                cfg->ps1_hud_contrast = atoi(val) != 0 ? 1 : 0;
            } else if (ieq_str(key, "gfx_msaa")) {
                cfg->gfx_msaa = atoi(val);
            } else if (ieq_str(key, "gfx_bloom")) {
                if (ieq_str(val, "subtle") || atoi(val) == 1) cfg->gfx_bloom = BW_BLOOM_SUBTLE;
                else if (ieq_str(val, "high") || atoi(val) == 2) cfg->gfx_bloom = BW_BLOOM_HIGH;
                else cfg->gfx_bloom = BW_BLOOM_OFF;
            } else if (ieq_str(key, "gfx_dynamic_lights")) {
                cfg->gfx_lights = atoi(val) != 0 ? 1 : 0;
            } else if (ieq_str(key, "gfx_anisotropy")) {
                cfg->gfx_aniso = atoi(val);
            }
        } else if (ieq_str(section, "Audio")) {
            if (ieq_str(key, "bgm_volume")) {
                cfg->bgm_volume = atoi(val);
            } else if (ieq_str(key, "sfx_volume")) {
                cfg->sfx_volume = atoi(val);
            } else if (ieq_str(key, "audio_source")) {
                if (ieq_str(val, "cdda") || atoi(val) == 1) cfg->audio_source = BW_AUDIO_PC_CDDA;
                else if (ieq_str(val, "ps1") || ieq_str(val, "xa") || atoi(val) == 2) cfg->audio_source = BW_AUDIO_PS1_XA;
                else cfg->audio_source = BW_AUDIO_AUTO;
            }
        } else if (ieq_str(section, "Controls")) {
            if (ieq_str(key, "modern_controls")) {
                cfg->modern_controls = atoi(val) != 0 ? 1 : 0;
            } else if (ieq_str(key, "mouse_look")) {
                seen_mouse_look = 1;
                if (ieq_str(val, "free") || ieq_str(val, "2")) {
                    cfg->mouse_look_mode = BW_MOUSE_LOOK_FREE;
                } else if (ieq_str(val, "hold") || ieq_str(val, "mmb") || ieq_str(val, "1")) {
                    cfg->mouse_look_mode = BW_MOUSE_LOOK_HOLD;
                } else if (ieq_str(val, "off") || ieq_str(val, "0")) {
                    cfg->mouse_look_mode = BW_MOUSE_LOOK_OFF;
                } else {
                    cfg->mouse_look_mode = BW_MOUSE_LOOK_FREE;
                }
            } else if (ieq_str(key, "mouse_sens")) {
                cfg->mouse_sens = (float)atof(val);
            } else if (ieq_str(key, "invert_y")) {
                cfg->invert_y = atoi(val) != 0 ? 1 : 0;
            } else if (ieq_str(key, "gamepad_deadzone")) {
                cfg->gamepad_deadzone = (float)atof(val);
            }
        } else if (ieq_str(section, "Keybinds")) {
            static const char* const k_bind_keys[BW_ACTION_COUNT] = {
                "forward", "backward", "turn_left", "turn_right",
                "strafe_left", "strafe_right", "fire", "special", "jump", "transform",
                "camera", "sidestep"
            };
            for (int i = 0; i < BW_ACTION_COUNT; i++) {
                if (ieq_str(key, k_bind_keys[i])) {
                    cfg->keybinds[i] = (int32_t)strtol(val, NULL, 0);
                    break;
                }
            }
        } else if (ieq_str(section, "Gameplay")) {
            if (ieq_str(key, "skip_fmv")) {
                cfg->skip_fmv = atoi(val) != 0 ? 1 : 0;
            } else if (ieq_str(key, "fmv_source")) {
                if (ieq_str(val, "rpl") || atoi(val) == 1) cfg->fmv_source = BW_FMV_PC_RPL;
                else if (ieq_str(val, "str") || ieq_str(val, "ps1") || atoi(val) == 2) cfg->fmv_source = BW_FMV_PS1_STR;
                else cfg->fmv_source = BW_FMV_AUTO;
            } else if (ieq_str(key, "no_energon_drain")) {
                cfg->no_energon_drain = atoi(val) != 0 ? 1 : 0;
            } else if (ieq_str(key, "hud_kill_feed")) {
                cfg->hud_kill_feed = atoi(val) != 0 ? 1 : 0;
            } else if (ieq_str(key, "hud_hit_feedback")) {
                cfg->hud_hit_feedback = atoi(val) != 0 ? 1 : 0;
            } else if (ieq_str(key, "default_bot_count")) {
                cfg->default_bot_count = atoi(val);
            } else if (ieq_str(key, "default_bot_diff")) {
                cfg->default_bot_diff = atoi(val);
            } else if (ieq_str(key, "language")) {
                cfg->language = atoi(val);
            }
        } else if (ieq_str(section, "Mods")) {
            if (ieq_str(key, "active_pack")) {
                snprintf(cfg->active_mod_pack, sizeof(cfg->active_mod_pack), "%s", val);
            } else if (ieq_str(key, "custom_audio")) {
                cfg->mod_audio_enabled = atoi(val) != 0 ? 1 : 0;
            } else if (ieq_str(key, "custom_textures")) {
                cfg->mod_textures_enabled = atoi(val) != 0 ? 1 : 0;
            } else if (ieq_str(key, "custom_models")) {
                cfg->mod_mwd_enabled = atoi(val) != 0 ? 1 : 0;
            }
        }
    }
    fclose(f);
    if (!seen_mouse_look && !cfg->modern_controls) {
        cfg->mouse_look_mode = BW_MOUSE_LOOK_OFF;
    }
    bw_config_clamp(cfg);
    return 1;
}

int bw_config_save(const BwRuntimeConfig* cfg, const char* ini_path) {
    if (!cfg) return 0;
    if (cfg->cli_multi_instance) return 1; /* never write INI in multi-instance mode */
    const char* target = (ini_path && ini_path[0]) ? ini_path : cfg->ini_path;
    if (!target || !target[0]) return 0;

    FILE* f = fopen(target, "w");
    if (!f) return 0;

    const char* mode_str = "borderless";
    if (cfg->video_mode == BW_VIDEO_WINDOWED) mode_str = "windowed";
    else if (cfg->video_mode == BW_VIDEO_FULLSCREEN) mode_str = "fullscreen";

    const char* fog_str = "classic";
    if (cfg->fog_mode == BW_FOG_EXTENDED) fog_str = "extended";
    else if (cfg->fog_mode == BW_FOG_CLEAR) fog_str = "clear";

    fprintf(f, "[Paths]\n");
    fprintf(f, "game_dir=%s\n", cfg->game_dir);
    fprintf(f, "cdda_cue=%s\n", cfg->cdda_cue);
    fprintf(f, "ps1_disc=%s\n\n", cfg->ps1_disc);

    fprintf(f, "[Video]\n");
    fprintf(f, "mode=%s\n", mode_str);
    fprintf(f, "width=%d\n", cfg->width);
    fprintf(f, "height=%d\n", cfg->height);
    fprintf(f, "monitor=%d\n", cfg->monitor_idx);
    fprintf(f, "vsync=%d\n", cfg->vsync);
    const char* asp_str = "4:3";
    if (cfg->aspect_mode == BW_ASPECT_HOR_PLUS) asp_str = "hor+";
    else if (cfg->aspect_mode == BW_ASPECT_STRETCH) asp_str = "stretch";
    const char* fps_str = "60";
    if (cfg->fps_mode == BW_FPS_30) fps_str = "30";
    else if (cfg->fps_mode == BW_FPS_UNLOCKED) fps_str = "unlocked";

    fprintf(f, "texture_filter=%s\n", cfg->texture_filter == BW_FILTER_BILINEAR ? "bilinear" : "nearest");
    fprintf(f, "aspect_mode=%s\n", asp_str);
    fprintf(f, "hud_layout=%s\n", cfg->hud_layout == BW_HUD_SAFE_4_3 ? "safe43" : "edge");
    fprintf(f, "fps_mode=%s\n", fps_str);
    fprintf(f, "fog_mode=%s\n", fog_str);
    fprintf(f, "ps1_hud_contrast=%d\n", cfg->ps1_hud_contrast);
    fprintf(f, "gfx_msaa=%d\n", cfg->gfx_msaa);
    fprintf(f, "gfx_bloom=%d\n", cfg->gfx_bloom);
    fprintf(f, "gfx_dynamic_lights=%d\n", cfg->gfx_lights);
    fprintf(f, "gfx_anisotropy=%d\n\n", cfg->gfx_aniso);

    const char* aud_str = "auto";
    if (cfg->audio_source == BW_AUDIO_PC_CDDA) aud_str = "cdda";
    else if (cfg->audio_source == BW_AUDIO_PS1_XA) aud_str = "xa";

    fprintf(f, "[Audio]\n");
    fprintf(f, "bgm_volume=%d\n", cfg->bgm_volume);
    fprintf(f, "sfx_volume=%d\n", cfg->sfx_volume);
    fprintf(f, "audio_source=%s\n\n", aud_str);

    const char* ml_str = "free";
    if (cfg->mouse_look_mode == BW_MOUSE_LOOK_OFF) ml_str = "off";
    else if (cfg->mouse_look_mode == BW_MOUSE_LOOK_HOLD) ml_str = "hold";

    fprintf(f, "[Controls]\n");
    fprintf(f, "modern_controls=%d\n", cfg->modern_controls);
    fprintf(f, "mouse_look=%s\n", ml_str);
    fprintf(f, "mouse_sens=%.2f\n", cfg->mouse_sens);
    fprintf(f, "invert_y=%d\n", cfg->invert_y);
    fprintf(f, "gamepad_deadzone=%.2f\n\n", cfg->gamepad_deadzone);

    fprintf(f, "[Keybinds]\n");
    {
        static const char* const k_bind_keys[BW_ACTION_COUNT] = {
            "forward", "backward", "turn_left", "turn_right",
            "strafe_left", "strafe_right", "fire", "special", "jump", "transform",
            "camera", "sidestep"
        };
        for (int i = 0; i < BW_ACTION_COUNT; i++) {
            fprintf(f, "%s=0x%02X\n", k_bind_keys[i], (unsigned)(cfg->keybinds[i] & 0xFF));
        }
    }
    fprintf(f, "\n");

    const char* fmv_str = "auto";
    if (cfg->fmv_source == BW_FMV_PC_RPL) fmv_str = "rpl";
    else if (cfg->fmv_source == BW_FMV_PS1_STR) fmv_str = "str";

    fprintf(f, "[Gameplay]\n");
    fprintf(f, "skip_fmv=%d\n", cfg->skip_fmv);
    fprintf(f, "fmv_source=%s\n", fmv_str);
    fprintf(f, "no_energon_drain=%d\n", cfg->no_energon_drain);
    fprintf(f, "hud_kill_feed=%d\n", cfg->hud_kill_feed);
    fprintf(f, "hud_hit_feedback=%d\n", cfg->hud_hit_feedback);
    fprintf(f, "default_bot_count=%d\n", cfg->default_bot_count);
    fprintf(f, "default_bot_diff=%d\n", cfg->default_bot_diff);
    fprintf(f, "language=%d\n\n", cfg->language);

    fprintf(f, "[Mods]\n");
    fprintf(f, "active_pack=%s\n", cfg->active_mod_pack);
    fprintf(f, "custom_audio=%d\n", cfg->mod_audio_enabled);
    fprintf(f, "custom_textures=%d\n", cfg->mod_textures_enabled);
    fprintf(f, "custom_models=%d\n", cfg->mod_mwd_enabled);

    fclose(f);
    return 1;
}
