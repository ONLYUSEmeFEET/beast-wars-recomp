#include "bots/bw_bots.h"
#include "core/bw_mp_core.h"
#include "net/bw_net.h"
#include <stdio.h>
#include <string.h>

static int s_telemetry_flushed = 0;

void bw_telemetry_reset(void) {
    s_telemetry_flushed = 0;
}

void bw_telemetry_flush(const char* explicit_path) {
    const BwRuntimeConfig* cfg = BwCore_GetConfig();
    const char* out_path = explicit_path;
    if (!out_path || !out_path[0]) {
        if (cfg && cfg->cli_telemetry_out[0]) {
            out_path = cfg->cli_telemetry_out;
        } else {
            return;
        }
    }

    FILE* f = fopen(out_path, "w");
    if (!f) {
        BwCore_Log("[Telemetry] Failed to open '%s' for writing.\n", out_path);
        return;
    }

    const BwBotMatchState* m = &g_bw_match;
    fprintf(f, "{\n");
    fprintf(f, "  \"arena_idx\": %d,\n", m->arena_idx + 1);
    fprintf(f, "  \"mode\": \"ffa\",\n");
    fprintf(f, "  \"difficulty\": %d,\n", m->difficulty);
    fprintf(f, "  \"frag_limit\": %d,\n", m->frag_limit);
    fprintf(f, "  \"num_bots\": %d,\n", m->num_bots);
    fprintf(f, "  \"human_ui_char\": %d,\n", m->human_ui_char);
    fprintf(f, "  \"tick_count\": %u,\n", m->tick_count);
    fprintf(f, "  \"match_over\": %d,\n", m->match_over);
    double avg_pd = (m->pair_samples > 0u) ? (m->sum_pair_dist / (double)m->pair_samples) : 0.0;
    float  min_pd = (m->pair_samples > 0u) ? m->min_pair_dist : 0.0f;
    fprintf(f, "  \"min_pair_dist\": %.1f,\n", min_pd);
    fprintf(f, "  \"avg_pair_dist\": %.1f,\n", avg_pd);
    fprintf(f, "  \"clump_ticks\": %u,\n", m->clump_ticks);
    {
        BwNetTelemetry nt;
        bw_net_get_telemetry(&nt);
        fprintf(f, "  \"net_role\": %d,\n", nt.role);
        fprintf(f, "  \"net_tcp_connected\": %d,\n", nt.tcp_connected);
        fprintf(f, "  \"net_udp_established\": %d,\n", nt.udp_established);
        fprintf(f, "  \"net_rx_48f\": %u,\n", nt.rx_48f);
        fprintf(f, "  \"net_rx_486\": %u,\n", nt.rx_486);
        fprintf(f, "  \"net_tx_486\": %u,\n", nt.tx_486);
        fprintf(f, "  \"net_tx_48a\": %u,\n", nt.tx_48a);
        fprintf(f, "  \"net_rx_48a\": %u,\n", nt.rx_48a);
        fprintf(f, "  \"net_rx_48a_rejected\": %u,\n", nt.rx_48a_rejected);
        int16_t p0_x = *(volatile int16_t*)(0x0050abe0u + 0x0e8u);
        int16_t p0_y = *(volatile int16_t*)(0x0050abe0u + 0x0eau);
        int16_t p0_z = *(volatile int16_t*)(0x0050abe0u + 0x0ecu);
        int16_t p0_hp = *(volatile int16_t*)(0x0050abe0u + 0x168u);
        int16_t p0_frags = *(volatile int16_t*)(0x0050abe0u + 0x634u);
        fprintf(f, "  \"p0_hp\": %d,\n", (int)p0_hp);
        fprintf(f, "  \"p0_frags\": %d,\n", (int)p0_frags);
        fprintf(f, "  \"p0_pos\": [%d, %d, %d],\n", (int)p0_x, (int)p0_y, (int)p0_z);
        fprintf(f, "  \"remote_players\": [\n");
        int rfirst = 1;
        uint32_t mp_cnt = *(volatile uint32_t*)0x004efc60u;
        if (mp_cnt > BW_MAX_SLOTS) mp_cnt = BW_MAX_SLOTS;
        for (uint32_t li = 1; li < mp_cnt; li++) {
            uintptr_t pp = 0x0050abe0u + li * 0x674u;
            int32_t nslot = *(volatile int32_t*)(pp + 0x644u);
            int16_t rx = *(volatile int16_t*)(pp + 0x0e8u);
            int16_t ry = *(volatile int16_t*)(pp + 0x0eau);
            int16_t rz = *(volatile int16_t*)(pp + 0x0ecu);
            int16_t rhp = *(volatile int16_t*)(pp + 0x168u);
            int16_t rfrags = *(volatile int16_t*)(pp + 0x634u);
            uint32_t rf164 = *(volatile uint32_t*)(pp + 0x164u);
            uint32_t rf2fc = *(volatile uint32_t*)(pp + 0x2fcu);
            if (!rfirst) fprintf(f, ",\n");
            rfirst = 0;
            fprintf(f, "    {\"local_idx\": %u, \"net_slot\": %d, \"pos\": [%d, %d, %d], \"hp\": %d, \"frags\": %d, \"f164\": %u, \"f2fc\": %u}",
                    (unsigned)li, (int)nslot, (int)rx, (int)ry, (int)rz, (int)rhp, (int)rfrags,
                    (unsigned)rf164, (unsigned)rf2fc);
        }
        fprintf(f, "\n  ],\n");
    }
    fprintf(f, "  \"bots\": [\n");

    int first = 1;
    for (int s = 1; s < BW_MAX_SLOTS; s++) {
        const BwBotSlot* b = &m->bots[s];
        if (!b->active) continue;
        if (!first) fprintf(f, ",\n");
        first = 0;
        fprintf(f, "    {\n");
        fprintf(f, "      \"slot\": %d,\n", b->slot);
        fprintf(f, "      \"name\": \"%s\",\n", b->name);
        fprintf(f, "      \"ui_char_id\": %d,\n", b->ui_char_id);
        fprintf(f, "      \"internal_char_id\": %u,\n", (unsigned)b->internal_char);
        fprintf(f, "      \"faction\": \"%s\",\n", b->faction == 0 ? "maximal" : "predacon");
        fprintf(f, "      \"spawned\": %d,\n", b->spawned);
        fprintf(f, "      \"pos\": [%.1f, %.1f, %.1f],\n", b->x, b->y, b->z);
        fprintf(f, "      \"in_beast_mode\": %d,\n", b->in_beast_mode);
        fprintf(f, "      \"displacement\": %.2f,\n", b->total_displacement);
        float span_x = b->max_x - b->min_x;
        float span_z = b->max_z - b->min_z;
        float bbox_span = (span_x > span_z) ? span_x : span_z;
        fprintf(f, "      \"max_net_from_spawn\": %.1f,\n", b->max_net_from_spawn);
        fprintf(f, "      \"bbox_span\": %.1f,\n", bbox_span);
        fprintf(f, "      \"init_p0_dist\": %.1f,\n", b->init_p0_dist);
        fprintf(f, "      \"stuck_ticks\": %d,\n", b->stuck_ticks);
        fprintf(f, "      \"shots_fired\": %d,\n", b->shots_fired);
        fprintf(f, "      \"pickups_collected\": %d,\n", b->pickups_collected);
        fprintf(f, "      \"transforms\": %d,\n", b->transforms);
        fprintf(f, "      \"frags\": %d,\n", b->frags);
        fprintf(f, "      \"deaths\": %d,\n", b->deaths);
        fprintf(f, "      \"suicides\": %d\n", b->suicides);
        fprintf(f, "    }");
    }
    fprintf(f, "\n  ]\n");
    fprintf(f, "}\n");
    fclose(f);
    s_telemetry_flushed = 1;
    BwCore_Log("[Telemetry] Flushed bot telemetry to '%s' (ticks=%u, bots=%d)\n",
               out_path, m->tick_count, m->num_bots);
}

void bw_telemetry_write_user_dump(const char* json_path, uint32_t frame_count) {
    if (!json_path || !json_path[0]) return;
    FILE* f = fopen(json_path, "w");
    if (!f) return;

    const BwBotMatchState* m = &g_bw_match;
    int16_t game_state = *(volatile int16_t*)0x00508c8cu;
    uint8_t level_id   = *(volatile uint8_t*)0x004bade5u;
    uint8_t local_char = *(volatile uint8_t*)0x004bade2u;
    int16_t p0_x       = *(volatile int16_t*)(0x0050abe0u + 0x0e8u);
    int16_t p0_y       = *(volatile int16_t*)(0x0050abe0u + 0x0eau);
    int16_t p0_z       = *(volatile int16_t*)(0x0050abe0u + 0x0ecu);
    int16_t p0_hp      = *(volatile int16_t*)(0x0050abe0u + 0x168u);
    uint32_t p0_flags  = *(volatile uint32_t*)(0x0050abe0u + 0x2fcu);
    int16_t p0_frags   = *(volatile int16_t*)(0x0050abe0u + 0x634u);

    /* List currently active DIK keys from 0x005132c0 to diagnose sticky inputs */
    const uint8_t* dik = (const uint8_t*)0x005132c0u;

    fprintf(f, "{\n");
    fprintf(f, "  \"frame_count\": %u,\n", frame_count);
    fprintf(f, "  \"game_state\": %d,\n", (int)game_state);
    fprintf(f, "  \"sp_mode\": %s,\n", m->active ? "false" : "true");
    fprintf(f, "  \"level_id\": %u,\n", (unsigned)level_id);
    fprintf(f, "  \"arena_idx\": %d,\n", m->arena_idx + 1);
    fprintf(f, "  \"mode\": \"%s\",\n", m->active ? "ffa" : "sp");
    fprintf(f, "  \"tick_count\": %u,\n", m->tick_count);
    fprintf(f, "  \"player0\": {\n");
    fprintf(f, "    \"ui_char\": %d, \"internal_char\": %u, \"name\": \"%s\",\n",
            m->human_ui_char, (unsigned)local_char, g_bw_char_names[m->human_ui_char % BW_CHAR_COUNT]);
    fprintf(f, "    \"pos\": [%d, %d, %d], \"pos_valid\": %d,\n", (int)p0_x, (int)p0_y, (int)p0_z, m->active ? m->human_pos_valid : 1);
    fprintf(f, "    \"hp\": %d, \"flags\": \"0x%08X\", \"frags\": %d\n", (int)p0_hp, p0_flags, (int)p0_frags);
    fprintf(f, "  },\n");
    fprintf(f, "  \"active_dik\": [");
    int first_k = 1;
    for (int k = 0; k < 256; k++) {
        if (dik[k] & 0x80u) {
            fprintf(f, "%s\"0x%02X\"", first_k ? "" : ", ", k);
            first_k = 0;
        }
    }
    fprintf(f, "],\n");
    fprintf(f, "  \"bots\": [\n");
    int first_b = 1;
    for (int s = 1; s < BW_MAX_SLOTS; s++) {
        const BwBotSlot* b = &m->bots[s];
        if (!b->active) continue;
        uint32_t local_idx = *(volatile uint32_t*)(0x0050a7b0u + (uint32_t)s * 0x10cu + 4u);
        uint32_t vis_flag = (local_idx < BW_MAX_SLOTS) ? *(volatile uint32_t*)(0x0050abe0u + local_idx * 0x674u + 0x3c8u) : 0xFFFFFFFFu;
        if (!first_b) fprintf(f, ",\n");
        first_b = 0;
        fprintf(f, "    {\"slot\": %d, \"name\": \"%s\", \"char\": \"%s\", \"pos\": [%.1f, %.1f, %.1f], "
                   "\"hp\": %d, \"max_hp\": %d, \"beast\": %d, \"vis_3c8\": %u, \"frags\": %d, \"deaths\": %d}",
                b->slot, b->name, g_bw_char_names[b->ui_char_id % BW_CHAR_COUNT],
                b->x, b->y, b->z, b->hp, b->max_hp, b->in_beast_mode, vis_flag, b->frags, b->deaths);
    }
    fprintf(f, "\n  ]\n}\n");
    fclose(f);
    BwCore_Log("[Dump] User F12 telemetry dump written to '%s'\n", json_path);
}
