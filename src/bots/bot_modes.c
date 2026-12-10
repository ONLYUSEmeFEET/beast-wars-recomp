#include "bots/bw_bots.h"
#include "core/bw_mp_core.h"
#include <stdio.h>
#include <string.h>

static uint32_t mode_rand(uint32_t* state) {
    uint32_t x = *state ? *state : 0xA5A5F00Du;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

int bw_mode_char_faction(int ui_char_id) {
    /* Verified from 0x004b5b88 XAR table: UI 0..4 = Predacons (1), UI 5..9 = Maximals (0) */
    return (ui_char_id < 5) ? 1 : 0;
}

void bw_hud_push_kill_feed(const char* text, int highlight) {
    if (!text || !text[0]) return;
    for (int i = BW_KILL_FEED_COUNT - 1; i > 0; i--) {
        g_bw_hud.kill_feed[i] = g_bw_hud.kill_feed[i - 1];
    }
    snprintf(g_bw_hud.kill_feed[0].text, sizeof(g_bw_hud.kill_feed[0].text), "%s", text);
    g_bw_hud.kill_feed[0].ticks     = 150; /* ~5 seconds */
    g_bw_hud.kill_feed[0].highlight = highlight;
}

void bw_mode_assign_bot_chars(BwBotMatchState* m) {
    if (!m) return;

    m->human_faction = bw_mode_char_faction(m->human_ui_char);

    /* Authentic 1998 Free-For-All per-bot character assignment:
     *   - Custom (0..9): use the exact Transformer selected in Skirmish Hub (duplicates allowed!)
     *   - Random (-1)  : draw randomly from all 10 Transformers (duplicates allowed).
     */
    for (int s = 1; s <= m->num_bots && s < BW_MAX_SLOTS; s++) {
        int custom = m->bot_chars[s - 1];
        int picked = (custom >= 0 && custom < BW_CHAR_COUNT)
            ? custom
            : (int)(mode_rand(&m->rng_state) % (uint32_t)BW_CHAR_COUNT);

        m->bots[s].ui_char_id    = picked;
        m->bots[s].internal_char = g_bw_ui_to_internal_char[picked];
        m->bots[s].faction       = bw_mode_char_faction(picked);
    }
}

static void emit_score_490(int slot, int frags) {
    if (slot < 0 || slot >= BW_MAX_SLOTS) return;
    BwPktScore490 pkt;
    memset(&pkt, 0, sizeof(pkt));
    pkt.hdr.type = 0x0b;
    pkt.hdr.packet_size = (uint16_t)sizeof(pkt);
    pkt.hdr.msg_id = 0x490;
    pkt.hdr.player_slot = (uint8_t)slot;
    pkt.frags = (int16_t)frags;
    bw_bots_inject_packet(&pkt, (uint32_t)sizeof(pkt), 0x1000u + (uint32_t)slot);
}

static void emit_victory_491(int winner_slot) {
    if (winner_slot < 0 || winner_slot >= BW_MAX_SLOTS) return;
    BwPktVictory491 pkt;
    memset(&pkt, 0, sizeof(pkt));
    pkt.hdr.type = 0x0b;
    pkt.hdr.packet_size = (uint16_t)sizeof(pkt);
    pkt.hdr.msg_id = 0x491;
    pkt.hdr.player_slot = (uint8_t)winner_slot;
    bw_bots_inject_packet(&pkt, (uint32_t)sizeof(pkt), 0x1000u + (uint32_t)winner_slot);
}

const char* bw_mode_slot_name(int slot, uint32_t local_slot) {
    if (slot < 0 || slot >= BW_MAX_SLOTS) return "Player";
    if ((uint32_t)slot == local_slot) return "You";
    if (slot >= 1 && g_bw_match.bots[slot].active && g_bw_match.bots[slot].name[0]) {
        return g_bw_match.bots[slot].name;
    }
    if (g_bw_hud.slot_names[slot][0]) {
        return g_bw_hud.slot_names[slot];
    }
    /* Fallback: read live 16-byte retail name from BW.EXE g_PlayerArray[local_idx] + 0x648 */
    uint32_t li = *(volatile uint32_t*)(0x0050a7b0u + (uint32_t)slot * 0x10cu + 4u);
    if (li < BW_MAX_SLOTS) {
        const char* rn = (const char*)(0x0050abe0u + li * 0x674u + 0x648u);
        if (rn[0] >= 0x20 && rn[0] < 0x7f) return rn;
    }
    return "Player";
}

void bw_mode_record_frag(BwBotMatchState* m, int attacker_slot, int victim_slot) {
    if (!m || m->match_over) return;
    if (attacker_slot < 0 || attacker_slot >= BW_MAX_SLOTS) return;
    if (victim_slot < 0 || victim_slot >= BW_MAX_SLOTS) return;

    uint32_t local_slot = *(volatile uint32_t*)0x004b0780u;
    if (local_slot >= BW_MAX_SLOTS) local_slot = 0u;

    if (victim_slot == 0) {
        m->human_deaths++;
    } else if (m->bots[victim_slot].active) {
        m->bots[victim_slot].deaths++;
    }

    int new_frags = 0;
    if (attacker_slot == 0) {
        m->human_frags++;
        new_frags = m->human_frags;
    } else if (m->bots[attacker_slot].active) {
        m->bots[attacker_slot].frags++;
        new_frags = m->bots[attacker_slot].frags;
    } else {
        /* Remote Human Client killed a Host-owned Bot: increment their real BW.EXE frag count
         * (g_PlayerArray[local_idx] + 0x634) instead of an uninitialized bot struct! */
        uint32_t li = *(volatile uint32_t*)(0x0050a7b0u + (uint32_t)attacker_slot * 0x10cu + 4u);
        if (li < BW_MAX_SLOTS) {
            volatile int16_t* fp = (volatile int16_t*)(0x0050abe0u + li * 0x674u + 0x634u);
            new_frags = (int)(*fp) + 1;
            *fp = (int16_t)new_frags;
        } else {
            new_frags = g_bw_hud.slot_frags[attacker_slot] + 1;
        }
        g_bw_hud.slot_frags[attacker_slot] = new_frags;
    }

    /* Push compact 3-line arena kill feed entry with verified non-empty names for all 4 slots */
    {
        const char* att_name = bw_mode_slot_name(attacker_slot, local_slot);
        const char* vic_name = bw_mode_slot_name(victim_slot, local_slot);
        char kbuf[48];
        if (attacker_slot == victim_slot) {
            snprintf(kbuf, sizeof(kbuf), "%s self-destructed", att_name);
        } else {
            snprintf(kbuf, sizeof(kbuf), "%s fragged %s", att_name, vic_name);
        }
        int hl = ((uint32_t)attacker_slot == local_slot) ? 1 : (((uint32_t)victim_slot == local_slot) ? 2 : 0);
        bw_hud_push_kill_feed(kbuf, hl);
    }

    emit_score_490(attacker_slot, new_frags);

    if (new_frags >= m->frag_limit) {
        m->match_over = 1;
        m->winner_slot = attacker_slot;
        /* Immediately sync HUD so the winning frag (e.g. 15/15) is displayed during the 4s victory fanfare! */
        bw_bots_sync_hud_state();
        BwCore_Log("[Bots] Match victory! winner_slot=%d mode=FFA frags=%d\n",
                   attacker_slot, new_frags);
        /* Always inject 0x491 (including attacker_slot == 0) so BW.EXE runs its full 4-second
         * DAT_0050c6a4 = 0x78 victory camera + fade-out (UpdateMatchEndTimer 0x004492b0). */
        emit_victory_491(attacker_slot);
        bw_telemetry_flush(NULL);
    } else {
        bw_bots_sync_hud_state();
    }
}

void bw_mode_record_suicide(BwBotMatchState* m, int slot) {
    if (!m || slot < 0 || slot >= BW_MAX_SLOTS) return;
    if (slot == 0) {
        if (m->human_frags > 0) m->human_frags--;
        m->human_deaths++;
        bw_hud_push_kill_feed("You fell to arena hazard", 2);
    } else {
        m->bots[slot].suicides++;
        if (m->bots[slot].frags > 0) m->bots[slot].frags--;
        m->bots[slot].deaths++;
        char kbuf[48];
        snprintf(kbuf, sizeof(kbuf), "%s fell to hazard", m->bots[slot].name);
        bw_hud_push_kill_feed(kbuf, 0);
    }
    bw_bots_sync_hud_state();
}
