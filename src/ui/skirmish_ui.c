#include "ui/skirmish_ui.h"
#include <windows.h>
#include <GL/gl.h>
#include <ctype.h>
#include <stdio.h>
#include <string.h>

/* Compact 5x7 uppercase/digit/symbol bitmap font (each byte = 5-bit row, 7 rows) */
static void get_glyph_5x7(char ch, uint8_t rows[7]) {
    memset(rows, 0, 7);
    ch = (char)toupper((unsigned char)ch);
    switch (ch) {
        case 'A': { static const uint8_t g[7]={0x0E,0x11,0x11,0x1F,0x11,0x11,0x11}; memcpy(rows,g,7); break; }
        case 'B': { static const uint8_t g[7]={0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E}; memcpy(rows,g,7); break; }
        case 'C': { static const uint8_t g[7]={0x0E,0x11,0x10,0x10,0x10,0x11,0x0E}; memcpy(rows,g,7); break; }
        case 'D': { static const uint8_t g[7]={0x1E,0x11,0x11,0x11,0x11,0x11,0x1E}; memcpy(rows,g,7); break; }
        case 'E': { static const uint8_t g[7]={0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F}; memcpy(rows,g,7); break; }
        case 'F': { static const uint8_t g[7]={0x1F,0x10,0x10,0x1E,0x10,0x10,0x10}; memcpy(rows,g,7); break; }
        case 'G': { static const uint8_t g[7]={0x0E,0x11,0x10,0x13,0x11,0x11,0x0F}; memcpy(rows,g,7); break; }
        case 'H': { static const uint8_t g[7]={0x11,0x11,0x11,0x1F,0x11,0x11,0x11}; memcpy(rows,g,7); break; }
        case 'I': { static const uint8_t g[7]={0x0E,0x04,0x04,0x04,0x04,0x04,0x0E}; memcpy(rows,g,7); break; }
        case 'J': { static const uint8_t g[7]={0x07,0x02,0x02,0x02,0x12,0x12,0x0C}; memcpy(rows,g,7); break; }
        case 'K': { static const uint8_t g[7]={0x11,0x12,0x14,0x18,0x14,0x12,0x11}; memcpy(rows,g,7); break; }
        case 'L': { static const uint8_t g[7]={0x10,0x10,0x10,0x10,0x10,0x10,0x1F}; memcpy(rows,g,7); break; }
        case 'M': { static const uint8_t g[7]={0x11,0x1B,0x15,0x15,0x11,0x11,0x11}; memcpy(rows,g,7); break; }
        case 'N': { static const uint8_t g[7]={0x11,0x19,0x15,0x13,0x11,0x11,0x11}; memcpy(rows,g,7); break; }
        case 'O': { static const uint8_t g[7]={0x0E,0x11,0x11,0x11,0x11,0x11,0x0E}; memcpy(rows,g,7); break; }
        case 'P': { static const uint8_t g[7]={0x1E,0x11,0x11,0x1E,0x10,0x10,0x10}; memcpy(rows,g,7); break; }
        case 'Q': { static const uint8_t g[7]={0x0E,0x11,0x11,0x11,0x15,0x12,0x0D}; memcpy(rows,g,7); break; }
        case 'R': { static const uint8_t g[7]={0x1E,0x11,0x11,0x1E,0x14,0x12,0x11}; memcpy(rows,g,7); break; }
        case 'S': { static const uint8_t g[7]={0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E}; memcpy(rows,g,7); break; }
        case 'T': { static const uint8_t g[7]={0x1F,0x04,0x04,0x04,0x04,0x04,0x04}; memcpy(rows,g,7); break; }
        case 'U': { static const uint8_t g[7]={0x11,0x11,0x11,0x11,0x11,0x11,0x0E}; memcpy(rows,g,7); break; }
        case 'V': { static const uint8_t g[7]={0x11,0x11,0x11,0x11,0x11,0x0A,0x04}; memcpy(rows,g,7); break; }
        case 'W': { static const uint8_t g[7]={0x11,0x11,0x11,0x15,0x15,0x1B,0x11}; memcpy(rows,g,7); break; }
        case 'X': { static const uint8_t g[7]={0x11,0x11,0x0A,0x04,0x0A,0x11,0x11}; memcpy(rows,g,7); break; }
        case 'Y': { static const uint8_t g[7]={0x11,0x11,0x0A,0x04,0x04,0x04,0x04}; memcpy(rows,g,7); break; }
        case 'Z': { static const uint8_t g[7]={0x1F,0x01,0x02,0x04,0x08,0x10,0x1F}; memcpy(rows,g,7); break; }
        case '0': { static const uint8_t g[7]={0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}; memcpy(rows,g,7); break; }
        case '1': { static const uint8_t g[7]={0x04,0x0C,0x04,0x04,0x04,0x04,0x0E}; memcpy(rows,g,7); break; }
        case '2': { static const uint8_t g[7]={0x0E,0x11,0x01,0x06,0x08,0x10,0x1F}; memcpy(rows,g,7); break; }
        case '3': { static const uint8_t g[7]={0x1E,0x01,0x01,0x0E,0x01,0x01,0x1E}; memcpy(rows,g,7); break; }
        case '4': { static const uint8_t g[7]={0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}; memcpy(rows,g,7); break; }
        case '5': { static const uint8_t g[7]={0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E}; memcpy(rows,g,7); break; }
        case '6': { static const uint8_t g[7]={0x0E,0x10,0x1E,0x11,0x11,0x11,0x0E}; memcpy(rows,g,7); break; }
        case '7': { static const uint8_t g[7]={0x1F,0x01,0x02,0x04,0x08,0x08,0x08}; memcpy(rows,g,7); break; }
        case '8': { static const uint8_t g[7]={0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E}; memcpy(rows,g,7); break; }
        case '9': { static const uint8_t g[7]={0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C}; memcpy(rows,g,7); break; }
        case ':': { static const uint8_t g[7]={0x00,0x04,0x04,0x00,0x04,0x04,0x00}; memcpy(rows,g,7); break; }
        case '-': { static const uint8_t g[7]={0x00,0x00,0x00,0x1F,0x00,0x00,0x00}; memcpy(rows,g,7); break; }
        case '/': { static const uint8_t g[7]={0x01,0x02,0x02,0x04,0x08,0x08,0x10}; memcpy(rows,g,7); break; }
        case '(': { static const uint8_t g[7]={0x02,0x04,0x08,0x08,0x08,0x04,0x02}; memcpy(rows,g,7); break; }
        case ')': { static const uint8_t g[7]={0x08,0x04,0x02,0x02,0x02,0x04,0x08}; memcpy(rows,g,7); break; }
        case '<': { static const uint8_t g[7]={0x02,0x04,0x08,0x10,0x08,0x04,0x02}; memcpy(rows,g,7); break; }
        case '>': { static const uint8_t g[7]={0x08,0x04,0x02,0x01,0x02,0x04,0x08}; memcpy(rows,g,7); break; }
        case '.': { static const uint8_t g[7]={0x00,0x00,0x00,0x00,0x00,0x04,0x04}; memcpy(rows,g,7); break; }
        case '[': { static const uint8_t g[7]={0x0E,0x08,0x08,0x08,0x08,0x08,0x0E}; memcpy(rows,g,7); break; }
        case ']': { static const uint8_t g[7]={0x0E,0x02,0x02,0x02,0x02,0x02,0x0E}; memcpy(rows,g,7); break; }
        case ';': { static const uint8_t g[7]={0x00,0x04,0x04,0x00,0x04,0x04,0x08}; memcpy(rows,g,7); break; }
        case ',': { static const uint8_t g[7]={0x00,0x00,0x00,0x00,0x04,0x04,0x08}; memcpy(rows,g,7); break; }
        case '=': { static const uint8_t g[7]={0x00,0x00,0x1F,0x00,0x1F,0x00,0x00}; memcpy(rows,g,7); break; }
        case '+': { static const uint8_t g[7]={0x00,0x04,0x04,0x1F,0x04,0x04,0x00}; memcpy(rows,g,7); break; }
        case '*': { static const uint8_t g[7]={0x00,0x15,0x0E,0x1F,0x0E,0x15,0x00}; memcpy(rows,g,7); break; }
        case '\'':{ static const uint8_t g[7]={0x04,0x04,0x08,0x00,0x00,0x00,0x00}; memcpy(rows,g,7); break; }
        case '\\':{ static const uint8_t g[7]={0x10,0x08,0x08,0x04,0x02,0x02,0x01}; memcpy(rows,g,7); break; }
        case '`': { static const uint8_t g[7]={0x08,0x04,0x00,0x00,0x00,0x00,0x00}; memcpy(rows,g,7); break; }
        default: break;
    }
}

static void draw_rect(float x, float y, float w, float h, float r, float g, float b, float a) {
    glColor4f(r, g, b, a);
    glBegin(GL_QUADS);
    glVertex2f(x, y);
    glVertex2f(x + w, y);
    glVertex2f(x + w, y + h);
    glVertex2f(x, y + h);
    glEnd();
}

static void draw_text(float x, float y, float scale, const char* text, float r, float g, float b, float a) {
    if (!text) return;
    glColor4f(r, g, b, a);
    glBegin(GL_QUADS);
    float cx = x;
    for (const char* p = text; *p; p++) {
        uint8_t rows[7];
        get_glyph_5x7(*p, rows);
        for (int ry = 0; ry < 7; ry++) {
            uint8_t bits = rows[ry];
            for (int rx = 0; rx < 5; rx++) {
                if (bits & (1u << (4 - rx))) {
                    float px = cx + rx * scale;
                    float py = y + ry * scale;
                    glVertex2f(px, py);
                    glVertex2f(px + scale, py);
                    glVertex2f(px + scale, py + scale);
                    glVertex2f(px, py + scale);
                }
            }
        }
        cx += 6.0f * scale;
    }
    glEnd();
}

static float measure_text_w(const char* text, float scale) {
    if (!text) return 0.0f;
    size_t n = strlen(text);
    return n > 0 ? ((float)n * 6.0f - 1.0f) * scale : 0.0f;
}

static void draw_text_right(float right_x, float y, float scale, const char* text, float r, float g, float b, float a) {
    float w = measure_text_w(text, scale);
    draw_text(right_x - w, y, scale, text, r, g, b, a);
}

static void draw_text_center(float cx, float y, float scale, const char* text, float r, float g, float b, float a) {
    float w = measure_text_w(text, scale);
    draw_text(cx - w * 0.5f, y, scale, text, r, g, b, a);
}

static void render_skirmish_hub(const BwSkirmishHudState* hud) {
    static const char* const diff_names[3] = { "EASY", "NORMAL", "HARD" };
    static const char* const kind_names[4] = { "OPEN", "HUMAN", "AI BOT", "CLOSED" };

    /* Full translucent backdrop + centered modern panel */
    draw_rect(0.0f, 0.0f, 640.0f, 480.0f, 0.03f, 0.04f, 0.08f, 0.90f);
    draw_rect(58.0f, 12.0f, 524.0f, 452.0f, 0.28f, 0.45f, 0.74f, 0.88f);
    draw_rect(60.0f, 14.0f, 520.0f, 448.0f, 0.06f, 0.09f, 0.15f, 0.97f);
    draw_rect(60.0f, 14.0f, 520.0f, 30.0f, 0.12f, 0.22f, 0.40f, 1.0f);
    draw_rect(60.0f, 44.0f, 520.0f, 2.0f,  0.88f, 0.70f, 0.22f, 0.95f);
    draw_text_center(320.0f, 22.0f, 2.0f, "MULTIPLAYER", 1.0f, 0.92f, 0.35f, 1.0f);

    /* 3 Hub Tab Pills: Y=[48..70], X=[80..560] */
    static const char* const k_tabs[3] = { "SKIRMISH", "HOST LAN", "JOIN LAN" };
    for (int t = 0; t < 3; t++) {
        float tx = 80.0f + (float)t * 160.0f;
        int act = (hud->hub_tab == t);
        draw_rect(tx, 48.0f, 156.0f, 22.0f,
                  act ? 0.22f : 0.09f, act ? 0.42f : 0.13f, act ? 0.72f : 0.21f, 0.96f);
        if (act) {
            draw_rect(tx, 68.0f, 156.0f, 2.0f, 1.00f, 0.85f, 0.25f, 1.0f);
        }
        draw_text_center(tx + 78.0f, 54.0f, 1.30f, k_tabs[t],
                         act ? 1.0f : 0.65f, act ? 0.94f : 0.72f, act ? 0.42f : 0.84f, 1.0f);
    }

    char labels[10][48];
    char values[10][48];
    int  is_action[10];
    int  row_count = 0;
    for (int i = 0; i < 10; i++) { labels[i][0] = '\0'; values[i][0] = '\0'; is_action[i] = 0; }

    int cidx = hud->selected_char;
    if (cidx < 0 || cidx >= BW_CHAR_COUNT) cidx = 0;

    if (hud->hub_tab == 0) {
        row_count = 10;
        snprintf(labels[0], 48, "FIGHTER");    snprintf(values[0], 48, "< %s >", g_bw_char_names[cidx]);
        snprintf(labels[1], 48, "ARENA");      snprintf(values[1], 48, "< %s >", g_bw_arenas[(unsigned)hud->selected_map % BW_ARENA_COUNT].name);
        snprintf(labels[2], 48, "FRAG LIMIT"); snprintf(values[2], 48, "< %d >", hud->frag_limit);
        snprintf(labels[3], 48, "BOT COUNT");  snprintf(values[3], 48, "< %d >", hud->num_bots);
        for (int b = 0; b < 3; b++) {
            snprintf(labels[4 + b], 48, "BOT %d", b + 1);
            if (b + 1 > hud->num_bots) {
                snprintf(values[4 + b], 48, "OFF");
            } else if (hud->bot_chars[b] < 0 || hud->bot_chars[b] >= BW_CHAR_COUNT) {
                snprintf(values[4 + b], 48, "< RANDOM >");
            } else {
                snprintf(values[4 + b], 48, "< %s >", g_bw_char_names[hud->bot_chars[b]]);
            }
        }
        snprintf(labels[7], 48, "BOT SKILL");  snprintf(values[7], 48, "< %s >", diff_names[(unsigned)hud->difficulty % 3u]);
        snprintf(labels[8], 48, "START MATCH"); is_action[8] = 2; /* primary accent */
        snprintf(labels[9], 48, "BACK");        is_action[9] = 1;
    } else if (hud->hub_tab == 1) {
        static const char* const p2_pad_names[3] = { "AUTO", "P2 GAMEPAD 1", "2 GAMEPADS" };
        row_count = 10;
        snprintf(labels[0], 48, "FIGHTER");    snprintf(values[0], 48, "< %s >", g_bw_char_names[cidx]);
        snprintf(labels[1], 48, "ARENA");      snprintf(values[1], 48, "< %s >", g_bw_arenas[(unsigned)hud->selected_map % BW_ARENA_COUNT].name);
        snprintf(labels[2], 48, "FRAG LIMIT"); snprintf(values[2], 48, "< %d >", hud->frag_limit);
        for (int s = 1; s < BW_MAX_SLOTS; s++) {
            int k = hud->net_slot_kind[s] & 3;
            snprintf(labels[2 + s], 48, "PLAYER %d", s + 1);
            if (k == 1) {
                snprintf(values[2 + s], 48, "%s (%dms)", hud->net_slot_names[s], hud->net_slot_ping[s]);
            } else {
                snprintf(values[2 + s], 48, "< %s >", kind_names[k]);
            }
        }
        snprintf(labels[6], 48, "P2 INPUT");   snprintf(values[6], 48, "< %s >", p2_pad_names[(unsigned)hud->net_p2_pad_mode % 3u]);
        snprintf(labels[7], 48, "LAUNCH 2ND WINDOW"); is_action[7] = 1;
        snprintf(labels[8], 48, "START HOST (PORT %u)", (unsigned)hud->net_port); is_action[8] = 2;
        snprintf(labels[9], 48, "BACK");       is_action[9] = 1;
    } else {
        row_count = 8;
        snprintf(labels[0], 48, "FIGHTER");    snprintf(values[0], 48, "< %s >", g_bw_char_names[cidx]);
        snprintf(labels[1], 48, "SERVER IP");  snprintf(values[1], 48, "%s%s", hud->net_ip_buf, hud->net_editing_ip ? "_" : "");
        snprintf(labels[2], 48, "CONNECT");    is_action[2] = 2;
        for (int r = 0; r < 4; r++) {
            snprintf(labels[3 + r], 48, "LAN GAME %d", r + 1);
            if (r < hud->lan_room_count) {
                snprintf(values[3 + r], 48, "%s", hud->lan_room_desc[r]);
            } else {
                snprintf(values[3 + r], 48, "SCANNING...");
            }
        }
        snprintf(labels[7], 48, "BACK");       is_action[7] = 1;
    }

    for (int i = 0; i < row_count; i++) {
        float ry = 82.0f + i * 31.0f;
        int sel = (hud->hub_cursor == i);
        int dim = (hud->hub_tab == 0 && i >= 4 && i <= 6 && (i - 3) > hud->num_bots);
        if (sel) {
            if (is_action[i] == 2) {
                draw_rect(80.0f, ry - 4.0f, 480.0f, 24.0f, 0.16f, 0.50f, 0.28f, 0.94f);
                draw_rect(80.0f, ry - 4.0f, 4.0f,   24.0f, 0.50f, 1.00f, 0.58f, 1.0f);
            } else {
                draw_rect(80.0f, ry - 4.0f, 480.0f, 24.0f, 0.22f, 0.38f, 0.64f, 0.90f);
                draw_rect(80.0f, ry - 4.0f, 4.0f,   24.0f, 1.00f, 0.85f, 0.24f, 1.0f);
            }
        } else {
            draw_rect(80.0f, ry - 4.0f, 480.0f, 24.0f,
                      is_action[i] == 2 ? 0.09f : 0.08f,
                      is_action[i] == 2 ? 0.22f : 0.11f,
                      is_action[i] == 2 ? 0.14f : 0.18f, 0.60f);
        }
        float r = dim ? 0.42f : (sel ? 1.0f : 0.86f);
        float g = dim ? 0.46f : (sel ? 0.96f : 0.90f);
        float b = dim ? 0.54f : (sel ? 0.48f : 0.96f);
        if (is_action[i]) {
            draw_text_center(320.0f, ry + 2.0f, 1.45f, labels[i], r, g, b, 1.0f);
        } else {
            draw_text(96.0f, ry + 2.0f, 1.45f, labels[i], r, g, b, 1.0f);
            if (values[i][0]) {
                draw_text_right(546.0f, ry + 2.0f, 1.40f, values[i],
                                dim ? 0.42f : 0.72f, dim ? 0.46f : 0.95f, dim ? 0.54f : 1.00f, 1.0f);
            }
        }
    }

    draw_rect(76.0f, 396.0f, 488.0f, 1.0f, 0.25f, 0.36f, 0.56f, 0.75f);
    if (hud->hub_tab != 0 && hud->net_status[0]) {
        draw_text_center(320.0f, 405.0f, 1.15f, hud->net_status, 0.62f, 0.96f, 0.72f, 1.0f);
    } else {
        draw_text_center(320.0f, 405.0f, 1.10f, "Q/E/TAB: TABS   ARROWS: ADJUST   ENTER: SELECT   ESC: BACK", 0.68f, 0.78f, 0.90f, 1.0f);
    }
    if (hud->hub_tab != 0 && hud->net_status[0]) {
        draw_text_center(320.0f, 430.0f, 1.08f, "Q/E/TAB: TABS   ARROWS: ADJUST   ENTER: SELECT   ESC: BACK", 0.64f, 0.74f, 0.86f, 1.0f);
    }
    if (hud->hub_mouse_valid) {
        draw_rect(hud->hub_mouse_x - 3.0f, hud->hub_mouse_y - 3.0f, 6.0f, 6.0f, 1.0f, 0.92f, 0.35f, 0.95f);
    }
}

static void render_arena_hud(const BwSkirmishHudState* hud) {
    /* Zero permanent top bar UI – keep BW.EXE's native 1998 HUD (bottom-right frags, top-right enemy HP bar)
     * 100% unobstructed. Only render compact 3-line kill feed, F1 scoreboard, and ESC menu when needed. */
    {
        float ky = hud->dbg_hud_open ? 56.0f : 10.0f;
        for (int i = 0; i < BW_KILL_FEED_COUNT; i++) {
            if (hud->kill_feed[i].ticks <= 0 || !hud->kill_feed[i].text[0]) continue;
            float fade = (hud->kill_feed[i].ticks < 30) ? ((float)hud->kill_feed[i].ticks / 30.0f) : 1.0f;
            float cr = 0.86f, cg = 0.94f, cb = 1.00f;
            if (hud->kill_feed[i].highlight == 1) { cr = 1.00f; cg = 0.90f; cb = 0.32f; }
            else if (hud->kill_feed[i].highlight == 2) { cr = 1.00f; cg = 0.46f; cb = 0.42f; }
            draw_rect(10.0f, ky, 250.0f, 15.0f, 0.04f, 0.06f, 0.10f, 0.65f * fade);
            draw_text(15.0f, ky + 4.0f, 1.10f, hud->kill_feed[i].text, cr, cg, cb, fade);
            ky += 17.0f;
        }
    }

    /* Phase 4B Match Flow Banners: Pre-Match 3-2-1, 3s Respawn Countdown, 1s Spawn Protection, Victory/Rematch */
    if (hud->match_over) {
        draw_rect(100.0f, 108.0f, 440.0f, 68.0f, 0.08f, 0.09f, 0.14f, 0.94f);
        draw_rect(100.0f, 108.0f, 440.0f, 36.0f, 0.36f, 0.28f, 0.08f, 0.96f);
        int ws = (hud->winner_slot >= 0 && hud->winner_slot < BW_MAX_SLOTS) ? hud->winner_slot : 0;
        char title_buf[64];
        snprintf(title_buf, sizeof(title_buf), "VICTORY! %s WINS!",
                 hud->slot_names[ws][0] ? hud->slot_names[ws] : "PLAYER");
        draw_text(132.0f, 120.0f, 1.85f, title_buf, 1.0f, 0.92f, 0.40f, 1.0f);
        draw_text(146.0f, 154.0f, 1.35f, "ENTER : REMATCH   |   ESC : MENU", 0.86f, 0.95f, 1.0f, 1.0f);
    } else if (hud->prematch_ticks > 0) {
        int sec = (hud->prematch_ticks + 29) / 30;
        char pbuf[48];
        snprintf(pbuf, sizeof(pbuf), "MATCH STARTS IN %d", sec);
        draw_rect(175.0f, 188.0f, 290.0f, 44.0f, 0.06f, 0.10f, 0.18f, 0.90f);
        draw_rect(175.0f, 188.0f, 290.0f, 3.0f,  1.00f, 0.85f, 0.25f, 1.0f);
        draw_text(204.0f, 203.0f, 2.0f, pbuf, 1.00f, 0.92f, 0.35f, 1.0f);
    } else if (hud->prematch_ticks <= 0 && hud->prematch_ticks > -24) {
        draw_rect(240.0f, 188.0f, 160.0f, 44.0f, 0.06f, 0.18f, 0.10f, 0.86f);
        draw_text(278.0f, 202.0f, 2.2f, "FIGHT!", 0.45f, 1.00f, 0.55f, 1.0f);
    } else if (hud->human_respawn_ticks > 0) {
        int sec = (hud->human_respawn_ticks + 29) / 30;
        char rbuf[48];
        snprintf(rbuf, sizeof(rbuf), "RESPAWNING IN %d...", sec);
        draw_rect(175.0f, 196.0f, 290.0f, 42.0f, 0.22f, 0.05f, 0.06f, 0.90f);
        draw_rect(175.0f, 196.0f, 290.0f, 3.0f,  0.96f, 0.28f, 0.24f, 1.0f);
        draw_text(210.0f, 210.0f, 1.85f, rbuf, 1.00f, 0.84f, 0.45f, 1.0f);
    } else if (hud->human_spawn_prot_ticks > 0) {
        draw_rect(225.0f, 424.0f, 190.0f, 22.0f, 0.06f, 0.18f, 0.28f, 0.82f);
        draw_text(242.0f, 430.0f, 1.25f, "SPAWN PROTECTION", 0.55f, 0.92f, 1.00f, 1.0f);
    }
}

static void draw_slider_bar(float x, float y, float w, float h, float frac, int sel) {
    if (frac < 0.0f) frac = 0.0f;
    if (frac > 1.0f) frac = 1.0f;
    draw_rect(x, y, w, h, 0.10f, 0.14f, 0.22f, 0.95f);
    draw_rect(x + 1.0f, y + 1.0f, (w - 2.0f) * frac, h - 2.0f,
              sel ? 0.98f : 0.32f, sel ? 0.78f : 0.82f, sel ? 0.22f : 0.56f, 1.0f);
}

static void format_vk_name(int vk, char* out, size_t out_sz) {
    if (vk >= 'A' && vk <= 'Z') { snprintf(out, out_sz, "%c", (char)vk); return; }
    if (vk >= '0' && vk <= '9') { snprintf(out, out_sz, "%c", (char)vk); return; }
    if (vk >= VK_F1 && vk <= VK_F12) { snprintf(out, out_sz, "F%d", (vk - VK_F1) + 1); return; }
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) { snprintf(out, out_sz, "NUM %d", vk - VK_NUMPAD0); return; }
    switch (vk) {
        case VK_LBUTTON:    snprintf(out, out_sz, "LMB"); break;
        case VK_RBUTTON:    snprintf(out, out_sz, "RMB"); break;
        case VK_MBUTTON:    snprintf(out, out_sz, "MMB"); break;
        case VK_XBUTTON1:   snprintf(out, out_sz, "MOUSE4"); break;
        case VK_XBUTTON2:   snprintf(out, out_sz, "MOUSE5"); break;
        case VK_SPACE:      snprintf(out, out_sz, "SPACE"); break;
        case VK_RETURN:     snprintf(out, out_sz, "ENTER"); break;
        case VK_TAB:        snprintf(out, out_sz, "TAB"); break;
        case VK_BACK:       snprintf(out, out_sz, "BKSP"); break;
        case VK_LEFT:       snprintf(out, out_sz, "LEFT"); break;
        case VK_RIGHT:      snprintf(out, out_sz, "RIGHT"); break;
        case VK_UP:         snprintf(out, out_sz, "UP"); break;
        case VK_DOWN:       snprintf(out, out_sz, "DOWN"); break;
        case VK_LSHIFT:     snprintf(out, out_sz, "LSHIFT"); break;
        case VK_RSHIFT:     snprintf(out, out_sz, "RSHIFT"); break;
        case VK_LCONTROL:   snprintf(out, out_sz, "LCTRL"); break;
        case VK_RCONTROL:   snprintf(out, out_sz, "RCTRL"); break;
        case VK_LMENU:      snprintf(out, out_sz, "LALT"); break;
        case VK_RMENU:      snprintf(out, out_sz, "RALT"); break;
        case VK_CAPITAL:    snprintf(out, out_sz, "CAPS"); break;
        case VK_INSERT:     snprintf(out, out_sz, "INS"); break;
        case VK_DELETE:     snprintf(out, out_sz, "DEL"); break;
        case VK_HOME:       snprintf(out, out_sz, "HOME"); break;
        case VK_END:        snprintf(out, out_sz, "END"); break;
        case VK_PRIOR:      snprintf(out, out_sz, "PGUP"); break;
        case VK_NEXT:       snprintf(out, out_sz, "PGDN"); break;
        case VK_SNAPSHOT:   snprintf(out, out_sz, "PRTSC"); break;
        case VK_PAUSE:      snprintf(out, out_sz, "PAUSE"); break;
        case VK_MULTIPLY:   snprintf(out, out_sz, "NUM *"); break;
        case VK_ADD:        snprintf(out, out_sz, "NUM +"); break;
        case VK_SUBTRACT:   snprintf(out, out_sz, "NUM -"); break;
        case VK_DECIMAL:    snprintf(out, out_sz, "NUM ."); break;
        case VK_DIVIDE:     snprintf(out, out_sz, "NUM /"); break;
        case VK_OEM_1:      snprintf(out, out_sz, ";"); break;
        case VK_OEM_PLUS:   snprintf(out, out_sz, "="); break;
        case VK_OEM_COMMA:  snprintf(out, out_sz, ","); break;
        case VK_OEM_MINUS:  snprintf(out, out_sz, "-"); break;
        case VK_OEM_PERIOD: snprintf(out, out_sz, "."); break;
        case VK_OEM_2:      snprintf(out, out_sz, "/"); break;
        case VK_OEM_3:      snprintf(out, out_sz, "`"); break;
        case VK_OEM_4:      snprintf(out, out_sz, "["); break;
        case VK_OEM_5:      snprintf(out, out_sz, "\\"); break;
        case VK_OEM_6:      snprintf(out, out_sz, "]"); break;
        case VK_OEM_7:      snprintf(out, out_sz, "'"); break;
        default:            snprintf(out, out_sz, "KEY %d", vk & 0xFF); break;
    }
}

static void render_settings_menu(const BwSettingsMenuState* st) {
    if (!st || st->mode == BW_UI_NONE) return;

    /* Subtle dark vignette behind modal menus */
    draw_rect(0.0f, 0.0f, 640.0f, 480.0f, 0.02f, 0.03f, 0.06f, 0.62f);

    /* Generous modern panel: 520x412 centered (X=60..580, Y=34..446) */
    float px = 60.0f, py = 34.0f, pw = 520.0f, ph = 412.0f;
    draw_rect(px - 2.0f, py - 2.0f, pw + 4.0f, ph + 4.0f, 0.28f, 0.45f, 0.74f, 0.90f);
    draw_rect(px, py, pw, ph, 0.05f, 0.07f, 0.13f, 0.96f);
    draw_rect(px, py, pw, 40.0f, 0.11f, 0.20f, 0.38f, 0.98f);
    draw_rect(px, py + 40.0f, pw, 2.0f, 0.88f, 0.70f, 0.22f, 0.95f);

    const char* title = "OPTIONS";
    if (st->mode == BW_UI_PAUSE)         title = "PAUSED";
    else if (st->mode == BW_UI_HUB)      title = "OPTIONS";
    else if (st->mode == BW_UI_DISPLAY)  title = "VIDEO";
    else if (st->mode == BW_UI_GFX_FX)   title = "GRAPHICS";
    else if (st->mode == BW_UI_AUDIO)    title = "AUDIO";
    else if (st->mode == BW_UI_CONTROLS) title = "CONTROLS";
    else if (st->mode == BW_UI_GAMEPLAY) title = "GAMEPLAY";
    else if (st->mode == BW_UI_MODS)     title = "MODS";
    draw_text_center(px + pw * 0.5f, py + 12.0f, 2.1f, title, 1.00f, 0.90f, 0.34f, 1.0f);

    /* Sub-tab pills on Controls and Gameplay: Y=[82..106] */
    if (st->mode == BW_UI_GAMEPLAY || st->mode == BW_UI_CONTROLS) {
        int active_tab = (st->mode == BW_UI_GAMEPLAY) ? st->gp_tab : st->ctrl_tab;
        const char* t0 = "GENERAL";
        const char* t1 = (st->mode == BW_UI_GAMEPLAY) ? "CHEATS" : "KEYBINDS";
        draw_rect(78.0f, 82.0f, 236.0f, 24.0f,
                  active_tab == 0 ? 0.22f : 0.09f, active_tab == 0 ? 0.42f : 0.12f, active_tab == 0 ? 0.72f : 0.20f, 0.96f);
        if (active_tab == 0) draw_rect(78.0f, 104.0f, 236.0f, 2.0f, 1.00f, 0.85f, 0.25f, 1.0f);
        draw_text_center(196.0f, 88.0f, 1.35f, t0,
                         active_tab == 0 ? 1.0f : 0.65f, active_tab == 0 ? 0.95f : 0.72f, active_tab == 0 ? 0.45f : 0.82f, 1.0f);

        draw_rect(326.0f, 82.0f, 236.0f, 24.0f,
                  active_tab == 1 ? 0.44f : 0.09f, active_tab == 1 ? 0.22f : 0.12f, active_tab == 1 ? 0.26f : 0.20f, 0.96f);
        if (active_tab == 1) draw_rect(326.0f, 104.0f, 236.0f, 2.0f, 1.00f, 0.85f, 0.25f, 1.0f);
        draw_text_center(444.0f, 88.0f, 1.35f, t1,
                         active_tab == 1 ? 1.0f : 0.65f, active_tab == 1 ? 0.90f : 0.72f, active_tab == 1 ? 0.45f : 0.82f, 1.0f);
    }

    char labels[14][48];
    char values[14][48];
    float sliders[14];
    int centered[14];
    int row_count = 0;
    for (int i = 0; i < 14; i++) { labels[i][0] = '\0'; values[i][0] = '\0'; sliders[i] = -1.0f; centered[i] = 0; }

    static const char* const k_vmodes[3] = { "BORDERLESS", "WINDOWED", "FULLSCREEN" };
    static const char* const k_fogs[3]   = { "CLASSIC", "EXTENDED", "MAX" };
    static const char* const k_diffs[3]  = { "EASY", "NORMAL", "HARD" };
    static const char* const k_act_names[12] = {
        "FORWARD", "BACKWARD", "TURN LEFT", "TURN RIGHT",
        "STRAFE LEFT", "STRAFE RIGHT", "FIRE / LOCK", "SPECIAL",
        "JUMP / HOVER", "TRANSFORM", "CAMERA", "SIDESTEP"
    };

    if (st->mode == BW_UI_PAUSE) {
        row_count = 4;
        snprintf(labels[0], 48, "RESUME");     centered[0] = 1;
        snprintf(labels[1], 48, "OPTIONS");    centered[1] = 1;
        snprintf(labels[2], 48, "MAIN MENU");  centered[2] = 1;
        snprintf(labels[3], 48, "EXIT GAME");  centered[3] = 1;
    } else if (st->mode == BW_UI_HUB) {
        int fx_on = (st->gfx_msaa > 0) + (st->gfx_bloom > 0) + (st->gfx_lights > 0) + (st->gfx_aniso > 0);
        row_count = 7;
        snprintf(labels[0], 48, "VIDEO");    snprintf(values[0], 48, "%d X %d", st->width, st->height);
        snprintf(labels[1], 48, "GRAPHICS"); snprintf(values[1], 48, fx_on ? "%d ACTIVE" : "CLASSIC", fx_on);
        snprintf(labels[2], 48, "AUDIO");    snprintf(values[2], 48, "MUS %d%% / SFX %d%%", st->bgm_volume, st->sfx_volume);
        snprintf(labels[3], 48, "CONTROLS"); snprintf(values[3], 48, "%s", st->modern_controls ? "MODERN" : "CLASSIC");
        snprintf(labels[4], 48, "GAMEPLAY"); snprintf(values[4], 48, "GENERAL / CHEATS");
        snprintf(labels[5], 48, "MODS");     snprintf(values[5], 48, "%s", st->mod_pack_label[0] ? st->mod_pack_label : "STOCK (OFF)");
        snprintf(labels[6], 48, "BACK");     centered[6] = 1;
    } else if (st->mode == BW_UI_DISPLAY) {
        static const char* const k_asps[3] = { "4:3", "16:9 WIDE", "STRETCH" };
        static const char* const k_fps[2]  = { "30 FPS", "60 FPS" };
        row_count = 12;
        snprintf(labels[0],  48, "WINDOW MODE");   snprintf(values[0],  48, "< %s >", k_vmodes[st->video_mode % 3]);
        snprintf(labels[1],  48, "RESOLUTION");    snprintf(values[1],  48, "< %d X %d >", st->width, st->height);
        snprintf(labels[2],  48, "DISPLAY");       snprintf(values[2],  48, "< MONITOR %d >", st->monitor_idx + 1);
        snprintf(labels[3],  48, "V-SYNC");        snprintf(values[3],  48, "< %s >", st->vsync ? "ON" : "OFF");
        snprintf(labels[4],  48, "TEXTURES");      snprintf(values[4],  48, "< %s >", st->texture_filter ? "SMOOTH" : "SHARP");
        snprintf(labels[5],  48, "ASPECT RATIO");  snprintf(values[5],  48, "< %s >", k_asps[(unsigned)st->aspect_mode % 3u]);
        snprintf(labels[6],  48, "HUD BOUNDS");    snprintf(values[6],  48, "< %s >", st->hud_layout ? "4:3 SAFE" : "EDGE");
        snprintf(labels[7],  48, "FRAME RATE");    snprintf(values[7],  48, "< %s >", k_fps[(unsigned)st->fps_mode % 2u]);
        snprintf(labels[8],  48, "DRAW DISTANCE"); snprintf(values[8],  48, "< %s >", k_fogs[st->fog_mode % 3]);
        snprintf(labels[9],  48, "HUD STYLE");     snprintf(values[9],  48, "< %s >", st->ps1_hud_contrast ? "PS1 SOLID" : "PC CLASSIC");
        snprintf(labels[10], 48, "RESET DEFAULTS"); centered[10] = 1;
        snprintf(labels[11], 48, "BACK");           centered[11] = 1;
    } else if (st->mode == BW_UI_GFX_FX) {
        static const char* const k_blooms[3] = { "OFF", "LOW", "HIGH" };
        row_count = 6;
        snprintf(labels[0], 48, "ANTI-ALIASING");
        if (st->gfx_msaa > 0) snprintf(values[0], 48, "< %dX MSAA >", st->gfx_msaa);
        else                  snprintf(values[0], 48, "< OFF >");
        snprintf(labels[1], 48, "BLOOM");
        snprintf(values[1], 48, "< %s >", k_blooms[(unsigned)st->gfx_bloom % 3u]);
        snprintf(labels[2], 48, "DYNAMIC LIGHTS");
        snprintf(values[2], 48, "< %s >", st->gfx_lights ? "ON" : "OFF");
        snprintf(labels[3], 48, "ANISOTROPIC");
        if (st->gfx_aniso > 0) snprintf(values[3], 48, "< %dX >", st->gfx_aniso);
        else                   snprintf(values[3], 48, "< OFF >");
        snprintf(labels[4], 48, "RESET DEFAULTS"); centered[4] = 1;
        snprintf(labels[5], 48, "BACK");           centered[5] = 1;
    } else if (st->mode == BW_UI_AUDIO) {
        static const char* const k_asrc[3] = { "AUTO", "PC CD", "PS1" };
        row_count = 4;
        snprintf(labels[0], 48, "MUSIC");      snprintf(values[0], 48, "%3d%%", st->bgm_volume); sliders[0] = (float)st->bgm_volume / 100.0f;
        snprintf(labels[1], 48, "SFX");        snprintf(values[1], 48, "%3d%%", st->sfx_volume); sliders[1] = (float)st->sfx_volume / 100.0f;
        snprintf(labels[2], 48, "SOUNDTRACK"); snprintf(values[2], 48, "< %s >", k_asrc[(unsigned)st->audio_source % 3u]);
        snprintf(labels[3], 48, "BACK");       centered[3] = 1;
    } else if (st->mode == BW_UI_CONTROLS) {
        if (st->ctrl_tab == 0) {
            static const char* const k_mlook[3] = { "OFF", "HOLD MMB", "FREE" };
            row_count = 8;
            snprintf(labels[0], 48, "PRESET");         snprintf(values[0], 48, "< %s >", st->modern_controls ? "MODERN" : "CLASSIC");
            snprintf(labels[1], 48, "MOUSE LOOK");     snprintf(values[1], 48, "< %s >", k_mlook[(unsigned)st->mouse_look_mode % 3u]);
            snprintf(labels[2], 48, "LOOK SENS");      snprintf(values[2], 48, "%.1fX", st->mouse_sens); sliders[2] = (st->mouse_sens - 0.2f) / 3.8f;
            snprintf(labels[3], 48, "INVERT Y");       snprintf(values[3], 48, "< %s >", st->invert_y ? "ON" : "OFF");
            snprintf(labels[4], 48, "DEADZONE");       snprintf(values[4], 48, "%d%%", (int)(st->gamepad_deadzone * 100.0f + 0.5f)); sliders[4] = (st->gamepad_deadzone - 0.05f) / 0.45f;
            snprintf(labels[5], 48, "GAMEPAD");        snprintf(values[5], 48, "%.20s", st->gamepad_name[0] ? st->gamepad_name : "NONE DETECTED");
            snprintf(labels[6], 48, "RESET DEFAULTS"); centered[6] = 1;
            snprintf(labels[7], 48, "BACK");           centered[7] = 1;
        } else {
            row_count = 14;
            for (int a = 0; a < 12; a++) {
                snprintf(labels[a], 48, "%s", k_act_names[a]);
                if (st->listening_act == a) {
                    snprintf(values[a], 48, "[ PRESS KEY... ]");
                } else {
                    char kn[24];
                    format_vk_name(st->keybinds[a], kn, sizeof(kn));
                    snprintf(values[a], 48, "[ %s ]", kn);
                }
            }
            snprintf(labels[12], 48, "RESET DEFAULTS"); centered[12] = 1;
            snprintf(labels[13], 48, "BACK");           centered[13] = 1;
        }
    } else if (st->mode == BW_UI_GAMEPLAY) {
        static const char* const k_fsrc[3] = { "AUTO", "PC", "PS1" };
        row_count = 7;
        if (st->gp_tab == 0) {
            snprintf(labels[0], 48, "SKIP INTROS");  snprintf(values[0], 48, "< %s >", st->skip_fmv ? "ON" : "OFF");
            snprintf(labels[1], 48, "CUTSCENES");    snprintf(values[1], 48, "< %s >", k_fsrc[(unsigned)st->fmv_source % 3u]);
            snprintf(labels[2], 48, "KILL FEED");    snprintf(values[2], 48, "< %s >", st->hud_kill_feed ? "ON" : "OFF");
            snprintf(labels[3], 48, "HIT MARKERS");  snprintf(values[3], 48, "< %s >", st->hud_hit_feedback ? "ON" : "OFF");
            snprintf(labels[4], 48, "DEFAULT BOTS"); snprintf(values[4], 48, "< %d >", st->default_bot_count);
            snprintf(labels[5], 48, "BOT SKILL");    snprintf(values[5], 48, "< %s >", k_diffs[st->default_bot_diff % 3]);
            snprintf(labels[6], 48, "BACK");         centered[6] = 1;
        } else {
            row_count = 7;
            snprintf(labels[0], 48, "GOD MODE");        snprintf(values[0], 48, "< %s >", st->god_mode ? "ON" : "OFF");
            snprintf(labels[1], 48, "NO ENERGON DRAIN");snprintf(values[1], 48, "< %s >", st->no_energon_drain ? "ON" : "OFF");
            snprintf(labels[2], 48, "HEAL + ROCKETS");  snprintf(values[2], 48, "APPLY");
            snprintf(labels[3], 48, "UNLOCK MISSIONS"); snprintf(values[3], 48, "APPLY");
            snprintf(labels[4], 48, "UNLOCK FIGHTERS"); snprintf(values[4], 48, "APPLY");
            snprintf(labels[5], 48, "DEBUG INFO");      snprintf(values[5], 48, "< %s >", st->dbg_hud_open ? "ON" : "OFF");
            snprintf(labels[6], 48, "BACK");            centered[6] = 1;
        }
    } else if (st->mode == BW_UI_MODS) {
        row_count = 7;
        snprintf(labels[0], 48, "ACTIVE PACK");       snprintf(values[0], 48, "< %s >", st->mod_pack_label[0] ? st->mod_pack_label : "STOCK (OFF)");
        snprintf(labels[1], 48, "CUSTOM AUDIO");      snprintf(values[1], 48, "< %s >", st->mod_audio_enabled ? "ON" : "OFF");
        snprintf(labels[2], 48, "CUSTOM TEXTURES");   snprintf(values[2], 48, "< %s >", st->mod_textures_enabled ? "ON" : "OFF");
        snprintf(labels[3], 48, "CUSTOM MODELS");     snprintf(values[3], 48, "< %s >", st->mod_mwd_enabled ? "ON" : "OFF");
        snprintf(labels[4], 48, "DUMP STOCK VOICES"); snprintf(values[4], 48, "EXPORT WAV");
        snprintf(labels[5], 48, "DUMP TEXTURES");     snprintf(values[5], 48, "< %s >", st->mod_dump_textures ? "ON" : "OFF");
        snprintf(labels[6], 48, "BACK");              centered[6] = 1;
    }

    int has_tabs = (st->mode == BW_UI_GAMEPLAY || st->mode == BW_UI_CONTROLS) ? 1 : 0;
    float row_y0 = has_tabs ? 118.0f : 92.0f;
    float row_step = 32.0f;
    float font_sz = 1.45f;
    if (st->mode == BW_UI_DISPLAY) {
        row_y0 = 86.0f; row_step = 24.5f; font_sz = 1.32f;
    } else if (st->mode == BW_UI_CONTROLS && st->ctrl_tab == 0) {
        row_y0 = 114.0f; row_step = 28.0f; font_sz = 1.35f;
    } else if (st->mode == BW_UI_CONTROLS && st->ctrl_tab == 1) {
        row_y0 = 114.0f; row_step = 19.5f; font_sz = 1.18f;
    }

    for (int i = 0; i < row_count; i++) {
        float ry = row_y0 + (float)i * row_step;
        float rh = row_step - 4.0f;
        int sel = (st->cursor == i) ? 1 : 0;
        if (sel) {
            draw_rect(px + 18.0f, ry, pw - 36.0f, rh, 0.22f, 0.36f, 0.62f, 0.90f);
            draw_rect(px + 18.0f, ry, 4.0f,       rh, 1.00f, 0.85f, 0.24f, 1.0f);
        } else {
            draw_rect(px + 18.0f, ry, pw - 36.0f, rh, 0.08f, 0.11f, 0.18f, 0.55f);
        }
        float ty = ry + (rh - 7.0f * font_sz) * 0.5f;
        float tr = sel ? 1.00f : 0.86f;
        float tg = sel ? 0.96f : 0.90f;
        float tb = sel ? 0.48f : 0.96f;
        if (centered[i]) {
            draw_text_center(px + pw * 0.5f, ty, font_sz, labels[i], tr, tg, tb, 1.0f);
        } else {
            draw_text(px + 32.0f, ty, font_sz, labels[i], tr, tg, tb, 1.0f);
            if (sliders[i] >= 0.0f) {
                float sy = ry + (rh - 10.0f) * 0.5f;
                draw_slider_bar(px + 270.0f, sy, 145.0f, 10.0f, sliders[i], sel);
                draw_text_right(px + pw - 28.0f, ty, font_sz - 0.05f, values[i], 0.72f, 0.98f, 0.76f, 1.0f);
            } else if (values[i][0]) {
                int is_listen = (st->mode == BW_UI_CONTROLS && st->ctrl_tab == 1 && st->listening_act == i) ? 1 : 0;
                draw_text_right(px + pw - 28.0f, ty, font_sz - 0.05f, values[i],
                                is_listen ? 1.00f : 0.72f, is_listen ? 0.85f : 0.95f, is_listen ? 0.25f : 1.00f, 1.0f);
            }
        }
    }

    /* Clean footer divider + 1-line description + concise controls bar (never overlaps rows) */
    draw_rect(px + 18.0f, py + ph - 52.0f, pw - 36.0f, 1.0f, 0.25f, 0.36f, 0.56f, 0.75f);

    const char* desc = NULL;
    char desc_buf[96];
    if (st->mode == BW_UI_GFX_FX) {
        static const char* const k_fx_tips[6] = {
            "SMOOTHES JAGGED 3D EDGES WHILE KEEPING PIXELS CRISP",
            "SOFT GLOW ON LASERS, EXPLOSIONS & ENERGON (PRE-HUD)",
            "DYNAMIC GLOW FROM SHOTS, PICKUPS & ACID/LAVA",
            "SHARPENS DISTANT FLOORS IN SHARP & SMOOTH MODES",
            "RESETS ALL GRAPHICS FX TO CLASSIC 1998 OFF",
            "RETURN TO OPTIONS"
        };
        desc = k_fx_tips[(st->cursor >= 0 && st->cursor < 6) ? st->cursor : 0];
    } else if (st->mode == BW_UI_AUDIO) {
        snprintf(desc_buf, sizeof(desc_buf), "PC CD-DA: %s (%d TRK)   |   PS1 DISC: %s",
                 st->cdda_tracks > 0 ? "OK" : "NONE", st->cdda_tracks,
                 st->ps1_region_label[0] ? st->ps1_region_label : "NONE");
        desc = desc_buf;
    } else if (st->mode == BW_UI_CONTROLS && st->ctrl_tab == 0) {
        desc = "FREE MOUSE-LOOK AUTO-PAUSES WHEN WINDOWS OSK IS OPEN";
    } else if (st->mode == BW_UI_MODS) {
        snprintf(desc_buf, sizeof(desc_buf), "PACKS IN mods/: %d   |   PUT WAV/OGG/PNG/XAR IN mods/<pack>/",
                 st->mod_pack_count);
        desc = desc_buf;
    }
    if (desc) {
        draw_text_center(px + pw * 0.5f, py + ph - 43.0f, 1.05f, desc, 0.62f, 0.88f, 0.74f, 1.0f);
    }

    const char* hint = has_tabs
        ? "ARROWS: ADJUST   Q/E/TAB: TABS   ESC: BACK"
        : "ARROWS: NAVIGATE   ENTER: SELECT   ESC: BACK";
    draw_text_center(px + pw * 0.5f, py + ph - 22.0f, 1.08f, hint, 0.68f, 0.78f, 0.90f, 1.0f);

    /* Visible yellow square mouse cursor */
    if (st->mouse_valid) {
        draw_rect(st->mouse_x - 3.0f, st->mouse_y - 3.0f, 6.0f, 6.0f, 1.0f, 0.92f, 0.35f, 0.95f);
    }
}

void bw_overlay_render(int viewport_w, int viewport_h,
                       const BwSkirmishHudState* hud,
                       const BwSettingsMenuState* settings) {
    if (!hud || viewport_w <= 0 || viewport_h <= 0) return;
    int settings_open = (settings && settings->mode != BW_UI_NONE) ? 1 : 0;
    if (!hud->hub_open && !hud->arena_active && !settings_open && !hud->sound_menu_open && !hud->dbg_hud_open &&
        hud->toast_ticks <= 0 && hud->damage_flash_ticks <= 0 && hud->hit_confirm_ticks <= 0) return;

    /* Save full OpenGL fixed-function state */
    GLint prev_vp[4] = {0, 0, 0, 0};
    GLint prev_mat_mode = GL_MODELVIEW;
    GLint prev_tex = 0;
    GLint prev_blend_src = GL_SRC_ALPHA, prev_blend_dst = GL_ONE_MINUS_SRC_ALPHA;
    GLfloat prev_color[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    GLboolean prev_tex2d   = glIsEnabled(GL_TEXTURE_2D);
    GLboolean prev_blend   = glIsEnabled(GL_BLEND);
    GLboolean prev_alpha   = glIsEnabled(GL_ALPHA_TEST);
    GLboolean prev_depth   = glIsEnabled(GL_DEPTH_TEST);
    GLboolean prev_scissor = glIsEnabled(GL_SCISSOR_TEST);
    GLboolean prev_cull    = glIsEnabled(GL_CULL_FACE);

    glGetIntegerv(GL_VIEWPORT, prev_vp);
    glGetIntegerv(GL_MATRIX_MODE, &prev_mat_mode);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &prev_tex);
    glGetIntegerv(GL_BLEND_SRC, &prev_blend_src);
    glGetIntegerv(GL_BLEND_DST, &prev_blend_dst);
    glGetFloatv(GL_CURRENT_COLOR, prev_color);

    /* Compute centered 4:3 overlay viewport so menus, hitmarker, and kill feed stay 1:1 unstretched */
    int ov_x = 0, ov_y = 0, ov_w = viewport_w, ov_h = viewport_h;
    if (viewport_w * 3 > viewport_h * 4) {
        ov_w = (viewport_h * 4) / 3;
        ov_x = (viewport_w - ov_w) / 2;
    } else if (viewport_w * 3 < viewport_h * 4) {
        ov_h = (viewport_w * 3) / 4;
        ov_y = (viewport_h - ov_h) / 2;
    }
    glViewport(ov_x, ov_y, ov_w, ov_h);
    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glLoadIdentity();
    glOrtho(0.0, 640.0, 480.0, 0.0, -1.0, 1.0);

    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();

    glDisable(GL_TEXTURE_2D);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_ALPHA_TEST);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    int allow_hit_fx = (!settings || settings->hud_hit_feedback) ? 1 : 0;
    if (allow_hit_fx && hud->damage_flash_ticks > 0) {
        float a = ((float)hud->damage_flash_ticks / 16.0f) * 0.48f;
        if (a > 0.50f) a = 0.50f;
        int dir = hud->damage_flash_dir ? hud->damage_flash_dir : BW_DMG_DIR_ALL;
        /* Directional red screen-edge pulse highlighting the attacker's direction */
        if (dir & BW_DMG_DIR_TOP)    draw_rect(0.0f,   0.0f,   640.0f, 34.0f,  0.94f, 0.06f, 0.04f, a);
        if (dir & BW_DMG_DIR_BOTTOM) draw_rect(0.0f,   446.0f, 640.0f, 34.0f,  0.94f, 0.06f, 0.04f, a);
        if (dir & BW_DMG_DIR_LEFT)   draw_rect(0.0f,   34.0f,  34.0f,  412.0f, 0.94f, 0.06f, 0.04f, a);
        if (dir & BW_DMG_DIR_RIGHT)  draw_rect(606.0f, 34.0f,  34.0f,  412.0f, 0.94f, 0.06f, 0.04f, a);
    }
    if (allow_hit_fx && hud->hit_confirm_ticks > 0 && hud->arena_active) {
        if (hud->hit_was_kill) {
            char kbuf[48];
            snprintf(kbuf, sizeof(kbuf), "FRAGGED %s!", hud->hit_target_name);
            draw_rect(210.0f, 38.0f, 220.0f, 22.0f, 0.08f, 0.07f, 0.04f, 0.86f);
            draw_text(220.0f, 44.0f, 1.35f, kbuf, 1.00f, 0.90f, 0.25f, 1.0f);
        }
        /* Crisp 6-frame center crosshair hitmarker pulse */
        if (hud->hit_confirm_ticks > 20) {
            float ha = (float)(hud->hit_confirm_ticks - 20) / 6.0f;
            float r = 1.0f;
            float g = hud->hit_was_kill ? 0.90f : 0.35f;
            float b = 0.20f;
            draw_rect(311.0f, 239.0f, 6.0f, 2.0f, r, g, b, ha);
            draw_rect(323.0f, 239.0f, 6.0f, 2.0f, r, g, b, ha);
            draw_rect(319.0f, 231.0f, 2.0f, 6.0f, r, g, b, ha);
            draw_rect(319.0f, 243.0f, 2.0f, 6.0f, r, g, b, ha);
        }
    }
    if (hud->hub_open) {
        render_skirmish_hub(hud);
    } else if (settings_open && !hud->match_over) {
        if (hud->arena_active && (!settings || settings->hud_kill_feed)) {
            /* Keep compact kill feed visible behind non-freezing MP pause */
        }
        render_settings_menu(settings);
    } else if (hud->arena_active) {
        render_arena_hud(hud);
    } else if (hud->sound_menu_open) {
        /* Retail PC BW.EXE (FUN_004178a0) hardcoded *psVar4 = 1 (Sound Effects slider only, omitting
         * the PS1's second Music slider). Render a clean Music Volume slider right beside it! */
        int vol = hud->bgm_volume;
        if (vol < 0) vol = 0;
        if (vol > 100) vol = 100;
        draw_rect(170.0f, 18.0f, 300.0f, 54.0f, 0.05f, 0.07f, 0.14f, 0.88f);
        draw_rect(170.0f, 18.0f, 300.0f, 2.0f,  0.35f, 0.52f, 0.85f, 0.95f);
        char mhdr[48];
        snprintf(mhdr, sizeof(mhdr), "MUSIC VOLUME : %3d%%", vol);
        draw_text(184.0f, 26.0f, 1.45f, mhdr, 0.90f, 0.95f, 1.00f, 1.0f);
        /* Slider track + filled bar */
        draw_rect(184.0f, 44.0f, 272.0f, 10.0f, 0.14f, 0.18f, 0.28f, 0.95f);
        draw_rect(186.0f, 46.0f, 2.68f * (float)vol, 6.0f, 0.35f, 0.85f, 0.55f, 1.0f);
        draw_text(184.0f, 58.0f, 1.05f, "LEFT/RIGHT OR -/= TO ADJUST (AUTO-SAVES)", 0.70f, 0.80f, 0.92f, 1.0f);
    }
    if (hud->dbg_hud_open) {
        float by = hud->arena_active ? 32.0f : 10.0f;
        uint8_t lvl = *(volatile uint8_t*)0x004bade5u;
        int16_t hp  = *(volatile int16_t*)(0x0050abe0u + 0x168u);
        int16_t px  = *(volatile int16_t*)(0x0050abe0u + 0x0e8u);
        int16_t py  = *(volatile int16_t*)(0x0050abe0u + 0x0eau);
        int16_t pz  = *(volatile int16_t*)(0x0050abe0u + 0x0ecu);
        char dbg1[96], dbg2[96];
        snprintf(dbg1, sizeof(dbg1), "DBG LVL:%u (%s) HP:%d GOD:%s (%d,%d,%d)",
                 (unsigned)lvl, (lvl >= 20 && lvl <= 39) ? "PRD" : "MAX",
                 (int)hp, hud->dbg_god_mode ? "ON" : "OFF", (int)px, (int)py, (int)pz);
        snprintf(dbg2, sizeof(dbg2), "F2:GOD F3:HEAL F4:UNLOCK F5/F6:LVL F7:FAC F8:HIDE");
        draw_rect(10.0f, by, 440.0f, 36.0f, 0.04f, 0.08f, 0.14f, 0.82f);
        draw_text(16.0f, by + 5.0f,  1.15f, dbg1, 0.55f, 1.00f, 0.65f, 1.0f);
        draw_text(16.0f, by + 20.0f, 1.00f, dbg2, 0.82f, 0.90f, 1.00f, 1.0f);
    }
    if (hud->toast_ticks > 0) {
        const char* msg = hud->toast_text[0] ? hud->toast_text : "DUMP SAVED (F12)";
        draw_rect(340.0f, 442.0f, 290.0f, 26.0f, 0.08f, 0.36f, 0.14f, 0.92f);
        draw_text(350.0f, 450.0f, 1.35f, msg, 0.88f, 1.0f, 0.88f, 1.0f);
    }

    /* Restore full OpenGL state */
    glMatrixMode(GL_MODELVIEW);
    glPopMatrix();
    glMatrixMode(GL_PROJECTION);
    glPopMatrix();
    glMatrixMode((GLenum)prev_mat_mode);
    glViewport(prev_vp[0], prev_vp[1], prev_vp[2], prev_vp[3]);

    glBindTexture(GL_TEXTURE_2D, (GLuint)prev_tex);
    if (prev_tex2d)   glEnable(GL_TEXTURE_2D);   else glDisable(GL_TEXTURE_2D);
    if (prev_blend)   glEnable(GL_BLEND);        else glDisable(GL_BLEND);
    glBlendFunc((GLenum)prev_blend_src, (GLenum)prev_blend_dst);
    if (prev_alpha)   glEnable(GL_ALPHA_TEST);   else glDisable(GL_ALPHA_TEST);
    if (prev_depth)   glEnable(GL_DEPTH_TEST);   else glDisable(GL_DEPTH_TEST);
    if (prev_scissor) glEnable(GL_SCISSOR_TEST); else glDisable(GL_SCISSOR_TEST);
    if (prev_cull)    glEnable(GL_CULL_FACE);    else glDisable(GL_CULL_FACE);
    glColor4fv(prev_color);
}
