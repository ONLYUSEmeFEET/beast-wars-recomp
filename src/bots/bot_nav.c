#include "bots/bw_bots.h"
#include <math.h>
#include <string.h>

/* Verified retail BW.EXE GetGroundHeight (VA 0x0047d760 / Raw 0x07cb60):
 * Samples 128x128 BWM0 heightmap at DAT_0050a260 and writes negated int16_t y to *(int16_t*)(out + 2).
 */
typedef void (__cdecl *fn_get_ground_height_t)(uint16_t x, uint16_t z, void* out_buf);
/* Verified retail BW.EXE RayCastTerrain (VA 0x00430020 / Raw 0x02f420): returns 0 if clear, non-zero if blocked. */
typedef int  (__cdecl *fn_nav_raycast_t)(const int16_t* src, const int16_t* dst, void* hit_out);

int bw_nav_query_ground_y(float x, float z, float* out_y) {
    if (*(volatile int16_t*)0x00508c8cu != 2) return 0;
    if (*(volatile uintptr_t*)0x0050a260u == 0u) return 0;
    uint8_t hit_buf[32];
    memset(hit_buf, 0, sizeof(hit_buf));
    ((fn_get_ground_height_t)0x0047d760u)((uint16_t)(int16_t)x, (uint16_t)(int16_t)z, hit_buf);
    int16_t gy = *(int16_t*)(hit_buf + 2);
    *out_y = (float)gy;
    return 1;
}

static int nav_has_los(float x0, float y0, float z0, float x1, float y1, float z1) {
    if (*(volatile int16_t*)0x00508c8cu != 2) return 1;
    int16_t src[4] = { (int16_t)x0, (int16_t)(y0 - 64.0f), (int16_t)z0, 0 };
    int16_t dst[4] = { (int16_t)x1, (int16_t)(y1 - 64.0f), (int16_t)z1, 0 };
    return ((fn_nav_raycast_t)0x00430020u)(src, dst, NULL) == 0;
}

static int is_hazard_ground(const BwArenaNavData* arena, float gy) {
    /* On hazard arenas (e.g. MPLAYER6.MAP central acid pool), h == 0 maps to gy == 0.0f.
     * Block anything above -16.0f so bots strictly stay on elevated ramps/platforms. */
    return (arena && arena->has_hazard && gy > -16.0f) ? 1 : 0;
}

static int feeler_blocked(float x0, float y0, float z0, float x1, float z1,
                          const BwArenaNavData* arena) {
    float min_x = (float)arena->min_wx + 128.0f;
    float max_x = (float)arena->max_wx - 128.0f;
    float min_z = (float)arena->min_wz + 128.0f;
    float max_z = (float)arena->max_wz - 128.0f;
    if (min_x < max_x && (x1 < min_x || x1 > max_x)) return 1;
    if (min_z < max_z && (z1 < min_z || z1 > max_z)) return 1;

    /* Sample 3 points along the look-ahead ray:
     * In BW.EXE world space, Y is negated (higher elevation = more negative Y).
     * Retail canyon ramps (e.g. MPLAYER3 hscale=5) rise 384-512u per 256u tile (slope ~1.5-2.0),
     * whereas sheer vertical walls rise 1000+u per tile (slope >= 3.5).
     * Block only sheer vertical climbs ((prev_y - gy) > 420 per ~93u sub-step) and hazards. */
    float prev_y = y0;
    for (int step = 1; step <= 3; step++) {
        float t = (float)step / 3.0f;
        float sx = x0 + (x1 - x0) * t;
        float sz = z0 + (z1 - z0) * t;
        float gy = prev_y;
        if (bw_nav_query_ground_y(sx, sz, &gy)) {
            if ((prev_y - gy) > 420.0f) return 1;
            if (is_hazard_ground(arena, gy) && !is_hazard_ground(arena, y0)) return 1;
            prev_y = gy;
        }
    }
    return 0;
}

static int step_is_walkable(const BwArenaNavData* arena, float cur_x, float cur_y, float cur_z,
                            float nx, float nz, float* out_y) {
    (void)cur_z;
    float min_x = (float)arena->min_wx + 128.0f;
    float max_x = (float)arena->max_wx - 128.0f;
    float min_z = (float)arena->min_wz + 128.0f;
    float max_z = (float)arena->max_wz - 128.0f;
    /* Allow moving inward if spawned slightly outside the soft border; block moving further out */
    if (min_x < max_x) {
        if (nx < min_x && nx < cur_x) return 0;
        if (nx > max_x && nx > cur_x) return 0;
    }
    if (min_z < max_z) {
        if (nz < min_z && nz < cur_z) return 0;
        if (nz > max_z && nz > cur_z) return 0;
    }

    float qy = cur_y;
    if (bw_nav_query_ground_y(nx, nz, &qy)) {
        int entering_hazard = (is_hazard_ground(arena, qy) && !is_hazard_ground(arena, cur_y)) ? 1 : 0;
        /* Only block climbing UP sheer vertical cliffs ((cur_y - qy) > 420); allow steep canyon ramps & drops! */
        if (entering_hazard || (cur_y - qy) > 420.0f) return 0;
        *out_y = qy;
    } else {
        *out_y = cur_y;
    }
    return 1;
}

static uint32_t nav_rand(uint32_t* state) {
    uint32_t x = *state ? *state : 0x13579BDFu;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

int bw_nav_is_point_safe(int arena_idx, float x, float z, float ref_y) {
    if (arena_idx < 0 || arena_idx >= BW_ARENA_COUNT) arena_idx = 0;
    const BwArenaNavData* arena = &g_bw_arenas[arena_idx];
    float min_x = (float)arena->min_wx + 160.0f;
    float max_x = (float)arena->max_wx - 160.0f;
    float min_z = (float)arena->min_wz + 160.0f;
    float max_z = (float)arena->max_wz - 160.0f;
    if (min_x < max_x && (x < min_x || x > max_x)) return 0;
    if (min_z < max_z && (z < min_z || z > max_z)) return 0;

    float gy = ref_y;
    if (bw_nav_query_ground_y(x, z, &gy)) {
        if (is_hazard_ground(arena, gy)) return 0;
        if (fabsf(gy - ref_y) > 420.0f) return 0;
    }
    return 1;
}

static int find_nearest_nav_node(const BwArenaNavData* arena, float x, float z) {
    int best = -1;
    float best_d2 = 1e18f;
    int n = arena->nav_node_count;
    if (n > BW_ARENA_NAV_MAX_NODES) n = BW_ARENA_NAV_MAX_NODES;
    for (int i = 0; i < n; i++) {
        float dx = (float)arena->nav_nodes[i].x - x;
        float dz = (float)arena->nav_nodes[i].z - z;
        float d2 = dx * dx + dz * dz;
        if (d2 < best_d2) {
            best_d2 = d2;
            best = i;
        }
    }
    return best;
}

/* Lightweight A* pathfinder over the precomputed MPLAYER1-7 nav-graph (<= 48 nodes, < 5us/call).
 * Routes bots cleanly around central acid pits, moats, pillars, and multi-tier ramps.
 */
int bw_nav_find_path(int arena_idx, float sx, float sz, float gx, float gz,
                     float* out_next_x, float* out_next_z, int* out_node_idx) {
    if (arena_idx < 0 || arena_idx >= BW_ARENA_COUNT) arena_idx = 0;
    const BwArenaNavData* arena = &g_bw_arenas[arena_idx];
    int n = arena->nav_node_count;
    if (n <= 0 || n > BW_ARENA_NAV_MAX_NODES) {
        *out_next_x = gx;
        *out_next_z = gz;
        if (out_node_idx) *out_node_idx = -1;
        return 0;
    }

    int start_idx = find_nearest_nav_node(arena, sx, sz);
    int goal_idx  = find_nearest_nav_node(arena, gx, gz);
    if (start_idx < 0 || goal_idx < 0 || start_idx == goal_idx) {
        *out_next_x = gx;
        *out_next_z = gz;
        if (out_node_idx) *out_node_idx = goal_idx;
        return 0;
    }

    float g_score[BW_ARENA_NAV_MAX_NODES];
    float f_score[BW_ARENA_NAV_MAX_NODES];
    int8_t came_from[BW_ARENA_NAV_MAX_NODES];
    uint8_t open_set[BW_ARENA_NAV_MAX_NODES];
    uint8_t closed_set[BW_ARENA_NAV_MAX_NODES];

    for (int i = 0; i < n; i++) {
        g_score[i] = 1e18f;
        f_score[i] = 1e18f;
        came_from[i] = -1;
        open_set[i] = 0;
        closed_set[i] = 0;
    }

    float gnx = (float)arena->nav_nodes[goal_idx].x;
    float gnz = (float)arena->nav_nodes[goal_idx].z;
    g_score[start_idx] = 0.0f;
    {
        float hx = (float)arena->nav_nodes[start_idx].x - gnx;
        float hz = (float)arena->nav_nodes[start_idx].z - gnz;
        f_score[start_idx] = sqrtf(hx * hx + hz * hz);
    }
    open_set[start_idx] = 1;

    int found = 0;
    for (int iter = 0; iter < n; iter++) {
        int cur = -1;
        float best_f = 1e18f;
        for (int i = 0; i < n; i++) {
            if (open_set[i] && f_score[i] < best_f) {
                best_f = f_score[i];
                cur = i;
            }
        }
        if (cur < 0) break;
        if (cur == goal_idx) {
            found = 1;
            break;
        }
        open_set[cur] = 0;
        closed_set[cur] = 1;

        const BwNavNode* cnode = &arena->nav_nodes[cur];
        int nc = cnode->neighbor_count;
        if (nc > BW_NAV_MAX_NEIGHBORS) nc = BW_NAV_MAX_NEIGHBORS;
        for (int k = 0; k < nc; k++) {
            int nb = (int)cnode->neighbors[k];
            if (nb < 0 || nb >= n || closed_set[nb]) continue;
            float dx = (float)arena->nav_nodes[nb].x - (float)cnode->x;
            float dz = (float)arena->nav_nodes[nb].z - (float)cnode->z;
            float tent_g = g_score[cur] + sqrtf(dx * dx + dz * dz);
            if (tent_g < g_score[nb]) {
                came_from[nb] = (int8_t)cur;
                g_score[nb] = tent_g;
                float hx = (float)arena->nav_nodes[nb].x - gnx;
                float hz = (float)arena->nav_nodes[nb].z - gnz;
                f_score[nb] = tent_g + sqrtf(hx * hx + hz * hz);
                open_set[nb] = 1;
            }
        }
    }

    if (!found) {
        *out_next_x = gx;
        *out_next_z = gz;
        if (out_node_idx) *out_node_idx = -1;
        return 0;
    }

    /* Walk back from goal_idx to find the immediate next hop after start_idx */
    int step = goal_idx;
    int guard = 0;
    while (came_from[step] >= 0 && came_from[step] != start_idx && guard++ < n) {
        step = (int)came_from[step];
    }

    /* If we're still far from start_idx, steer to start_idx first; otherwise advance straight to step */
    float sdx = (float)arena->nav_nodes[start_idx].x - sx;
    float sdz = (float)arena->nav_nodes[start_idx].z - sz;
    int chosen = (sdx * sdx + sdz * sdz > 420.0f * 420.0f) ? start_idx : step;

    *out_next_x = (float)arena->nav_nodes[chosen].x;
    *out_next_z = (float)arena->nav_nodes[chosen].z;
    if (out_node_idx) *out_node_idx = chosen;
    return 1;
}

int bw_nav_pick_tactical_node(int arena_idx, float bx, float bz, float ex, float ez,
                              uint8_t required_flag, int break_los,
                              float* out_x, float* out_z) {
    if (arena_idx < 0 || arena_idx >= BW_ARENA_COUNT) arena_idx = 0;
    const BwArenaNavData* arena = &g_bw_arenas[arena_idx];
    int n = arena->nav_node_count;
    if (n <= 0 || n > BW_ARENA_NAV_MAX_NODES) return 0;

    float ey = (float)arena->safe_y;
    bw_nav_query_ground_y(ex, ez, &ey);

    int best = -1;
    float best_score = -1e18f;
    for (int i = 0; i < n; i++) {
        const BwNavNode* nd = &arena->nav_nodes[i];
        if ((nd->flags & required_flag) == 0) continue;

        float nx = (float)nd->x, ny = (float)nd->y, nz = (float)nd->z;
        float db = sqrtf((nx - bx) * (nx - bx) + (nz - bz) * (nz - bz));
        float de = sqrtf((nx - ex) * (nx - ex) + (nz - ez) * (nz - ez));
        int clear = nav_has_los(nx, ny, nz, ex, ey, ez);

        float score = 0.0f;
        if (break_los) {
            /* Cover retreat: reward breaking LOS + moving away from enemy + staying reachable */
            score = (clear ? -900.0f : 1200.0f) + de * 0.55f - db * 0.65f;
        } else {
            /* High-ground vantage: reward clear sightline + combat range (600..2000u) + elevation + proximity */
            if (!clear) continue;
            float range_pen = (de < 550.0f) ? (550.0f - de) : ((de > 2000.0f) ? (de - 2000.0f) : 0.0f);
            score = (-ny - (-ey)) * 1.4f - db * 0.45f - range_pen * 0.8f;
        }

        if (score > best_score) {
            best_score = score;
            best = i;
        }
    }

    if (best < 0) return 0;
    *out_x = (float)arena->nav_nodes[best].x;
    *out_z = (float)arena->nav_nodes[best].z;
    return 1;
}

int bw_get_human_slot_pos(int slot, float* out_x, float* out_y, float* out_z) {
    if (slot < 0 || slot >= BW_MAX_SLOTS) return 0;
    if (slot == 0) {
        if (g_bw_match.human_pos_valid) {
            if (out_x) *out_x = g_bw_match.human_x;
            if (out_y) *out_y = g_bw_match.human_y;
            if (out_z) *out_z = g_bw_match.human_z;
            return 1;
        }
        if (*(volatile int16_t*)0x00508c8cu == 2) {
            int16_t px = *(volatile int16_t*)(0x0050abe0u + 0x0e8u);
            int16_t py = *(volatile int16_t*)(0x0050abe0u + 0x0eau);
            int16_t pz = *(volatile int16_t*)(0x0050abe0u + 0x0ecu);
            if (px > -9000 && px < 9000 && pz > -9000 && pz < 9000) {
                if (out_x) *out_x = (float)px;
                if (out_y) *out_y = (float)py;
                if (out_z) *out_z = (float)pz;
                return 1;
            }
        }
        return 0;
    }
    /* Remote Human Client slot (1..3): active in g_MPSlotTable AND NOT a Host-owned AI bot */
    if (g_bw_match.bots[slot].active) return 0;
    if (*(volatile int16_t*)0x00508c8cu != 2) return 0;
    if (*(volatile int32_t*)(0x0050a7b0u + (uint32_t)slot * 0x10cu + 0x108u) != 1) return 0;
    uint32_t li = *(volatile uint32_t*)(0x0050a7b0u + (uint32_t)slot * 0x10cu + 4u);
    if (li == 0u || li >= BW_MAX_SLOTS) return 0;
    uintptr_t pp = 0x0050abe0u + li * 0x674u;
    int16_t px = *(volatile int16_t*)(pp + 0x0e8u);
    int16_t py = *(volatile int16_t*)(pp + 0x0eau);
    int16_t pz = *(volatile int16_t*)(pp + 0x0ecu);
    if (px <= -9000 || px >= 9000 || pz <= -9000 || pz >= 9000) return 0;
    if (out_x) *out_x = (float)px;
    if (out_y) *out_y = (float)py;
    if (out_z) *out_z = (float)pz;
    return 1;
}

void bw_nav_pick_spawn(int arena_idx, int slot, float* out_x, float* out_y, float* out_z) {
    if (arena_idx < 0 || arena_idx >= BW_ARENA_COUNT) arena_idx = 0;
    const BwArenaNavData* arena = &g_bw_arenas[arena_idx];

    /* On initial match start (!human_pos_valid), SpawnAllPlayers (0x0044d210) places Player 0 at spawns[0].
     * Strictly reserve spawns[0] for Player 0 so bots 1..3 start cleanly on distinct pads 1, 2, 3! */
    int prev_sp = (slot >= 1 && slot < BW_MAX_SLOTS) ? g_bw_match.bots[slot].last_spawn_idx : -1;
    int has_death_pos = (slot >= 1 && slot < BW_MAX_SLOTS && g_bw_match.bots[slot].spawned) ? 1 : 0;
    float death_x = has_death_pos ? g_bw_match.bots[slot].x : 0.0f;
    float death_z = has_death_pos ? g_bw_match.bots[slot].z : 0.0f;
    int best_idx = (slot % BW_ARENA_SPAWN_COUNT);
    if (!g_bw_match.human_pos_valid) {
        best_idx = (slot >= 1 && slot < BW_ARENA_SPAWN_COUNT) ? slot : 1;
    } else {
        best_idx = ((prev_sp >= 0 ? prev_sp + 1 : slot) % BW_ARENA_SPAWN_COUNT);
        float best_score = -1e18f;

        for (int s = 0; s < BW_ARENA_SPAWN_COUNT; s++) {
            float sx = (float)arena->spawns[s].x;
            float sz = (float)arena->spawns[s].z;
            float min_opp_dist = 1e9f;
            /* Check ALL living Human players (Host slot 0 + remote Human Clients in slots 1..3) */
            for (int hs = 0; hs < BW_MAX_SLOTS; hs++) {
                float hx = 0.0f, hy = 0.0f, hz = 0.0f;
                if (!bw_get_human_slot_pos(hs, &hx, &hy, &hz)) continue;
                float dx = sx - hx;
                float dz = sz - hz;
                float d = sqrtf(dx * dx + dz * dz);
                if (d < min_opp_dist) min_opp_dist = d;
            }
            /* Check all other living Bots */
            for (int b = 1; b < BW_MAX_SLOTS; b++) {
                if (b == slot || !g_bw_match.bots[b].active || g_bw_match.bots[b].respawn_ticks > 0) continue;
                float dx = sx - g_bw_match.bots[b].x;
                float dz = sz - g_bw_match.bots[b].z;
                float d = sqrtf(dx * dx + dz * dz);
                if (d < min_opp_dist) min_opp_dist = d;
            }
            if (min_opp_dist > 2600.0f) min_opp_dist = 2600.0f;

            float score = min_opp_dist;
            /* Never respawn right where this bot just died or on the exact same pad twice in a row */
            if (s == prev_sp) score -= 1800.0f;
            if (has_death_pos) {
                float ddx = sx - death_x;
                float ddz = sz - death_z;
                float d_death = sqrtf(ddx * ddx + ddz * ddz);
                if (d_death < 900.0f) score -= (1600.0f + (900.0f - d_death));
                else score += (d_death < 1800.0f ? d_death : 1800.0f) * 0.35f;
            }
            /* Small deterministic tie-breaker jitter so respawns vary across pads */
            score += (float)(((g_bw_match.tick_count + (uint32_t)(slot * 17 + s * 31)) % 11u) * 18u);
            if (score > best_score) {
                best_score = score;
                best_idx = s;
            }
        }
    }
    if (slot >= 1 && slot < BW_MAX_SLOTS) {
        g_bw_match.bots[slot].last_spawn_idx = best_idx;
    }

    *out_x = (float)arena->spawns[best_idx].x;
    *out_z = (float)arena->spawns[best_idx].z;
    float gy = (float)arena->spawns[best_idx].y;
    if (bw_nav_query_ground_y(*out_x, *out_z, &gy) && !is_hazard_ground(arena, gy)) {
        *out_y = gy;
    } else if (!is_hazard_ground(arena, (float)arena->spawns[best_idx].y)) {
        *out_y = (float)arena->spawns[best_idx].y;
    } else if (arena->nav_node_count > 0) {
        int ni = (slot * 5) % arena->nav_node_count;
        *out_x = (float)arena->nav_nodes[ni].x;
        *out_y = (float)arena->nav_nodes[ni].y;
        *out_z = (float)arena->nav_nodes[ni].z;
    } else {
        int wp = (slot * 4) % BW_ARENA_WAYPOINT_COUNT;
        *out_x = (float)arena->waypoints[wp].x;
        *out_y = (float)arena->waypoints[wp].y;
        *out_z = (float)arena->waypoints[wp].z;
    }
}

void bw_nav_step(BwBotSlot* bot, int arena_idx, float target_x, float target_z,
                 float speed, int difficulty, uint32_t* rng) {
    if (!bot) return;
    if (arena_idx < 0 || arena_idx >= BW_ARENA_COUNT) arena_idx = 0;
    const BwArenaNavData* arena = &g_bw_arenas[arena_idx];

    if (bot->recent_damage_ticks > 0) bot->recent_damage_ticks--;
    if (bot->dodge_timer > 0) bot->dodge_timer--;

    /* Active evasion & burst strafe-dodging when taking fire (difficulty-scaled) */
    if (difficulty >= BW_DIFF_NORMAL && bot->recent_damage_ticks > 0 && bot->dodge_timer <= 0) {
        uint32_t chance = (difficulty == BW_DIFF_HARD) ? 90u : 50u;
        if ((nav_rand(rng) % 100u) < chance) {
            bot->dodge_timer = 16 + (int32_t)(nav_rand(rng) % 12u);
            if (difficulty == BW_DIFF_HARD || (nav_rand(rng) & 1u)) {
                bot->strafe_dir = -bot->strafe_dir;
            }
        }
    }

    float dx = target_x - bot->x;
    float dz = target_z - bot->z;
    float dist = sqrtf(dx * dx + dz * dz);

    float dir_x = 0.0f;
    float dir_z = 0.0f;
    if (dist > 48.0f) {
        dir_x = dx / dist;
        dir_z = dz / dist;
    }

    /* Apply evasive perpendicular sidestep burst while dodging */
    if (bot->dodge_timer > 0 && (dir_x != 0.0f || dir_z != 0.0f)) {
        float dodge_w = (difficulty == BW_DIFF_HARD) ? 1.15f : 0.78f;
        dir_x += (-dir_z * (float)bot->strafe_dir) * dodge_w;
        dir_z += ( dir_x * (float)bot->strafe_dir) * dodge_w;
    }

    /* 1. Bot-to-bot & human personal-space separation force (anti-clumping) */
    float sep_x = 0.0f, sep_z = 0.0f;
    for (int s = 1; s < BW_MAX_SLOTS; s++) {
        if (s == bot->slot) continue;
        const BwBotSlot* other = &g_bw_match.bots[s];
        if (!other->active || !other->spawned || other->respawn_ticks > 0) continue;
        float ox = bot->x - other->x;
        float oz = bot->z - other->z;
        float od2 = ox * ox + oz * oz;
        if (od2 < 560.0f * 560.0f) {
            float od = sqrtf(od2);
            if (od < 1.0f) {
                float ang = (float)bot->slot * 2.094f;
                sep_x += cosf(ang) * 2.0f;
                sep_z += sinf(ang) * 2.0f;
            } else {
                float weight = (560.0f - od) / 560.0f;
                if (od < 300.0f) weight *= 2.4f;
                sep_x += (ox / od) * weight * 1.6f;
                sep_z += (oz / od) * weight * 1.6f;
            }
        }
    }
    if (g_bw_match.human_pos_valid) {
        float hx = bot->x - g_bw_match.human_x;
        float hz = bot->z - g_bw_match.human_z;
        float hd2 = hx * hx + hz * hz;
        if (hd2 < 340.0f * 340.0f && hd2 > 1.0f) {
            float hd = sqrtf(hd2);
            float w = (340.0f - hd) / 340.0f;
            sep_x += (hx / hd) * w * 1.4f;
            sep_z += (hz / hd) * w * 1.4f;
        }
    }

    /* 1b. Proactive 4-way hazard & steep-cliff repulsion so bots steer smoothly around acid pits & walls */
    if (arena->has_hazard) {
        static const float k_dirs[4][2] = { {1.0f, 0.0f}, {-1.0f, 0.0f}, {0.0f, 1.0f}, {0.0f, -1.0f} };
        for (int k = 0; k < 4; k++) {
            float sx = bot->x + k_dirs[k][0] * 240.0f;
            float sz = bot->z + k_dirs[k][1] * 240.0f;
            float sy = bot->y;
            if (bw_nav_query_ground_y(sx, sz, &sy) && is_hazard_ground(arena, sy)) {
                sep_x -= k_dirs[k][0] * 1.9f;
                sep_z -= k_dirs[k][1] * 1.9f;
            }
        }
    }

    /* No artificial perimeter repulsion – centered MPLAYER1-7 nav-graphs already stay strictly inside walkable bounds,
     * and artificial edge pushes canceled out goal vectors near edge pickups/spawns (verified via NavDbg!). */

    dir_x += sep_x;
    dir_z += sep_z;

    /* If actively committed to a tangential wall-slide around an obstacle, hold that heading cleanly */
    if (bot->wall_slide_timer > 0) {
        bot->wall_slide_timer--;
        dir_x = bot->wall_slide_dx;
        dir_z = bot->wall_slide_dz;
    }

    float dlen = sqrtf(dir_x * dir_x + dir_z * dir_z);
    if (dlen > 0.01f) {
        dir_x /= dlen;
        dir_z /= dlen;

        /* 2. 3-Ray look-ahead feelers via GetGroundHeight (0x0047d760) */
        const float feeler_dist = 280.0f;
        float cx = bot->x + dir_x * feeler_dist;
        float cz = bot->z + dir_z * feeler_dist;
        if (feeler_blocked(bot->x, bot->y, bot->z, cx, cz, arena)) {
            float lx = dir_x * 0.788f - dir_z * 0.616f;
            float lz = dir_x * 0.616f + dir_z * 0.788f;
            float rx = dir_x * 0.788f + dir_z * 0.616f;
            float rz = -dir_x * 0.616f + dir_z * 0.788f;
            int left_blk  = feeler_blocked(bot->x, bot->y, bot->z, bot->x + lx * feeler_dist, bot->z + lz * feeler_dist, arena);
            int right_blk = feeler_blocked(bot->x, bot->y, bot->z, bot->x + rx * feeler_dist, bot->z + rz * feeler_dist, arena);
            if (!left_blk && right_blk) {
                dir_x = lx; dir_z = lz;
            } else if (!right_blk && left_blk) {
                dir_x = rx; dir_z = rz;
            } else if (!left_blk && !right_blk) {
                if (bot->strafe_dir >= 0) { dir_x = lx; dir_z = lz; }
                else                      { dir_x = rx; dir_z = rz; }
            } else {
                /* All 3 forward rays blocked: scan 8 compass angles for the clearest open escape corridor */
                static const float k_ang[8][2] = {
                    { 1.0f, 0.0f}, {-1.0f, 0.0f}, { 0.0f, 1.0f}, { 0.0f,-1.0f},
                    { 0.707f, 0.707f}, {-0.707f, 0.707f}, { 0.707f,-0.707f}, {-0.707f,-0.707f}
                };
                int found_open = 0;
                for (int c = 0; c < 8; c++) {
                    int idx = (c + bot->slot * 2) & 7;
                    if (!feeler_blocked(bot->x, bot->y, bot->z,
                                        bot->x + k_ang[idx][0] * feeler_dist,
                                        bot->z + k_ang[idx][1] * feeler_dist, arena)) {
                        dir_x = k_ang[idx][0];
                        dir_z = k_ang[idx][1];
                        found_open = 1;
                        break;
                    }
                }
                if (!found_open) {
                    float px = -dir_z * (float)bot->strafe_dir;
                    float pz =  dir_x * (float)bot->strafe_dir;
                    dir_x = px; dir_z = pz;
                }
            }
            /* Commit briefly to the chosen clear steer direction so we clear the obstacle corner */
            if (bot->wall_slide_timer <= 0) {
                bot->wall_slide_dx = dir_x;
                bot->wall_slide_dz = dir_z;
                bot->wall_slide_timer = 12;
            }
        }

        float eff_speed = (dist < 220.0f && dlen < 1.2f) ? (speed * 0.65f) : speed;
        if (bot->dodge_timer > 0) eff_speed *= 1.15f;
        float desired_vx = dir_x * eff_speed;
        float desired_vz = dir_z * eff_speed;
        bot->vx += (desired_vx - bot->vx) * 0.28f;
        bot->vz += (desired_vz - bot->vz) * 0.28f;

        /* Smooth damped yaw turning (mirroring SteerEnemyToTarget 0x0047a010) */
        float desired_yaw = atan2f(dir_x, dir_z);
        float dyaw = desired_yaw - bot->yaw;
        while (dyaw >  3.14159265f) dyaw -= 6.28318530f;
        while (dyaw < -3.14159265f) dyaw += 6.28318530f;
        float step_yaw = dyaw * 0.28f;
        if (step_yaw >  0.18f) step_yaw =  0.18f;
        if (step_yaw < -0.18f) step_yaw = -0.18f;
        bot->yaw += step_yaw;
    } else {
        bot->vx *= 0.7f;
        bot->vz *= 0.7f;
    }

    float next_x = bot->x + bot->vx;
    float next_z = bot->z + bot->vz;
    float target_y = bot->y;

    /* True wall-sliding: try full step -> X-only slide -> Z-only slide -> committed tangential slide */
    if (!step_is_walkable(arena, bot->x, bot->y, bot->z, next_x, next_z, &target_y)) {
        if (fabsf(bot->vx) > 2.0f && step_is_walkable(arena, bot->x, bot->y, bot->z, next_x, bot->z, &target_y)) {
            next_z = bot->z;
            bot->vz = 0.0f;
            bot->wall_slide_dx = (bot->vx >= 0.0f) ? 1.0f : -1.0f;
            bot->wall_slide_dz = 0.0f;
            bot->wall_slide_timer = 14;
        } else if (fabsf(bot->vz) > 2.0f && step_is_walkable(arena, bot->x, bot->y, bot->z, bot->x, next_z, &target_y)) {
            next_x = bot->x;
            bot->vx = 0.0f;
            bot->wall_slide_dx = 0.0f;
            bot->wall_slide_dz = (bot->vz >= 0.0f) ? 1.0f : -1.0f;
            bot->wall_slide_timer = 14;
        } else {
            /* Blocked head-on: slide tangentially at full speed and commit for 14 ticks to clear the corner */
            float tdx = -dir_z * (float)bot->strafe_dir;
            float tdz =  dir_x * (float)bot->strafe_dir;
            float tx = tdx * speed;
            float tz = tdz * speed;
            if (step_is_walkable(arena, bot->x, bot->y, bot->z, bot->x + tx, bot->z + tz, &target_y)) {
                next_x = bot->x + tx;
                next_z = bot->z + tz;
                bot->vx = tx;
                bot->vz = tz;
                bot->wall_slide_dx = tdx;
                bot->wall_slide_dz = tdz;
                bot->wall_slide_timer = 14;
            } else if (step_is_walkable(arena, bot->x, bot->y, bot->z, bot->x - tx, bot->z - tz, &target_y)) {
                bot->strafe_dir = -bot->strafe_dir;
                next_x = bot->x - tx;
                next_z = bot->z - tz;
                bot->vx = -tx;
                bot->vz = -tz;
                bot->wall_slide_dx = -tdx;
                bot->wall_slide_dz = -tdz;
                bot->wall_slide_timer = 14;
            } else {
                next_x = bot->x;
                next_z = bot->z;
                bot->vx = -bot->vx * 0.5f;
                bot->vz = -bot->vz * 0.5f;
                bot->wall_slide_timer = 0;
                bw_nav_query_ground_y(bot->x, bot->z, &target_y);
            }
        }
    }

    bot->vy = 0.0f;
    bot->y += (target_y - bot->y) * 0.55f;

    float step_dx = next_x - bot->x;
    float step_dz = next_z - bot->z;
    float moved = sqrtf(step_dx * step_dx + step_dz * step_dz);
    bot->x = next_x;
    bot->z = next_z;
    bot->total_displacement += moved;

    /* Track true net travel from spawn and bounding-box coverage */
    if (bot->x < bot->min_x) bot->min_x = bot->x;
    if (bot->x > bot->max_x) bot->max_x = bot->x;
    if (bot->z < bot->min_z) bot->min_z = bot->z;
    if (bot->z > bot->max_z) bot->max_z = bot->z;
    float net_d = sqrtf((bot->x - bot->spawn_x) * (bot->x - bot->spawn_x) +
                        (bot->z - bot->spawn_z) * (bot->z - bot->spawn_z));
    if (net_d > bot->max_net_from_spawn) bot->max_net_from_spawn = net_d;

    /* True anchor-progress watchdog: detects both zero-movement pinning AND wall oscillation!
     * Trigger immediate escape steer after 1s (<120u net), and record stuck_ticks if still pinned after 2s. */
    bot->anchor_ticks++;
    if (bot->anchor_ticks >= 30) {
        float adx = bot->x - bot->anchor_x;
        float adz = bot->z - bot->anchor_z;
        float net_sec = sqrtf(adx * adx + adz * adz);
        if (net_sec < 120.0f && dist > 140.0f) {
            bot->low_move_ticks += 30;
            if (bot->low_move_ticks >= 60) {
                bot->stuck_ticks += 30;
            }
            bot->strafe_dir = -bot->strafe_dir;
            bot->target_wp = (bot->target_wp + 3 + (int)(nav_rand(rng) % 7)) % BW_ARENA_WAYPOINT_COUNT;
            bot->flank_timer = 0;
            /* Escape toward the nearest connected nav-node's open neighbor */
            int ni = find_nearest_nav_node(arena, bot->x, bot->z);
            if (ni >= 0 && arena->nav_nodes[ni].neighbor_count > 0) {
                int nb_idx = arena->nav_nodes[ni].neighbors[nav_rand(rng) % arena->nav_nodes[ni].neighbor_count];
                if (nb_idx >= 0 && nb_idx < arena->nav_node_count) {
                    float ex = (float)arena->nav_nodes[nb_idx].x - bot->x;
                    float ez = (float)arena->nav_nodes[nb_idx].z - bot->z;
                    float el = sqrtf(ex * ex + ez * ez);
                    if (el > 1.0f) {
                        bot->wall_slide_dx = ex / el;
                        bot->wall_slide_dz = ez / el;
                        bot->wall_slide_timer = 24;
                    }
                }
            }
        } else {
            bot->low_move_ticks = 0;
        }
        bot->anchor_x = bot->x;
        bot->anchor_z = bot->z;
        bot->anchor_ticks = 0;
    }

    if (moved < 3.0f) {
        bot->low_move_ticks++;
        if ((bot->low_move_ticks % 8) == 0) {
            bot->target_wp = (bot->target_wp + 3 + (int)(nav_rand(rng) % 7)) % BW_ARENA_WAYPOINT_COUNT;
            bot->flank_timer = 0;
            bot->strafe_dir = -bot->strafe_dir;
        }
    }

    if (bot->y > (float)arena->safe_y + 1500.0f) {
        bw_mode_record_suicide(&g_bw_match, bot->slot);
        bw_nav_pick_spawn(arena_idx, bot->slot, &bot->x, &bot->y, &bot->z);
        bot->vy = 0.0f;
    }

    bot->last_x = bot->x;
    bot->last_z = bot->z;
}
