#include "bots/bw_bots.h"
#include "core/bw_mp_core.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

static uint32_t brain_rand(uint32_t* state) {
    uint32_t x = *state ? *state : 0x9E3779B9u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

static float brain_rand_f(uint32_t* state) {
    return (float)(brain_rand(state) & 0xFFFFu) / 65535.0f;
}

static void emit_spawn_48f(BwBotSlot* bot) {
    if (!bot || bot->slot < 1 || bot->slot >= BW_MAX_SLOTS) return;

    BwPktSpawn48f pkt;
    memset(&pkt, 0, sizeof(pkt));
    pkt.hdr.type = 0x0b;
    pkt.hdr.packet_size = (uint16_t)sizeof(pkt);
    pkt.hdr.msg_id = 0x48f;
    pkt.hdr.player_slot = (uint8_t)bot->slot;
    pkt.char_id = bot->internal_char; /* Translated via {0,1,2,3,4,6,7,8,9,10} */
    snprintf(pkt.name, sizeof(pkt.name), "%s", bot->name);

    bw_bots_inject_packet(&pkt, (uint32_t)sizeof(pkt), 0x1000u + (uint32_t)bot->slot);
    bot->spawned = 1;
}

static void emit_transform_488_once(BwBotSlot* bot) {
    if (!bot || !bot->spawned || bot->slot < 1 || bot->slot >= BW_MAX_SLOTS) return;
    /* Verified from MRQuatToMatrix (0x00494820): forward (+Z) col is (-2*w*y, 0, 1-2*y^2),
     * so qy = -sin(yaw/2) faces (+sin(yaw), 0, +cos(yaw)) = exact direction of travel! */
    float half_yaw = bot->yaw * 0.5f;
    int16_t qw = (int16_t)(cosf(half_yaw) * 4096.0f);
    int16_t qy = (int16_t)(-sinf(half_yaw) * 4096.0f);

    BwPktFullTransform488 p488;
    memset(&p488, 0, sizeof(p488));
    p488.hdr.type = 0x0b;
    p488.hdr.packet_size = (uint32_t)sizeof(p488);
    p488.hdr.msg_id = 0x488;
    p488.hdr.player_slot = (uint8_t)bot->slot;
    p488.q1[0] = qw; p488.q1[1] = 0; p488.q1[2] = qy; p488.q1[3] = 0;
    p488.p1[0] = (int16_t)bot->x; p488.p1[1] = (int16_t)bot->y; p488.p1[2] = (int16_t)bot->z;
    p488.q2[0] = qw; p488.q2[1] = 0; p488.q2[2] = qy; p488.q2[3] = 0;
    p488.p2[0] = (int16_t)bot->x; p488.p2[1] = (int16_t)bot->y; p488.p2[2] = (int16_t)bot->z;
    bw_bots_inject_packet(&p488, (uint32_t)sizeof(p488), 0x1000u + (uint32_t)bot->slot);
}

static void emit_flags_489(BwBotSlot* bot, int moving) {
    if (!bot || !bot->spawned || bot->slot < 1 || bot->slot >= BW_MAX_SLOTS) return;
    /* CRITICAL: Must preserve bit 0x10000 (viewport-owned MR_ANIM_ENV flag set by InitPlayerSlot 0x0044d630)!
     * Verified from UpdatePlayerAnimState (0x0044f500):
     *   bit 1  (0x0002) = Robot Mode (0 = Beast Mode)
     *   bit 15 (0x8000) = Run/Walk Forward animation (anim 10 Robot / anim 0x26 Beast) + footsteps!
     */
    uint32_t sf = 0x00010001u | (bot->in_beast_mode ? 0x0000u : 0x0002u) | (moving ? 0x00008000u : 0u);
    uint32_t af = 0x0400u;
    if (sf == bot->last_state_flags && af == bot->last_action_flags) return;
    bot->last_state_flags  = sf;
    bot->last_action_flags = af;

    BwPktFlags489 pkt;
    memset(&pkt, 0, sizeof(pkt));
    pkt.hdr.type = 0x0b;
    pkt.hdr.msg_id = 0x489;
    pkt.hdr.packet_size = (uint32_t)sizeof(pkt);
    pkt.hdr.player_slot = (uint8_t)bot->slot;
    pkt.state_flags = sf;
    pkt.action_flags = af;
    bw_bots_inject_packet(&pkt, (uint32_t)sizeof(pkt), 0x1000u + (uint32_t)bot->slot);
}

static void sync_bot_retail_max_hp(BwBotSlot* bot) {
    if (!bot || bot->slot < 1 || bot->slot >= BW_MAX_SLOTS) return;
    uint32_t local_idx = *(volatile uint32_t*)(0x0050a7b0u + (uint32_t)bot->slot * 0x10cu + 4u);
    if (local_idx == 0u || local_idx >= BW_MAX_SLOTS) return;
    uintptr_t stats = *(volatile uintptr_t*)(0x0050abe0u + local_idx * 0x674u + 0x1d4u);
    if (stats > 0x00400000u && stats < 0x00600000u) {
        /* Verified retail BW_CHAR_STATS+0xd4: 2400 (Rattrap/Tarantulas) .. 6000 (Rhinox/Inferno) */
        uint16_t r_max = *(volatile uint16_t*)(stats + 0xd4u);
        if (r_max >= 500u && r_max <= 10000u && (int32_t)r_max != bot->max_hp) {
            bot->max_hp = (int32_t)r_max;
            bot->hp = bot->max_hp;
        }
    }
}

static void set_env_display_flag(uintptr_t env, int show) {
    if (env < 0x00010000u || env > 0x7FFF0000u) return;
    /* Verified in MR_ANIM.H & InitPlayerSlot (0x0044d630):
     *   env + 0x08 = uint16_t ae_flags; bit 12 (0x1000) = MR_ANIM_ENV_DISPLAY! */
    volatile uint16_t* ae_flags = (volatile uint16_t*)(env + 0x08u);
    if (show) *ae_flags |= 0x1000u;
    else      *ae_flags &= (uint16_t)~0x1000u;
}

static void set_bot_hidden_in_bw(int slot, int hidden) {
    if (slot < 1 || slot >= BW_MAX_SLOTS) return;
    uint32_t local_idx = *(volatile uint32_t*)(0x0050a7b0u + (uint32_t)slot * 0x10cu + 4u);
    if (local_idx == 0u || local_idx >= BW_MAX_SLOTS) return;
    uintptr_t p = 0x0050abe0u + local_idx * 0x674u;

    /* Engine-native hide/show via MR_ANIM_ENV_DISPLAY (0x1000) on Beast (p+0x22c), Robot (p+0x230), & active (p+0x100) */
    uintptr_t env_beast  = *(volatile uintptr_t*)(p + 0x22cu);
    uintptr_t env_robot  = *(volatile uintptr_t*)(p + 0x230u);
    uintptr_t env_active = *(volatile uintptr_t*)(p + 0x100u);
    if (hidden) {
        set_env_display_flag(env_beast,  0);
        set_env_display_flag(env_robot,  0);
        set_env_display_flag(env_active, 0);
        /* Also banish authoritative MR_FRAME translation (p+0x44/48/4c) & pos off-map so hitboxes/locks vanish */
        *(volatile int32_t*)(p + 0x044u) = 30000;
        *(volatile int32_t*)(p + 0x048u) = 30000;
        *(volatile int32_t*)(p + 0x04cu) = 30000;
        *(volatile int16_t*)(p + 0x0e8u) = 30000;
        *(volatile int16_t*)(p + 0x0eau) = 30000;
        *(volatile int16_t*)(p + 0x0ecu) = 30000;
        *(volatile int32_t*)(p + 0x098u) = 30000;
        *(volatile int32_t*)(p + 0x09cu) = 30000;
        *(volatile int32_t*)(p + 0x0a0u) = 30000;
    } else {
        set_env_display_flag(env_active, 1);
    }
}

void bw_brain_on_bot_killed(BwBotSlot* bot) {
    if (!bot || bot->slot < 1 || bot->slot >= BW_MAX_SLOTS) return;
    set_bot_hidden_in_bw(bot->slot, 1);
    /* Teleport dead bot off-map (exact same technique as retail 0x48c) so it despawns immediately */
    BwPktTransform486 pkt;
    memset(&pkt, 0, sizeof(pkt));
    pkt.hdr.type = 0x0b;
    pkt.hdr.msg_id = 0x486;
    pkt.hdr.packet_size = (uint32_t)sizeof(pkt);
    pkt.hdr.player_slot = (uint8_t)bot->slot;
    pkt.qw = 4096;
    pkt.pos_x = 10000;
    pkt.pos_y = 10000;
    pkt.pos_z = 10000;
    bw_bots_inject_packet(&pkt, (uint32_t)sizeof(pkt), 0x1000u + (uint32_t)bot->slot);
}

static void emit_transform_486(BwBotSlot* bot) {
    if (!bot || !bot->spawned || bot->slot < 1 || bot->slot >= BW_MAX_SLOTS) return;

    /* Verified from MRQuatToMatrix (0x00494820): forward (+Z) col is (-2*w*y, 0, 1-2*y^2),
     * so qy = -sin(yaw/2) faces (+sin(yaw), 0, +cos(yaw)) = exact direction of travel! */
    float half_yaw = bot->yaw * 0.5f;
    int16_t qw = (int16_t)(cosf(half_yaw) * 4096.0f);
    int16_t qy = (int16_t)(-sinf(half_yaw) * 4096.0f);

    BwPktTransform486 pkt;
    memset(&pkt, 0, sizeof(pkt));
    pkt.hdr.type = 0x0b;
    pkt.hdr.packet_size = (uint16_t)sizeof(pkt);
    pkt.hdr.msg_id = 0x486;
    pkt.hdr.player_slot = (uint8_t)bot->slot;
    pkt.qw = qw;
    pkt.qx = 0;
    pkt.qy = qy;
    pkt.qz = 0;
    pkt.pos_x = (int16_t)bot->x;
    pkt.pos_y = (int16_t)bot->y;
    pkt.pos_z = (int16_t)bot->z;
    pkt.flags = bot->in_beast_mode ? 0x0002u : 0x0000u;

    bw_bots_inject_packet(&pkt, (uint32_t)sizeof(pkt), 0x1000u + (uint32_t)bot->slot);
}

/* Stat-driven Transformer archetypes derived from verified retail BW_CHAR_STATS+0xd4:
 *   Heavy  (>= 5000 HP): Rhinox 6000, Inferno 6000, Optimus Primal 5400, Megatron 5400
 *   Medium (3300..4999): Dinobot 3600, Scorponok 3600
 *   Light  (< 3300 HP) : Cheetor 3000, Blackarachnia 3000, Rattrap 2400, Tarantulas 2400
 */
typedef struct BwArchetypeParams {
    float retreat_hp_ratio;
    float flank_min_r;
    float flank_max_r;
    float robot_speed;
    float beast_speed;
} BwArchetypeParams;

static BwArchetypeParams get_archetype(int32_t max_hp) {
    BwArchetypeParams p;
    if (max_hp >= 5000) {
        p.retreat_hp_ratio = 0.30f;
        p.flank_min_r = 520.0f;
        p.flank_max_r = 880.0f;
        p.robot_speed = 13.5f;
        p.beast_speed = 18.5f;
    } else if (max_hp >= 3300) {
        p.retreat_hp_ratio = 0.45f;
        p.flank_min_r = 700.0f;
        p.flank_max_r = 1150.0f;
        p.robot_speed = 15.0f;
        p.beast_speed = 20.5f;
    } else {
        p.retreat_hp_ratio = 0.55f;
        p.flank_min_r = 920.0f;
        p.flank_max_r = 1500.0f;
        p.robot_speed = 16.5f;
        p.beast_speed = 22.5f;
    }
    return p;
}

static void sample_polar_flank(BwBotSlot* b, int arena_idx, float tx, float ty, float tz,
                               float min_r, float max_r, int difficulty, uint32_t* rng) {
    /* On Normal/Hard, test 8 candidates and prefer elevated high-ground flanks! */
    float best_x = tx, best_z = tz;
    float best_score = -1e18f;
    int attempts = (difficulty >= BW_DIFF_NORMAL) ? 8 : 4;
    for (int attempt = 0; attempt < attempts; attempt++) {
        float ang = brain_rand_f(rng) * 6.28318530f;
        float r   = min_r + brain_rand_f(rng) * (max_r - min_r);
        float cx  = tx + cosf(ang) * r;
        float cz  = tz + sinf(ang) * r;
        if (!bw_nav_is_point_safe(arena_idx, cx, cz, ty)) continue;
        float gy = ty;
        bw_nav_query_ground_y(cx, cz, &gy);
        /* Lower numeric Y = higher elevation in BW.EXE world space */
        float elev_bonus = (difficulty >= BW_DIFF_NORMAL) ? ((ty - gy) * 1.2f) : 0.0f;
        float dist_pen = fabsf(r - (min_r + max_r) * 0.5f) * 0.25f;
        float score = elev_bonus - dist_pen;
        if (score > best_score) {
            best_score = score;
            best_x = cx;
            best_z = cz;
        }
    }
    b->flank_x = best_x;
    b->flank_z = best_z;
    int base_t = (difficulty == BW_DIFF_HARD) ? 36 : ((difficulty == BW_DIFF_NORMAL) ? 50 : 70);
    b->flank_timer = base_t + (int32_t)(brain_rand(rng) % 35u);
}

void bw_brain_init_bots(BwBotMatchState* m) {
    if (!m) return;

    m->min_pair_dist = 99999.0f;
    m->sum_pair_dist = 0.0;
    m->pair_samples  = 0u;
    m->clump_ticks   = 0u;

    for (int i = 0; i < BW_ARENA_PICKUP_COUNT; i++) {
        m->pickups[i].available = 1;
        m->pickups[i].respawn_ticks = 0;
    }

    bw_mode_assign_bot_chars(m);

    for (int s = 1; s < BW_MAX_SLOTS; s++) {
        BwBotSlot* b = &m->bots[s];
        int ui_c = b->ui_char_id;
        uint16_t int_c = b->internal_char;
        int fac = b->faction;
        memset(b, 0, sizeof(*b));
        if (s > m->num_bots) continue;

        b->active = 1;
        b->spawned = 0;
        b->slot = s;
        b->ui_char_id = ui_c;
        b->internal_char = int_c;
        b->faction = fac;
        snprintf(b->name, sizeof(b->name), "%s", g_bw_bot_char_names[ui_c % BW_CHAR_COUNT]);

        b->max_hp = 3600; /* Immediately synced to exact retail BW_CHAR_STATS+0xd4 on tick 1 */
        b->hp = b->max_hp;
        b->invuln_ticks = 15; /* Brief 0.5s spawn grace only (no invisible god-mode) */
        b->respawn_ticks = 0;
        b->focus_target_slot = -1;
        b->last_spawn_idx = -1;
        b->strafe_dir = (s % 2) ? 1 : -1;
        b->target_wp = (s * 4) % BW_ARENA_WAYPOINT_COUNT;
        b->target_pickup = s % BW_ARENA_PICKUP_COUNT;
        bw_nav_pick_spawn(m->arena_idx, s, &b->x, &b->y, &b->z);
        b->last_x = b->x;
        b->last_z = b->z;
        b->spawn_x = b->x;
        b->spawn_z = b->z;
        b->min_x = b->x;
        b->max_x = b->x;
        b->min_z = b->z;
        b->max_z = b->z;
        b->anchor_x = b->x;
        b->anchor_z = b->z;
        b->anchor_ticks = 0;
        b->max_net_from_spawn = 0.0f;
        b->init_p0_dist = -1.0f;
    }
}

void bw_brain_emit_spawn_packets(BwBotMatchState* m) {
    if (!m || !m->active) return;
    for (int s = 1; s < BW_MAX_SLOTS; s++) {
        if (m->bots[s].active && !m->bots[s].spawned) {
            emit_spawn_48f(&m->bots[s]);
        }
    }
}

void bw_brain_enforce_opening_spawn_separation(BwBotMatchState* m) {
    if (!m || !m->active || !m->human_pos_valid) return;
    int aidx = (m->arena_idx >= 0 && m->arena_idx < BW_ARENA_COUNT) ? m->arena_idx : 0;
    for (int s = 1; s < BW_MAX_SLOTS; s++) {
        BwBotSlot* b = &m->bots[s];
        if (!b->active || !b->spawned || b->init_p0_dist >= 0.0f) continue;
        float pdx = b->x - m->human_x;
        float pdz = b->z - m->human_z;
        float pdist = sqrtf(pdx * pdx + pdz * pdz);
        if (pdist < 900.0f) {
            bw_nav_pick_spawn(aidx, b->slot, &b->x, &b->y, &b->z);
            b->last_x = b->x; b->last_z = b->z;
            b->spawn_x = b->x; b->spawn_z = b->z;
            b->min_x = b->x; b->max_x = b->x;
            b->min_z = b->z; b->max_z = b->z;
            b->anchor_x = b->x; b->anchor_z = b->z;
            b->anchor_ticks = 0;
            b->max_net_from_spawn = 0.0f;
            emit_transform_486(b);
            pdx = b->x - m->human_x;
            pdz = b->z - m->human_z;
            pdist = sqrtf(pdx * pdx + pdz * pdz);
        }
        b->init_p0_dist = pdist;
    }
}

void bw_brain_tick(BwBotMatchState* m) {
    if (!m || !m->active || m->match_over) return;
    m->tick_count++;

    bw_combat_tick_pickups(m);
    int aidx = (m->arena_idx >= 0 && m->arena_idx < BW_ARENA_COUNT) ? m->arena_idx : 0;
    const BwArenaNavData* arena = &g_bw_arenas[aidx];

    /* Sample pairwise bot separation telemetry for steady-state anti-clumping verification */
    int any_clump = 0;
    for (int i = 1; i < BW_MAX_SLOTS; i++) {
        const BwBotSlot* bi = &m->bots[i];
        if (!bi->active || !bi->spawned || bi->respawn_ticks > 0) continue;
        for (int j = i + 1; j < BW_MAX_SLOTS; j++) {
            const BwBotSlot* bj = &m->bots[j];
            if (!bj->active || !bj->spawned || bj->respawn_ticks > 0) continue;
            float ddx = bi->x - bj->x;
            float ddz = bi->z - bj->z;
            float d = sqrtf(ddx * ddx + ddz * ddz);
            if (d < m->min_pair_dist) m->min_pair_dist = d;
            m->sum_pair_dist += (double)d;
            m->pair_samples++;
            if (d < 260.0f) any_clump = 1;
        }
    }
    if (any_clump) m->clump_ticks++;

    for (int s = 1; s < BW_MAX_SLOTS; s++) {
        BwBotSlot* b = &m->bots[s];
        if (!b->active) continue;
        if (!b->spawned) {
            emit_spawn_48f(b);
            continue;
        }
        if (b->respawn_ticks > 0) {
            b->respawn_ticks--;
            if (b->respawn_ticks > 0) {
                set_bot_hidden_in_bw(b->slot, 1);
            } else {
                sync_bot_retail_max_hp(b);
                b->hp = b->max_hp;
                b->invuln_ticks = 30; /* 1.0s post-teleport spawn protection (matching humans) */
                b->in_beast_mode = 0;
                b->special_type = 0;
                b->special_ammo = 0;
                b->flank_timer = 0;
                b->focus_target_slot = -1;
                bw_nav_pick_spawn(m->arena_idx, s, &b->x, &b->y, &b->z);
                set_bot_hidden_in_bw(b->slot, 0);
                BwPktRespawn499 p499;
                memset(&p499, 0, sizeof(p499));
                p499.hdr.type = 0x0b;
                p499.hdr.msg_id = 0x499;
                p499.hdr.packet_size = (uint32_t)sizeof(p499);
                p499.hdr.player_slot = (uint8_t)b->slot;
                bw_bots_inject_packet(&p499, (uint32_t)sizeof(p499), 0x1000u + (uint32_t)b->slot);
                emit_transform_488_once(b);
                emit_transform_486(b);
            }
            continue;
        }
        if (m->tick_count == 1u) {
            sync_bot_retail_max_hp(b);
            b->hp = b->max_hp;
            emit_transform_488_once(b);
        }

        BwArchetypeParams arch = get_archetype(b->max_hp);
        float hp_ratio = (b->max_hp > 0) ? ((float)b->hp / (float)b->max_hp) : 1.0f;
        int want_retreat = (hp_ratio < arch.retreat_hp_ratio) ? 1 : 0;
        int diff = m->difficulty;

        /* 1. Find nearest available pickup (difficulty-scaled radius + pickup denial on Normal/Hard) */
        int chosen_pickup = -1;
        float pk_rad = (diff == BW_DIFF_EASY) ? 1200.0f : (diff == BW_DIFF_HARD ? 2800.0f : 2000.0f);
        if (want_retreat) pk_rad = 4800.0f;
        float best_pk_score = pk_rad * pk_rad;
        float best_pk_d2 = 1e18f;
        for (int p = 0; p < BW_ARENA_PICKUP_COUNT; p++) {
            if (!m->pickups[p].available) continue;
            float px = (float)arena->pickups[p].x;
            float py = (float)arena->pickups[p].y;
            float pz = (float)arena->pickups[p].z;
            /* Skip pickups perched on sheer cliffs/towers far above our current elevation */
            if (fabsf(py - b->y) > 480.0f) continue;
            float dx = px - b->x;
            float dz = pz - b->z;
            float d2 = dx * dx + dz * dz;
            float score = d2;
            /* Pickup denial: on Normal/Hard, race enemies if a rival is closing in on this pad */
            if (diff >= BW_DIFF_NORMAL && !want_retreat) {
                for (int o = 1; o < BW_MAX_SLOTS; o++) {
                    if (o == b->slot || !m->bots[o].active || m->bots[o].respawn_ticks > 0) continue;
                    float odx = px - m->bots[o].x, odz = pz - m->bots[o].z;
                    if (odx * odx + odz * odz < 900.0f * 900.0f) {
                        score *= (diff == BW_DIFF_HARD) ? 0.50f : 0.72f;
                        break;
                    }
                }
                for (int hs = 0; hs < BW_MAX_SLOTS; hs++) {
                    float hx = 0.0f, hy = 0.0f, hz = 0.0f;
                    if (!bw_get_human_slot_pos(hs, &hx, &hy, &hz)) continue;
                    float hdx = px - hx, hdz = pz - hz;
                    if (hdx * hdx + hdz * hdz < 900.0f * 900.0f) {
                        score *= (diff == BW_DIFF_HARD) ? 0.50f : 0.72f;
                        break;
                    }
                }
            }
            if (score < best_pk_score) {
                best_pk_score = score;
                best_pk_d2 = d2;
                chosen_pickup = p;
            }
        }

        /* 2. Authentic FFA target selector: third-partying & wounded vulturing on Normal/Hard */
        int enemy_slot = -1;
        float best_en_score = 1e18f;
        float best_en_d2 = 1e18f;
        float ex = 0.0f, ey = b->y, ez = 0.0f;
        for (int o = 1; o < BW_MAX_SLOTS; o++) {
            if (o == b->slot) continue;
            const BwBotSlot* ob = &m->bots[o];
            if (!ob->active || !ob->spawned || ob->respawn_ticks > 0) continue;
            float dx = ob->x - b->x;
            float dz = ob->z - b->z;
            float d2 = dx * dx + dz * dz;
            float score = d2;
            if (diff >= BW_DIFF_NORMAL) {
                /* Vulture wounded rivals (< 45% HP) */
                if (ob->max_hp > 0 && ob->hp * 100 < ob->max_hp * 45) {
                    score *= (diff == BW_DIFF_HARD) ? 0.45f : 0.62f;
                }
                /* React to whoever just shot us */
                if (o == b->last_attacker_slot && b->recent_damage_ticks > 0) {
                    score *= 0.65f;
                }
            }
            if (diff == BW_DIFF_HARD) {
                /* Third-party active duels: prioritize rivals already fighting within 950u of each other */
                for (int k = 1; k < BW_MAX_SLOTS; k++) {
                    if (k == b->slot || k == o || !m->bots[k].active || m->bots[k].respawn_ticks > 0) continue;
                    float kdx = ob->x - m->bots[k].x, kdz = ob->z - m->bots[k].z;
                    if (kdx * kdx + kdz * kdz < 950.0f * 950.0f) {
                        score *= 0.72f;
                        break;
                    }
                }
            }
            if (score < best_en_score) {
                best_en_score = score;
                best_en_d2 = d2;
                enemy_slot = o;
                ex = ob->x; ey = ob->y; ez = ob->z;
            }
        }
        for (int hs = 0; hs < BW_MAX_SLOTS; hs++) {
            float hx = 0.0f, hy = 0.0f, hz = 0.0f;
            if (!bw_get_human_slot_pos(hs, &hx, &hy, &hz)) continue;
            float dx = hx - b->x;
            float dz = hz - b->z;
            float d2 = dx * dx + dz * dz;
            float score = d2;
            if (diff >= BW_DIFF_NORMAL && b->last_attacker_slot == hs && b->recent_damage_ticks > 0) {
                score *= 0.65f;
            }
            if (score < best_en_score) {
                best_en_score = score;
                best_en_d2 = d2;
                enemy_slot = hs;
                ex = hx; ey = hy; ez = hz;
            }
        }

        /* 3. Tactical Utility Selector (Cover Retreat / Pickup Denial / High-Ground Flank / Hunt) */
        float gx = (float)arena->waypoints[b->target_wp].x;
        float gz = (float)arena->waypoints[b->target_wp].z;
        int use_astar = 0;

        if (want_retreat && chosen_pickup >= 0) {
            /* State 1a: Low-HP tactical retreat to nearest pickup via A* */
            b->focus_target_slot = -1;
            gx = (float)arena->pickups[chosen_pickup].x;
            gz = (float)arena->pickups[chosen_pickup].z;
            use_astar = 1;
        } else if (want_retreat && diff >= BW_DIFF_NORMAL && enemy_slot >= 0 &&
                   bw_nav_pick_tactical_node(aidx, b->x, b->z, ex, ez, BW_NAV_COVER, 1, &gx, &gz)) {
            /* State 1b: Break LOS behind pillar/wall cover while wounded */
            b->focus_target_slot = -1;
            use_astar = 1;
        } else if (chosen_pickup >= 0 &&
                   ((b->special_ammo <= 0 && best_pk_d2 < 1600.0f * 1600.0f) ||
                    best_pk_d2 < 650.0f * 650.0f)) {
            /* State 2: Active power-up control & denial via A* (don't abandon combat when already armed!) */
            b->focus_target_slot = -1;
            gx = (float)arena->pickups[chosen_pickup].x;
            gz = (float)arena->pickups[chosen_pickup].z;
            use_astar = 1;
        } else if (enemy_slot >= 0 && best_en_d2 < 3200.0f * 3200.0f) {
            /* State 3: High-ground vantage (Hard) or grounded polar-flank duel */
            if (b->focus_target_slot != enemy_slot || b->flank_timer <= 0) {
                b->focus_target_slot = enemy_slot;
                float hgx = 0.0f, hgz = 0.0f;
                if (diff == BW_DIFF_HARD && (brain_rand(&m->rng_state) % 100u) < 55u &&
                    bw_nav_pick_tactical_node(aidx, b->x, b->z, ex, ez, BW_NAV_HIGH_GROUND, 0, &hgx, &hgz)) {
                    b->flank_x = hgx;
                    b->flank_z = hgz;
                    b->flank_timer = 55;
                } else {
                    sample_polar_flank(b, aidx, ex, ey, ez, arch.flank_min_r, arch.flank_max_r, diff, &m->rng_state);
                }
            } else {
                b->flank_timer--;
                float fdx = b->flank_x - b->x;
                float fdz = b->flank_z - b->z;
                if (fdx * fdx + fdz * fdz < 180.0f * 180.0f) {
                    sample_polar_flank(b, aidx, ex, ey, ez, arch.flank_min_r, arch.flank_max_r, diff, &m->rng_state);
                }
            }
            gx = b->flank_x;
            gz = b->flank_z;
            float gdx = gx - b->x, gdz = gz - b->z;
            if (gdx * gdx + gdz * gdz > 900.0f * 900.0f) use_astar = 1;
        } else if (enemy_slot >= 0) {
            /* State 4: Hunt distant enemy across arena via A* nav-graph */
            b->focus_target_slot = enemy_slot;
            gx = ex;
            gz = ez;
            use_astar = 1;
        } else {
            /* Fallback: Independent arena patrol */
            b->focus_target_slot = -1;
            float dx = gx - b->x;
            float dz = gz - b->z;
            if (dx * dx + dz * dz < 260.0f * 260.0f) {
                b->target_wp = (b->target_wp + 1 + (int)(brain_rand(&m->rng_state) % 5u)) % BW_ARENA_WAYPOINT_COUNT;
                gx = (float)arena->waypoints[b->target_wp].x;
                gz = (float)arena->waypoints[b->target_wp].z;
            }
            use_astar = 1;
        }

        if (use_astar) {
            float nx = gx, nz = gz;
            bw_nav_find_path(aidx, b->x, b->z, gx, gz, &nx, &nz, &b->path_node_idx);
            gx = nx;
            gz = nz;
        }

        float prev_x = b->x, prev_z = b->z;
        if (m->human_pos_valid && b->init_p0_dist < 0.0f) {
            float pdx = b->x - m->human_x;
            float pdz = b->z - m->human_z;
            float pdist = sqrtf(pdx * pdx + pdz * pdz);
            if (pdist < 600.0f) {
                /* BW.EXE randomly assigned Player 0 to the same retail spawn pad as this bot!
                 * Relocate this bot to the unused spawn pad farthest from Player 0 and other bots. */
                bw_nav_pick_spawn(aidx, b->slot, &b->x, &b->y, &b->z);
                b->last_x = b->x;
                b->last_z = b->z;
                b->spawn_x = b->x;
                b->spawn_z = b->z;
                b->min_x = b->x;
                b->max_x = b->x;
                b->min_z = b->z;
                b->max_z = b->z;
                b->anchor_x = b->x;
                b->anchor_z = b->z;
                b->anchor_ticks = 0;
                b->max_net_from_spawn = 0.0f;
                prev_x = b->x;
                prev_z = b->z;
                pdx = b->x - m->human_x;
                pdz = b->z - m->human_z;
                pdist = sqrtf(pdx * pdx + pdz * pdz);
            }
            b->init_p0_dist = pdist;
        }
        float speed = b->in_beast_mode ? arch.beast_speed : arch.robot_speed;
        bw_nav_step(b, aidx, gx, gz, speed, diff, &m->rng_state);
        bw_combat_update_bot(m, b);
        float mdx = b->x - prev_x, mdz = b->z - prev_z;
        int moving = (mdx * mdx + mdz * mdz) > 4.0f ? 1 : 0;
        emit_flags_489(b, moving);
        emit_transform_486(b);
    }
}
