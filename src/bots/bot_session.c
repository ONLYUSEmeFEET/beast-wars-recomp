#include "bots/bw_bots.h"
#include "core/bw_mp_core.h"
#include "net/bw_net.h"
#include "ui/settings_menu.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

/* Verified retail BW.EXE addresses (962,048-byte EN retail binary) */
#define VA_MN_SET_RECV_CB     0x00446440u
#define VA_MN_SET_HWND        0x004465c0u
#define VA_MN_INIT            0x00446720u
#define VA_MN_SHUTDOWN        0x00446820u
#define VA_MN_SEND_ALL_UNREL  0x00446f00u
#define VA_MN_DESTROY_PLAYER  0x00446fb0u
#define VA_MN_CLOSE_SESSION   0x00447830u
#define VA_MN_RECEIVE_POLL    0x00448330u
#define VA_MN_START_TIMER     0x00448560u
#define VA_MN_STOP_TIMER      0x00448610u
#define VA_LANG_SELECT        0x0045e490u /* Language select screen (returns 0 = US English) */
#define VA_MP_MENU_ENTRY      0x00467540u
#define VA_MP_SETUP_FLOW      0x00468630u
#define VA_MP_SEND_FRAGS      0x00474a50u
#define VA_MP_PACKET_RECV     0x00474aa0u
#define VA_MP_RESET_MAP_BUF   0x00475f30u
#define VA_WIN_CURSOR_SHOW    0x0048b300u

/* Verified retail BW.EXE BSS globals */
#define VA_DP_OBJ             0x004b06ecu /* IDirectPlay3* (keep NULL) */
#define VA_MN_PLAYER_LIST     0x004b0710u /* MNGetPlayerList() */
#define VA_MN_LOCAL_SLOT      0x004b075cu /* MNLocalSlot() */
#define VA_MN_IS_HOST         0x004b0768u /* MNIsHost() */
#define VA_MN_IS_ACTIVE       0x004b0770u /* MNIsActive() */
#define VA_MN_COM_INIT        0x004b0774u /* COM init flag (keep 0) */
#define VA_MP_READY_EXPECTED  0x004ef790u /* WORD bitmask of expected ready players */
#define VA_MP_READY_ACTUAL    0x004ef7b8u /* WORD bitmask of actual ready players */
#define VA_MP_MATCH_STARTED   0x004f893cu /* DWORD 1 once 0x004746d0 starts arena */
#define VA_MP_PLAYER_COUNT    0x004efc60u /* Spawned players count */
#define VA_MP_MAP_INDEX       0x004efc68u /* Active MP map index 0..7 */
#define VA_MP_FRAG_LIMIT      0x004f8944u /* WORD frag limit */
#define VA_MP_SLOT_TABLE      0x0050a7b0u /* 4 slots, stride 0x10c */
#define VA_MN_LOCAL_DPID      0x0050c6a8u /* MNLocalDPID() */
#define VA_MAIN_STATE_FN      0x00510a18u /* Main loop state fn ptr */
#define VA_APP_ACTIVE         0x00513524u /* g_app_active (cleared by 0x4675e8 WM_ACTIVATEAPP(0)) */
#define VA_FRONTEND_LOOP      0x00413980u /* Frontend menu loop (after 0x0041c220 init) */
#define VA_TITLE_SCREEN_STATE 0x00413c20u /* Title Screen (TRANSFORMERS + fire) state fn */
#define VA_MAIN_MENU_STATE    0x00415380u /* Main Menu (3 Heads) state fn */
#define VA_WIN_CTX_HWND       0x00524334u /* MRAPIWindow HWND */

typedef void (__cdecl *fn_mp_packet_recv_t)(void* buf, uint32_t size, uint32_t id_from, uint32_t id_to);
typedef void (__cdecl *fn_set_recv_cb_t)(void* cb);
typedef void (__cdecl *fn_set_hwnd_t)(HWND hwnd);
typedef void (__cdecl *fn_void_int_t)(int v);

/* Static local player list for ds:0x4b0710 with valid entries[4] DPID structs (engine_safety R2 Nit) */
typedef struct BwLocalDpEntry {
    uint32_t dpid;
    uint32_t reserved[3];
} BwLocalDpEntry;

typedef struct BwLocalPlayerList {
    uint32_t count;
    void*    entries[BW_MAX_SLOTS];
} BwLocalPlayerList;

static BwLocalDpEntry    s_dp_entries[BW_MAX_SLOTS];
static BwLocalPlayerList s_local_player_list;

BwBotMatchState   g_bw_match;
BwSkirmishHudState g_bw_hud;

static int s_hooks_installed = 0;
static int s_skirmish_auto_triggered = 0;
static int s_overlay_modal = 0;
static DWORD s_modal_release_until_ms = 0;
static BwOverlayPresentFn s_overlay_present_cb = NULL;
static BwOverlayRenderFn  s_overlay_render_cb  = NULL;

/* Lazy-loaded USER32.dll pointers (keeps bw_mp_core.dll static imports strictly KERNEL32 + CRT) */
typedef SHORT (WINAPI *fn_GetAsyncKeyState_t)(int);
typedef BOOL  (WINAPI *fn_PeekMessageA_t)(LPMSG, HWND, UINT, UINT, UINT);
typedef BOOL  (WINAPI *fn_TranslateMessage_t)(const MSG*);
typedef LRESULT (WINAPI *fn_DispatchMessageA_t)(const MSG*);
typedef void  (WINAPI *fn_PostQuitMessage_t)(int);
typedef BOOL  (WINAPI *fn_ClipCursor_t)(const RECT*);
typedef BOOL  (WINAPI *fn_PostMessageA_t)(HWND, UINT, WPARAM, LPARAM);
typedef BOOL  (WINAPI *fn_GetCursorPos_t)(LPPOINT);
typedef BOOL  (WINAPI *fn_ScreenToClient_t)(HWND, LPPOINT);
typedef BOOL  (WINAPI *fn_GetClientRect_t)(HWND, LPRECT);
typedef BOOL  (WINAPI *fn_GetWindowRect_t)(HWND, LPRECT);
typedef BOOL  (WINAPI *fn_SetWindowPos_t)(HWND, HWND, int, int, int, int, UINT);
typedef HMONITOR (WINAPI *fn_MonitorFromWindow_t)(HWND, DWORD);
typedef BOOL  (WINAPI *fn_GetMonitorInfoA_t)(HMONITOR, LPMONITORINFO);
typedef HWND  (WINAPI *fn_WindowFromPoint_t)(POINT);

static fn_GetAsyncKeyState_t p_bot_GetAsyncKeyState = NULL;
static fn_PeekMessageA_t     p_bot_PeekMessageA     = NULL;
static fn_TranslateMessage_t p_bot_TranslateMessage = NULL;
static fn_DispatchMessageA_t p_bot_DispatchMessageA = NULL;
static fn_PostQuitMessage_t  p_bot_PostQuitMessage  = NULL;
static fn_ClipCursor_t       p_bot_ClipCursor       = NULL;
static fn_PostMessageA_t     p_bot_PostMessageA     = NULL;
static fn_GetCursorPos_t     p_bot_GetCursorPos     = NULL;
static fn_ScreenToClient_t   p_bot_ScreenToClient   = NULL;
static fn_GetClientRect_t    p_bot_GetClientRect    = NULL;
static fn_GetWindowRect_t    p_bot_GetWindowRect    = NULL;
static fn_SetWindowPos_t     p_bot_SetWindowPos     = NULL;
static fn_MonitorFromWindow_t p_bot_MonitorFromWindow = NULL;
static fn_GetMonitorInfoA_t  p_bot_GetMonitorInfoA  = NULL;
static fn_WindowFromPoint_t  p_bot_WindowFromPoint  = NULL;

static void ensure_bot_user32(void) {
    if (p_bot_GetAsyncKeyState) return;
    HMODULE u32 = GetModuleHandleA("USER32.dll");
    if (!u32) u32 = LoadLibraryA("USER32.dll");
    if (!u32) return;
    p_bot_GetAsyncKeyState  = (fn_GetAsyncKeyState_t)GetProcAddress(u32, "GetAsyncKeyState");
    p_bot_PeekMessageA      = (fn_PeekMessageA_t)GetProcAddress(u32, "PeekMessageA");
    p_bot_TranslateMessage  = (fn_TranslateMessage_t)GetProcAddress(u32, "TranslateMessage");
    p_bot_DispatchMessageA  = (fn_DispatchMessageA_t)GetProcAddress(u32, "DispatchMessageA");
    p_bot_PostQuitMessage   = (fn_PostQuitMessage_t)GetProcAddress(u32, "PostQuitMessage");
    p_bot_ClipCursor        = (fn_ClipCursor_t)GetProcAddress(u32, "ClipCursor");
    p_bot_PostMessageA      = (fn_PostMessageA_t)GetProcAddress(u32, "PostMessageA");
    p_bot_GetCursorPos      = (fn_GetCursorPos_t)GetProcAddress(u32, "GetCursorPos");
    p_bot_ScreenToClient    = (fn_ScreenToClient_t)GetProcAddress(u32, "ScreenToClient");
    p_bot_GetClientRect     = (fn_GetClientRect_t)GetProcAddress(u32, "GetClientRect");
    p_bot_GetWindowRect     = (fn_GetWindowRect_t)GetProcAddress(u32, "GetWindowRect");
    p_bot_SetWindowPos      = (fn_SetWindowPos_t)GetProcAddress(u32, "SetWindowPos");
    p_bot_MonitorFromWindow = (fn_MonitorFromWindow_t)GetProcAddress(u32, "MonitorFromWindow");
    p_bot_GetMonitorInfoA   = (fn_GetMonitorInfoA_t)GetProcAddress(u32, "GetMonitorInfoA");
    p_bot_WindowFromPoint   = (fn_WindowFromPoint_t)GetProcAddress(u32, "WindowFromPoint");
}

/* Key edge tracking for modal Skirmish Hub */
static int key_pressed_once(int vk, uint8_t* prev_state) {
    int down = (p_bot_GetAsyncKeyState && (p_bot_GetAsyncKeyState(vk) & 0x8000)) ? 1 : 0;
    int fired = (down && !(*prev_state));
    *prev_state = (uint8_t)down;
    return fired;
}

static void scrub_bw_mp_bss(void) {
    *(volatile uint32_t*)VA_DP_OBJ          = 0u;
    *(volatile uint32_t*)VA_MN_COM_INIT     = 0u;
    *(volatile uint32_t*)VA_MN_IS_ACTIVE    = 0u;
    *(volatile uint32_t*)VA_MN_IS_HOST      = 0u;
    *(volatile uint32_t*)VA_MN_PLAYER_LIST  = 0u;
    *(volatile uint32_t*)VA_MN_LOCAL_SLOT   = 0u;
    *(volatile uint32_t*)VA_MN_LOCAL_DPID   = 0x1000u;
    *(volatile uint32_t*)VA_MP_PLAYER_COUNT   = 1u;
    *(volatile uint32_t*)VA_MP_MATCH_STARTED  = 0u;
    *(volatile uint16_t*)VA_MP_READY_EXPECTED = 0u;
    *(volatile uint16_t*)VA_MP_READY_ACTUAL   = 0u;
    *(volatile uint16_t*)0x0050c6a4u          = 0u; /* Match-end timer */
    *(volatile uint8_t*)0x004bb540u           = 0u; /* Transform send throttle */
    *(volatile uint32_t*)0x004bb544u          = 0u; /* Transform ring write cursor */
    *(volatile uint32_t*)0x004bb548u          = 0u; /* Transform ring pending count */
    ((void (__cdecl *)(void))VA_MP_RESET_MAP_BUF)();

    /* Reset DAT_0050a7b0[0..3] cleanly so 0x48f spawns never collide on rematch */
    for (int s = 0; s < BW_MAX_SLOTS; s++) {
        uintptr_t base = VA_MP_SLOT_TABLE + (uint32_t)s * 0x10cu;
        *(volatile int32_t*)(base + 0x000u) = -1; /* char_id */
        *(volatile int32_t*)(base + 0x004u) = 0;  /* player_array_idx */
        *(volatile int32_t*)(base + 0x108u) = 0;  /* is_active */
    }
}

void bw_bots_sync_hud_state(void) {
    g_bw_hud.arena_active   = g_bw_match.active;
    g_bw_hud.match_over     = g_bw_match.match_over;
    g_bw_hud.winner_slot    = g_bw_match.winner_slot;
    g_bw_hud.selected_char  = g_bw_match.human_ui_char;
    g_bw_hud.selected_map   = g_bw_match.arena_idx;
    g_bw_hud.frag_limit     = g_bw_match.frag_limit;
    g_bw_hud.num_bots       = g_bw_match.num_bots;
    g_bw_hud.difficulty     = g_bw_match.difficulty;

    if (bw_net_is_active()) {
        const BwNetLobbyState* lb = bw_net_get_lobby();
        uint32_t local_slot = *(volatile uint32_t*)VA_MN_LOCAL_SLOT;
        for (int s = 0; s < BW_MAX_SLOTS; s++) {
            int active = (lb && (lb->slots[s].kind == BW_SLOT_HUMAN || lb->slots[s].kind == BW_SLOT_BOT)) ? 1 : 0;
            g_bw_hud.slot_active[s] = active;
            if (!active) continue;
            uint8_t ui_ch = lb ? (uint8_t)(lb->slots[s].ui_char_id % BW_CHAR_COUNT) : 0u;
            g_bw_hud.slot_faction[s] = (ui_ch >= 5u) ? 0 : 1;
            uint32_t li = *(volatile uint32_t*)(VA_MP_SLOT_TABLE + (uint32_t)s * 0x10cu + 4u);
            if (li < BW_MAX_SLOTS) {
                uintptr_t p = 0x0050abe0u + li * 0x674u;
                g_bw_hud.slot_frags[s] = (int32_t)*(volatile int16_t*)(p + 0x634u);
            }
            if ((uint32_t)s == local_slot) {
                snprintf(g_bw_hud.slot_names[s], sizeof(g_bw_hud.slot_names[s]), "You (%s)",
                         g_bw_char_names[g_bw_match.human_ui_char % BW_CHAR_COUNT]);
            } else if (lb && lb->slots[s].name[0]) {
                snprintf(g_bw_hud.slot_names[s], sizeof(g_bw_hud.slot_names[s]), "%s", lb->slots[s].name);
            } else {
                snprintf(g_bw_hud.slot_names[s], sizeof(g_bw_hud.slot_names[s]), "%s", g_bw_char_names[ui_ch]);
            }
        }
        return;
    }

    g_bw_hud.slot_active[0]  = g_bw_match.active;
    g_bw_hud.slot_faction[0] = g_bw_match.human_faction;
    g_bw_hud.slot_frags[0]   = g_bw_match.human_frags;
    g_bw_hud.slot_deaths[0]  = g_bw_match.human_deaths;
    snprintf(g_bw_hud.slot_names[0], sizeof(g_bw_hud.slot_names[0]), "You (%s)",
             g_bw_char_names[g_bw_match.human_ui_char % BW_CHAR_COUNT]);

    for (int s = 1; s < BW_MAX_SLOTS; s++) {
        const BwBotSlot* b = &g_bw_match.bots[s];
        g_bw_hud.slot_active[s]  = b->active;
        g_bw_hud.slot_faction[s] = b->faction;
        g_bw_hud.slot_frags[s]   = b->frags;
        g_bw_hud.slot_deaths[s]  = b->deaths;
        snprintf(g_bw_hud.slot_names[s], sizeof(g_bw_hud.slot_names[s]), "%s", b->name);
    }
}

static uint8_t  s_local_48f[32];
static int      s_has_local_48f = 0;
static uint32_t s_last_48f_resend_ms = 0;
static int      s_last_human_spawn_idx = -1;
static int      s_dmg_log_cnt = 0;
static float    s_human_death_x = 0.0f;
static float    s_human_death_z = 0.0f;
static int      s_prematch_armed = 0;

static int16_t update_remote_player_hp_bar(uint8_t net_slot, int16_t damage, int reset_full, int force_zero);

static void inject_validated_packet(const void* buf, uint32_t size, uint32_t id_from, int forward_host_bot) {
    if (!buf || size < sizeof(BwNetHeader)) return;
    uint8_t tmp[128];
    if (size > sizeof(tmp)) return;
    memcpy(tmp, buf, size);
    BwNetHeader* hdr = (BwNetHeader*)tmp;
    if (hdr->type != 0x0bu) return;
    if (hdr->msg_id == 0x48cu) {
        if (hdr->player_slot >= BW_MAX_SLOTS && hdr->player_slot != 0xFFu) return;
    } else {
        if (hdr->player_slot >= BW_MAX_SLOTS) return;
    }
    if (hdr->sender_dpid == 0u) hdr->sender_dpid = id_from;

    /* Strict per-msg_id whitelist across all 21 retail MP opcodes (unknown msg_id rejected) */
    switch (hdr->msg_id) {
        case 0x486:
            if (size < 30u) return;
            if (*(volatile uint32_t*)(VA_MP_SLOT_TABLE + (uint32_t)hdr->player_slot * 0x10cu + 4u) >= BW_MAX_SLOTS) return;
            break;
        case 0x487:
            if (size < 14u) return;
            if (*(volatile uint32_t*)(VA_MP_SLOT_TABLE + (uint32_t)hdr->player_slot * 0x10cu + 4u) >= BW_MAX_SLOTS) return;
            break;
        case 0x488:
            if (size < 54u) return;
            if (*(volatile uint32_t*)(VA_MP_SLOT_TABLE + (uint32_t)hdr->player_slot * 0x10cu + 4u) >= BW_MAX_SLOTS) return;
            break;
        case 0x489:
            if (size < 22u) return;
            if (*(volatile uint32_t*)(VA_MP_SLOT_TABLE + (uint32_t)hdr->player_slot * 0x10cu + 4u) >= BW_MAX_SLOTS) return;
            break;
        case 0x48a:
            if (size < 17u) return;
            if (((const BwPktDamage48a*)tmp)->attacker >= BW_MAX_SLOTS) return;
            break;
        case 0x48b:
            if (size != 100u) return;
            if (*(volatile uint32_t*)(VA_MP_SLOT_TABLE + (uint32_t)hdr->player_slot * 0x10cu + 4u) >= BW_MAX_SLOTS) return;
            break;
        case 0x48c: if (size < 14u) return; break;
        case 0x48e: if (size < 17u) return; break;
        case 0x48f: {
            if (size < 32u) return;
            BwPktSpawn48f* sp = (BwPktSpawn48f*)tmp;
            if (sp->char_id > 10u || sp->char_id == 5u) return;
            sp->name[15] = '\0';
            /* Ignore duplicate 0x48f if this slot is already spawned in g_MPSlotTable */
            if (*(volatile int32_t*)(VA_MP_SLOT_TABLE + (uint32_t)hdr->player_slot * 0x10cu + 0x108u) != 0) {
                return;
            }
            break;
        }
        case 0x490: if (size < 16u) return; break;
        case 0x491: if (size < 14u) return; break;
        case 0x492: if (size < 16u) return; break;
        case 0x493: if (size < 22u) return; break;
        case 0x494: if (size < 16u) return; break;
        case 0x495: if (size < 16u) return; break;
        case 0x496: if (size < 18u) return; break;
        case 0x497: if (size < 14u) return; break;
        case 0x498: if (size < 18u) return; break;
        case 0x499:
            if (size < 14u) return;
            if (*(volatile uint32_t*)(VA_MP_SLOT_TABLE + (uint32_t)hdr->player_slot * 0x10cu + 4u) >= BW_MAX_SLOTS) return;
            break;
        case 0x49a: if (size < 15u) return; break;
        case 0x49b:
            if (size != 55u) return;
            if (*(volatile uint32_t*)(VA_MP_SLOT_TABLE + (uint32_t)hdr->player_slot * 0x10cu + 4u) >= BW_MAX_SLOTS) return;
            break;
        default:
            return; /* Reject unknown/malformed msg_id */
    }

    /* Forward Host-owned AI bot packets to connected remote human Clients */
    if (forward_host_bot && bw_net_get_role() == BW_NET_HOST && id_from >= 0x1001u) {
        uint8_t bslot = (uint8_t)(id_from - 0x1000u);
        if (bslot < BW_MAX_SLOTS && g_bw_match.bots[bslot].active) {
            bw_net_send_game_pkt(tmp, size, bslot);
            /* When a Host-owned Bot damages a remote Human Client, keep Host's enemy HP bar synced too! */
            if (hdr->msg_id == 0x48au && size >= 17u && hdr->player_slot != 0u && hdr->player_slot < BW_MAX_SLOTS &&
                !g_bw_match.bots[hdr->player_slot].active) {
                update_remote_player_hp_bar(hdr->player_slot, ((const BwPktDamage48a*)tmp)->damage, 0, 0);
            }
        }
    }

    uint32_t id_to = *(volatile uint32_t*)VA_MN_LOCAL_DPID;
    if (id_to == 0u) id_to = 0x1000u;
    fn_mp_packet_recv_t recv_fn = (fn_mp_packet_recv_t)VA_MP_PACKET_RECV;
    recv_fn((void*)tmp, size, id_from, id_to);
}

void bw_bots_inject_packet(const void* buf, uint32_t size, uint32_t id_from) {
    inject_validated_packet(buf, size, id_from, 1);
}

static void apply_damage_to_host_bot(int victim_slot, int attacker_slot, int16_t damage, int show_local_hit) {
    if (victim_slot < 1 || victim_slot >= BW_MAX_SLOTS) return;
    BwBotSlot* vic = &g_bw_match.bots[victim_slot];
    if (!vic->active || vic->respawn_ticks > 0 || vic->invuln_ticks > 0) return;

    int16_t p0_hp = *(volatile int16_t*)(0x0050abe0u + 0x168u);
    if (p0_hp > vic->max_hp) vic->max_hp = p0_hp;
    vic->hp -= damage;
    vic->recent_damage_ticks = 30;
    vic->last_attacker_slot  = attacker_slot;
    {
        uint32_t v_local = *(volatile uint32_t*)(VA_MP_SLOT_TABLE + (uint32_t)vic->slot * 0x10cu + 4u);
        if (v_local > 0u && v_local < BW_MAX_SLOTS) {
            uintptr_t vp = 0x0050abe0u + v_local * 0x674u;
            *(volatile uint32_t*)(vp + 0x10u)  |= 0x20u;
            *(volatile uint16_t*)(vp + 0x15eu)  = (uint16_t)(vic->max_hp > 0 ? vic->max_hp : 3600);
            *(volatile int16_t*)(vp + 0x168u)   = (int16_t)(vic->hp > 0 ? vic->hp : 0);
        }
    }
    if (show_local_hit) {
        g_bw_hud.hit_confirm_ticks = 26;
        g_bw_hud.hit_was_kill      = (vic->hp <= 0) ? 1 : 0;
        snprintf(g_bw_hud.hit_target_name, sizeof(g_bw_hud.hit_target_name), "%s", vic->name);
    }
    if (vic->hp <= 0) {
        BwPktExplosion493 p493;
        memset(&p493, 0, sizeof(p493));
        p493.hdr.type = 0x0b;
        p493.hdr.msg_id = 0x493;
        p493.hdr.packet_size = (uint32_t)sizeof(p493);
        p493.hdr.player_slot = (uint8_t)vic->slot;
        p493.pos[0] = (int16_t)vic->x;
        p493.pos[1] = (int16_t)vic->y;
        p493.pos[2] = (int16_t)vic->z;
        bw_bots_inject_packet(&p493, (uint32_t)sizeof(p493), 0x1000u + (uint32_t)vic->slot);
        bw_brain_on_bot_killed(vic);
        bw_mode_record_frag(&g_bw_match, attacker_slot, vic->slot);
        vic->respawn_ticks = 90; /* Unified 3.0-second respawn delay (matching humans) */
    }
}

/* Update BW.EXE's native remote-player HP bar fields (+0x10 bit 5, +0x15e max_hp, +0x168 hp)
 * symmetrically on BOTH Host and Client so enemy health bars work for remote Humans and Bots alike. */
static int16_t update_remote_player_hp_bar(uint8_t net_slot, int16_t damage, int reset_full, int force_zero) {
    if (net_slot >= BW_MAX_SLOTS) return 0;
    uint32_t li = *(volatile uint32_t*)(VA_MP_SLOT_TABLE + (uint32_t)net_slot * 0x10cu + 4u);
    if (li == 0u || li >= BW_MAX_SLOTS) return 0;
    uintptr_t vp = 0x0050abe0u + li * 0x674u;
    uint16_t max_hp = *(volatile uint16_t*)(vp + 0x15eu);
    if (max_hp == 0u) {
        uint32_t cstats = *(volatile uint32_t*)(vp + 0x1d4u);
        if (cstats >= 0x00400000u && cstats < 0x00600000u) {
            max_hp = *(volatile uint16_t*)(cstats + 0xd4u);
        }
        if (max_hp == 0u) {
            int16_t p0_hp = *(volatile int16_t*)(0x0050abe0u + 0x168u);
            max_hp = (p0_hp > 0) ? (uint16_t)p0_hp : 3600u;
        }
        *(volatile uint16_t*)(vp + 0x15eu) = max_hp;
        if (*(volatile int16_t*)(vp + 0x168u) <= 0) {
            *(volatile int16_t*)(vp + 0x168u) = (int16_t)max_hp;
        }
    }
    if (damage > 0) {
        /* Bit 0x20 of player+0x10 triggers BW.EXE's hit-flinch animation (anim 3 in FUN_0044f500);
         * ONLY set it on actual damage, NEVER every frame (setting it every frame froze all animations
         * and blocked UpdatePlayerTransformAnim!). */
        *(volatile uint32_t*)(vp + 0x10u) |= 0x20u;
    }
    int16_t cur_hp = *(volatile int16_t*)(vp + 0x168u);
    if (reset_full) {
        cur_hp = (int16_t)max_hp;
    } else if (force_zero) {
        cur_hp = 0;
    } else if (damage > 0) {
        cur_hp = (int16_t)(cur_hp - damage);
        if (cur_hp < 0) cur_hp = 0;
    }
    *(volatile int16_t*)(vp + 0x168u) = cur_hp;
    return cur_hp;
}

static int32_t compute_net_damage_dir_mask(uint8_t attacker_slot) {
    if (attacker_slot >= BW_MAX_SLOTS) return BW_DMG_DIR_ALL;
    uint32_t ai = *(volatile uint32_t*)(VA_MP_SLOT_TABLE + (uint32_t)attacker_slot * 0x10cu + 4u);
    if (ai == 0u || ai >= BW_MAX_SLOTS) return BW_DMG_DIR_ALL;
    uintptr_t ap = 0x0050abe0u + ai * 0x674u;
    float ax = (float)*(volatile int16_t*)(ap + 0x0e8u);
    float az = (float)*(volatile int16_t*)(ap + 0x0ecu);
    float px = (float)*(volatile int16_t*)(0x0050abe0u + 0x0e8u);
    float pz = (float)*(volatile int16_t*)(0x0050abe0u + 0x0ecu);
    float dx = ax - px;
    float dz = az - pz;
    float len = sqrtf(dx * dx + dz * dz);
    if (len < 1.0f) return BW_DMG_DIR_ALL;
    dx /= len;
    dz /= len;
    const volatile int16_t* m = (const volatile int16_t*)0x0050b194u;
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

static void net_on_game_pkt(const void* pkt, uint32_t size, uint32_t from_slot) {
    if (!g_bw_match.active) return;
    if (from_slot >= BW_MAX_SLOTS) return;
    uint32_t local_slot = *(volatile uint32_t*)VA_MN_LOCAL_SLOT;
    if (from_slot == local_slot) return;
    if (size >= sizeof(BwNetHeader)) {
        const BwNetHeader* h = (const BwNetHeader*)pkt;
        if (h->type == 0x0bu) {
            if (h->msg_id == 0x48au && size >= 17u) {
                const BwPktDamage48a* dmg = (const BwPktDamage48a*)pkt;
                if (s_dmg_log_cnt < 24) {
                    s_dmg_log_cnt++;
                    uint32_t v_li = *(volatile uint32_t*)(VA_MP_SLOT_TABLE + (uint32_t)h->player_slot * 0x10cu + 4u);
                    BwCore_Log("[Net] RX 0x48a from=%u victim=%u(li=%u) atk=%u dmg=%d local=%u hp0=%d wait=%u flags=%08X\n",
                               (unsigned)from_slot, (unsigned)h->player_slot, (unsigned)v_li,
                               (unsigned)dmg->attacker, (int)dmg->damage, (unsigned)local_slot,
                               (int)*(volatile int16_t*)(0x0050abe0u + 0x168u),
                               (unsigned)*(volatile uint32_t*)0x0050a7a0u,
                               (unsigned)*(volatile uint32_t*)0x0050aedcu);
                }
                if (h->player_slot == local_slot) {
                    /* Local player took damage from a remote Human or Bot: directional red screen-edge pulse! */
                    int16_t cur_hp = *(volatile int16_t*)(0x0050abe0u + 0x168u);
                    if (cur_hp > 0 && cur_hp <= dmg->damage &&
                        (*(volatile uint32_t*)0x0050aedcu & 4u) == 0u &&
                        *(volatile uint32_t*)0x0050a7a0u == 0u) {
                        const char* aname = bw_mode_slot_name((int)dmg->attacker, local_slot);
                        char kf[48];
                        snprintf(kf, sizeof(kf), "%s fragged You", aname);
                        bw_hud_push_kill_feed(kf, 2);
                    }
                    g_bw_hud.damage_flash_dir  |= compute_net_damage_dir_mask(dmg->attacker);
                    g_bw_hud.damage_flash_ticks = 16;
                } else if (bw_net_get_role() == BW_NET_HOST &&
                           h->player_slot >= 1 && h->player_slot < BW_MAX_SLOTS &&
                           g_bw_match.bots[h->player_slot].active) {
                    /* On Host, route incoming Client 0x48a damage targeting a Host-owned AI Bot into bot HP/kill logic */
                    apply_damage_to_host_bot((int)h->player_slot, (int)dmg->attacker, dmg->damage, 0);
                } else {
                    update_remote_player_hp_bar(h->player_slot, dmg->damage, 0, 0);
                }
            } else if (h->msg_id == 0x499u && size >= 14u && h->player_slot != local_slot) {
                /* Reset remote player's native enemy HP bar to full on respawn (do NOT zero on 0x493,
                 * because ApplyPlayerDamageOrDeath 0x00450c10 sends a 2nd 0x493 arrival flash AFTER 0x499!) */
                update_remote_player_hp_bar(h->player_slot, 0, 1, 0);
            } else if (h->msg_id == 0x490u && size >= 16u && h->player_slot < BW_MAX_SLOTS) {
                const BwPktScore490* sc = (const BwPktScore490*)pkt;
                int32_t prev_f = g_bw_hud.slot_frags[h->player_slot];
                g_bw_hud.slot_frags[h->player_slot] = (int32_t)sc->frags;
                if (bw_net_get_role() == BW_NET_HOST && h->player_slot >= 1 &&
                    g_bw_match.bots[h->player_slot].active) {
                    g_bw_match.bots[h->player_slot].frags = (int32_t)sc->frags;
                }
                if ((int32_t)sc->frags > prev_f) {
                    const char* sname = bw_mode_slot_name((int)h->player_slot, local_slot);
                    char kf[48];
                    snprintf(kf, sizeof(kf), "%s scored frag #%u", sname, (unsigned)sc->frags);
                    bw_hud_push_kill_feed(kf, (h->player_slot == local_slot) ? 1 : 0);
                }
            }
        }
    }
    inject_validated_packet(pkt, size, 0x1000u + from_slot, 0);
}

/* --- Hooked MN* Functions --- */

static int __cdecl hook_mn_start_timer(void) {
    return 1; /* Stubbed: zero WinMM timeSetEvent threads */
}

static int __cdecl hook_mn_stop_timer(void) {
    return 1;
}

static int __cdecl hook_mn_init(void) {
    *(volatile uint32_t*)VA_DP_OBJ      = 0u;
    *(volatile uint32_t*)VA_MN_COM_INIT = 0u;
    return 1;
}

static int __cdecl hook_mn_send_all_unrel(void* buf, uint32_t size) {
    /* Forward outgoing packets over Dual-Channel Winsock2 when Online/LAN session is active */
    if (!g_bw_match.active || !buf || size < sizeof(BwNetHeader)) return 1;
    uint8_t local_slot = (uint8_t)(*(volatile uint32_t*)VA_MN_LOCAL_SLOT & 3u);
    if (bw_net_is_active()) {
        bw_net_send_game_pkt(buf, size, local_slot);
    }

    const BwNetHeader* hdr = (const BwNetHeader*)buf;
    if (hdr->msg_id == 0x48f && size >= 32u) {
        memcpy(s_local_48f, buf, 32u);
        s_has_local_48f = 1;
    }
    if (hdr->msg_id == 0x486 && size >= 30u && hdr->player_slot == local_slot) {
        const BwPktTransform486* t = (const BwPktTransform486*)buf;
        g_bw_match.human_x = (float)t->pos_x;
        g_bw_match.human_y = (float)t->pos_y;
        g_bw_match.human_z = (float)t->pos_z;
        g_bw_match.human_pos_valid = 1;
    }
    if (hdr->msg_id == 0x48a && size >= 17u) {
        const BwPktDamage48a* dmg = (const BwPktDamage48a*)buf;
        if (s_dmg_log_cnt < 24) {
            s_dmg_log_cnt++;
            BwCore_Log("[Net] TX 0x48a local=%u victim=%u atk=%u dmg=%d\n",
                       (unsigned)local_slot, (unsigned)dmg->hdr.player_slot,
                       (unsigned)dmg->attacker, (int)dmg->damage);
        }
        /* Only intercept damage locally for Host-owned AI Bot slots (never remote Human slots!) */
        if (bw_net_get_role() != BW_NET_CLIENT &&
            dmg->hdr.player_slot >= 1 && dmg->hdr.player_slot < BW_MAX_SLOTS &&
            g_bw_match.bots[dmg->hdr.player_slot].active) {
            apply_damage_to_host_bot((int)dmg->hdr.player_slot, (int)local_slot, dmg->damage, 1);
        } else if (dmg->hdr.player_slot < BW_MAX_SLOTS && dmg->hdr.player_slot != local_slot) {
            /* Symmetric hit confirmation & native top-right enemy HP bar update on BOTH Host and Client! */
            int16_t rem_hp = update_remote_player_hp_bar(dmg->hdr.player_slot, dmg->damage, 0, 0);
            g_bw_hud.hit_confirm_ticks = 26;
            g_bw_hud.hit_was_kill      = (rem_hp <= 0) ? 1 : 0;
            const char* tname = g_bw_hud.slot_names[dmg->hdr.player_slot][0]
                                ? g_bw_hud.slot_names[dmg->hdr.player_slot] : "OPPONENT";
            snprintf(g_bw_hud.hit_target_name, sizeof(g_bw_hud.hit_target_name), "%s", tname);
        }
    }
    if (hdr->msg_id == 0x490 && size >= 16u) {
        /* Intercept BW.EXE's MPBroadcastScore (0x00474990) for Host AI bot frags or local suicide only */
        const BwPktScore490* sc = (const BwPktScore490*)buf;
        if (bw_net_get_role() != BW_NET_CLIENT &&
            sc->hdr.player_slot >= 1 && sc->hdr.player_slot < BW_MAX_SLOTS &&
            g_bw_match.bots[sc->hdr.player_slot].active) {
            bw_mode_record_frag(&g_bw_match, (int)sc->hdr.player_slot, (int)local_slot);
        } else if (sc->hdr.player_slot == local_slot) {
            g_bw_match.human_frags = (int32_t)sc->frags;
            g_bw_match.human_deaths++;
            bw_bots_sync_hud_state();
        }
    }
    return 1;
}

static void cleanup_offline_session(const char* reason) {
    if (g_bw_match.active) {
        BwCore_Log("[Bots] Ending MP session (%s), ticks=%u\n", reason, g_bw_match.tick_count);
        bw_telemetry_flush(NULL);
    }
    if (bw_net_is_active()) {
        bw_net_shutdown();
    }
    g_bw_match.active = 0;
    g_bw_hud.arena_active = 0;
    g_bw_hud.esc_open = 0;
    g_bw_hud.scoreboard_open = 0;
    s_overlay_modal = 0;
    /* Clear DirectPlay/MN active flags safely, but DO NOT clobber g_MPPlayerCount / g_MPSlotTable
     * mid-teardown while BW.EXE is still running DestroyPlayerSlot / MRFreeMem!
     * Full scrub_bw_mp_bss() runs cleanly on next hook_mp_setup_flow(). */
    *(volatile uint32_t*)VA_DP_OBJ         = 0u;
    *(volatile uint32_t*)VA_MN_COM_INIT    = 0u;
    *(volatile uint32_t*)VA_MN_IS_ACTIVE   = 0u;
    *(volatile uint32_t*)VA_MN_IS_HOST     = 0u;
    *(volatile uint32_t*)VA_MN_PLAYER_LIST = 0u;
    /* Reset g_LevelId (0x004bade5) from MPLAYER (44+) back to 0 so returning to Single-Player
     * never lands on unfinished retail dev map 43 (TESTMAP4, NULL collision ptr crash at 0x00431778). */
    *(volatile uint8_t*)0x004bade5u        = 0u;
}

static int __cdecl hook_mn_close_session(void) {
    cleanup_offline_session("MNCloseSession");
    return 1;
}

static int __cdecl hook_mn_destroy_player(uint32_t dpid) {
    (void)dpid;
    cleanup_offline_session("MNDestroyPlayer");
    return 1;
}

static int __cdecl hook_mn_shutdown(void) {
    cleanup_offline_session("MNShutdown");
    return 1;
}

static int __cdecl hook_mn_receive_poll(void) {
    /* Strict Single-Player non-regression gate: no-op unless MP skirmish or net session is active */
    if (!g_bw_match.active && !bw_net_is_active()) return 0;

    static uint32_t s_poll_cnt = 0;
    s_poll_cnt++;

    /* 0. Pump Dual-Channel Winsock2 TCP+UDP + snapshot interpolation; keep g_AppActive = 1 in net play */
    if (bw_net_is_active()) {
        *(volatile uint32_t*)VA_APP_ACTIVE = 1u;
        bw_net_poll();
        /* Avoid retail 50-frame (1.67s) stationary 0x486 throttle (DAT_004bb540) delaying initial MP ready sync */
        if (*(volatile int16_t*)0x00508c8cu == 2 && *(volatile uint32_t*)VA_MP_MATCH_STARTED == 0u &&
            (s_poll_cnt % 5u) == 0u) {
            *(volatile uint8_t*)0x004bb540u = 0u;
        }
    }

    int is_client = (bw_net_get_role() == BW_NET_CLIENT) ? 1 : 0;

    /* 1. Host/Offline: emit bot 0x48f spawn packets during MPWaitForPlayers sync loop */
    if (!is_client) {
        bw_brain_emit_spawn_packets(&g_bw_match);
    }
    /* 1b. Online/LAN: periodically re-send local 0x48f & Host bot 0x48f until match starts so late-entering Clients never miss spawns */
    if (bw_net_is_active() && *(volatile uint32_t*)VA_MP_MATCH_STARTED == 0u) {
        uint32_t now_ms = GetTickCount();
        if (s_last_48f_resend_ms == 0 || (uint32_t)(now_ms - s_last_48f_resend_ms) >= 200u) {
            s_last_48f_resend_ms = now_ms;
            uint8_t lslot = (uint8_t)(*(volatile uint32_t*)VA_MN_LOCAL_SLOT & 3u);
            if (s_has_local_48f) {
                bw_net_send_game_pkt(s_local_48f, 32u, lslot);
            }
            if (!is_client) {
                for (int s = 1; s < BW_MAX_SLOTS; s++) {
                    if (g_bw_match.bots[s].active) {
                        BwPktSpawn48f bp;
                        memset(&bp, 0, sizeof(bp));
                        bp.hdr.type = 0x0b;
                        bp.hdr.msg_id = 0x48f;
                        bp.hdr.packet_size = (uint32_t)sizeof(bp);
                        bp.hdr.sender_dpid = 0x1000u + (uint32_t)s;
                        bp.hdr.player_slot = (uint8_t)s;
                        bp.char_id = g_bw_match.bots[s].internal_char;
                        snprintf(bp.name, sizeof(bp.name), "%s", g_bw_match.bots[s].name);
                        bw_net_send_game_pkt(&bp, (uint32_t)sizeof(bp), (uint8_t)s);
                    }
                }
            }
        }
    }

    /* 2. Mark ONLY active AI bot slots ready in 0x004ef7b8 (remote Humans mark themselves ready via 0x486!) */
    uint16_t expected_ready = *(volatile uint16_t*)VA_MP_READY_EXPECTED;
    if (expected_ready != 0u && !is_client) {
        if (!bw_net_is_active()) {
            *(volatile uint16_t*)VA_MP_READY_ACTUAL = expected_ready;
        } else {
            uint16_t bot_mask = 0u;
            for (int s = 1; s < BW_MAX_SLOTS; s++) {
                if (g_bw_match.bots[s].active) {
                    uint32_t li = *(volatile uint32_t*)(VA_MP_SLOT_TABLE + (uint32_t)s * 0x10cu + 4u);
                    if (li < BW_MAX_SLOTS) bot_mask |= (uint16_t)(1u << li);
                }
            }
            *(volatile uint16_t*)VA_MP_READY_ACTUAL |= (uint16_t)(bot_mask & expected_ready);
        }
    }

    if (s_poll_cnt <= 3u || s_poll_cnt == 30u) {
        BwCore_Log("[Bots] MNReceivePoll #%u: players=%u ready=%04X/%04X started=%u state=%d role=%d\n",
                   s_poll_cnt,
                   *(volatile uint32_t*)VA_MP_PLAYER_COUNT,
                   *(volatile uint16_t*)VA_MP_READY_ACTUAL,
                   expected_ready,
                   *(volatile uint32_t*)VA_MP_MATCH_STARTED,
                   (int)*(volatile int16_t*)0x00508c8cu,
                   (int)bw_net_get_role());
    }

    /* 2b. Immediately enforce opening spawn separation on frame 1 (BEFORE the 3-2-1 countdown!) */
    if (!is_client && g_bw_match.num_bots > 0 && *(volatile int16_t*)0x00508c8cu == 2) {
        bw_brain_enforce_opening_spawn_separation(&g_bw_match);
    }

    /* 3. Advance tactical Bot AI on the main thread at steady 30 Hz (Host/Offline only) */
    if (!is_client && g_bw_match.num_bots > 0 &&
        *(volatile int16_t*)0x00508c8cu == 2 &&
        *(volatile uint32_t*)VA_MP_MATCH_STARTED != 0u &&
        *(volatile uint16_t*)0x0050c6a4u == 0u &&
        g_bw_hud.prematch_ticks <= 0) {
        static DWORD s_last_bot_tick_ms = 0;
        DWORD now = GetTickCount();
        /* 25ms floor avoids beat-frequency frame skipping at ~30 FPS (which caused 15 Hz skidding!) */
        if (s_last_bot_tick_ms == 0 || (now - s_last_bot_tick_ms) >= 25u) {
            s_last_bot_tick_ms = now;
            bw_brain_tick(&g_bw_match);
        }
    }
    return 1;
}

static void launch_second_screen(uint16_t port) {
    const BwRuntimeConfig* cfg = BwCore_GetConfig();
    if (!cfg || !cfg->launcher_path[0]) {
        BwCore_Log("[Net] LAUNCH 2ND SCREEN: launcher_path missing.\n");
        return;
    }
    /* Persist Player 1's latest Display/Audio/Controls/Gameplay options so the 2nd screen mirrors them! */
    if (!cfg->cli_multi_instance && cfg->ini_path[0]) {
        bw_config_save(cfg, cfg->ini_path);
    }

    ensure_bot_user32();
    HWND host_hwnd = *(HWND*)VA_WIN_CTX_HWND;
    int cw = (cfg->width  >= 320) ? cfg->width  : 640;
    int ch = (cfg->height >= 240) ? cfg->height : 480;
    int x2 = 660, y2 = 60;
    const int gap = 12;

    if (host_hwnd && p_bot_GetWindowRect && p_bot_GetClientRect) {
        RECT wr, cr;
        memset(&wr, 0, sizeof(wr));
        memset(&cr, 0, sizeof(cr));
        if (p_bot_GetWindowRect(host_hwnd, &wr) && p_bot_GetClientRect(host_hwnd, &cr)) {
            int cur_cw = cr.right - cr.left;
            int cur_ch = cr.bottom - cr.top;
            if (cur_cw >= 320 && cur_ch >= 240) {
                cw = cur_cw;
                ch = cur_ch;
            }
            int outer_w = wr.right - wr.left;
            int outer_h = wr.bottom - wr.top;
            int frame_w = outer_w - cw;
            int frame_h = outer_h - ch;
            if (frame_w < 0) frame_w = 16;
            if (frame_h < 0) frame_h = 39;

            RECT work = { 0, 0, 1920, 1040 };
            if (p_bot_MonitorFromWindow && p_bot_GetMonitorInfoA) {
                HMONITOR hmon = p_bot_MonitorFromWindow(host_hwnd, MONITOR_DEFAULTTOPRIMARY);
                MONITORINFO mi;
                memset(&mi, 0, sizeof(mi));
                mi.cbSize = sizeof(mi);
                if (p_bot_GetMonitorInfoA(hmon, &mi)) {
                    work = mi.rcWork;
                }
            }
            int work_w = work.right - work.left;
            int work_h = work.bottom - work.top;

            if (wr.right + gap + outer_w <= work.right) {
                /* Room directly to the right of Host */
                x2 = wr.right + gap;
                y2 = wr.top;
            } else if (wr.left - gap - outer_w >= work.left) {
                /* Room directly to the left of Host */
                x2 = wr.left - gap - outer_w;
                y2 = wr.top;
            } else {
                /* Host is centered or wide: tile Host on the left and 2nd screen cleanly on the right! */
                int max_outer_w = (work_w - 3 * gap) / 2;
                if (outer_w > max_outer_w && max_outer_w >= 340) {
                    int new_cw = max_outer_w - frame_w;
                    int new_ch = (cw > 0) ? (int)((int64_t)ch * new_cw / cw) : (new_cw * 3 / 4);
                    if (new_ch + frame_h > work_h - 2 * gap) {
                        new_ch = work_h - 2 * gap - frame_h;
                    }
                    if (new_cw >= 320 && new_ch >= 240) {
                        cw = new_cw;
                        ch = new_ch;
                        outer_w = cw + frame_w;
                        outer_h = ch + frame_h;
                    }
                }
                int x1 = work.left + gap;
                int y1 = work.top + (work_h - outer_h) / 2;
                if (y1 < work.top + gap) y1 = work.top + gap;
                if (p_bot_SetWindowPos) {
                    p_bot_SetWindowPos(host_hwnd, HWND_NOTOPMOST, x1, y1, outer_w, outer_h,
                                       SWP_NOACTIVATE | SWP_SHOWWINDOW);
                }
                /* Lock Host's tiled position/size in live runtime config so mr_create_display()
                 * never re-centers Window 1 on top of Window 2 when entering the 3D arena! */
                BwRuntimeConfig* mcfg = BwCore_GetConfigMut();
                if (mcfg) {
                    mcfg->cli_has_pos  = 1;
                    mcfg->cli_pos_x    = x1;
                    mcfg->cli_pos_y    = y1;
                    mcfg->cli_has_size = 1;
                    mcfg->cli_width    = cw;
                    mcfg->cli_height   = ch;
                }
                x2 = x1 + outer_w + gap;
                y2 = y1;
            }
        }
    }

    char pad_arg[24];
    if (g_bw_hud.net_p2_pad_mode == 1)      snprintf(pad_arg, sizeof(pad_arg), " --pad 0");
    else if (g_bw_hud.net_p2_pad_mode == 2) snprintf(pad_arg, sizeof(pad_arg), " --pad 1");
    else                                    pad_arg[0] = '\0';

    char cmd[1400];
    snprintf(cmd, sizeof(cmd),
             "\"%s\" --game-dir \"%s\" --multi-instance --windowed --pos %d %d --size %d %d --mute-bgm%s --join 127.0.0.1:%u",
             cfg->launcher_path, cfg->game_dir, x2, y2, cw, ch, pad_arg, (unsigned)port);
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    memset(&pi, 0, sizeof(pi));
    si.cb = sizeof(si);
    if (CreateProcessA(cfg->launcher_path, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
        BwCore_Log("[Net] LAUNCH 2ND SCREEN spawned -> 127.0.0.1:%u at (%d,%d) %dx%d%s\n",
                   (unsigned)port, x2, y2, cw, ch, pad_arg);
    } else {
        BwCore_Log("[Net] LAUNCH 2ND SCREEN CreateProcessA failed (%lu)\n", (unsigned long)GetLastError());
    }
}

static void sync_zone_hub_ui(void) {
    const BwNetLobbyState* lb = bw_net_get_lobby();
    g_bw_hud.net_port = bw_net_get_host_port();
    snprintf(g_bw_hud.net_status, sizeof(g_bw_hud.net_status), "%s", bw_net_get_status_text());
    if (bw_net_is_active() && lb) {
        for (int i = 0; i < BW_MAX_SLOTS; i++) {
            g_bw_hud.net_slot_kind[i] = lb->slots[i].kind;
            g_bw_hud.net_slot_ping[i] = lb->slots[i].ping_ms;
            snprintf(g_bw_hud.net_slot_names[i], sizeof(g_bw_hud.net_slot_names[i]), "%s", lb->slots[i].name);
        }
    }
    BwNetLanRoom rooms[4];
    int rc = bw_net_get_lan_rooms(rooms, 4);
    g_bw_hud.lan_room_count = rc;
    for (int i = 0; i < rc; i++) {
        snprintf(g_bw_hud.lan_room_desc[i], sizeof(g_bw_hud.lan_room_desc[i]), "%s (%s:%u %u/%u)",
                 rooms[i].room_name, rooms[i].ip, (unsigned)rooms[i].port,
                 (unsigned)rooms[i].cur_players, (unsigned)rooms[i].max_players);
    }
}

/* Modal OpenGL 3-Tab Multiplayer Hub (Offline Skirmish | Host Game Table | Join Game)
 * start_tab: 0 = Offline Skirmish, 1 = Host Game Table, 2 = Join Game (auto-connected) */
static int run_modal_skirmish_hub(int start_tab) {
    ensure_bot_user32();
    bw_net_set_game_pkt_cb(net_on_game_pkt);

    uint8_t prev_up  = (uint8_t)((p_bot_GetAsyncKeyState && (p_bot_GetAsyncKeyState(VK_UP) & 0x8000)) ? 1 : 0);
    uint8_t prev_dn  = (uint8_t)((p_bot_GetAsyncKeyState && (p_bot_GetAsyncKeyState(VK_DOWN) & 0x8000)) ? 1 : 0);
    uint8_t prev_lt  = (uint8_t)((p_bot_GetAsyncKeyState && (p_bot_GetAsyncKeyState(VK_LEFT) & 0x8000)) ? 1 : 0);
    uint8_t prev_rt  = (uint8_t)((p_bot_GetAsyncKeyState && (p_bot_GetAsyncKeyState(VK_RIGHT) & 0x8000)) ? 1 : 0);
    uint8_t prev_ret = (uint8_t)((p_bot_GetAsyncKeyState && (p_bot_GetAsyncKeyState(VK_RETURN) & 0x8000)) ? 1 : 0);
    uint8_t prev_esc = (uint8_t)((p_bot_GetAsyncKeyState && (p_bot_GetAsyncKeyState(VK_ESCAPE) & 0x8000)) ? 1 : 0);
    uint8_t prev_lmb = (uint8_t)((p_bot_GetAsyncKeyState && (p_bot_GetAsyncKeyState(VK_LBUTTON) & 0x8000)) ? 1 : 0);
    uint8_t prev_q = 0, prev_e = 0, prev_tab = 0;
    uint8_t prev_ip_keys[16];
    memset(prev_ip_keys, 0, sizeof(prev_ip_keys));

    if (!g_bw_hud.net_ip_buf[0]) {
        snprintf(g_bw_hud.net_ip_buf, sizeof(g_bw_hud.net_ip_buf), "127.0.0.1:27960");
    }
    g_bw_hud.hub_open = 1;
    g_bw_hud.hub_tab = (start_tab >= 0 && start_tab <= 2) ? start_tab : 0;
    g_bw_hud.hub_cursor = 0;
    g_bw_hud.net_editing_ip = 0;
    if (g_bw_hud.hub_tab == 2) {
        bw_net_start_lan_browser();
    }
    s_overlay_modal = 1;
    if (p_bot_ClipCursor) p_bot_ClipCursor(NULL);

    /* Seed gamepad edge latch on entry so held A/B from the title screen never misfires on frame 1 */
    bw_input_poll_gamepad_main_thread();
    uint32_t init_pad = bw_input_get_gamepad_ui_mask();
    uint8_t hub_pad_prev[8];
    hub_pad_prev[0] = (uint8_t)((init_pad & BW_PAD_UI_UP)    != 0);
    hub_pad_prev[1] = (uint8_t)((init_pad & BW_PAD_UI_DOWN)  != 0);
    hub_pad_prev[2] = (uint8_t)((init_pad & BW_PAD_UI_LEFT)  != 0);
    hub_pad_prev[3] = (uint8_t)((init_pad & BW_PAD_UI_RIGHT) != 0);
    hub_pad_prev[4] = (uint8_t)((init_pad & BW_PAD_UI_A)     != 0);
    hub_pad_prev[5] = (uint8_t)((init_pad & BW_PAD_UI_TAB_L) != 0);
    hub_pad_prev[6] = (uint8_t)((init_pad & BW_PAD_UI_TAB_R) != 0);
    hub_pad_prev[7] = (uint8_t)((init_pad & BW_PAD_UI_B)     != 0);

    int result = 0; /* 1 = Launch, 0 = Back / Quit */
    int running = 1;

    while (running) {
        MSG msg;
        while (p_bot_PeekMessageA && p_bot_PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT || msg.message == WM_CLOSE) {
                if (msg.message == WM_QUIT && p_bot_PostQuitMessage) p_bot_PostQuitMessage((int)msg.wParam);
                bw_net_shutdown();
                result = 0;
                running = 0;
                break;
            }
            if (p_bot_TranslateMessage) p_bot_TranslateMessage(&msg);
            if (p_bot_DispatchMessageA) p_bot_DispatchMessageA(&msg);
        }
        if (!running) break;

        bw_input_poll_gamepad_main_thread();
        uint32_t hub_pad = bw_input_get_gamepad_ui_mask();
        int pad_up = ((hub_pad & BW_PAD_UI_UP)    != 0); int p_up_e = (pad_up && !hub_pad_prev[0]); hub_pad_prev[0] = (uint8_t)pad_up;
        int pad_dn = ((hub_pad & BW_PAD_UI_DOWN)  != 0); int p_dn_e = (pad_dn && !hub_pad_prev[1]); hub_pad_prev[1] = (uint8_t)pad_dn;
        int pad_lt = ((hub_pad & BW_PAD_UI_LEFT)  != 0); int p_lt_e = (pad_lt && !hub_pad_prev[2]); hub_pad_prev[2] = (uint8_t)pad_lt;
        int pad_rt = ((hub_pad & BW_PAD_UI_RIGHT) != 0); int p_rt_e = (pad_rt && !hub_pad_prev[3]); hub_pad_prev[3] = (uint8_t)pad_rt;
        int pad_a  = ((hub_pad & BW_PAD_UI_A)     != 0); int p_a_e  = (pad_a  && !hub_pad_prev[4]); hub_pad_prev[4] = (uint8_t)pad_a;
        int pad_tl = ((hub_pad & BW_PAD_UI_TAB_L) != 0); int p_tl_e = (pad_tl && !hub_pad_prev[5]); hub_pad_prev[5] = (uint8_t)pad_tl;
        int pad_tr = ((hub_pad & BW_PAD_UI_TAB_R) != 0); int p_tr_e = (pad_tr && !hub_pad_prev[6]); hub_pad_prev[6] = (uint8_t)pad_tr;
        int pad_b  = ((hub_pad & BW_PAD_UI_B)     != 0); int p_b_e  = (pad_b  && !hub_pad_prev[7]); hub_pad_prev[7] = (uint8_t)pad_b;

        bw_net_poll();
        sync_zone_hub_ui();

        /* If Client received LOBBY_START from Host, immediately launch match! */
        if (bw_net_get_role() == BW_NET_CLIENT && bw_net_match_started()) {
            result = 1;
            break;
        }

        /* Tab switching (Q/E/Tab, disabled while editing Direct IP field for OSK safety) */
        if (!g_bw_hud.net_editing_ip) {
            int tab_delta = 0;
            if (key_pressed_once('Q', &prev_q) || p_tl_e) tab_delta = -1;
            if (key_pressed_once('E', &prev_e) || key_pressed_once(VK_TAB, &prev_tab) || p_tr_e) tab_delta = 1;
            if (tab_delta != 0) {
                int new_tab = (g_bw_hud.hub_tab + 3 + tab_delta) % 3;
                if (new_tab != g_bw_hud.hub_tab) {
                    if (bw_net_is_active()) bw_net_shutdown();
                    bw_net_stop_lan_browser();
                    g_bw_hud.hub_tab = new_tab;
                    g_bw_hud.hub_cursor = 0;
                    if (new_tab == 1) {
                        BwNetLobbyState init;
                        memset(&init, 0, sizeof(init));
                        init.arena_idx  = (uint8_t)g_bw_hud.selected_map;
                        init.frag_limit = (uint8_t)g_bw_hud.frag_limit;
                        init.difficulty = (uint8_t)g_bw_hud.difficulty;
                        init.slots[0].kind = BW_SLOT_HUMAN;
                        init.slots[0].ui_char_id = (uint8_t)g_bw_hud.selected_char;
                        init.slots[0].ready = 1;
                        snprintf(init.slots[0].name, 16, "%s", g_bw_char_names[g_bw_hud.selected_char % BW_CHAR_COUNT]);
                        init.slots[1].kind = BW_SLOT_OPEN; snprintf(init.slots[1].name, 16, "OPEN");
                        init.slots[2].kind = BW_SLOT_BOT;  snprintf(init.slots[2].name, 16, "AI BOT");
                        init.slots[3].kind = BW_SLOT_OPEN; snprintf(init.slots[3].name, 16, "OPEN");
                        bw_net_start_host((uint16_t)BW_NET_DEFAULT_PORT, &init);
                    } else if (new_tab == 2) {
                        bw_net_start_lan_browser();
                    }
                }
            }
        } else {
            /* OSK-safe GetAsyncKeyState IP:Port editor (0-9, '.', ':', Backspace, Enter/Esc) */
            static const int k_ip_vks[13] = {
                '0','1','2','3','4','5','6','7','8','9', VK_OEM_PERIOD, VK_OEM_1, VK_BACK
            };
            static const char k_ip_ch[12] = { '0','1','2','3','4','5','6','7','8','9', '.', ':' };
            for (int k = 0; k < 13; k++) {
                if (key_pressed_once(k_ip_vks[k], &prev_ip_keys[k])) {
                    size_t len = strlen(g_bw_hud.net_ip_buf);
                    if (k == 12) {
                        if (len > 0) g_bw_hud.net_ip_buf[len - 1] = '\0';
                    } else if (len + 1 < sizeof(g_bw_hud.net_ip_buf)) {
                        g_bw_hud.net_ip_buf[len] = k_ip_ch[k];
                        g_bw_hud.net_ip_buf[len + 1] = '\0';
                    }
                }
            }
            if (key_pressed_once(VK_RETURN, &prev_ret) || key_pressed_once(VK_ESCAPE, &prev_esc)) {
                g_bw_hud.net_editing_ip = 0;
            }
            if (s_overlay_present_cb) s_overlay_present_cb();
            Sleep(16);
            continue;
        }

        int max_rows = (g_bw_hud.hub_tab == 0) ? 10 : ((g_bw_hud.hub_tab == 1) ? 10 : 8);
        if (key_pressed_once(VK_UP, &prev_up)   || p_up_e) g_bw_hud.hub_cursor = (g_bw_hud.hub_cursor + max_rows - 1) % max_rows;
        if (key_pressed_once(VK_DOWN, &prev_dn) || p_dn_e) g_bw_hud.hub_cursor = (g_bw_hud.hub_cursor + 1) % max_rows;

        int delta = 0;
        if (key_pressed_once(VK_LEFT, &prev_lt)  || p_lt_e) delta = -1;
        if (key_pressed_once(VK_RIGHT, &prev_rt) || p_rt_e) delta = 1;
        int activated = key_pressed_once(VK_RETURN, &prev_ret) || p_a_e;

        /* Mouse hover & click with WindowFromPoint(pt) == hwnd guard (OSK.exe safe!) */
        int mouse_clicked = key_pressed_once(VK_LBUTTON, &prev_lmb);
        g_bw_hud.hub_mouse_valid = 0;
        HWND hwnd = *(HWND*)VA_WIN_CTX_HWND;
        if (hwnd && p_bot_GetCursorPos && p_bot_ScreenToClient && p_bot_GetClientRect) {
            POINT scr_pt;
            RECT rc;
            if (p_bot_GetCursorPos(&scr_pt)) {
                int over_game = (!p_bot_WindowFromPoint || p_bot_WindowFromPoint(scr_pt) == hwnd) ? 1 : 0;
                POINT pt = scr_pt;
                if (over_game && p_bot_ScreenToClient(hwnd, &pt) && p_bot_GetClientRect(hwnd, &rc)) {
                    int cw = rc.right - rc.left;
                    int ch = rc.bottom - rc.top;
                    if (cw > 0 && ch > 0) {
                        float lx = (float)pt.x * 640.0f / (float)cw;
                        float ly = (float)pt.y * 480.0f / (float)ch;
                        if (lx >= 0.0f && lx <= 640.0f && ly >= 0.0f && ly <= 480.0f) {
                            g_bw_hud.hub_mouse_x = lx;
                            g_bw_hud.hub_mouse_y = ly;
                            g_bw_hud.hub_mouse_valid = 1;
                        }
                        /* Top 3 Hub Tab Pills: Y=[48..70] */
                        if (mouse_clicked && ly >= 46.0f && ly <= 72.0f && lx >= 80.0f && lx <= 560.0f) {
                            int clicked_tab = (lx < 240.0f) ? 0 : (lx < 400.0f ? 1 : 2);
                            if (clicked_tab != g_bw_hud.hub_tab) {
                                if (bw_net_is_active()) bw_net_shutdown();
                                bw_net_stop_lan_browser();
                                g_bw_hud.hub_tab = clicked_tab;
                                g_bw_hud.hub_cursor = 0;
                                if (clicked_tab == 1) {
                                    BwNetLobbyState init;
                                    memset(&init, 0, sizeof(init));
                                    init.arena_idx  = (uint8_t)g_bw_hud.selected_map;
                                    init.frag_limit = (uint8_t)g_bw_hud.frag_limit;
                                    init.difficulty = (uint8_t)g_bw_hud.difficulty;
                                    init.slots[0].kind = BW_SLOT_HUMAN;
                                    init.slots[0].ui_char_id = (uint8_t)g_bw_hud.selected_char;
                                    init.slots[0].ready = 1;
                                    snprintf(init.slots[0].name, 16, "%s", g_bw_char_names[g_bw_hud.selected_char % BW_CHAR_COUNT]);
                                    init.slots[1].kind = BW_SLOT_OPEN; snprintf(init.slots[1].name, 16, "OPEN");
                                    init.slots[2].kind = BW_SLOT_BOT;  snprintf(init.slots[2].name, 16, "AI BOT");
                                    init.slots[3].kind = BW_SLOT_OPEN; snprintf(init.slots[3].name, 16, "OPEN");
                                    bw_net_start_host((uint16_t)BW_NET_DEFAULT_PORT, &init);
                                } else if (clicked_tab == 2) {
                                    bw_net_start_lan_browser();
                                }
                            }
                        } else if (lx >= 80.0f && lx <= 560.0f) {
                            for (int row = 0; row < max_rows; row++) {
                                float ry = 82.0f + row * 33.0f;
                                if (ly >= ry && ly <= ry + 26.0f) {
                                    g_bw_hud.hub_cursor = row;
                                    if (mouse_clicked) {
                                        if (g_bw_hud.hub_tab == 0 && row < 8) delta = (lx < 320.0f) ? -1 : 1;
                                        else if (g_bw_hud.hub_tab == 1 && row < 7) delta = (lx < 320.0f) ? -1 : 1;
                                        else activated = 1;
                                    }
                                    break;
                                }
                            }
                        }
                    }
                }
            }
        }

        if (key_pressed_once(VK_ESCAPE, &prev_esc) || p_b_e) {
            if (bw_net_is_active()) bw_net_shutdown();
            bw_net_stop_lan_browser();
            result = 0;
            running = 0;
            break;
        }

        if (g_bw_hud.hub_tab == 0) {
            /* Tab 0: Offline Skirmish */
            if (delta != 0) {
                switch (g_bw_hud.hub_cursor) {
                    case 0: g_bw_hud.selected_char = (g_bw_hud.selected_char + BW_CHAR_COUNT + delta) % BW_CHAR_COUNT; break;
                    case 1: g_bw_hud.selected_map  = (g_bw_hud.selected_map + BW_ARENA_COUNT + delta) % BW_ARENA_COUNT; break;
                    case 2:
                        g_bw_hud.frag_limit += delta * 5;
                        if (g_bw_hud.frag_limit < 5) g_bw_hud.frag_limit = 5;
                        if (g_bw_hud.frag_limit > 50) g_bw_hud.frag_limit = 50;
                        break;
                    case 3:
                        g_bw_hud.num_bots += delta;
                        if (g_bw_hud.num_bots < 1) g_bw_hud.num_bots = 3;
                        if (g_bw_hud.num_bots > 3) g_bw_hud.num_bots = 1;
                        break;
                    case 4: case 5: case 6: {
                        int bi = g_bw_hud.hub_cursor - 4;
                        if (bi + 1 <= g_bw_hud.num_bots) {
                            int v = g_bw_hud.bot_chars[bi] + 1;
                            v = (v + (BW_CHAR_COUNT + 1) + delta) % (BW_CHAR_COUNT + 1);
                            g_bw_hud.bot_chars[bi] = v - 1;
                        }
                        break;
                    }
                    case 7: g_bw_hud.difficulty = (g_bw_hud.difficulty + 3 + delta) % 3; break;
                    default: break;
                }
            }
            if (activated) {
                if (g_bw_hud.hub_cursor == 9) { result = 0; running = 0; }
                else if (g_bw_hud.hub_cursor <= 8) { result = 1; running = 0; }
            }
        } else if (g_bw_hud.hub_tab == 1) {
            /* Tab 1: Host Game Table (0:Char, 1:Map, 2:Frags, 3..5:Slot1..3, 6:2nd Screen Input, 7:Launch 2nd Screen, 8:Start Match, 9:Back) */
            const BwNetLobbyState* cur = bw_net_get_lobby();
            BwNetLobbyState upd = cur ? *cur : (BwNetLobbyState){0};
            int dirty = 0;
            if (delta != 0) {
                if (g_bw_hud.hub_cursor == 0) {
                    g_bw_hud.selected_char = (g_bw_hud.selected_char + BW_CHAR_COUNT + delta) % BW_CHAR_COUNT;
                    upd.slots[0].ui_char_id = (uint8_t)g_bw_hud.selected_char;
                    snprintf(upd.slots[0].name, 16, "%s", g_bw_char_names[g_bw_hud.selected_char % BW_CHAR_COUNT]);
                    dirty = 1;
                } else if (g_bw_hud.hub_cursor == 1) {
                    g_bw_hud.selected_map = (g_bw_hud.selected_map + BW_ARENA_COUNT + delta) % BW_ARENA_COUNT;
                    upd.arena_idx = (uint8_t)g_bw_hud.selected_map;
                    dirty = 1;
                } else if (g_bw_hud.hub_cursor == 2) {
                    g_bw_hud.frag_limit += delta * 5;
                    if (g_bw_hud.frag_limit < 5) g_bw_hud.frag_limit = 5;
                    if (g_bw_hud.frag_limit > 50) g_bw_hud.frag_limit = 50;
                    upd.frag_limit = (uint8_t)g_bw_hud.frag_limit;
                    dirty = 1;
                } else if (g_bw_hud.hub_cursor >= 3 && g_bw_hud.hub_cursor <= 5) {
                    int s = g_bw_hud.hub_cursor - 2; /* slot 1..3 */
                    if (upd.slots[s].kind != BW_SLOT_HUMAN) {
                        /* Cycle OPEN -> BOT -> CLOSED */
                        int next_k = (upd.slots[s].kind == BW_SLOT_OPEN) ? BW_SLOT_BOT
                                   : ((upd.slots[s].kind == BW_SLOT_BOT) ? BW_SLOT_CLOSED : BW_SLOT_OPEN);
                        upd.slots[s].kind = (uint8_t)next_k;
                        snprintf(upd.slots[s].name, 16, "%s",
                                 next_k == BW_SLOT_BOT ? "AI BOT" : (next_k == BW_SLOT_OPEN ? "OPEN" : "CLOSED"));
                        dirty = 1;
                    }
                } else if (g_bw_hud.hub_cursor == 6) {
                    g_bw_hud.net_p2_pad_mode = (g_bw_hud.net_p2_pad_mode + 3 + delta) % 3;
                }
            }
            if (dirty) bw_net_host_update_lobby(&upd);
            if (activated) {
                if (g_bw_hud.hub_cursor == 6) {
                    g_bw_hud.net_p2_pad_mode = (g_bw_hud.net_p2_pad_mode + 1) % 3;
                } else if (g_bw_hud.hub_cursor == 7) {
                    launch_second_screen(bw_net_get_host_port());
                } else if (g_bw_hud.hub_cursor == 8) {
                    bw_net_host_start_match();
                    result = 1;
                    running = 0;
                } else if (g_bw_hud.hub_cursor == 9) {
                    bw_net_shutdown();
                    result = 0;
                    running = 0;
                }
            }
        } else {
            /* Tab 2: Join Game (0:Char, 1:Direct IP:Port, 2:Connect, 3..6:LAN Rooms 0..3, 7:Back) */
            if (delta != 0 && g_bw_hud.hub_cursor == 0) {
                g_bw_hud.selected_char = (g_bw_hud.selected_char + BW_CHAR_COUNT + delta) % BW_CHAR_COUNT;
                bw_net_client_send_ready((uint8_t)g_bw_hud.selected_char, 1);
            }
            if (activated) {
                if (g_bw_hud.hub_cursor == 1) {
                    g_bw_hud.net_editing_ip = 1;
                } else if (g_bw_hud.hub_cursor == 2) {
                    char ip[48];
                    uint16_t port = (uint16_t)BW_NET_DEFAULT_PORT;
                    const char* colon = strchr(g_bw_hud.net_ip_buf, ':');
                    if (colon) {
                        size_t l = (size_t)(colon - g_bw_hud.net_ip_buf);
                        if (l >= sizeof(ip)) l = sizeof(ip) - 1;
                        memcpy(ip, g_bw_hud.net_ip_buf, l); ip[l] = '\0';
                        port = (uint16_t)atoi(colon + 1);
                    } else {
                        snprintf(ip, sizeof(ip), "%s", g_bw_hud.net_ip_buf);
                    }
                    bw_net_start_client(ip, port, (uint8_t)g_bw_hud.selected_char,
                                        g_bw_char_names[g_bw_hud.selected_char % BW_CHAR_COUNT]);
                } else if (g_bw_hud.hub_cursor >= 3 && g_bw_hud.hub_cursor <= 6) {
                    BwNetLanRoom rooms[4];
                    int rc = bw_net_get_lan_rooms(rooms, 4);
                    int idx = g_bw_hud.hub_cursor - 3;
                    if (idx < rc) {
                        snprintf(g_bw_hud.net_ip_buf, sizeof(g_bw_hud.net_ip_buf), "%s:%u",
                                 rooms[idx].ip, (unsigned)rooms[idx].port);
                        bw_net_start_client(rooms[idx].ip, rooms[idx].port, (uint8_t)g_bw_hud.selected_char,
                                            g_bw_char_names[g_bw_hud.selected_char % BW_CHAR_COUNT]);
                    }
                } else if (g_bw_hud.hub_cursor == 7) {
                    bw_net_shutdown();
                    bw_net_stop_lan_browser();
                    result = 0;
                    running = 0;
                }
            }
        }

        if (s_overlay_present_cb) s_overlay_present_cb();
        Sleep(16);
    }

    bw_net_stop_lan_browser();
    g_bw_hud.hub_open = 0;
    g_bw_hud.net_editing_ip = 0;
    s_overlay_modal = 0;
    return result;
}

static int __cdecl hook_mp_setup_flow(int* out_char_id) {
    BwCore_Log("[Bots] hook_mp_setup_flow ENTER out_char_id=%p\n", (void*)out_char_id);
    const BwRuntimeConfig* cfg = BwCore_GetConfig();
    bw_net_set_game_pkt_cb(net_on_game_pkt);

    /* CLI --host [port] or --join <ip[:port]> headless loopback handshake */
    if (cfg && cfg->cli_net_host) {
        ensure_bot_user32();
        g_bw_hud.selected_char = cfg->cli_char;
        g_bw_hud.selected_map  = cfg->cli_map - 1;
        g_bw_hud.frag_limit    = cfg->cli_frags;
        g_bw_hud.difficulty    = cfg->cli_diff;
        g_bw_hud.num_bots      = cfg->cli_bots;
        BwNetLobbyState init;
        memset(&init, 0, sizeof(init));
        init.arena_idx  = (uint8_t)g_bw_hud.selected_map;
        init.frag_limit = (uint8_t)g_bw_hud.frag_limit;
        init.difficulty = (uint8_t)g_bw_hud.difficulty;
        init.slots[0].kind = BW_SLOT_HUMAN;
        init.slots[0].ui_char_id = (uint8_t)g_bw_hud.selected_char;
        init.slots[0].ready = 1;
        snprintf(init.slots[0].name, 16, "Host");
        init.slots[1].kind = BW_SLOT_OPEN; snprintf(init.slots[1].name, 16, "OPEN");
        init.slots[2].kind = (cfg->cli_bots >= 1) ? BW_SLOT_BOT : BW_SLOT_CLOSED;
        snprintf(init.slots[2].name, 16, cfg->cli_bots >= 1 ? "AI BOT" : "CLOSED");
        init.slots[3].kind = (cfg->cli_bots >= 2) ? BW_SLOT_BOT : BW_SLOT_CLOSED;
        snprintf(init.slots[3].name, 16, cfg->cli_bots >= 2 ? "AI BOT" : "CLOSED");
        if (!bw_net_start_host((uint16_t)cfg->cli_net_port, &init)) return 0;

        DWORD t0 = GetTickCount();
        while ((uint32_t)(GetTickCount() - t0) < 12000u) {
            MSG msg;
            while (p_bot_PeekMessageA && p_bot_PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
                if (p_bot_TranslateMessage) p_bot_TranslateMessage(&msg);
                if (p_bot_DispatchMessageA) p_bot_DispatchMessageA(&msg);
            }
            bw_net_poll();
            if (bw_net_is_connected()) {
                /* Wait briefly (300ms) for client's UDP_HELLO handshake before starting */
                DWORD t_udp = GetTickCount();
                while ((uint32_t)(GetTickCount() - t_udp) < 350u) {
                    bw_net_poll();
                    Sleep(15);
                }
                break;
            }
            Sleep(16);
        }
        bw_net_host_start_match();
    } else if (cfg && cfg->cli_net_join) {
        ensure_bot_user32();
        g_bw_hud.selected_char = cfg->cli_char;
        snprintf(g_bw_hud.net_ip_buf, sizeof(g_bw_hud.net_ip_buf), "%s:%d", cfg->cli_net_ip, cfg->cli_net_port);
        bw_net_start_client(cfg->cli_net_ip, (uint16_t)cfg->cli_net_port,
                            (uint8_t)cfg->cli_char,
                            g_bw_char_names[cfg->cli_char % BW_CHAR_COUNT]);
        if (cfg->cli_verify_frames > 0) {
            /* Automated QA loopback: bounded 15s headless wait */
            DWORD t0 = GetTickCount();
            while (!bw_net_match_started() && (uint32_t)(GetTickCount() - t0) < 15000u) {
                MSG msg;
                while (p_bot_PeekMessageA && p_bot_PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
                    if (p_bot_TranslateMessage) p_bot_TranslateMessage(&msg);
                    if (p_bot_DispatchMessageA) p_bot_DispatchMessageA(&msg);
                }
                bw_net_poll();
                Sleep(16);
            }
            if (!bw_net_match_started()) {
                BwCore_Log("[Net] CLI --join timed out waiting for Host LOBBY_START.\n");
                bw_net_shutdown();
                return 0;
            }
        } else {
            /* Interactive LAUNCH 2ND SCREEN: show live Join Game lobby with zero 15s timeout!
             * Player 2 can pick their Transformer while connected and auto-launches when Host starts. */
            if (!run_modal_skirmish_hub(2)) {
                BwCore_Log("[Net] 2nd Screen Join Lobby cancelled.\n");
                cleanup_offline_session("JoinBack");
                *(volatile uint32_t*)VA_APP_ACTIVE = 1u;
                return 0;
            }
        }
    } else if (cfg && cfg->cli_skirmish) {
        g_bw_hud.selected_char = cfg->cli_char;
        g_bw_hud.selected_map  = cfg->cli_map - 1;
        g_bw_hud.frag_limit    = cfg->cli_frags;
        g_bw_hud.num_bots      = cfg->cli_bots;
        g_bw_hud.difficulty    = cfg->cli_diff;
        g_bw_hud.bot_chars[0]  = -1;
        g_bw_hud.bot_chars[1]  = -1;
        g_bw_hud.bot_chars[2]  = -1;
    } else {
        if (g_bw_hud.frag_limit < 5) {
            g_bw_hud.frag_limit = 15;
            g_bw_hud.selected_char = 5; /* Default Optimus Primal */
            g_bw_hud.bot_chars[0] = -1; /* RANDOM */
            g_bw_hud.bot_chars[1] = -1;
            g_bw_hud.bot_chars[2] = -1;
            if (cfg) {
                g_bw_hud.num_bots   = cfg->default_bot_count;
                g_bw_hud.difficulty = cfg->default_bot_diff;
            }
        }
        if (g_bw_hud.num_bots < 1 || g_bw_hud.num_bots > 3) {
            g_bw_hud.num_bots = (cfg && cfg->default_bot_count >= 1 && cfg->default_bot_count <= 3)
                                ? cfg->default_bot_count : 3;
        }
        if (g_bw_hud.difficulty < 0 || g_bw_hud.difficulty > 2) {
            g_bw_hud.difficulty = (cfg && cfg->default_bot_diff >= 0 && cfg->default_bot_diff <= 2)
                                  ? cfg->default_bot_diff : BW_DIFF_NORMAL;
        }
        if (!run_modal_skirmish_hub(0)) {
            BwCore_Log("[Bots] Multiplayer Hub cancelled -> returning to Title Screen.\n");
            cleanup_offline_session("HubBack");
            *(volatile uint32_t*)VA_APP_ACTIVE = 1u;
            return 0;
        }
    }

    /* Scrub previous match state and configure Offline / Host / Client session */
    *(volatile int16_t*)0x004b1a08u = 100; /* Suppress spawn-frame 2D footstep burst in InitPlayerSlot */
    s_has_local_48f = 0;
    s_last_48f_resend_ms = 0;
    s_last_human_spawn_idx = -1;
    s_dmg_log_cnt = 0;
    s_prematch_armed = 0;
    g_bw_hud.prematch_ticks = 0;
    g_bw_hud.human_respawn_ticks = 0;
    g_bw_hud.human_spawn_prot_ticks = 0;
    memset(&g_bw_match, 0, sizeof(g_bw_match));
    memset(g_bw_hud.kill_feed, 0, sizeof(g_bw_hud.kill_feed));
    g_bw_hud.locked_target_name[0] = '\0';
    g_bw_hud.damage_flash_ticks    = 0;
    g_bw_hud.damage_flash_dir      = 0;
    g_bw_hud.hit_confirm_ticks     = 0;

    BwNetRole role = bw_net_get_role();
    const BwNetLobbyState* lb = bw_net_get_lobby();
    uint32_t local_slot = 0u;
    uint32_t total_players = 1u;

    if (role == BW_NET_CLIENT && lb) {
        local_slot = lb->local_slot;
        if (local_slot < 1u || local_slot >= BW_MAX_SLOTS) local_slot = 1u;
        total_players = lb->total_players >= 2u ? lb->total_players : 2u;
        g_bw_match.active        = 1;
        g_bw_match.arena_idx     = lb->arena_idx;
        g_bw_match.difficulty    = lb->difficulty;
        g_bw_match.frag_limit    = lb->frag_limit;
        g_bw_match.num_bots      = 0; /* Host owns all AI bots */
        g_bw_match.human_ui_char = g_bw_hud.selected_char;
        bw_telemetry_reset();
    } else if (role == BW_NET_HOST && lb) {
        local_slot = 0u;
        int host_bots = 0;
        total_players = 1u;
        for (int s = 1; s < BW_MAX_SLOTS; s++) {
            if (lb->slots[s].kind == BW_SLOT_HUMAN) total_players++;
            else if (lb->slots[s].kind == BW_SLOT_BOT) { total_players++; host_bots++; }
        }
        g_bw_match.active        = 1;
        g_bw_match.arena_idx     = lb->arena_idx;
        g_bw_match.difficulty    = lb->difficulty;
        g_bw_match.frag_limit    = lb->frag_limit;
        g_bw_match.num_bots      = host_bots;
        g_bw_match.bot_chars[0]  = -1;
        g_bw_match.bot_chars[1]  = -1;
        g_bw_match.bot_chars[2]  = -1;
        g_bw_match.human_ui_char = g_bw_hud.selected_char;
        g_bw_match.rng_state     = (uint32_t)GetTickCount() ^ 0x51A7BEEFu;
        bw_telemetry_reset();
        if (host_bots > 0) {
            bw_brain_init_bots(&g_bw_match);
            /* Remap initialized bots to exact BW_SLOT_BOT slots so they never collide with Human slots! */
            BwBotSlot tmp_bots[BW_MAX_SLOTS];
            memcpy(tmp_bots, g_bw_match.bots, sizeof(tmp_bots));
            memset(g_bw_match.bots, 0, sizeof(g_bw_match.bots));
            int src = 1;
            for (int s = 1; s < BW_MAX_SLOTS; s++) {
                if (lb->slots[s].kind == BW_SLOT_BOT && src < BW_MAX_SLOTS && tmp_bots[src].active) {
                    g_bw_match.bots[s] = tmp_bots[src];
                    g_bw_match.bots[s].slot = s;
                    src++;
                }
            }
        }
    } else {
        /* Offline Bot Skirmish (100% preserved) */
        local_slot = 0u;
        g_bw_match.active        = 1;
        g_bw_match.arena_idx     = g_bw_hud.selected_map;
        g_bw_match.difficulty    = g_bw_hud.difficulty;
        g_bw_match.frag_limit    = g_bw_hud.frag_limit;
        g_bw_match.num_bots      = g_bw_hud.num_bots;
        g_bw_match.bot_chars[0]  = g_bw_hud.bot_chars[0];
        g_bw_match.bot_chars[1]  = g_bw_hud.bot_chars[1];
        g_bw_match.bot_chars[2]  = g_bw_hud.bot_chars[2];
        g_bw_match.human_ui_char = g_bw_hud.selected_char;
        g_bw_match.rng_state     = (uint32_t)GetTickCount() ^ 0x51A7BEEFu ^
                                   (uint32_t)(g_bw_match.arena_idx * 997 + g_bw_match.human_ui_char * 31);
        total_players = (uint32_t)(1 + g_bw_match.num_bots);
        bw_telemetry_reset();
        bw_brain_init_bots(&g_bw_match);
    }

    bw_bots_sync_hud_state();

    /* Initialize BW.EXE MN* globals for MPMenuEntry / MPWaitForPlayers (0x004676d0) */
    scrub_bw_mp_bss();
    if (total_players > BW_MAX_SLOTS) total_players = BW_MAX_SLOTS;
    s_local_player_list.count = total_players;
    for (int i = 0; i < BW_MAX_SLOTS; i++) {
        s_dp_entries[i].dpid = 0x1000u + (uint32_t)i;
        s_local_player_list.entries[i] = &s_dp_entries[i];
    }

    *(volatile uint32_t*)VA_MN_LOCAL_SLOT   = local_slot;
    *(volatile uint32_t*)VA_MN_IS_HOST      = (role == BW_NET_CLIENT) ? 0u : 1u;
    *(volatile uint32_t*)VA_MN_IS_ACTIVE    = 1u;
    *(volatile uint32_t*)VA_MN_LOCAL_DPID   = 0x1000u + local_slot;
    *(volatile uint32_t*)VA_MN_PLAYER_LIST  = (uint32_t)(uintptr_t)&s_local_player_list;
    *(volatile uint32_t*)VA_MP_PLAYER_COUNT = 1u;
    {
        int aidx = g_bw_match.arena_idx;
        if (aidx < 0 || aidx >= BW_ARENA_COUNT) aidx = 0;
        *(volatile uint32_t*)VA_MP_MAP_INDEX = (uint32_t)((g_bw_arenas[aidx].level_id - 44) & 0xFF);
    }
    *(volatile uint16_t*)VA_MP_FRAG_LIMIT   = (uint16_t)g_bw_match.frag_limit;
    /* Write 16-byte local player name into 0x0050b228 (copied by MPSendPlayerSpawn 0x00475880 into 0x48f) */
    snprintf((char*)0x0050b228u, 16, "%s", g_bw_char_names[g_bw_match.human_ui_char % BW_CHAR_COUNT]);

    ((fn_set_recv_cb_t)VA_MN_SET_RECV_CB)((void*)VA_MP_PACKET_RECV);
    HWND hwnd = *(HWND*)VA_WIN_CTX_HWND;
    if (hwnd) ((fn_set_hwnd_t)VA_MN_SET_HWND)(hwnd);
    ((void (__cdecl *)(void))VA_MP_RESET_MAP_BUF)();

    if (out_char_id) *out_char_id = g_bw_match.human_ui_char;
    *(volatile uint32_t*)VA_APP_ACTIVE = 1u;

    BwCore_Log("[Bots] MPSetupFlow launching role=%d slot=%u total=%u arena=%d (MPLAYER%d) char=%d bots=%d frags=%d\n",
               (int)role, local_slot, total_players, g_bw_match.arena_idx, g_bw_match.arena_idx + 1,
               g_bw_match.human_ui_char, g_bw_match.num_bots, g_bw_match.frag_limit);
    return 1;
}

static int __cdecl hook_lang_select_us(void) {
    /* Verified in GameMainLoop (0x00473da0) & LanguageSelectScreen (0x0045e490):
     * 2 = English (0 shifted LoadLocaleStrings into Spanish save/load text!). */
    ((void (__cdecl *)(int))0x004761f0u)(2);
    BwCore_Log("[Bots] LanguageSelect (0x0045e490) bypassed -> defaulting to English (2).\n");
    return 2;
}

static void __cdecl hook_frontend_loop_sp(void) {
    static int s_sp_auto_triggered = 0;
    if (!s_sp_auto_triggered) {
        s_sp_auto_triggered = 1;
        const BwRuntimeConfig* cfg = BwCore_GetConfig();
        int lvl = (cfg && cfg->cli_sp_level >= 0) ? cfg->cli_sp_level : 0;
        /* Predacon campaign is levels 20..39; Maximal campaign is 0..19 and Rescue is 52..55 */
        int is_pred = (lvl >= 20 && lvl <= 39) ? 1 : 0;
        uint8_t char_id = (uint8_t)(is_pred ? 0 : 6); /* 0 = Megatron, 6 = Optimus Primal */
        if (lvl >= 52 && lvl <= 55) {
            /* Rescue stages (52..55): 0x004bade1 == 0 is Maximal (0x0C Primal, 0x0F Airazor),
             * 1 is Predacon (0x0D Waspinator, 0x0E Terrorsaur). */
            *(volatile uint8_t*)0x004bade1u = 0u; /* Maximal faction */
            *(volatile uint8_t*)0x004bade3u = 6u; /* Saved ground Primal */
            char_id = (cfg && cfg->cli_has_char && cfg->cli_char == 1) ? 0x0Fu : 0x0Cu;
        } else if (cfg && cfg->cli_has_char) {
            char_id = (uint8_t)g_bw_ui_to_internal_char[cfg->cli_char % BW_CHAR_COUNT];
        }
        *(volatile uint32_t*)VA_MN_IS_ACTIVE = 0u;
        *(volatile uint32_t*)VA_MN_IS_HOST   = 0u;
        *(volatile uint8_t*)0x004bade5u      = (uint8_t)lvl;  /* g_LevelId */
        *(volatile uint8_t*)0x004bade2u      = char_id;       /* g_LocalCharId */
        *(volatile int16_t*)0x00508c8cu      = (lvl >= 52 && lvl <= 55) ? 4 : 2; /* 2=3D Mission, 4=Rescue Stage */
        *(volatile uint32_t*)VA_APP_ACTIVE   = 1u;
        BwCore_Log("[SP] CLI --sp-level %d: g_LocalCharId=%u, g_GameState=2, g_MNIsActive=0\n",
                   lvl, (unsigned)char_id);
        return;
    }
    ensure_bot_user32();
    HWND hwnd = *(HWND*)VA_WIN_CTX_HWND;
    if (hwnd && p_bot_PostMessageA) {
        p_bot_PostMessageA(hwnd, WM_CLOSE, 0, 0);
    }
}

static void __cdecl hook_frontend_loop_skirmish(void) {
    if (!s_skirmish_auto_triggered) {
        s_skirmish_auto_triggered = 1;
        BwCore_Log("[Bots] CLI --skirmish: FrontendLoop (0x00413980) -> invoking MPMenuEntry (0x00467540)!\n");
        ((void (__cdecl *)(void))VA_MP_MENU_ENTRY)();
        BwCore_Log("[Bots] MPMenuEntry returned! GameState=%d players=%u ready=%04X\n",
                   (int)*(volatile int16_t*)0x00508c8cu,
                   *(volatile uint32_t*)VA_MP_PLAYER_COUNT,
                   *(volatile uint16_t*)VA_MP_READY_EXPECTED);
        return;
    }
    ensure_bot_user32();
    bw_telemetry_flush(NULL);
    HWND hwnd = *(HWND*)VA_WIN_CTX_HWND;
    if (hwnd && p_bot_PostMessageA) {
        p_bot_PostMessageA(hwnd, WM_CLOSE, 0, 0);
    }
}

static const uint8_t k_valid_sp_levels[27] = {
    /* 13 Maximal Campaign maps */
    0, 1, 3, 5, 6, 8, 10, 11, 13, 15, 16, 18, 19,
    /* 14 Predacon Campaign maps */
    20, 21, 23, 24, 25, 26, 28, 30, 31, 33, 35, 36, 38, 39
};

static void show_hud_toast(const char* msg) {
    if (!msg) return;
    snprintf(g_bw_hud.toast_text, sizeof(g_bw_hud.toast_text), "%s", msg);
    g_bw_hud.toast_ticks = 90; /* ~3s */
}

static int find_sp_level_idx(uint8_t lvl) {
    for (int i = 0; i < 27; i++) {
        if (k_valid_sp_levels[i] == lvl) return i;
    }
    return 0;
}

static void trigger_sp_level_jump(uint8_t new_lvl) {
    int16_t gs = *(volatile int16_t*)0x00508c8cu;
    if (g_bw_match.active || gs != 2) {
        show_hud_toast("F5/F6/F7: USE IN SINGLE-PLAYER");
        return;
    }
    int is_pred = (new_lvl >= 20 && new_lvl <= 39) ? 1 : 0;
    uint8_t cur_char = *(volatile uint8_t*)0x004bade2u;
    /* Keep player's chosen character if it matches the target faction; otherwise switch to faction leader */
    if (is_pred && cur_char >= 5) {
        *(volatile uint8_t*)0x004bade2u = 0; /* Megatron */
    } else if (!is_pred && cur_char < 6) {
        *(volatile uint8_t*)0x004bade2u = 6; /* Optimus Primal */
    }
    *(volatile uint8_t*)0x004bade5u = new_lvl; /* g_LevelId */
    *(volatile int16_t*)0x00508c8cu = 0;       /* GameMainLoop case 0 -> clean teardown + reload case 2 */
    char buf[64];
    snprintf(buf, sizeof(buf), "SP LEVEL %u (%s)", (unsigned)new_lvl, is_pred ? "PREDACON" : "MAXIMAL");
    show_hud_toast(buf);
    BwCore_Log("[Debug] Switching SP level -> %u (%s)\n", (unsigned)new_lvl, is_pred ? "PRD" : "MAX");
}

static volatile LONG s_dbg_vk_latch = 0;

void bw_bots_latch_debug_vk(uint32_t vk) {
    if (vk >= VK_F2 && vk <= VK_F8) {
        LONG bit = (LONG)(1u << (vk - VK_F2));
        InterlockedOr(&s_dbg_vk_latch, bit);
    }
}

static int consume_debug_key(int vk, uint8_t* prev_state, LONG latched_mask) {
    int async_hit = key_pressed_once(vk, prev_state);
    int latch_hit = (vk >= VK_F2 && vk <= VK_F8 && (latched_mask & (1 << (vk - VK_F2)))) ? 1 : 0;
    return (async_hit || latch_hit) ? 1 : 0;
}

static void sync_hor_plus_viewports(void);
static void execute_smart_human_respawn(void);

static int s_cheat_unlock_missions = 0;
static int s_cheat_unlock_fighters = 0;

static void apply_unlock_all_missions_now(void) {
    /* Verified in Ghidra FUN_0041c1c0 & TitleScreenState (0x00413c20):
     *   - DAT_004badee |= 0x14 (bits 2+4: selectable missions + Col 3 Rescue stages across all 4 sectors)
     *   - Keep bit 0x40 CLEAR so broken Row 4 (MPLAYER1..8 stub entries with no briefing UI) stays hidden!
     *   - DAT_004bae01..004bae30 holds the 16 real SP/Rescue entries (4 sectors x 4 cols). */
    *(volatile uint8_t*)0x004badeeu = (uint8_t)((*(volatile uint8_t*)0x004badeeu | 0x14u) & ~0x40u);
    for (int mi = 0; mi < 16; mi++) {
        ((volatile uint8_t*)0x004bae02u)[mi * 3] = 0u;
        ((volatile uint8_t*)0x004bae03u)[mi * 3] = 1u;
    }
}

static void apply_unlock_all_fighters_now(void) {
    /* Verified in Ghidra FUN_0045ee30 (0x0045ee30) & FUN_00418150 (0x00418150):
     *   - DAT_004bae48 is a 12-element uint32_t array (4 bytes each! 0x004bae54 = [3], 0x004bae60 = [6]):
     *     indices 0..5 = Predacons (incl. Waspinator [3] & Terrorsaur [5]),
     *     indices 6..11 = Maximals (incl. Optimus Primal [6] & Airazor [11]).
     *   - DAT_004bade6 = active faction unlocked count. */
    for (int fi = 0; fi < 12; fi++) {
        ((volatile uint32_t*)0x004bae48u)[fi] = 1u;
    }
    *(volatile uint8_t*)0x004bade6u = 6u;
}

void bw_cheats_unlock_all_missions(void) {
    s_cheat_unlock_missions = 1;
    apply_unlock_all_missions_now();
}

void bw_cheats_unlock_all_fighters(void) {
    s_cheat_unlock_fighters = 1;
    apply_unlock_all_fighters_now();
}

void bw_bots_on_frame_tick(void) {
    const BwRuntimeConfig* cfg = BwCore_GetConfig();
    static uint32_t s_last_state = 0xFFFFFFFFu;
    uint32_t cur_state = *(volatile uint32_t*)VA_MAIN_STATE_FN;
    if (cur_state != s_last_state) {
        s_last_state = cur_state;
        BwCore_Log("[Bots] Main state fn @ 0x00510a18 = 0x%08X\n", cur_state);
    }

    ensure_bot_user32();

    /* Mute retail DirectSound SFX during automated --verify-frames runs unless BW_TEST_AUDIO=1 */
    if (cfg && cfg->cli_verify_frames > 0) {
        const char* ta = getenv("BW_TEST_AUDIO");
        if (!(ta && strcmp(ta, "1") == 0)) {
            ((void (__cdecl *)(int, uint32_t))0x00487e90u)(2, 0u);
        }
        /* Optional automated menu capture trigger via --verify-menu <page> */
        if (cfg->cli_verify_menu[0]) {
            static int s_vmenu_ticks = 0;
            static int s_vmenu_opened = 0;
            int16_t gs_vm = *(volatile int16_t*)0x00508c8cu;
            if (!s_vmenu_opened && (gs_vm == 2 || gs_vm == 4)) {
                s_vmenu_ticks++;
                if (s_vmenu_ticks >= 12) {
                    const char* m = cfg->cli_verify_menu;
                    s_vmenu_opened = 1;
                    if (_stricmp(m, "skirmish") == 0) {
                        g_bw_hud.hub_open = 1;
                        g_bw_hud.hub_tab = 0;
                        g_bw_hud.hub_cursor = 0;
                        if (g_bw_hud.frag_limit <= 0) g_bw_hud.frag_limit = 15;
                        if (g_bw_hud.num_bots <= 0)   g_bw_hud.num_bots = 3;
                        if (g_bw_hud.selected_map <= 0) g_bw_hud.selected_map = 1;
                        g_bw_hud.difficulty = BW_DIFF_NORMAL;
                        for (int bi = 0; bi < 3; bi++) g_bw_hud.bot_chars[bi] = -1;
                    } else if (_stricmp(m, "pause") == 0) {
                        bw_settings_menu_open_page(BW_UI_PAUSE);
                    } else if (_stricmp(m, "hub") == 0) {
                        bw_settings_menu_open_page(BW_UI_HUB);
                    } else if (_stricmp(m, "video") == 0) {
                        bw_settings_menu_open_page(BW_UI_DISPLAY);
                    } else if (_stricmp(m, "world") == 0) {
                        bw_settings_menu_open_page(BW_UI_DISPLAY_WORLD);
                    } else if (_stricmp(m, "gfx") == 0) {
                        bw_settings_menu_open_page(BW_UI_GFX_FX);
                    } else if (_stricmp(m, "audio") == 0) {
                        bw_settings_menu_open_page(BW_UI_AUDIO);
                    } else if (_stricmp(m, "controls") == 0) {
                        bw_settings_menu_open_page(BW_UI_CONTROLS);
                    } else if (_stricmp(m, "keybinds") == 0) {
                        bw_settings_menu_open_page(BW_UI_KEYBINDS_1);
                    } else if (_stricmp(m, "keybinds2") == 0) {
                        bw_settings_menu_open_page(BW_UI_KEYBINDS_2);
                    } else if (_stricmp(m, "gameplay") == 0) {
                        bw_settings_menu_open_page(BW_UI_GAMEPLAY);
                    } else if (_stricmp(m, "cheats") == 0) {
                        bw_settings_menu_open_page(BW_UI_CHEATS);
                    } else if (_stricmp(m, "mods") == 0) {
                        bw_settings_menu_open_page(BW_UI_MODS);
                    }
                }
            }
        }
    }

    /* Function-key Debug & Cheat hotkeys (F2-F8, disabled under automated --verify-frames) */
    if (!cfg || cfg->cli_verify_frames == 0) {
        static uint8_t s_prev_f2 = 0, s_prev_f3 = 0, s_prev_f4 = 0;
        static uint8_t s_prev_f5 = 0, s_prev_f6 = 0, s_prev_f7 = 0, s_prev_f8 = 0;
        LONG latched = InterlockedExchange(&s_dbg_vk_latch, 0);

        if (consume_debug_key(VK_F2, &s_prev_f2, latched)) {
            g_bw_hud.dbg_god_mode = !g_bw_hud.dbg_god_mode;
            if (g_bw_hud.dbg_god_mode) {
                *(volatile uint8_t*)0x004badeeu |= 0x03u; /* Retail Invincible + Infinite Energon */
                show_hud_toast("INFINITE HP: ON (F2)");
            } else {
                *(volatile uint8_t*)0x004badeeu &= (uint8_t)~0x03u;
                *(volatile uint32_t*)(0x0050abe0u + 0x164u) &= ~0x40u;
                show_hud_toast("INFINITE HP: OFF (F2)");
            }
            BwCore_Log("[Debug] Infinite HP (F2) -> %d\n", g_bw_hud.dbg_god_mode);
        }

        if (consume_debug_key(VK_F3, &s_prev_f3, latched)) {
            int16_t gs = *(volatile int16_t*)0x00508c8cu;
            uint32_t cstats = *(volatile uint32_t*)(0x0050abe0u + 0x1d4u);
            if (gs == 2 && cstats != 0u) {
                uint16_t max_hp = *(volatile uint16_t*)(cstats + 0xd4u);
                if (max_hp == 0u) max_hp = 1000u;
                *(volatile int16_t*)(0x0050abe0u + 0x168u)  = (int16_t)max_hp;
                *(volatile int32_t*)(0x0050abe0u + 0x304u)  = 0; /* Clear energon poisoning */
                *(volatile uint32_t*)0x0050b248u            = 0x12u; /* Rockets */
                *(volatile int32_t*)0x0050b24cu             = 10;
                show_hud_toast("HEALED + 10 ROCKETS (F3)");
                BwCore_Log("[Debug] Full HP (%u) + 10 Rockets granted (F3)\n", (unsigned)max_hp);
            }
        }

        if (consume_debug_key(VK_F4, &s_prev_f4, latched)) {
            bw_cheats_unlock_all_missions();
            bw_cheats_unlock_all_fighters();
            show_hud_toast("ALL MISSIONS & FIGHTERS UNLOCKED (F4)");
            BwCore_Log("[Debug] All 20 campaign/rescue slots & 12 fighters unlocked (F4)\n");
        }

        if (consume_debug_key(VK_F5, &s_prev_f5, latched)) {
            int idx = find_sp_level_idx(*(volatile uint8_t*)0x004bade5u);
            idx = (idx + 26) % 27;
            trigger_sp_level_jump(k_valid_sp_levels[idx]);
        }

        if (consume_debug_key(VK_F6, &s_prev_f6, latched)) {
            int idx = find_sp_level_idx(*(volatile uint8_t*)0x004bade5u);
            idx = (idx + 1) % 27;
            trigger_sp_level_jump(k_valid_sp_levels[idx]);
        }

        if (consume_debug_key(VK_F7, &s_prev_f7, latched)) {
            int16_t gs = *(volatile int16_t*)0x00508c8cu;
            if (g_bw_match.active || gs != 2) {
                show_hud_toast("F5/F6/F7: USE IN SINGLE-PLAYER");
            } else {
                /* Return cleanly to Title/Faction Select WITHOUT mutating g_LocalCharId (0x004bade2)
                 * before FUN_00451b50 tears down the active character's VAB buffers (fixes 0x004873CD crash). */
                *(volatile int16_t*)0x00508c8cu = 1;
                show_hud_toast("RETURNING TO FACTION SELECT (F7)");
                BwCore_Log("[Debug] F7 -> clean return to Frontend/Faction Select (GameState=1)\n");
            }
        }

        if (consume_debug_key(VK_F8, &s_prev_f8, latched)) {
            g_bw_hud.dbg_hud_open = !g_bw_hud.dbg_hud_open;
            show_hud_toast(g_bw_hud.dbg_hud_open ? "DEBUG HUD: ON (F8)" : "DEBUG HUD: OFF (F8)");
        }
    }

    /* Enforce Infinite HP + Zero Energon every frame while F2 God Mode is ON */
    if (g_bw_hud.dbg_god_mode) {
        *(volatile uint8_t*)0x004badeeu |= 0x03u;
        int16_t gs = *(volatile int16_t*)0x00508c8cu;
        uint32_t cstats = *(volatile uint32_t*)(0x0050abe0u + 0x1d4u);
        if (gs == 2 && cstats != 0u) {
            uint16_t max_hp = *(volatile uint16_t*)(cstats + 0xd4u);
            if (max_hp == 0u) max_hp = 1000u;
            *(volatile uint32_t*)(0x0050abe0u + 0x164u) |= 0x40u;
            *(volatile int16_t*)(0x0050abe0u + 0x168u)   = (int16_t)max_hp;
            *(volatile int32_t*)(0x0050abe0u + 0x304u)   = 0;
        }
    }

    /* Keep bgm_volume synced for HUD display (music volume is adjusted inside the dedicated Audio menu) */
    g_bw_hud.bgm_volume = bw_cdda_get_volume();
    g_bw_hud.sound_menu_open = 0;

    /* Poll SDL2 GameController strictly on the main thread (never on the WinMM timer thread!) */
    bw_input_poll_gamepad_main_thread();

    /* Update Unified Settings & Pause Menu (handles Keyboard, Mouse, Gamepad, OSK, and live commits) */
    if (bw_settings_menu_is_open()) {
        bw_settings_menu_tick();
    }
    /* Drive BW.EXE's native pause flag (DAT_004f8934 in FUN_00448e50) strictly in Single-Player
     * so ESC truly freezes energon drain, HP loss, and enemies while paused (never freezing MP!). */
    /* Re-apply persistent Mission/Fighter unlocks in Frontend so New Game (FUN_0041c1c0) never clears them */
    {
        int16_t gs_u = *(volatile int16_t*)0x00508c8cu;
        if (gs_u == 1 || gs_u == 3) {
            if (s_cheat_unlock_missions) apply_unlock_all_missions_now();
            if (s_cheat_unlock_fighters) apply_unlock_all_fighters_now();
            /* Guard: never allow a Flying Rescue ID (12..15) to persist into a Ground Mission (< 52),
             * which crashes InitPlayerSlot (0x0044D86C) because flyers have no Beast Mode MR_ANIM_ENV! */
            uint32_t cur_fn = *(volatile uint32_t*)0x00510a18u;
            uint8_t  cur_lvl = *(volatile uint8_t*)0x004bade5u;
            uint8_t  cur_ch  = *(volatile uint8_t*)0x004bade2u;
            if (cur_fn != 0x00418150u && cur_lvl < 52u && cur_ch >= 12u) {
                uint8_t saved = *(volatile uint8_t*)0x004bade3u;
                uint8_t is_pred = *(volatile uint8_t*)0x004bade1u;
                if (saved >= 12u || saved == 5u || saved == 11u) saved = is_pred ? 0u : 6u;
                *(volatile uint8_t*)0x004bade2u = saved;
            }
        }
    }

    if (!g_bw_match.active && (*(volatile int16_t*)0x00508c8cu == 2 || *(volatile int16_t*)0x00508c8cu == 4)) {
        *(volatile uint32_t*)0x004f8934u = bw_settings_menu_is_open() ? 1u : 0u;
    } else {
        *(volatile uint32_t*)0x004f8934u = 0u;
    }

    /* Keep Hor+ Widescreen viewports & HUD anchors synced live on every frame */
    sync_hor_plus_viewports();

    /* Keep Redbook CD-DA / PS1 XA music running in SP levels, Rescue stages (GameState 4), and MP arenas,
     * and stop cleanly on return to Frontend (unless Audio Settings preview is open). */
    {
        static int s_prev_in_3d = 0;
        int16_t gs_bgm = *(volatile int16_t*)0x00508c8cu;
        int in_3d_now = (gs_bgm == 2 || gs_bgm == 4) ? 1 : 0;
        if (in_3d_now && !g_bw_hud.hub_open) {
            if (g_bw_match.active) {
                bw_cdda_ensure_arena_bgm(g_bw_match.arena_idx);
            } else {
                uint8_t sp_lvl = *(volatile uint8_t*)0x004bade5u;
                bw_cdda_ensure_arena_bgm((int)sp_lvl);
            }
        } else if (s_prev_in_3d && !in_3d_now && !bw_settings_menu_is_open()) {
            bw_cdda_stop_bgm();
        }
        s_prev_in_3d = in_3d_now;
    }

    /* Phase 5A: Optional Single-Player 'No Energon Drain' toggle (separate from full God Mode) */
    if (cfg && cfg->no_energon_drain && !g_bw_match.active && *(volatile int16_t*)0x00508c8cu == 2) {
        *(volatile int32_t*)(0x0050abe0u + 0x304u) = 0;
    }

    /* Ensure BW.EXE's native pause-box damage blocker (DAT_0050a7a0) is NEVER stuck non-zero during live MP! */
    if (g_bw_match.active && !bw_settings_menu_is_open() && !g_bw_hud.hub_open) {
        *(volatile uint16_t*)0x0050a7a0u = 0u;
    }

    /* Update in-match MP Match Flow (3-2-1 countdown, 3s human respawn timer, 1s spawn protection, Rematch) */
    if (g_bw_match.active && !g_bw_hud.hub_open) {
        if (bw_net_is_active()) {
            bw_net_poll(); /* Keep TCP PING/PONG & UDP 0x486 pumped on every rendered frame */
        }
        if (*(volatile int16_t*)0x00508c8cu == 2) {
            static DWORD s_mp_timer_ms = 0;
            DWORD now_ms = GetTickCount();
            int do_30hz = (s_mp_timer_ms == 0 || (uint32_t)(now_ms - s_mp_timer_ms) >= 32u) ? 1 : 0;
            if (do_30hz) s_mp_timer_ms = now_ms;

            if (!s_prematch_armed && *(volatile uint32_t*)VA_MP_MATCH_STARTED != 0u) {
                s_prematch_armed = 1;
                if (!cfg || cfg->cli_verify_frames == 0) {
                    g_bw_hud.prematch_ticks = 90; /* 3.0s pre-match 3-2-1 countdown */
                }
            }
            if (g_bw_hud.prematch_ticks > 0) {
                /* Keep global footstep timer silenced during 3-2-1 countdown so zero footsteps fire while frozen */
                *(volatile int16_t*)0x004b1a08u = 100;
            }
            if (do_30hz) {
                if (g_bw_hud.prematch_ticks > -24) {
                    g_bw_hud.prematch_ticks--;
                }
                if (g_bw_hud.human_respawn_ticks > 0) {
                    *(volatile uint32_t*)(0x0050abe0u + 0x164u) |= 0x40u;
                    /* Hide Player 0's 3D model cleanly during the 3-second respawn countdown via MR_ANIM_ENV_DISPLAY */
                    uintptr_t e_b = *(volatile uintptr_t*)(0x0050abe0u + 0x22cu);
                    uintptr_t e_r = *(volatile uintptr_t*)(0x0050abe0u + 0x230u);
                    uintptr_t e_a = *(volatile uintptr_t*)(0x0050abe0u + 0x100u);
                    if (e_b >= 0x00010000u && e_b < 0x7FFF0000u) *(volatile uint16_t*)(e_b + 0x08u) &= (uint16_t)~0x1000u;
                    if (e_r >= 0x00010000u && e_r < 0x7FFF0000u) *(volatile uint16_t*)(e_r + 0x08u) &= (uint16_t)~0x1000u;
                    if (e_a >= 0x00010000u && e_a < 0x7FFF0000u) *(volatile uint16_t*)(e_a + 0x08u) &= (uint16_t)~0x1000u;
                    g_bw_hud.human_respawn_ticks--;
                    if (g_bw_hud.human_respawn_ticks == 0) {
                        execute_smart_human_respawn();
                        if (e_a >= 0x00010000u && e_a < 0x7FFF0000u) *(volatile uint16_t*)(e_a + 0x08u) |= 0x1000u;
                    }
                } else if (g_bw_hud.human_spawn_prot_ticks > 0) {
                    *(volatile uint32_t*)(0x0050abe0u + 0x164u) |= 0x40u;
                    g_bw_hud.human_spawn_prot_ticks--;
                    if (g_bw_hud.human_spawn_prot_ticks == 0 && !g_bw_hud.dbg_god_mode) {
                        *(volatile uint32_t*)(0x0050abe0u + 0x164u) &= ~0x40u;
                    }
                }
            }
            if (bw_net_is_active()) {
                bw_bots_sync_hud_state();
                uint32_t lslot = *(volatile uint32_t*)VA_MN_LOCAL_SLOT;
                for (uint8_t s = 0; s < BW_MAX_SLOTS; s++) {
                    if ((uint32_t)s != lslot) update_remote_player_hp_bar(s, 0, 0, 0);
                }
            }
        }
        ensure_bot_user32();
        static uint8_t s_prev_rematch = 0;
        static uint8_t s_prev_pad_rematch = 0;
        uint32_t rm_pad = bw_input_get_gamepad_ui_mask();
        int pad_rm_now = (rm_pad & (BW_PAD_UI_A | BW_PAD_UI_START)) ? 1 : 0;
        int pad_rm_edge = (pad_rm_now && !s_prev_pad_rematch) ? 1 : 0;
        s_prev_pad_rematch = (uint8_t)pad_rm_now;
        int rematch_consumed_start = 0;
        if (g_bw_hud.match_over && (!cfg || cfg->cli_verify_frames == 0)) {
            if (key_pressed_once(VK_RETURN, &s_prev_rematch) || pad_rm_edge) {
                rematch_consumed_start = 1;
                /* Clean in-arena rematch: reset scores, HP, victory timer, and trigger 3-2-1 countdown */
                g_bw_match.match_over = 0;
                g_bw_match.human_frags = 0;
                g_bw_match.human_deaths = 0;
                g_bw_hud.match_over = 0;
                *(volatile uint16_t*)0x0050c6a4u = 0u; /* Clear match-end countdown */
                *(volatile int16_t*)0x004efc74u  = -1; /* Clear winner slot */
                for (int s = 0; s < BW_MAX_SLOTS; s++) {
                    g_bw_hud.slot_frags[s] = 0;
                    g_bw_hud.slot_deaths[s] = 0;
                    *(volatile int16_t*)(0x0050abe0u + (uint32_t)s * 0x674u + 0x634u) = 0;
                    if (s >= 1 && g_bw_match.bots[s].active) {
                        g_bw_match.bots[s].frags = 0;
                        g_bw_match.bots[s].deaths = 0;
                        g_bw_match.bots[s].hp = g_bw_match.bots[s].max_hp;
                        g_bw_match.bots[s].respawn_ticks = 0;
                    }
                }
                g_bw_hud.prematch_ticks = 90;
                show_hud_toast("REMATCH STARTED!");
            }
        }
        g_bw_hud.scoreboard_open = 0;
        if (rematch_consumed_start) {
            /* Consume Start edge on this tick so rematching never opens the Pause Menu simultaneously */
            goto skip_pause_check;
        }
    }

    /* Unified In-Game ESC Pause Menu (works in MP Skirmish, SP Missions, and Rescue Stages!) */
    if (!g_bw_hud.hub_open && (!cfg || (!cfg->cli_skirmish && cfg->cli_verify_frames == 0))) {
        static uint8_t s_prev_esc = 0;
        static uint8_t s_prev_pad_start = 0;
        int16_t gs_esc = *(volatile int16_t*)0x00508c8cu;
        int in_3d = (gs_esc == 2 || gs_esc == 4) ? 1 : 0;
        uint32_t pad_ui = bw_input_get_gamepad_ui_mask();
        int pad_start_now = (pad_ui & BW_PAD_UI_START) ? 1 : 0;
        int pad_start_edge = (pad_start_now && !s_prev_pad_start) ? 1 : 0;
        s_prev_pad_start = (uint8_t)pad_start_now;
        if (in_3d && !bw_settings_menu_is_open()) {
            if (key_pressed_once(VK_ESCAPE, &s_prev_esc) || pad_start_edge) {
                bw_settings_menu_open_pause(g_bw_match.active ? 1 : 0);
            }
        } else {
            s_prev_esc = (p_bot_GetAsyncKeyState && (p_bot_GetAsyncKeyState(VK_ESCAPE) & 0x8000)) ? 1 : 0;
        }
    }
skip_pause_check:
    (void)0;
}

/* Verified retail Frontend Options entry (VA 0x00417750 / Raw 0x016b50):
 * Opens our unified Phase 3A Settings Hub (Display, Audio, Controls, Gameplay & Cheats)
 * directly from BW.EXE's native Options menu button and returns cleanly to Main Menu (0x00415380).
 */
static void __cdecl hook_frontend_options(void) {
    ensure_bot_user32();
    s_overlay_modal = 1;
    memset((void*)0x005132c0u, 0, 0x100);
    memset((void*)0x00512b40u, 0, 0x100);
    bw_settings_menu_open_frontend();

    while (bw_settings_menu_is_open()) {
        MSG msg;
        if (p_bot_PeekMessageA && p_bot_PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                bw_settings_menu_close_all();
                s_overlay_modal = 0;
                *(volatile int16_t*)0x00508c8cu = 5; /* Clean exit */
                return;
            }
            if (p_bot_TranslateMessage) p_bot_TranslateMessage(&msg);
            if (p_bot_DispatchMessageA) p_bot_DispatchMessageA(&msg);
            continue;
        }
        bw_input_poll_gamepad_main_thread();
        bw_settings_menu_tick();
        if (s_overlay_present_cb) s_overlay_present_cb();
        Sleep(16);
    }
    s_overlay_modal = 0;
    /* Suppress DIK pass-through for 240 ms on exit so ENTER/ESC on BACK never triggers Main Menu! */
    s_modal_release_until_ms = GetTickCount() + 240u;
    memset((void*)0x005132c0u, 0, 0x100);
    memset((void*)0x00512b40u, 0, 0x100);
}

/* Verified retail UpdateRemotePlayer (0x00450f30) calls UpdatePlayerAnimState (0x0044f500) at VA 0x0045102e.
 * UpdatePlayerAnimState decrements the single global footstep timer DAT_004b1a08 and triggers full-volume 2D
 * footstep SFX 0x11 for ALL players, causing rapid constant stomping with 3 bots. Preserve DAT_004b1a08 for
 * remote players so bots animate normally while only Player 0 plays 2D footsteps.
 */
static void __cdecl hook_remote_update_anim_state(void* player) {
    volatile int16_t* step_cd = (volatile int16_t*)0x004b1a08u;
    int16_t saved = *step_cd;
    *step_cd = 100;
    ((void (__cdecl *)(void*))0x0044f500u)(player);
    *step_cd = saved;
}

/* Verified retail UpdateLocalPlayer (0x0044fba0) calls UpdatePlayerAnimState (0x0044f500) at VA 0x0044ffe3.
 * Suppress 2D footstep SFX 0x11 during MP match load, 3-2-1 countdown, and 3s respawn freeze! */
static void __cdecl hook_local_update_anim_state(void* player) {
    int mute_steps = (g_bw_match.active &&
                      (g_bw_hud.prematch_ticks > 0 ||
                       g_bw_hud.human_respawn_ticks > 0 ||
                       *(volatile uint32_t*)VA_MP_MATCH_STARTED == 0u)) ? 1 : 0;
    if (mute_steps) {
        volatile int16_t* step_cd = (volatile int16_t*)0x004b1a08u;
        int16_t saved = *step_cd;
        *step_cd = 100;
        ((void (__cdecl *)(void*))0x0044f500u)(player);
        *step_cd = saved;
    } else {
        ((void (__cdecl *)(void*))0x0044f500u)(player);
    }
}

static void execute_smart_human_respawn(void) {
    typedef void (__cdecl *fn_tp_t)(int16_t*, uint16_t*, int16_t, int);
    fn_tp_t orig_tp = (fn_tp_t)0x0044f450u;
    int16_t num_sp = *(volatile int16_t*)0x004f8928u;
    if (num_sp < 1 || num_sp > 16) return;

    uint32_t mp_cnt = *(volatile uint32_t*)VA_MP_PLAYER_COUNT;
    if (mp_cnt > BW_MAX_SLOTS) mp_cnt = BW_MAX_SLOTS;

    int best_idx = 0;
    float best_score = -1e18f;
    for (int i = 0; i < (int)num_sp; i++) {
        int16_t* sp = (int16_t*)(0x0050c5b0u + (uint32_t)i * 0x10u);
        float sx = (float)sp[0];
        float sz = (float)sp[2];
        float min_opp = 1e9f;
        for (uint32_t pi = 1; pi < mp_cnt; pi++) {
            uintptr_t pp = 0x0050abe0u + pi * 0x674u;
            int16_t ox = *(volatile int16_t*)(pp + 0x0e8u);
            int16_t oz = *(volatile int16_t*)(pp + 0x0ecu);
            if (ox <= -9000 || ox >= 9000 || oz <= -9000 || oz >= 9000) continue;
            float dx = sx - (float)ox;
            float dz = sz - (float)oz;
            float d = sqrtf(dx * dx + dz * dz);
            if (d < min_opp) min_opp = d;
        }
        if (min_opp > 2600.0f) min_opp = 2600.0f;

        float ddx = sx - s_human_death_x;
        float ddz = sz - s_human_death_z;
        float d_death = sqrtf(ddx * ddx + ddz * ddz);
        float score = min_opp;
        if (num_sp >= 2 && i == s_last_human_spawn_idx) score -= 1800.0f;
        if (d_death < 900.0f) score -= (1600.0f + (900.0f - d_death));
        else score += (d_death < 1800.0f ? d_death : 1800.0f) * 0.35f;

        if (score > best_score) {
            best_score = score;
            best_idx = i;
        }
    }
    s_last_human_spawn_idx = best_idx;
    *(volatile int16_t*)0x004b1a0cu = (int16_t)best_idx;
    int16_t*  pos_ptr = (int16_t*)(0x0050c5b0u + (uint32_t)best_idx * 0x10u);
    uint16_t* rot_ptr = (uint16_t*)(0x0050c5b8u + (uint32_t)best_idx * 0x10u);
    orig_tp(pos_ptr, rot_ptr, 0, 1);

    /* Notify peers of arrival respawn reset (0x499) + flash (0x493) and grant 1.0s spawn protection */
    uint8_t lslot = (uint8_t)(*(volatile uint32_t*)VA_MN_LOCAL_SLOT & 3u);
    BwPktRespawn499 p499;
    memset(&p499, 0, sizeof(p499));
    p499.hdr.type = 0x0b; p499.hdr.msg_id = 0x499; p499.hdr.packet_size = (uint32_t)sizeof(p499);
    p499.hdr.sender_dpid = 0x1000u + (uint32_t)lslot; p499.hdr.player_slot = lslot;
    hook_mn_send_all_unrel(&p499, (uint32_t)sizeof(p499));

    BwPktExplosion493 p493;
    memset(&p493, 0, sizeof(p493));
    p493.hdr.type = 0x0b; p493.hdr.msg_id = 0x493; p493.hdr.packet_size = (uint32_t)sizeof(p493);
    p493.hdr.sender_dpid = 0x1000u + (uint32_t)lslot; p493.hdr.player_slot = lslot;
    p493.pos[0] = pos_ptr[0]; p493.pos[1] = pos_ptr[1]; p493.pos[2] = pos_ptr[2];
    hook_mn_send_all_unrel(&p493, (uint32_t)sizeof(p493));

    g_bw_hud.human_spawn_prot_ticks = 30; /* 1.0s post-teleport spawn protection */
    *(volatile uint32_t*)(0x0050abe0u + 0x164u) |= 0x40u;
    BwCore_Log("[Respawn] Human smart respawn -> pad %d (%d,%d) away from death (%d,%d) + 1s grace\n",
               best_idx, (int)pos_ptr[0], (int)pos_ptr[2], (int)s_human_death_x, (int)s_human_death_z);
}

/* Verified retail ApplyPlayerDamageOrDeath (0x00450c10) calls TeleportPlayerToPos (0x0044f450) at
 * VA 0x00450d94 (Raw 0x050194) when the local human dies in MP. Hold the player at the death spot
 * for a unified 3-second respawn countdown (matching bots), then teleport to the safest anti-camp pad! */
static void __cdecl hook_human_respawn_teleport(int16_t* pos_ptr, uint16_t* rot_ptr, int16_t player_idx, int snap_ground) {
    typedef void (__cdecl *fn_tp_t)(int16_t*, uint16_t*, int16_t, int);
    fn_tp_t orig_tp = (fn_tp_t)0x0044f450u;

    if (g_bw_match.active && player_idx == 0) {
        s_human_death_x = (float)*(volatile int16_t*)(0x0050abe0u + 0x0e8u);
        s_human_death_z = (float)*(volatile int16_t*)(0x0050abe0u + 0x0ecu);
        g_bw_hud.human_respawn_ticks = 90; /* 3.0s at 30 Hz */
        g_bw_hud.human_spawn_prot_ticks = 0;
        *(volatile uint32_t*)(0x0050abe0u + 0x164u) |= 0x40u; /* Invulnerable while waiting to respawn */
        BwCore_Log("[Respawn] Human died at (%d,%d) -> 3.0s respawn countdown started\n",
                   (int)s_human_death_x, (int)s_human_death_z);
        return;
    }
    orig_tp(pos_ptr, rot_ptr, player_idx, snap_ground);
}

/* ============================================================================
 * Phase 4A: True Hor+ Widescreen (16:9 / 21:9) & Decoupled 60/120+ FPS Interp
 * ============================================================================ */

static void sync_hor_plus_viewports(void) {
    const BwRuntimeConfig* cfg = BwCore_GetConfig();
    int16_t gs = *(volatile int16_t*)0x00508c8cu;
    int in_3d = (gs == 2 || gs == 4) ? 1 : 0;
    int32_t vw = (in_3d && cfg && cfg->aspect_mode == BW_ASPECT_HOR_PLUS && cfg->live_virt_w > 640)
                 ? cfg->live_virt_w : 640;
    int32_t hud_w = (vw > 640 && cfg && cfg->hud_layout == BW_HUD_EDGE) ? vw : 640;

    uintptr_t world_vp = *(volatile uintptr_t*)0x004f8a50u;
    uintptr_t hud_vp   = *(volatile uintptr_t*)0x004f8920u;

    if (world_vp >= 0x00010000u) {
        *(volatile int16_t*)(world_vp + 0x10u) = (int16_t)vw;
        *(volatile float*)(world_vp + 0x34u)   = (float)vw;
        *(volatile int16_t*)(world_vp + 0x3cu) = (int16_t)(vw >> 1);
        /* Keep 1:1 square pixels (0x2000 == 2.0x from PS1 320x240 to 640x480 base) */
        *(volatile int16_t*)(world_vp + 0x6cu) = 0x2000;
        *(volatile int16_t*)(world_vp + 0x74u) = 0x2000;
    }
    if (hud_vp >= 0x00010000u) {
        int16_t prev_hw = *(volatile int16_t*)(hud_vp + 0x10u);
        *(volatile int16_t*)(hud_vp + 0x10u) = (int16_t)hud_w;
        *(volatile float*)(hud_vp + 0x34u)   = (float)hud_w;
        *(volatile int16_t*)(hud_vp + 0x3cu) = (int16_t)(hud_w >> 1);
        *(volatile int16_t*)(hud_vp + 0x6cu) = 0x2000;
        *(volatile int16_t*)(hud_vp + 0x74u) = 0x2000;

        /* Keep right-edge enemy layered HP bar (FUN_00456650) anchored to hud_w - 0x14 / hud_w - 0x13 */
        if (in_3d && prev_hw != (int16_t)hud_w) {
            for (int layer = 0; layer < 5; layer++) {
                for (int buf = 0; buf < 2; buf++) {
                    uintptr_t p = 0x004ec4a8u + (uint32_t)layer * 0x48u + (uint32_t)buf * 0x24u;
                    *(volatile int16_t*)(p + 0x10u) = (int16_t)(hud_w - 0x14);
                    *(volatile int16_t*)(p + 0x18u) = (int16_t)(hud_w - 0x14);
                }
            }
            for (int buf = 0; buf < 2; buf++) {
                uintptr_t bg = 0x004ebb08u + (uint32_t)buf * 0x24u;
                *(volatile int16_t*)(bg + 0x10u) = (int16_t)(hud_w - 0x13);
                *(volatile int16_t*)(bg + 0x18u) = (int16_t)(hud_w - 0x13);
            }
        }
    }
}

/* Lifted C99 terrain visibility frustum trapezoid builder (replaces FUN_00433bb0 @ VA 0x00433bb0 / Raw 0x032fb0).
 * Scales the 4 frustum trapezoid horizontal corners for Hor+ Widescreen while strictly enforcing
 * BW.EXE's 32x32 terrain ring-buffer bound (FUN_00410ef0 / FUN_004584e0: Z_span <= 31, X_span <= 31 tiles)
 * so near terrain can NEVER be truncated into a black void at any camera yaw! */
static void __cdecl hook_build_terrain_frustum(int param_1) {
    sync_hor_plus_viewports();
    const BwRuntimeConfig* cfg = BwCore_GetConfig();
    int32_t vw = (cfg && cfg->aspect_mode == BW_ASPECT_HOR_PLUS && cfg->live_virt_w > 640)
                 ? cfg->live_virt_w : 640;
    float scale = (vw > 640) ? ((float)vw / 640.0f) : 1.0f;
    float f_far_x  = 3500.0f * scale;
    float f_near_x = 140.0f * scale;
    if (f_far_x > 4200.0f)  f_far_x  = 4200.0f;
    if (f_near_x > 320.0f)  f_near_x = 320.0f;

    *(volatile uint32_t*)(param_1 + 0x10) = 1u;
    *(volatile int16_t*)(param_1 + 0xa4)  = 4;
    uint16_t orig_far_z = *(volatile uint16_t*)(param_1 + 4);
    float f_far_z = (float)orig_far_z;

    uintptr_t world_vp = *(volatile uintptr_t*)0x004f8a50u;
    uintptr_t cam_fr   = *(volatile uintptr_t*)(world_vp + 0x68u);
    uintptr_t gte_ctrl = *(volatile uintptr_t*)0x004c45ccu;
    uintptr_t gte_data = *(volatile uintptr_t*)0x004c45c8u;
    for (int i = 0; i < 8; i++) {
        *(volatile uint32_t*)(gte_ctrl + (uint32_t)i * 4u) = *(volatile uint32_t*)(cam_fr + 0x60u + (uint32_t)i * 4u);
    }

    typedef void (__cdecl *fn_gte_rtir_t)(void);
    fn_gte_rtir_t gte_rtir = (fn_gte_rtir_t)0x00483b90u;
    const uint32_t dst_off[4] = { 0x34u, 0x44u, 0x54u, 0x64u };

    /* Up to 2 passes: if the transformed trapezoid exceeds BW.EXE's 32-tile scanline cap
     * (FUN_004584e0 clamps DAT_0050ca2c to 0x20, which chops off near terrain!), tighten far_z/far_x
     * proportionally so all 4 corners stay strictly inside 31 tiles at every camera yaw (0..360 deg). */
    for (int pass = 0; pass < 2; pass++) {
        int16_t far_x  = (int16_t)f_far_x;
        int16_t near_x = (int16_t)f_near_x;
        uint16_t far_z = (uint16_t)f_far_z;
        const int16_t cx[4]  = { (int16_t)-far_x, far_x, near_x, (int16_t)-near_x };
        const uint16_t cz[4] = { far_z, far_z, 10u, 10u };

        int32_t min_x =  0x7FFFFFFF, max_x = -0x7FFFFFFF;
        int32_t min_z =  0x7FFFFFFF, max_z = -0x7FFFFFFF;
        for (int k = 0; k < 4; k++) {
            *(volatile uint32_t*)(gte_data + 0u) = (uint32_t)(uint16_t)cx[k];
            *(volatile uint32_t*)(gte_data + 4u) = (uint32_t)cz[k];
            gte_rtir();
            int32_t wx = *(volatile int32_t*)(gte_data + 0x64u);
            int32_t wz = *(volatile int32_t*)(gte_data + 0x6cu);
            *(volatile int32_t*)(param_1 + dst_off[k] + 0u) = wx;
            *(volatile uint32_t*)(param_1 + dst_off[k] + 4u) = 0u;
            *(volatile int32_t*)(param_1 + dst_off[k] + 8u) = wz;
            if (wx < min_x) min_x = wx;
            if (wx > max_x) max_x = wx;
            if (wz < min_z) min_z = wz;
            if (wz > max_z) max_z = wz;
        }
        int32_t z_tiles = (max_z >> 8) - (min_z >> 8) + 1;
        int32_t x_tiles = (max_x >> 8) - (min_x >> 8) + 1;
        int32_t worst = (z_tiles > x_tiles) ? z_tiles : x_tiles;
        if (worst <= 31 || pass == 1) break;
        float shrink = 30.0f / (float)worst;
        f_far_x *= shrink;
        f_far_z *= shrink;
    }
    *(volatile int16_t*)(param_1 + 0xa4) = 4;
}

typedef struct BwInterpXform {
    int16_t  m[9];
    int32_t  t[3];
    int      valid;
} BwInterpXform;

static BwInterpXform s_cam_prev, s_cam_curr;
static BwInterpXform s_pl_prev[BW_MAX_SLOTS], s_pl_curr[BW_MAX_SLOTS];
static LARGE_INTEGER s_qpc_freq;
static LARGE_INTEGER s_last_tick_qpc;
static int           s_qpc_ready = 0;

static void read_mr_xform(uintptr_t frame_va, BwInterpXform* out) {
    const volatile int16_t* mp = (const volatile int16_t*)(frame_va + 0x60u);
    const volatile int32_t* tp = (const volatile int32_t*)(frame_va + 0x74u);
    for (int i = 0; i < 9; i++) out->m[i] = mp[i];
    for (int i = 0; i < 3; i++) out->t[i] = tp[i];
    out->valid = 1;
}

static void write_mr_xform(uintptr_t frame_va, const BwInterpXform* in) {
    volatile int16_t* mp = (volatile int16_t*)(frame_va + 0x60u);
    volatile int32_t* tp = (volatile int32_t*)(frame_va + 0x74u);
    for (int i = 0; i < 9; i++) mp[i] = in->m[i];
    for (int i = 0; i < 3; i++) tp[i] = in->t[i];
}

static void apply_lerped_xform(uintptr_t frame_va, const BwInterpXform* a, const BwInterpXform* b, float alpha) {
    if (!a->valid || !b->valid) return;
    /* Skip interpolation on teleports / respawns (> 400 world units in 1 tick) */
    int32_t dx = b->t[0] - a->t[0];
    int32_t dy = b->t[1] - a->t[1];
    int32_t dz = b->t[2] - a->t[2];
    if (dx * dx + dy * dy + dz * dz > 400 * 400) return;

    BwInterpXform out;
    out.valid = 1;
    for (int i = 0; i < 3; i++) {
        out.t[i] = a->t[i] + (int32_t)((float)(b->t[i] - a->t[i]) * alpha);
    }
    /* Orthonormalized row-wise 3x3 rotation lerp (smooth, drift-free fixed-point 12-bit basis) */
    for (int r = 0; r < 3; r++) {
        float x = (float)a->m[r * 3 + 0] + (float)(b->m[r * 3 + 0] - a->m[r * 3 + 0]) * alpha;
        float y = (float)a->m[r * 3 + 1] + (float)(b->m[r * 3 + 1] - a->m[r * 3 + 1]) * alpha;
        float z = (float)a->m[r * 3 + 2] + (float)(b->m[r * 3 + 2] - a->m[r * 3 + 2]) * alpha;
        float len = sqrtf(x * x + y * y + z * z);
        if (len > 1.0f) {
            float inv = 4096.0f / len;
            out.m[r * 3 + 0] = (int16_t)(x * inv);
            out.m[r * 3 + 1] = (int16_t)(y * inv);
            out.m[r * 3 + 2] = (int16_t)(z * inv);
        } else {
            out.m[r * 3 + 0] = b->m[r * 3 + 0];
            out.m[r * 3 + 1] = b->m[r * 3 + 1];
            out.m[r * 3 + 2] = b->m[r * 3 + 2];
        }
    }
    write_mr_xform(frame_va, &out);
}

/* Decoupled 60 / 120+ FPS Render Interpolation hook replacing FUN_004761b0 (VA 0x004761b0 / Raw 0x0755b0).
 * Authoritative 30 Hz simulation, cooldowns, 40s pickup timers, and netcode cadence are 100% untouched;
 * between 30 Hz ticks, renders interpolated camera + player sub-frames and restores exact curr state! */
static int __cdecl hook_wait_30hz_tick(void) {
    if (!s_qpc_ready) {
        QueryPerformanceFrequency(&s_qpc_freq);
        QueryPerformanceCounter(&s_last_tick_qpc);
        s_qpc_ready = 1;
    }

    const BwRuntimeConfig* cfg = BwCore_GetConfig();
    int fps_mode = cfg ? cfg->fps_mode : BW_FPS_60;
    int in_3d    = (*(volatile int16_t*)0x00508c8cu == 2) ? 1 : 0;
    int paused   = (*(volatile uint32_t*)0x004f8934u != 0u) ? 1 : 0;
    int allow_interp = (in_3d && !paused && fps_mode >= BW_FPS_60 &&
                        (!cfg || cfg->cli_verify_frames == 0 || (!cfg->cli_net_host && !cfg->cli_net_join))) ? 1 : 0;

    uintptr_t world_vp = *(volatile uintptr_t*)0x004f8a50u;
    uintptr_t hud_vp   = *(volatile uintptr_t*)0x004f8920u;
    uintptr_t cam_fr   = (world_vp >= 0x00010000u) ? *(volatile uintptr_t*)(world_vp + 0x68u) : 0u;
    uint32_t  mp_cnt   = g_bw_match.active ? *(volatile uint32_t*)VA_MP_PLAYER_COUNT : 1u;
    if (mp_cnt < 1u) mp_cnt = 1u;
    if (mp_cnt > BW_MAX_SLOTS) mp_cnt = BW_MAX_SLOTS;

    if (allow_interp && cam_fr >= 0x00010000u && hud_vp >= 0x00010000u) {
        s_cam_prev = s_cam_curr;
        read_mr_xform(cam_fr, &s_cam_curr);
        for (uint32_t i = 0; i < mp_cnt; i++) {
            s_pl_prev[i] = s_pl_curr[i];
            read_mr_xform(0x0050abe0u + i * 0x674u + 0x24u, &s_pl_curr[i]);
        }

        if (s_cam_prev.valid && *(volatile int32_t*)0x004bb51cu == 0) {
            typedef void (__cdecl *fn_void_t)(void);
            typedef void (__cdecl *fn_int_t)(int);
            typedef void (__cdecl *fn_vp_t)(uintptr_t);
            typedef void (__cdecl *fn_hud_t)(uintptr_t, uintptr_t);
            fn_void_t fn_upd_vp  = (fn_void_t)0x00459d30u; /* MRUpdateViewportRenderMatrices */
            fn_void_t fn_frustum = (fn_void_t)0x004634e0u; /* Build terrain frustum scanlines */
            fn_vp_t   fn_shadow  = (fn_vp_t)0x0044def0u;   /* Player shadow */
            fn_void_t fn_sky     = (fn_void_t)0x0047fd80u; /* Sky & stars */
            fn_int_t  fn_terrain = (fn_int_t)0x00410bd0u;  /* Terrain OT population */
            fn_hud_t  fn_hud     = (fn_hud_t)0x00452110u;  /* HUD bars & minimap */
            fn_vp_t   fn_rvp     = (fn_vp_t)0x004597e0u;   /* MRRenderViewport */
            fn_void_t fn_post    = (fn_void_t)0x0040b110u; /* Post-render */
            fn_void_t fn_swap    = (fn_void_t)0x00481430u; /* MRSwapDisplay */
            fn_void_t fn_clear   = (fn_void_t)0x00481580u; /* MRClearOTs */
            uintptr_t p0_ptr     = *(volatile uintptr_t*)0x004b19fcu;

            double tick_sec = 1.0 / 30.0;
            double sub_step = 1.0 / 60.0;
            int max_sub     = 1;
            int sub_drawn   = 0;

            while (*(volatile int32_t*)0x004bb51cu == 0) {
                LARGE_INTEGER now;
                QueryPerformanceCounter(&now);
                double dt = (double)(now.QuadPart - s_last_tick_qpc.QuadPart) / (double)s_qpc_freq.QuadPart;
                if (sub_drawn < max_sub && dt >= sub_step * (double)(sub_drawn + 1) && dt < tick_sec * 0.90) {
                    float alpha = (float)(dt / tick_sec);
                    if (alpha < 0.05f) alpha = 0.05f;
                    if (alpha > 0.95f) alpha = 0.95f;

                    apply_lerped_xform(cam_fr, &s_cam_prev, &s_cam_curr, alpha);
                    for (uint32_t i = 0; i < mp_cnt; i++) {
                        apply_lerped_xform(0x0050abe0u + i * 0x674u + 0x24u, &s_pl_prev[i], &s_pl_curr[i], alpha);
                    }
                    /* Populate COMPLETE interpolated frame (matrices + frustum + shadow + sky + terrain + HUD + meshes)
                     * BEFORE swapping display, then clear OT for the next sub-frame / authoritative 30 Hz tick! */
                    fn_upd_vp();
                    fn_frustum();
                    if (p0_ptr >= 0x00010000u) fn_shadow(p0_ptr);
                    fn_sky();
                    fn_terrain(0x1300);
                    if (p0_ptr >= 0x00010000u) fn_hud(hud_vp, p0_ptr);
                    fn_rvp(hud_vp);
                    fn_rvp(world_vp);
                    fn_post();
                    fn_swap();
                    fn_clear();
                    /* Re-link pure pre-wait OT elements (sky gradient + reticle + projectiles) into the
                     * freshly cleared OT so the next sub-frame / authoritative 30 Hz tick has zero flicker! */
                    if (p0_ptr >= 0x00010000u) {
                        ((void (__cdecl *)(int, uintptr_t))0x0047f550u)(5, p0_ptr);
                        ((void (__cdecl *)(uintptr_t))0x00421090u)(p0_ptr);
                    }
                    ((void (__cdecl *)(uintptr_t))0x00420f30u)(*(volatile uintptr_t*)0x0050cb6cu);
                    ((void (__cdecl *)(uintptr_t))0x00420f30u)(*(volatile uintptr_t*)0x0050cb64u);
                    ((void (__cdecl *)(uintptr_t))0x00420f30u)(*(volatile uintptr_t*)0x0050cb68u);
                    sub_drawn++;
                } else {
                    Sleep(1);
                }
            }
            /* Restore exact authoritative 30 Hz simulation transforms, viewport matrices & frustum! */
            write_mr_xform(cam_fr, &s_cam_curr);
            for (uint32_t i = 0; i < mp_cnt; i++) {
                write_mr_xform(0x0050abe0u + i * 0x674u + 0x24u, &s_pl_curr[i]);
            }
            if (sub_drawn > 0) {
                fn_upd_vp();
                fn_frustum();
            }
        }
    } else {
        s_cam_curr.valid = 0;
        for (int i = 0; i < BW_MAX_SLOTS; i++) s_pl_curr[i].valid = 0;
        while (*(volatile int32_t*)0x004bb51cu == 0) {
            Sleep(1);
        }
    }

    QueryPerformanceCounter(&s_last_tick_qpc);
    int32_t ticks = *(volatile int32_t*)0x004bb51cu;
    *(volatile int32_t*)0x004bb51cu = 0;
    return ticks;
}

/* Verified VA 0x00448830 (Raw 0x047c30): CALL 0x0044d210 (SpawnAllPlayers) inside FUN_00448710.
 * On Bonus SP/Boss Arenas (arena_idx 7..9), retail OBJS only has 1 SP spawn; populate all 4 MP spawn pads
 * (0x0050c5b0, stride 0x10) from extracted g_bw_arenas[arena_idx].spawns[0..3] before SpawnAllPlayers runs! */
static void __cdecl hook_spawn_all_players(void* p) {
    if (g_bw_match.active && g_bw_match.arena_idx >= 7 && g_bw_match.arena_idx < BW_ARENA_COUNT) {
        const BwArenaNavData* ar = &g_bw_arenas[g_bw_match.arena_idx];
        for (int i = 0; i < 4; i++) {
            int16_t* sp = (int16_t*)(0x0050c5b0u + (uint32_t)i * 0x10u);
            sp[0] = (int16_t)ar->spawns[i].x;
            sp[1] = (int16_t)ar->spawns[i].y;
            sp[2] = (int16_t)ar->spawns[i].z;
            sp[3] = 0;
            sp[4] = 0; sp[5] = (int16_t)(i * 1024); sp[6] = 0; sp[7] = 0;
        }
        *(volatile int16_t*)0x004f8928u = 4;
        BwCore_Log("[BonusArena] Populated 4 MP spawn pads for %s (level_id=%d)\n", ar->name, ar->level_id);
    }
    ((void (__cdecl *)(void*))0x0044d210u)(p);
}

void bw_bots_install_hooks(void) {
    if (s_hooks_installed) return;
    s_hooks_installed = 1;

    static const uint8_t b_start_timer[8] = { 0x53, 0xe8, 0xaa, 0x00, 0x00, 0x00, 0x68, 0x0c };
    static const uint8_t b_stop_timer[8]  = { 0x53, 0x8b, 0x0d, 0x64, 0x07, 0x4b, 0x00, 0xc7 };
    static const uint8_t b_mn_init[8]     = { 0x53, 0x56, 0xe8, 0xf9, 0x00, 0x00, 0x00, 0x8b };
    static const uint8_t b_mn_shutdown[8] = { 0x83, 0xec, 0x04, 0x53, 0x56, 0xe8, 0xe6, 0x1d };
    static const uint8_t b_send_unrel[8]  = { 0x8b, 0x44, 0x24, 0x08, 0x8b, 0x4c, 0x24, 0x04 };
    static const uint8_t b_destroy_pl[8]  = { 0x56, 0x68, 0xf4, 0x0a, 0x4b, 0x00, 0xe8, 0x25 };
    static const uint8_t b_close_sess[8]  = { 0x53, 0x56, 0x68, 0x18, 0x0c, 0x4b, 0x00, 0xe8 };
    static const uint8_t b_recv_poll[8]   = { 0x83, 0xec, 0x04, 0xa1, 0x90, 0x07, 0x4b, 0x00 };
    static const uint8_t b_mp_setup[8]    = { 0x83, 0xec, 0x04, 0x53, 0x56, 0x57, 0x8b, 0x35 };
    static const uint8_t b_lang_sel[8]    = { 0x81, 0xec, 0xec, 0x00, 0x00, 0x00, 0x66, 0xc7 };
    static const uint8_t b_frontend[8]    = { 0xe8, 0xfb, 0xdb, 0x06, 0x00, 0x8b, 0x0d, 0x18 };
    /* VA 0x0045102e (Raw 0x05042e): CALL 0x0044f500 inside UpdateRemotePlayer (0x00450f30) */
    static const uint8_t b_rem_anim[5]    = { 0xe8, 0xcd, 0xe4, 0xff, 0xff };
    /* VA 0x00450d94 (Raw 0x050194): CALL 0x0044f450 (TeleportPlayerToPos) inside ApplyPlayerDamageOrDeath */
    static const uint8_t b_respawn_tp[5]  = { 0xe8, 0xb7, 0xe6, 0xff, 0xff };
    /* VA 0x00448830 (Raw 0x047c30): CALL 0x0044d210 (SpawnAllPlayers) for Bonus MP Arena 4-pad setup */
    static const uint8_t b_spawn_all[5]   = { 0xe8, 0xdb, 0x49, 0x00, 0x00 };
    /* VA 0x00433bb0 (Raw 0x032fb0): BuildTerrainFrustum trapezoid for Hor+ Widescreen */
    static const uint8_t b_frustum[10]    = { 0x83, 0xec, 0x20, 0x66, 0xc7, 0x44, 0x24, 0x00, 0x54, 0xf2 };
    /* VA 0x004761b0 (Raw 0x0755b0): WaitFor30HzTick for decoupled 60/120+ FPS render interpolation */
    static const uint8_t b_wait30[8]      = { 0xa1, 0x1c, 0xb5, 0x4b, 0x00, 0x85, 0xc0, 0x75 };
    /* VA 0x00417750 (Raw 0x016b50): Frontend Options Menu entry */
    static const uint8_t b_fe_options[8]  = { 0x56, 0x68, 0xc4, 0xee, 0x4a, 0x00, 0x68, 0x94 };

    int ok = 1;
    ok &= bw_patch_verified_call(0x00448830u,         b_spawn_all,   5,  (void*)hook_spawn_all_players);
    ok &= bw_patch_verified_jmp(0x00433bb0u,          b_frustum,     10, (void*)hook_build_terrain_frustum);
    ok &= bw_patch_verified_jmp(0x004761b0u,          b_wait30,      8,  (void*)hook_wait_30hz_tick);
    ok &= bw_patch_verified_jmp(0x00417750u,          b_fe_options,  8,  (void*)hook_frontend_options);
    ok &= bw_patch_verified_call(0x00450d94u,         b_respawn_tp,  5, (void*)hook_human_respawn_teleport);
    /* VA 0x0044ffe3 (Raw 0x04f3e3): CALL 0x0044f500 inside UpdateLocalPlayer (0x0044fba0) */
    static const uint8_t b_loc_anim[5]    = { 0xe8, 0x18, 0xf5, 0xff, 0xff };
    ok &= bw_patch_verified_call(0x0045102eu,         b_rem_anim,    5, (void*)hook_remote_update_anim_state);
    ok &= bw_patch_verified_call(0x0044ffe3u,         b_loc_anim,    5, (void*)hook_local_update_anim_state);
    ok &= bw_patch_verified_jmp(VA_LANG_SELECT,       b_lang_sel,    8, (void*)hook_lang_select_us);
    ok &= bw_patch_verified_jmp(VA_MN_START_TIMER,    b_start_timer, 8, (void*)hook_mn_start_timer);
    ok &= bw_patch_verified_jmp(VA_MN_STOP_TIMER,     b_stop_timer,  8, (void*)hook_mn_stop_timer);
    ok &= bw_patch_verified_jmp(VA_MN_INIT,           b_mn_init,     8, (void*)hook_mn_init);
    ok &= bw_patch_verified_jmp(VA_MN_SHUTDOWN,       b_mn_shutdown, 8, (void*)hook_mn_shutdown);
    ok &= bw_patch_verified_jmp(VA_MN_SEND_ALL_UNREL, b_send_unrel,  8, (void*)hook_mn_send_all_unrel);
    ok &= bw_patch_verified_jmp(VA_MN_DESTROY_PLAYER, b_destroy_pl,  8, (void*)hook_mn_destroy_player);
    ok &= bw_patch_verified_jmp(VA_MN_CLOSE_SESSION,  b_close_sess,  8, (void*)hook_mn_close_session);
    ok &= bw_patch_verified_jmp(VA_MN_RECEIVE_POLL,   b_recv_poll,   8, (void*)hook_mn_receive_poll);
    ok &= bw_patch_verified_jmp(VA_MP_SETUP_FLOW,     b_mp_setup,    8, (void*)hook_mp_setup_flow);

    const BwRuntimeConfig* cfg = BwCore_GetConfig();
    if (cfg && (cfg->cli_skirmish || cfg->cli_net_host || cfg->cli_net_join)) {
        ok &= bw_patch_verified_jmp(VA_FRONTEND_LOOP, b_frontend, 8, (void*)hook_frontend_loop_skirmish);
    } else if (cfg && cfg->cli_sp_level >= 0) {
        ok &= bw_patch_verified_jmp(VA_FRONTEND_LOOP, b_frontend, 8, (void*)hook_frontend_loop_sp);
    }

    BwCore_Log("[Bots] Phase 2B MN* & MPSetupFlow hooks installed (all_ok=%d)\n", ok);
}

void bw_bots_shutdown(void) {
    cleanup_offline_session("Shutdown");
}

/* --- Exported Cross-DLL Overlay & Telemetry API --- */

void __cdecl BwCore_RegisterOverlayCallbacks(BwOverlayPresentFn present_cb, BwOverlayRenderFn render_cb) {
    s_overlay_present_cb = present_cb;
    s_overlay_render_cb  = render_cb;
}

void __cdecl BwCore_SetOverlayModal(int modal) {
    s_overlay_modal = modal ? 1 : 0;
}

int __cdecl BwCore_IsOverlayModal(void) {
    if (s_overlay_modal || bw_settings_menu_is_open()) return 1;
    if (s_modal_release_until_ms != 0u) {
        if ((int32_t)(s_modal_release_until_ms - GetTickCount()) > 0) return 1;
        s_modal_release_until_ms = 0u;
    }
    return 0;
}

int __cdecl BwCore_IsGameplayFrozen(void) {
    return (g_bw_match.active && (g_bw_hud.prematch_ticks > 0 || g_bw_hud.human_respawn_ticks > 0)) ? 1 : 0;
}

int __cdecl BwCore_IsArenaActive(void) {
    const BwRuntimeConfig* cfg = BwCore_GetConfig();
    if (cfg && cfg->cli_sp_level >= 0 && !cfg->cli_skirmish) {
        /* Single-player 3D mission active once g_GameState == 2 and player0 char_stats (+0x1d4) is bound */
        return (*(volatile int16_t*)0x00508c8cu == 2 &&
                *(volatile uint32_t*)(0x0050abe0u + 0x1d4u) != 0u) ? 1 : 0;
    }
    /* Only report arena active once loading bar finishes and 0x004746d0 starts the 3D match */
    return (g_bw_match.active && *(volatile uint32_t*)VA_MP_MATCH_STARTED != 0u) ? 1 : 0;
}

void __cdecl BwCore_FlushTelemetry(void) {
    bw_telemetry_flush(NULL);
}

void __cdecl BwCore_WriteUserDump(const char* json_path, uint32_t frame_count) {
    bw_telemetry_write_user_dump(json_path, frame_count);
    show_hud_toast("DUMP SAVED (F12)");
}

const void* __cdecl BwCore_GetSkirmishHudState(void) {
    bw_bots_on_frame_tick();
    if (g_bw_hud.toast_ticks > 0) g_bw_hud.toast_ticks--;
    if (g_bw_hud.damage_flash_ticks > 0) {
        g_bw_hud.damage_flash_ticks--;
        if (g_bw_hud.damage_flash_ticks == 0) g_bw_hud.damage_flash_dir = 0;
    }
    if (g_bw_hud.hit_confirm_ticks > 0) g_bw_hud.hit_confirm_ticks--;
    for (int i = 0; i < BW_KILL_FEED_COUNT; i++) {
        if (g_bw_hud.kill_feed[i].ticks > 0) g_bw_hud.kill_feed[i].ticks--;
    }
    return &g_bw_hud;
}
