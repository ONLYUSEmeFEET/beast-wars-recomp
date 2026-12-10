#include "bots/bw_bots.h"
#include "core/bw_mp_core.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

/* BW.EXE player struct array at 0x0050abe0, stride 0x674 */
#define BW_PLAYER_BASE      0x0050abe0u
#define BW_PLAYER_STRIDE    0x674u
#define BW_PLAYER_FLAGS_OFF 0x2fcu /* bit 2 (0x04) = invulnerable */
#define BW_SLOT_TABLE_BASE  0x0050a7b0u
#define BW_SLOT_STRIDE      0x10cu

static uint32_t combat_rand(uint32_t* state) {
    uint32_t x = *state ? *state : 0xCAFEBABEu;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

static int is_human_invulnerable(void) {
    volatile uint32_t* flags = (volatile uint32_t*)(BW_PLAYER_BASE + BW_PLAYER_FLAGS_OFF);
    volatile uint32_t* aflags = (volatile uint32_t*)(BW_PLAYER_BASE + 0x164u);
    return (((*flags) & 0x04u) != 0u || ((*aflags) & 0x40u) != 0u);
}

static void emit_mode_toggle_487(BwBotSlot* bot) {
    if (!bot || !bot->spawned || bot->slot < 1 || bot->slot >= BW_MAX_SLOTS) return;
    uint32_t local_idx = *(volatile uint32_t*)(BW_SLOT_TABLE_BASE + (uint32_t)bot->slot * BW_SLOT_STRIDE + 4u);
    if (local_idx >= BW_MAX_SLOTS) return;

    BwPktModeToggle487 pkt;
    memset(&pkt, 0, sizeof(pkt));
    pkt.hdr.type = 0x0b;
    pkt.hdr.packet_size = (uint16_t)sizeof(pkt);
    pkt.hdr.msg_id = 0x487;
    pkt.hdr.player_slot = (uint8_t)bot->slot;
    bw_bots_inject_packet(&pkt, (uint32_t)sizeof(pkt), 0x1000u + (uint32_t)bot->slot);

    bot->in_beast_mode = !bot->in_beast_mode;
    bot->transforms++;
}

/* Verified retail BW.EXE RayCastTerrain (VA 0x00430020 / Raw 0x02f420):
 * Returns 0 if line-of-sight is clear, non-zero if blocked by terrain.
 */
typedef int (__cdecl *fn_raycast_terrain_t)(const int16_t* src, const int16_t* dst, void* hit_out);

static int has_line_of_sight(float x0, float y0, float z0, float x1, float y1, float z1) {
    if (*(volatile int16_t*)0x00508c8cu != 2) return 1;
    int16_t src[4] = { (int16_t)x0, (int16_t)(y0 - 64.0f), (int16_t)z0, 0 };
    int16_t dst[4] = { (int16_t)x1, (int16_t)(y1 - 64.0f), (int16_t)z1, 0 };
    return ((fn_raycast_terrain_t)0x00430020u)(src, dst, NULL) == 0;
}

/* Verified retail BW_CHAR_STATS offsets (FUN_004516e0 @ VA 0x004516e0):
 *   In Multiplayer (DAT_004b6c50 != 0), FUN_004516e0 scales base damage (+0xf4..+0x104) by 4x (0x4000 >> 12)
 *   and writes the active runtime MP damage table into +0xe2..+0xf2:
 *     +0xe4 = Primary weapon MP damage (e.g. 200 Cheetor, 240 Megatron, 280 Rattrap/Rhinox)
 *     +0xee = Special weapon MP damage (1200 Rockets / Shockwave)
 */
static int16_t get_bot_retail_weapon_damage(const BwBotSlot* bot, int is_special) {
    if (!bot || bot->slot < 1 || bot->slot >= BW_MAX_SLOTS) return is_special ? 1200 : 240;
    uint32_t local_idx = *(volatile uint32_t*)(BW_SLOT_TABLE_BASE + (uint32_t)bot->slot * BW_SLOT_STRIDE + 4u);
    if (local_idx == 0u || local_idx >= BW_MAX_SLOTS) return is_special ? 1200 : 240;
    uintptr_t stats = *(volatile uintptr_t*)(BW_PLAYER_BASE + local_idx * BW_PLAYER_STRIDE + 0x1d4u);
    if (stats > 0x00400000u && stats < 0x00600000u) {
        uint32_t mp_off   = is_special ? 0xeeu  : 0xe4u;
        uint32_t base_off = is_special ? 0x100u : 0xf6u;
        int16_t dmg = *(volatile int16_t*)(stats + mp_off);
        if (dmg < 60) {
            dmg = (int16_t)(*(volatile int16_t*)(stats + base_off) * 4);
        }
        if (dmg >= 60 && dmg <= 2400) return dmg;
    }
    return is_special ? 1200 : 240;
}

static void emit_explosion_493(const BwBotSlot* bot) {
    if (!bot || bot->slot < 1 || bot->slot >= BW_MAX_SLOTS) return;
    BwPktExplosion493 pkt;
    memset(&pkt, 0, sizeof(pkt));
    pkt.hdr.type = 0x0b;
    pkt.hdr.msg_id = 0x493;
    pkt.hdr.packet_size = (uint32_t)sizeof(pkt);
    pkt.hdr.player_slot = (uint8_t)bot->slot;
    pkt.pos[0] = (int16_t)bot->x;
    pkt.pos[1] = (int16_t)bot->y;
    pkt.pos[2] = (int16_t)bot->z;
    bw_bots_inject_packet(&pkt, (uint32_t)sizeof(pkt), 0x1000u + (uint32_t)bot->slot);
}

/* Verified retail BW.EXE 3D Positional Audio (FUN_00451d40 @ VA 0x00451d40 / Raw 0x051140):
 * Attenuates volume by 3D distance to camera up to 8,128 units when pos3 != NULL.
 */
typedef uint32_t (__cdecl *fn_play_3d_sfx_t)(uint32_t sfx_id, const int16_t* pos3, uint16_t flags, int32_t pitch);

static int is_retail_sfx_loaded(int32_t sfx_id) {
    if (sfx_id <= 0 || sfx_id >= 256) return 0;
    if (*(volatile int32_t*)0x004c4988u != 1) return 0;
    uintptr_t sfx_tbl = *(volatile uintptr_t*)0x00513ac8u;
    if (sfx_tbl < 0x00010000u) return 0;
    /* Verified in FUN_00487420 (0x00487420): puVar8[6] (+0x18) is LPDIRECTSOUNDBUFFER; NULL crashes DuplicateSoundBuffer! */
    return (*(volatile uintptr_t*)(sfx_tbl + (uint32_t)sfx_id * 0x20u + 0x18u) != 0u) ? 1 : 0;
}

static void play_bot_3d_weapon_sfx(BwBotSlot* bot) {
    if (!bot || !bot->spawned || bot->sfx_cooldown > 0) return;
    if (*(volatile int16_t*)0x00508c8cu != 2) return;
    uint32_t local_idx = *(volatile uint32_t*)(BW_SLOT_TABLE_BASE + (uint32_t)bot->slot * BW_SLOT_STRIDE + 4u);
    if (local_idx == 0u || local_idx >= BW_MAX_SLOTS) return;
    uintptr_t stats = *(volatile uintptr_t*)(BW_PLAYER_BASE + local_idx * BW_PLAYER_STRIDE + 0x1d4u);
    int32_t sfx_id = -1;
    if (stats > 0x00400000u && stats < 0x00600000u) {
        int32_t cand = (int32_t)(*(volatile int16_t*)(stats + 0x10u)) + 5;
        if (is_retail_sfx_loaded(cand)) sfx_id = cand;
    }
    if (sfx_id < 0) {
        /* Fallback to Player 0's loaded primary weapon SFX bank if bot's character VAB isn't loaded */
        uintptr_t p0_stats = *(volatile uintptr_t*)(BW_PLAYER_BASE + 0x1d4u);
        if (p0_stats > 0x00400000u && p0_stats < 0x00600000u) {
            int32_t cand = (int32_t)(*(volatile int16_t*)(p0_stats + 0x10u)) + 5;
            if (is_retail_sfx_loaded(cand)) sfx_id = cand;
        }
    }
    if (sfx_id < 0) return;

    int16_t pos[4] = { (int16_t)bot->x, (int16_t)bot->y, (int16_t)bot->z, 0 };
    ((fn_play_3d_sfx_t)0x00451d40u)((uint32_t)sfx_id, pos, 0u, 0);
    bot->sfx_cooldown = 6; /* Throttle positional fire SFX so channels stay crisp */
}

/* Sync BW.EXE's native top-right enemy health bar (FUN_00456a20 @ VA 0x00456a20):
 * Writes MaxHP (+0x15e) and current HP (+0x168) into the bot's g_PlayerArray struct, and updates
 * g_bw_hud.locked_target_name whenever DAT_0050cb98 (FindPlayerAutoTarget 0x0042f950) locks onto this bot.
 */
static void sync_bot_native_hp_bar(const BwBotSlot* bot) {
    if (!bot || bot->slot < 1 || bot->slot >= BW_MAX_SLOTS) return;
    uint32_t local_idx = *(volatile uint32_t*)(BW_SLOT_TABLE_BASE + (uint32_t)bot->slot * BW_SLOT_STRIDE + 4u);
    if (local_idx == 0u || local_idx >= BW_MAX_SLOTS) return;
    uintptr_t p = BW_PLAYER_BASE + local_idx * BW_PLAYER_STRIDE;
    *(volatile uint16_t*)(p + 0x15eu) = (uint16_t)(bot->max_hp > 0 ? bot->max_hp : 3600);
    *(volatile int16_t*)(p + 0x168u)  = (int16_t)(bot->hp > 0 ? bot->hp : 0);

    uintptr_t locked = *(volatile uintptr_t*)0x0050cb98u;
    if (locked == p && bot->hp > 0 && bot->respawn_ticks <= 0) {
        snprintf(g_bw_hud.locked_target_name, sizeof(g_bw_hud.locked_target_name), "%s", bot->name);
    }
}

/* Compute directional damage edge bitmask from attacker bearing relative to Player 0's facing basis (0x0050b194) */
static int32_t compute_damage_dir_mask(const BwBotSlot* attacker) {
    if (!attacker || !g_bw_match.human_pos_valid) return BW_DMG_DIR_ALL;
    float dx = attacker->x - g_bw_match.human_x;
    float dz = attacker->z - g_bw_match.human_z;
    float len = sqrtf(dx * dx + dz * dz);
    if (len < 1.0f) return BW_DMG_DIR_ALL;
    dx /= len;
    dz /= len;

    const volatile int16_t* m = (const volatile int16_t*)0x0050b194u;
    /* Row-major 3x3 fixed-point (4096): Right (+X col 0) = (m[0], m[6]), Forward (+Z col 2) = (m[2], m[8]) */
    float rx = (float)m[0] / 4096.0f;
    float rz = (float)m[6] / 4096.0f;
    float fx = (float)m[2] / 4096.0f;
    float fz = (float)m[8] / 4096.0f;
    if (fx * fx + fz * fz < 0.01f) return BW_DMG_DIR_ALL;

    float dot_fwd   = dx * fx + dz * fz;
    float dot_right = dx * rx + dz * rz;
    int32_t mask = 0;
    if (dot_fwd   >  0.35f) mask |= BW_DMG_DIR_TOP;
    if (dot_fwd   < -0.35f) mask |= BW_DMG_DIR_BOTTOM;
    if (dot_right >  0.35f) mask |= BW_DMG_DIR_RIGHT;
    if (dot_right < -0.35f) mask |= BW_DMG_DIR_LEFT;
    return mask ? mask : BW_DMG_DIR_ALL;
}

static void emit_weapon_fire_488(BwBotSlot* bot, float target_x, float target_y, float target_z) {
    if (!bot || !bot->spawned || bot->slot < 1 || bot->slot >= BW_MAX_SLOTS) return;
    float dx = target_x - bot->x;
    float dz = target_z - bot->z;
    float aim_yaw = (dx * dx + dz * dz > 1.0f) ? atan2f(dx, dz) : bot->yaw;
    float half_yaw = aim_yaw * 0.5f;
    int16_t qw = (int16_t)(cosf(half_yaw) * 4096.0f);
    int16_t qy = (int16_t)(-sinf(half_yaw) * 4096.0f);

    BwPktFullTransform488 pkt;
    memset(&pkt, 0, sizeof(pkt));
    pkt.hdr.type = 0x0b;
    pkt.hdr.packet_size = (uint32_t)sizeof(pkt);
    pkt.hdr.msg_id = 0x488;
    pkt.hdr.player_slot = (uint8_t)bot->slot;
    pkt.q1[0] = qw; pkt.q1[1] = 0; pkt.q1[2] = qy; pkt.q1[3] = 0;
    pkt.p1[0] = (int16_t)bot->x; pkt.p1[1] = (int16_t)(bot->y - 80.0f); pkt.p1[2] = (int16_t)bot->z;
    pkt.q2[0] = qw; pkt.q2[1] = 0; pkt.q2[2] = qy; pkt.q2[3] = 0;
    pkt.p2[0] = (int16_t)bot->x; pkt.p2[1] = (int16_t)(bot->y - 80.0f); pkt.p2[2] = (int16_t)bot->z;
    /* Verified in MPSendWeaponFire (0x00475c90) & MPPacketRecv case 0x488:
     * +0x2e..+0x35 (pkt.pad) copies directly into player+0x2d0..+0x2d4 (target_x, target_y, target_z)
     * so each character's native laser beam (BW_CHAR_STATS+0x114) aims directly at the target! */
    {
        int16_t aim[4] = { (int16_t)target_x, (int16_t)(target_y - 80.0f), (int16_t)target_z, 0 };
        memcpy(pkt.anim, aim, sizeof(pkt.anim));
    }

    bw_bots_inject_packet(&pkt, (uint32_t)sizeof(pkt), 0x1000u + (uint32_t)bot->slot);
    play_bot_3d_weapon_sfx(bot);
    bot->shots_fired++;
}

static void emit_special_49b(BwBotSlot* bot, float target_x, float target_y, float target_z, uint8_t special_id) {
    if (!bot || !bot->spawned || bot->slot < 1 || bot->slot >= BW_MAX_SLOTS) return;
    float dx = target_x - bot->x;
    float dz = target_z - bot->z;
    float aim_yaw = (dx * dx + dz * dz > 1.0f) ? atan2f(dx, dz) : bot->yaw;
    float half_yaw = aim_yaw * 0.5f;
    int16_t qw = (int16_t)(cosf(half_yaw) * 4096.0f);
    int16_t qy = (int16_t)(-sinf(half_yaw) * 4096.0f);

    BwPktSpecial49b pkt;
    memset(&pkt, 0, sizeof(pkt));
    pkt.hdr.type = 0x0b;
    pkt.hdr.packet_size = (uint32_t)sizeof(pkt);
    pkt.hdr.msg_id = 0x49b;
    pkt.hdr.player_slot = (uint8_t)bot->slot;
    pkt.q1[0] = qw; pkt.q1[1] = 0; pkt.q1[2] = qy; pkt.q1[3] = 0;
    pkt.p1[0] = (int16_t)bot->x; pkt.p1[1] = (int16_t)(bot->y - 80.0f); pkt.p1[2] = (int16_t)bot->z;
    pkt.q2[0] = qw; pkt.q2[1] = 0; pkt.q2[2] = qy; pkt.q2[3] = 0;
    pkt.p2[0] = (int16_t)bot->x; pkt.p2[1] = (int16_t)(bot->y - 80.0f); pkt.p2[2] = (int16_t)bot->z;
    pkt.special_id = special_id; /* 0x12 = Rockets, 0x13 = Shockwave */

    bw_bots_inject_packet(&pkt, (uint32_t)sizeof(pkt), 0x1000u + (uint32_t)bot->slot);
    play_bot_3d_weapon_sfx(bot);
    bot->shots_fired++;
}

static void emit_damage_human_48a(BwBotSlot* attacker, uint8_t victim_slot, int16_t dmg) {
    if (!attacker || !attacker->spawned || attacker->slot < 1 || attacker->slot >= BW_MAX_SLOTS) return;
    if (victim_slot >= BW_MAX_SLOTS) return;
    if (victim_slot == 0 && is_human_invulnerable()) return;

    if (victim_slot == 0) {
        /* Trigger directional red screen-edge damage indicator pointing toward the shooter */
        g_bw_hud.damage_flash_dir  |= compute_damage_dir_mask(attacker);
        g_bw_hud.damage_flash_ticks = 16;
    }

    BwPktDamage48a pkt;
    memset(&pkt, 0, sizeof(pkt));
    pkt.hdr.type = 0x0b;
    pkt.hdr.packet_size = (uint16_t)sizeof(pkt);
    pkt.hdr.msg_id = 0x48a;
    pkt.hdr.player_slot = victim_slot; /* victim = Host (0) or remote Human Client (1..3) */
    pkt.attacker = (uint8_t)attacker->slot;
    pkt.damage = dmg;
    bw_bots_inject_packet(&pkt, (uint32_t)sizeof(pkt), 0x1000u + (uint32_t)attacker->slot);
}

static void emit_pickup_494(BwBotSlot* bot, uint16_t pickup_id) {
    if (!bot || !bot->spawned || bot->slot < 1 || bot->slot >= BW_MAX_SLOTS) return;
    BwPktPickup494 pkt;
    memset(&pkt, 0, sizeof(pkt));
    pkt.hdr.type = 0x0b;
    pkt.hdr.packet_size = (uint16_t)sizeof(pkt);
    pkt.hdr.msg_id = 0x494;
    pkt.hdr.player_slot = (uint8_t)bot->slot;
    pkt.pickup_id = pickup_id;
    bw_bots_inject_packet(&pkt, (uint32_t)sizeof(pkt), 0x1000u + (uint32_t)bot->slot);
}

void bw_combat_tick_pickups(BwBotMatchState* m) {
    if (!m) return;
    /* Clear locked_target_name each tick before bots re-check DAT_0050cb98 */
    g_bw_hud.locked_target_name[0] = '\0';
    for (int i = 0; i < BW_ARENA_PICKUP_COUNT; i++) {
        if (!m->pickups[i].available) {
            if (m->pickups[i].respawn_ticks > 0) {
                m->pickups[i].respawn_ticks--;
            }
            if (m->pickups[i].respawn_ticks <= 0) {
                m->pickups[i].available = 1;
            }
        }
    }
}

void bw_combat_update_bot(BwBotMatchState* m, BwBotSlot* bot) {
    if (!m || !bot || !bot->active || !bot->spawned) return;
    if (bot->invuln_ticks > 0) bot->invuln_ticks--;
    if (bot->fire_cooldown > 0) bot->fire_cooldown--;
    if (bot->mode_cooldown > 0) bot->mode_cooldown--;
    if (bot->sfx_cooldown > 0) bot->sfx_cooldown--;
    sync_bot_native_hp_bar(bot);

    int aidx = (m->arena_idx >= 0 && m->arena_idx < BW_ARENA_COUNT) ? m->arena_idx : 0;
    const BwArenaNavData* arena = &g_bw_arenas[aidx];

    /* 1. Pickup collection (within 320 world units of an available pickup pad) */
    for (int p = 0; p < BW_ARENA_PICKUP_COUNT; p++) {
        if (!m->pickups[p].available) continue;
        float dx = (float)arena->pickups[p].x - bot->x;
        float dz = (float)arena->pickups[p].z - bot->z;
        if (dx * dx + dz * dz < 320.0f * 320.0f) {
            m->pickups[p].available = 0;
            m->pickups[p].respawn_ticks = BW_PICKUP_RESPAWN_TICKS;
            bot->pickups_collected++;
            if (p == 2 || p == 5) {
                bot->special_type = 0x13u; /* Shockwave */
                bot->special_ammo = 2;
            } else {
                bot->special_type = 0x12u; /* Rockets */
                bot->special_ammo = 3;
            }
            /* Pickups restore a modest 16% health if injured without making duels endless */
            if (bot->hp < bot->max_hp) {
                bot->hp += bot->max_hp / 6;
                if (bot->hp > bot->max_hp) bot->hp = bot->max_hp;
            }
            emit_pickup_494(bot, (uint16_t)p);
            break;
        }
    }

    /* 2. Find nearest alive valid enemy (skipping dead/respawning bots!) */
    int target_slot = -1;
    float best_score_d2 = 1e18f;
    float best_d2 = 1e18f;
    float tx = 0.0f, ty = 0.0f, tz = 0.0f;

    for (int s = 1; s < BW_MAX_SLOTS; s++) {
        if (s == bot->slot || !m->bots[s].active || !m->bots[s].spawned) continue;
        if (m->bots[s].respawn_ticks > 0 || m->bots[s].invuln_ticks > 0) continue;

        float dx = m->bots[s].x - bot->x;
        float dz = m->bots[s].z - bot->z;
        float d2 = dx * dx + dz * dz;
        /* Focus/finisher bias on Normal/Hard so bots finish off wounded rivals */
        float score_d2 = d2;
        if (m->difficulty >= BW_DIFF_NORMAL) {
            if (s == bot->focus_target_slot) score_d2 *= 0.65f;
            if (m->bots[s].max_hp > 0 && m->bots[s].hp * 2 < m->bots[s].max_hp) score_d2 *= 0.65f;
        }
        if (score_d2 < best_score_d2) {
            best_score_d2 = score_d2;
            best_d2 = d2;
            target_slot = s;
            tx = m->bots[s].x;
            ty = m->bots[s].y;
            tz = m->bots[s].z;
        }
    }

    for (int hs = 0; hs < BW_MAX_SLOTS; hs++) {
        if (hs == 0 && is_human_invulnerable()) continue;
        float hx = 0.0f, hy = 0.0f, hz = 0.0f;
        if (!bw_get_human_slot_pos(hs, &hx, &hy, &hz)) {
            if (hs == 0) {
                hx = (float)arena->spawns[0].x;
                hy = (float)arena->spawns[0].y;
                hz = (float)arena->spawns[0].z;
            } else {
                continue;
            }
        }
        float dx = hx - bot->x;
        float dz = hz - bot->z;
        float d2 = dx * dx + dz * dz;
        float score_d2 = (bot->focus_target_slot == hs) ? (d2 * 0.65f) : d2;
        if (score_d2 < best_score_d2) {
            best_score_d2 = score_d2;
            best_d2 = d2;
            target_slot = hs;
            tx = hx; ty = hy; tz = hz;
        }
    }

    /* 3. Tactical Beast <-> Robot form switching:
     * Stay in Robot Mode whenever an enemy is within 2800u so bots actively attack!
     * Exit Beast Mode IMMEDIATELY when closing into combat (< 2800u), and only enter Beast Mode
     * when far across the arena (> 4200u) or retreating at critical HP (< 20%) with 6s cooldown.
     */
    {
        float hp_ratio = (bot->max_hp > 0) ? ((float)bot->hp / (float)bot->max_hp) : 1.0f;
        if (bot->in_beast_mode) {
            if (target_slot >= 0 && best_d2 < 2800.0f * 2800.0f && hp_ratio >= 0.20f && bot->mode_cooldown <= 135) {
                emit_mode_toggle_487(bot);
                bot->mode_cooldown = 180; /* Stay in Robot Mode at least 6s before considering Beast again */
            }
        } else if (bot->mode_cooldown <= 0) {
            if (target_slot < 0 || best_d2 > 4200.0f * 4200.0f || (hp_ratio < 0.20f && best_d2 > 1200.0f * 1200.0f)) {
                emit_mode_toggle_487(bot);
                bot->mode_cooldown = 150;
            }
        }
    }

    /* 4. Combat firing (Robot Mode + clear RayCastTerrain LOS + retail rapid-fire cadence) */
    if (target_slot >= 0 && !bot->in_beast_mode && bot->fire_cooldown <= 0 && best_d2 < 2800.0f * 2800.0f) {
        if (!has_line_of_sight(bot->x, bot->y, bot->z, tx, ty, tz)) {
            bot->fire_cooldown = 4;
            return;
        }

        int hit_pct = (m->difficulty == BW_DIFF_EASY) ? 45 : (m->difficulty == BW_DIFF_HARD ? 84 : 68);
        int base_cd = (m->difficulty == BW_DIFF_EASY) ? 13 : (m->difficulty == BW_DIFF_HARD ? 5  : 8);
        uint32_t sp_chance = (m->difficulty == BW_DIFF_HARD) ? 26u : 18u;
        int use_special = (bot->special_ammo > 0 && bot->special_type != 0 &&
                           (combat_rand(&m->rng_state) % 100u) < sp_chance) ? 1 : 0;

        if (use_special) {
            emit_special_49b(bot, tx, ty, tz, bot->special_type);
            bot->special_ammo--;
            if (bot->special_ammo <= 0) bot->special_type = 0;
            bot->fire_cooldown = base_cd + 8;
        } else {
            emit_weapon_fire_488(bot, tx, ty, tz);
            bot->fire_cooldown = base_cd + (int)(combat_rand(&m->rng_state) % 3u);
        }

        int roll = (int)(combat_rand(&m->rng_state) % 100u);
        if (roll < hit_pct) {
            int16_t dmg = get_bot_retail_weapon_damage(bot, use_special);
            if (target_slot == 0 || !m->bots[target_slot].active) {
                emit_damage_human_48a(bot, (uint8_t)target_slot, dmg);
            } else {
                BwBotSlot* vic = &m->bots[target_slot];
                vic->hp -= dmg;
                vic->recent_damage_ticks = 30;
                vic->last_attacker_slot  = bot->slot;
                sync_bot_native_hp_bar(vic);
                if (vic->hp <= 0) {
                    emit_explosion_493(vic);
                    bw_brain_on_bot_killed(vic);
                    bw_mode_record_frag(m, bot->slot, target_slot);
                    vic->respawn_ticks = 90; /* Unified 3.0-second respawn delay (matching humans) */
                }
            }
        }
    }
}
