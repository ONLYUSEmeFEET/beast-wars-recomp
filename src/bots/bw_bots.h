#ifndef BW_BOTS_H
#define BW_BOTS_H

#include <windows.h>
#include <stdint.h>
#include "common/bw_config.h"
#include "bots/bw_arena_data.h"

#ifdef __cplusplus
extern "C" {
#endif

#define BW_MAX_SLOTS       4
#define BW_CHAR_COUNT      10
#define BW_PICKUP_RESPAWN_TICKS (40 * 30) /* 40 seconds at 30 Hz */

/* Verified 1:1 from retail BW.EXE character model table at 0x004b5b88 (XAR descriptors):
 *   UI 0..4 -> internal 0..4  = Predacons (Megatron, Scorponok, Black Arachnia, Inferno, Tarantulas)
 *   internal 5                = NULL (skipped)
 *   UI 5..9 -> internal 6..10 = Maximals  (Optimus Primal, Cheetor, Dinobot, Rat Trap, Rhinox)
 */
static const uint16_t g_bw_ui_to_internal_char[BW_CHAR_COUNT] = {
    0, 1, 2, 3, 4, 6, 7, 8, 9, 10
};

static const char* const g_bw_char_names[BW_CHAR_COUNT] = {
    "Megatron", "Scorponok", "Black Arachnia", "Inferno", "Tarantulas",
    "Optimus Primal", "Cheetor", "Dinobot", "Rat Trap", "Rhinox"
};

static const char* const g_bw_bot_names[BW_MAX_SLOTS] = {
    "Player", "Bot-Alpha", "Bot-Bravo", "Bot-Gamma"
};

/* Short <=15-char retail-safe bot display names matching each Transformer (0..9) */
static const char* const g_bw_bot_char_names[BW_CHAR_COUNT] = {
    "Bot Megatron", "Bot Scorponok", "Bot Arachnia", "Bot Inferno", "Bot Tarantulas",
    "Bot Primal",   "Bot Cheetor",   "Bot Dinobot",  "Bot Rattrap", "Bot Rhinox"
};

/* Packed 14-byte BW.EXE network packet header (verified from 0x00475833 & 0x00474a53: sizeof == 14) */
#pragma pack(push, 1)
typedef struct BwNetHeader {
    uint8_t  type;        /* +0x00: 0x0b = game packet */
    uint32_t msg_id;      /* +0x01: 0x486..0x49b */
    uint32_t packet_size; /* +0x05: size (0x48b writes 0x04 despite 100-byte payload) */
    uint32_t sender_dpid; /* +0x09: sender DPID (0x1000 + slot) */
    uint8_t  player_slot; /* +0x0d: 0..3 strictly */
} BwNetHeader;

typedef struct BwPktTransform486 {
    BwNetHeader hdr;      /* 0x00..0x0d (14 bytes) */
    int16_t qw;           /* 0x0e */
    int16_t qx;           /* 0x10 */
    int16_t qy;           /* 0x12 */
    int16_t qz;           /* 0x14 */
    int16_t pos_x;        /* 0x16 */
    int16_t pos_y;        /* 0x18 */
    int16_t pos_z;        /* 0x1a */
    uint16_t flags;       /* 0x1c */
} BwPktTransform486;      /* 30 bytes (0x1e) */

typedef struct BwPktModeToggle487 {
    BwNetHeader hdr;      /* 0x00..0x0d (14 bytes) */
} BwPktModeToggle487;     /* 14 bytes */

typedef struct BwPktFullTransform488 {
    BwNetHeader hdr;      /* 0x00..0x0d (14 bytes) */
    int16_t  q1[4];       /* 0x0e..0x15 */
    int16_t  p1[3];       /* 0x16..0x1b */
    uint16_t pad1;        /* 0x1c..0x1d */
    int16_t  q2[4];       /* 0x1e..0x25 */
    int16_t  p2[3];       /* 0x26..0x2b */
    uint16_t pad2;        /* 0x2c..0x2d */
    uint32_t anim[2];     /* 0x2e..0x35 */
} BwPktFullTransform488;  /* 54 bytes (0x36) */

typedef struct BwPktFlags489 {
    BwNetHeader hdr;      /* 0x00..0x0d (14 bytes) */
    uint32_t state_flags; /* 0x0e: player+0x2fc */
    uint32_t action_flags;/* 0x12: player+0x164 */
} BwPktFlags489;          /* 22 bytes (0x16) */

typedef struct BwPktExplosion493 {
    BwNetHeader hdr;      /* 0x00..0x0d (14 bytes) */
    int16_t  pos[3];      /* 0x0e..0x13 */
    uint16_t pad;         /* 0x14..0x15 */
} BwPktExplosion493;      /* 22 bytes (0x16) */

typedef struct BwPktRespawn499 {
    BwNetHeader hdr;      /* 0x00..0x0d (14 bytes) */
} BwPktRespawn499;        /* 14 bytes (0x0e) */

typedef struct BwPktDamage48a {
    BwNetHeader hdr;      /* 0x00..0x0d (hdr.player_slot = victim slot) */
    uint8_t  attacker;    /* 0x0e */
    int16_t  damage;      /* 0x0f */
} BwPktDamage48a;         /* 17 bytes */

typedef struct BwPktProjectile48b {
    BwNetHeader hdr;      /* 0x00..0x0d (14 bytes) */
    uint8_t  payload[86]; /* 0x0e..0x63 -> total 100 bytes (0x64) */
} BwPktProjectile48b;

typedef struct BwPktSpawn48f {
    BwNetHeader hdr;      /* 0x00..0x0d (14 bytes) */
    uint16_t char_id;     /* 0x0e (translated internal char_id) */
    char     name[16];    /* 0x10..0x1f */
} BwPktSpawn48f;          /* 32 bytes (0x20) */

typedef struct BwPktScore490 {
    BwNetHeader hdr;      /* 0x00..0x0d */
    int16_t  frags;       /* 0x0e */
} BwPktScore490;          /* 16 bytes */

typedef struct BwPktVictory491 {
    BwNetHeader hdr;      /* 0x00..0x0d (hdr.player_slot = winner slot) */
} BwPktVictory491;        /* 14 bytes */

typedef struct BwPktPickup494 {
    BwNetHeader hdr;      /* 0x00..0x0d */
    uint16_t pickup_id;   /* 0x0e */
} BwPktPickup494;         /* 16 bytes */

/* Verified from MPSendSpecialAttack (0x00475d70, wire len 0x37 = 55 bytes) */
typedef struct BwPktSpecial49b {
    BwNetHeader hdr;      /* 0x00..0x0d (14 bytes) */
    int16_t  q1[4];       /* 0x0e..0x15 */
    int16_t  p1[3];       /* 0x16..0x1b */
    uint16_t pad1;        /* 0x1c..0x1d */
    int16_t  q2[4];       /* 0x1e..0x25 */
    int16_t  p2[3];       /* 0x26..0x2b */
    uint16_t pad2;        /* 0x2c..0x2d */
    uint32_t state[2];    /* 0x2e..0x35 */
    uint8_t  special_id;  /* 0x36: 0x12 = Rockets, 0x13 = Shockwave */
} BwPktSpecial49b;        /* 55 bytes (0x37) */
#pragma pack(pop)

/* Compile-time size verification */
typedef char bw_chk_hdr[sizeof(BwNetHeader) == 14 ? 1 : -1];
typedef char bw_chk_486[sizeof(BwPktTransform486) == 30 ? 1 : -1];
typedef char bw_chk_488[sizeof(BwPktFullTransform488) == 54 ? 1 : -1];
typedef char bw_chk_489[sizeof(BwPktFlags489) == 22 ? 1 : -1];
typedef char bw_chk_48a[sizeof(BwPktDamage48a) == 17 ? 1 : -1];
typedef char bw_chk_48b[sizeof(BwPktProjectile48b) == 100 ? 1 : -1];
typedef char bw_chk_48f[sizeof(BwPktSpawn48f) == 32 ? 1 : -1];
typedef char bw_chk_493[sizeof(BwPktExplosion493) == 22 ? 1 : -1];
typedef char bw_chk_499[sizeof(BwPktRespawn499) == 14 ? 1 : -1];
typedef char bw_chk_49b[sizeof(BwPktSpecial49b) == 55 ? 1 : -1];

typedef struct BwBotSlot {
    int32_t  active;
    int32_t  spawned;
    int32_t  slot;         /* 1..3 */
    int32_t  ui_char_id;   /* 0..9 */
    uint16_t internal_char;/* 0..4, 6..10 */
    int32_t  faction;      /* 0 = Maximal, 1 = Predacon */
    char     name[16];

    /* Kinematics in BW world units */
    float    x, y, z;
    float    vx, vy, vz;
    float    yaw;          /* radians */
    int32_t  in_beast_mode;
    int32_t  hp;
    int32_t  max_hp;
    int32_t  invuln_ticks;
    int32_t  respawn_ticks; /* >0 = dead/respawning delay */
    int32_t  fire_cooldown;
    int32_t  mode_cooldown;
    int32_t  strafe_dir;
    int32_t  strafe_timer;
    uint32_t last_state_flags;
    uint32_t last_action_flags;

    /* Navigation, Flanking & Tactical Combat Memory */
    int32_t  target_wp;
    int32_t  target_pickup;
    int32_t  last_spawn_idx;    /* Prevents respawning on the exact same pad twice in a row */
    int32_t  focus_target_slot; /* -1 = roam/pickup, 0..3 = active duel target */
    int32_t  path_node_idx;     /* Active A* nav-graph target node (-1 = direct) */
    int32_t  recent_damage_ticks; /* >0 = took damage recently (triggers evasive dodge) */
    int32_t  dodge_timer;       /* >0 = active burst-strafe evasion */
    int32_t  last_attacker_slot;/* 0..3 who last damaged this bot (-1 = none) */
    int32_t  sfx_cooldown;      /* Per-bot 3D positional weapon SFX throttle */
    float    flank_x, flank_z;
    int32_t  flank_timer;
    uint8_t  special_type;      /* 0 = none, 0x12 = Rockets, 0x13 = Shockwave */
    int32_t  special_ammo;
    float    last_x, last_z;
    int32_t  low_move_ticks;
    int32_t  wall_slide_timer;
    float    wall_slide_dx, wall_slide_dz;
    float    anchor_x, anchor_z;
    int32_t  anchor_ticks;

    /* Score & Telemetry */
    int32_t  frags;
    int32_t  deaths;
    int32_t  suicides;
    int32_t  stuck_ticks;
    int32_t  shots_fired;
    int32_t  pickups_collected;
    int32_t  transforms;
    float    total_displacement;
    float    spawn_x, spawn_z;
    float    min_x, max_x;
    float    min_z, max_z;
    float    max_net_from_spawn;
    float    init_p0_dist;
} BwBotSlot;

typedef struct BwPickupState {
    int32_t available;
    int32_t respawn_ticks;
} BwPickupState;

#define BW_KILL_FEED_COUNT 3

/* Directional damage indicator bitmask (relative to Player 0's facing basis @ 0x0050b194) */
#define BW_DMG_DIR_TOP    0x01
#define BW_DMG_DIR_BOTTOM 0x02
#define BW_DMG_DIR_LEFT   0x04
#define BW_DMG_DIR_RIGHT  0x08
#define BW_DMG_DIR_ALL    0x0F

typedef struct BwKillFeedEntry {
    char    text[48];
    int32_t ticks;
    int32_t highlight; /* 0 = neutral bot-vs-bot, 1 = human frag (gold), 2 = human death (red) */
} BwKillFeedEntry;

/* Shared HUD & Skirmish Hub state exposed to BWD3D16R.DLL overlay */
typedef struct BwSkirmishHudState {
    int32_t hub_open;
    int32_t esc_open;
    int32_t scoreboard_open;
    int32_t arena_active;
    int32_t match_over;
    int32_t bgm_volume;
    int32_t sound_menu_open;
    int32_t winner_slot;
    int32_t prematch_ticks;         /* 90..1 = 3-2-1 countdown, 0..-24 = FIGHT! flash */
    int32_t human_respawn_ticks;    /* 90..1 = 3.0s death respawn countdown */
    int32_t human_spawn_prot_ticks; /* 30..1 = 1.0s post-respawn invulnerability */

    /* Configurable settings (authentic 1998 Free-For-All Fragmatch) */
    int32_t hub_tab;       /* 0 = Offline Skirmish, 1 = Host Game Table, 2 = Join Game */
    int32_t selected_char; /* 0..9 */
    int32_t selected_map;  /* 0..6 (MPLAYER1..7) */
    int32_t frag_limit;    /* 5..50 */
    int32_t num_bots;      /* 0..3 */
    int32_t bot_chars[3];  /* -1 = RANDOM, 0..9 = custom Transformer (duplicates allowed) */
    int32_t difficulty;    /* BW_DIFF_EASY..HARD */
    int32_t hub_cursor;    /* Active row in Hub */

    /* Zone Table & Join Browser UI mirror (Phase 3B) */
    uint16_t net_port;
    int32_t  net_editing_ip;
    int32_t  net_p2_pad_mode; /* 0 = KB/AUTO, 1 = PAD 0 (P1 KB + P2 PAD), 2 = PAD 1 (2 PADS) */
    char     net_ip_buf[48];
    char     net_status[64];
    int32_t  net_slot_kind[BW_MAX_SLOTS];  /* 0=OPEN, 1=HUMAN, 2=BOT, 3=CLOSED */
    int32_t  net_slot_ping[BW_MAX_SLOTS];
    char     net_slot_names[BW_MAX_SLOTS][16];
    int32_t  lan_room_count;
    char     lan_room_desc[4][48];

    /* Live combat feedback & kill feed */
    int32_t toast_ticks;        /* >0 = show toast_text banner */
    char    toast_text[64];
    int32_t damage_flash_ticks; /* >0 = directional red hit-feedback pulse */
    int32_t damage_flash_dir;   /* BW_DMG_DIR_* bitmask */
    int32_t hit_confirm_ticks;  /* >0 = center hitmarker & frag confirmation */
    int32_t hit_was_kill;
    char    hit_target_name[24];
    char    locked_target_name[24]; /* Name of bot locked in DAT_0050cb98 (shown under native top-right HP bar) */
    BwKillFeedEntry kill_feed[BW_KILL_FEED_COUNT];

    int32_t dbg_hud_open;  /* F8 toggle: live SP/debug status + hotkey legend */
    int32_t dbg_god_mode;  /* F2 toggle: infinite HP + zero energon */
    float   hub_mouse_x;
    float   hub_mouse_y;
    int32_t hub_mouse_valid;
    int32_t slot_active[BW_MAX_SLOTS];
    int32_t slot_faction[BW_MAX_SLOTS];
    int32_t slot_frags[BW_MAX_SLOTS];
    int32_t slot_deaths[BW_MAX_SLOTS];
    char    slot_names[BW_MAX_SLOTS][20];
} BwSkirmishHudState;

typedef struct BwBotMatchState {
    int32_t  active;
    int32_t  arena_idx;    /* 0..7 */
    int32_t  difficulty;   /* 0..2 */
    int32_t  frag_limit;
    int32_t  num_bots;     /* 1..3 */
    int32_t  bot_chars[3]; /* -1 = RANDOM, 0..9 = custom Transformer (duplicates allowed) */
    int32_t  human_ui_char;/* 0..9 */
    int32_t  human_faction;/* 0=Maximal, 1=Predacon */
    int32_t  human_pos_valid;
    float    human_x, human_y, human_z;
    int32_t  human_frags;
    int32_t  human_deaths;
    int32_t  match_over;
    int32_t  winner_slot;
    uint32_t tick_count;
    uint32_t rng_state;

    /* Anti-clumping steady-state telemetry */
    float    min_pair_dist;
    double   sum_pair_dist;
    uint32_t pair_samples;
    uint32_t clump_ticks;

    BwBotSlot     bots[BW_MAX_SLOTS]; /* indices 1..num_bots used */
    BwPickupState pickups[BW_ARENA_PICKUP_COUNT];
} BwBotMatchState;

/* Global match state (owned by bot_session.c) */
extern BwBotMatchState   g_bw_match;
extern BwSkirmishHudState g_bw_hud;

/* Session & Packet Injection (bot_session.c) */
void bw_bots_install_hooks(void);
void bw_bots_shutdown(void);
void bw_bots_inject_packet(const void* buf, uint32_t size, uint32_t id_from);
void bw_bots_sync_hud_state(void);
void bw_bots_on_frame_tick(void);
void bw_cheats_unlock_all_missions(void);
void bw_cheats_unlock_all_fighters(void);
void bw_bots_latch_debug_vk(uint32_t vk);

/* Navigation & A* Nav-Graph Pathfinding (bot_nav.c) */
int  bw_get_human_slot_pos(int slot, float* out_x, float* out_y, float* out_z);
void bw_nav_pick_spawn(int arena_idx, int slot, float* out_x, float* out_y, float* out_z);
int  bw_nav_is_point_safe(int arena_idx, float x, float z, float ref_y);
int  bw_nav_query_ground_y(float x, float z, float* out_y);
int  bw_nav_find_path(int arena_idx, float sx, float sz, float gx, float gz,
                      float* out_next_x, float* out_next_z, int* out_node_idx);
int  bw_nav_pick_tactical_node(int arena_idx, float bx, float bz, float ex, float ez,
                               uint8_t required_flag, int break_los,
                               float* out_x, float* out_z);
void bw_nav_step(BwBotSlot* bot, int arena_idx, float target_x, float target_z,
                 float speed, int difficulty, uint32_t* rng);

/* FFA Scoring & Kill Feed (bot_modes.c) */
int         bw_mode_char_faction(int ui_char_id);
const char* bw_mode_slot_name(int slot, uint32_t local_slot);
void        bw_mode_assign_bot_chars(BwBotMatchState* m);
void bw_mode_record_frag(BwBotMatchState* m, int attacker_slot, int victim_slot);
void bw_mode_record_suicide(BwBotMatchState* m, int slot);
void bw_hud_push_kill_feed(const char* text, int highlight);

/* Combat & Pickups (bot_combat.c) */
void bw_combat_tick_pickups(BwBotMatchState* m);
void bw_combat_update_bot(BwBotMatchState* m, BwBotSlot* bot);

/* Brain & Packet Packing (bot_brain.c) */
void bw_brain_init_bots(BwBotMatchState* m);
void bw_brain_tick(BwBotMatchState* m);
void bw_brain_emit_spawn_packets(BwBotMatchState* m);
void bw_brain_enforce_opening_spawn_separation(BwBotMatchState* m);
void bw_brain_on_bot_killed(BwBotSlot* bot);

/* Telemetry & F12 User Dump (bot_telemetry.c) */
void bw_telemetry_reset(void);
void bw_telemetry_flush(const char* explicit_path);
void bw_telemetry_write_user_dump(const char* json_path, uint32_t frame_count);

#ifdef __cplusplus
}
#endif

#endif /* BW_BOTS_H */
