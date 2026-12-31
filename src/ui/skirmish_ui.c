#include "ui/skirmish_ui.h"
#include "renderer/bw_mr_types.h"
#include <windows.h>
#include <GL/gl.h>
#include <ctype.h>
#include <stdio.h>
#include <string.h>

#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif

/* ============================================================================
 * Native 1998 Beast Wars MR_FONT extractor + bold 8x9 fallback atlas
 *   Verified BW.EXE globals:
 *     0x004af8f0: MR_TEXTURE* fi_font_sprite (u0=+0x04, v0=+0x05, tpage_id=+0x0a)
 *     0x004af8f4: MR_FONT_CHAR_INFO* fi_font_info (4 bytes {x,y,w,pad} from 0x20)
 *     0x004af8f8: uint8_t fi_font_height (9)
 * ============================================================================ */

#define BW_ATLAS_COLS  16
#define BW_ATLAS_ROWS  6
#define BW_GLYPH_W     8
#define BW_GLYPH_H     9
#define BW_CELL_W      12
#define BW_CELL_H      13
#define BW_PAD_X       2
#define BW_PAD_Y       2
#define BW_ATLAS_W     (BW_ATLAS_COLS * BW_CELL_W) /* 192 */
#define BW_ATLAS_H     (BW_ATLAS_ROWS * BW_CELL_H) /* 78  */
#define BW_FONT_ADV    8.4f

typedef void (__cdecl *BwLogFn_t)(const char* fmt, ...);

static GLuint   s_font_outline_tex = 0;
static GLuint   s_font_fill_tex    = 0;
static uint32_t s_font_sig         = 0xFFFFFFFFu;
static int      s_font_logged      = 0;
static int      s_font_used_native = 0;

static void ui_log(const char* fmt, ...) {
    static BwLogFn_t s_log = NULL;
    static int s_checked = 0;
    if (!s_checked) {
        s_checked = 1;
        HMODULE h = GetModuleHandleA("bw_mp_core.dll");
        if (h) s_log = (BwLogFn_t)GetProcAddress(h, "BwCore_Log");
    }
    if (!s_log) return;
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    s_log("%s", buf);
}

/* Bold 8x9 uppercase/digit/symbol fallback glyphs matching Beast Wars' chunky pixel weight */
static void get_fallback_glyph_8x9(char ch, uint8_t rows[BW_GLYPH_H]) {
    memset(rows, 0, BW_GLYPH_H);
    ch = (char)toupper((unsigned char)ch);
    switch (ch) {
        case 'A': { static const uint8_t g[9]={0x18,0x3C,0x66,0x66,0x7E,0x7E,0x66,0x66,0x00}; memcpy(rows,g,9); break; }
        case 'B': { static const uint8_t g[9]={0x7C,0x66,0x66,0x7C,0x7E,0x66,0x66,0x7C,0x00}; memcpy(rows,g,9); break; }
        case 'C': { static const uint8_t g[9]={0x3C,0x66,0x60,0x60,0x60,0x60,0x66,0x3C,0x00}; memcpy(rows,g,9); break; }
        case 'D': { static const uint8_t g[9]={0x78,0x6C,0x66,0x66,0x66,0x66,0x6C,0x78,0x00}; memcpy(rows,g,9); break; }
        case 'E': { static const uint8_t g[9]={0x7E,0x60,0x60,0x7C,0x7C,0x60,0x60,0x7E,0x00}; memcpy(rows,g,9); break; }
        case 'F': { static const uint8_t g[9]={0x7E,0x60,0x60,0x7C,0x7C,0x60,0x60,0x60,0x00}; memcpy(rows,g,9); break; }
        case 'G': { static const uint8_t g[9]={0x3C,0x66,0x60,0x60,0x6E,0x66,0x66,0x3E,0x00}; memcpy(rows,g,9); break; }
        case 'H': { static const uint8_t g[9]={0x66,0x66,0x66,0x7E,0x7E,0x66,0x66,0x66,0x00}; memcpy(rows,g,9); break; }
        case 'I': { static const uint8_t g[9]={0x3C,0x18,0x18,0x18,0x18,0x18,0x18,0x3C,0x00}; memcpy(rows,g,9); break; }
        case 'J': { static const uint8_t g[9]={0x1E,0x0C,0x0C,0x0C,0x0C,0x6C,0x6C,0x38,0x00}; memcpy(rows,g,9); break; }
        case 'K': { static const uint8_t g[9]={0x66,0x6C,0x78,0x70,0x78,0x6C,0x66,0x66,0x00}; memcpy(rows,g,9); break; }
        case 'L': { static const uint8_t g[9]={0x60,0x60,0x60,0x60,0x60,0x60,0x7E,0x7E,0x00}; memcpy(rows,g,9); break; }
        case 'M': { static const uint8_t g[9]={0xC6,0xEE,0xFE,0xD6,0xC6,0xC6,0xC6,0xC6,0x00}; memcpy(rows,g,9); break; }
        case 'N': { static const uint8_t g[9]={0x66,0x76,0x7E,0x7E,0x6E,0x66,0x66,0x66,0x00}; memcpy(rows,g,9); break; }
        case 'O': { static const uint8_t g[9]={0x3C,0x66,0x66,0x66,0x66,0x66,0x66,0x3C,0x00}; memcpy(rows,g,9); break; }
        case 'P': { static const uint8_t g[9]={0x7C,0x66,0x66,0x7C,0x60,0x60,0x60,0x60,0x00}; memcpy(rows,g,9); break; }
        case 'Q': { static const uint8_t g[9]={0x3C,0x66,0x66,0x66,0x66,0x6E,0x3C,0x0E,0x00}; memcpy(rows,g,9); break; }
        case 'R': { static const uint8_t g[9]={0x7C,0x66,0x66,0x7C,0x78,0x6C,0x66,0x66,0x00}; memcpy(rows,g,9); break; }
        case 'S': { static const uint8_t g[9]={0x3E,0x60,0x60,0x3C,0x06,0x06,0x06,0x7C,0x00}; memcpy(rows,g,9); break; }
        case 'T': { static const uint8_t g[9]={0x7E,0x7E,0x18,0x18,0x18,0x18,0x18,0x18,0x00}; memcpy(rows,g,9); break; }
        case 'U': { static const uint8_t g[9]={0x66,0x66,0x66,0x66,0x66,0x66,0x66,0x3C,0x00}; memcpy(rows,g,9); break; }
        case 'V': { static const uint8_t g[9]={0x66,0x66,0x66,0x66,0x66,0x3C,0x3C,0x18,0x00}; memcpy(rows,g,9); break; }
        case 'W': { static const uint8_t g[9]={0xC6,0xC6,0xC6,0xC6,0xD6,0xFE,0xEE,0xC6,0x00}; memcpy(rows,g,9); break; }
        case 'X': { static const uint8_t g[9]={0x66,0x66,0x3C,0x18,0x3C,0x66,0x66,0x66,0x00}; memcpy(rows,g,9); break; }
        case 'Y': { static const uint8_t g[9]={0x66,0x66,0x66,0x3C,0x18,0x18,0x18,0x18,0x00}; memcpy(rows,g,9); break; }
        case 'Z': { static const uint8_t g[9]={0x7E,0x7E,0x0C,0x18,0x30,0x60,0x7E,0x7E,0x00}; memcpy(rows,g,9); break; }
        case '0': { static const uint8_t g[9]={0x3C,0x66,0x6E,0x76,0x66,0x66,0x66,0x3C,0x00}; memcpy(rows,g,9); break; }
        case '1': { static const uint8_t g[9]={0x18,0x38,0x78,0x18,0x18,0x18,0x18,0x7E,0x00}; memcpy(rows,g,9); break; }
        case '2': { static const uint8_t g[9]={0x3C,0x66,0x06,0x0C,0x18,0x30,0x60,0x7E,0x00}; memcpy(rows,g,9); break; }
        case '3': { static const uint8_t g[9]={0x3C,0x66,0x06,0x1C,0x06,0x06,0x66,0x3C,0x00}; memcpy(rows,g,9); break; }
        case '4': { static const uint8_t g[9]={0x0C,0x1C,0x3C,0x6C,0x7E,0x7E,0x0C,0x0C,0x00}; memcpy(rows,g,9); break; }
        case '5': { static const uint8_t g[9]={0x7E,0x60,0x60,0x7C,0x06,0x06,0x66,0x3C,0x00}; memcpy(rows,g,9); break; }
        case '6': { static const uint8_t g[9]={0x3C,0x60,0x60,0x7C,0x66,0x66,0x66,0x3C,0x00}; memcpy(rows,g,9); break; }
        case '7': { static const uint8_t g[9]={0x7E,0x7E,0x06,0x0C,0x18,0x18,0x18,0x18,0x00}; memcpy(rows,g,9); break; }
        case '8': { static const uint8_t g[9]={0x3C,0x66,0x66,0x3C,0x66,0x66,0x66,0x3C,0x00}; memcpy(rows,g,9); break; }
        case '9': { static const uint8_t g[9]={0x3C,0x66,0x66,0x3E,0x06,0x06,0x0C,0x38,0x00}; memcpy(rows,g,9); break; }
        case ':': { static const uint8_t g[9]={0x00,0x18,0x18,0x00,0x00,0x18,0x18,0x00,0x00}; memcpy(rows,g,9); break; }
        case ';': { static const uint8_t g[9]={0x00,0x18,0x18,0x00,0x00,0x18,0x18,0x30,0x00}; memcpy(rows,g,9); break; }
        case '.': { static const uint8_t g[9]={0x00,0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x00}; memcpy(rows,g,9); break; }
        case ',': { static const uint8_t g[9]={0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x30,0x00}; memcpy(rows,g,9); break; }
        case '-': { static const uint8_t g[9]={0x00,0x00,0x00,0x7E,0x7E,0x00,0x00,0x00,0x00}; memcpy(rows,g,9); break; }
        case '_': { static const uint8_t g[9]={0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x7E,0x00}; memcpy(rows,g,9); break; }
        case '/': { static const uint8_t g[9]={0x06,0x06,0x0C,0x18,0x18,0x30,0x60,0x60,0x00}; memcpy(rows,g,9); break; }
        case '\\':{ static const uint8_t g[9]={0x60,0x60,0x30,0x18,0x18,0x0C,0x06,0x06,0x00}; memcpy(rows,g,9); break; }
        case '+': { static const uint8_t g[9]={0x00,0x18,0x18,0x7E,0x7E,0x18,0x18,0x00,0x00}; memcpy(rows,g,9); break; }
        case '=': { static const uint8_t g[9]={0x00,0x00,0x7E,0x00,0x00,0x7E,0x00,0x00,0x00}; memcpy(rows,g,9); break; }
        case '*': { static const uint8_t g[9]={0x00,0x66,0x3C,0x7E,0x3C,0x66,0x00,0x00,0x00}; memcpy(rows,g,9); break; }
        case '%': { static const uint8_t g[9]={0x62,0x66,0x0C,0x18,0x30,0x66,0x46,0x00,0x00}; memcpy(rows,g,9); break; }
        case '!': { static const uint8_t g[9]={0x18,0x18,0x18,0x18,0x18,0x00,0x18,0x18,0x00}; memcpy(rows,g,9); break; }
        case '&': { static const uint8_t g[9]={0x38,0x6C,0x38,0x76,0xCC,0xCC,0x7E,0x00,0x00}; memcpy(rows,g,9); break; }
        case '>': { static const uint8_t g[9]={0x30,0x38,0x1C,0x0E,0x1C,0x38,0x30,0x00,0x00}; memcpy(rows,g,9); break; }
        case '<': { static const uint8_t g[9]={0x0C,0x1C,0x38,0x70,0x38,0x1C,0x0C,0x00,0x00}; memcpy(rows,g,9); break; }
        case '(': { static const uint8_t g[9]={0x0C,0x18,0x30,0x30,0x30,0x30,0x18,0x0C,0x00}; memcpy(rows,g,9); break; }
        case ')': { static const uint8_t g[9]={0x30,0x18,0x0C,0x0C,0x0C,0x0C,0x18,0x30,0x00}; memcpy(rows,g,9); break; }
        case '[': { static const uint8_t g[9]={0x3C,0x30,0x30,0x30,0x30,0x30,0x30,0x3C,0x00}; memcpy(rows,g,9); break; }
        case ']': { static const uint8_t g[9]={0x3C,0x0C,0x0C,0x0C,0x0C,0x0C,0x0C,0x3C,0x00}; memcpy(rows,g,9); break; }
        case '\'':{ static const uint8_t g[9]={0x18,0x18,0x30,0x00,0x00,0x00,0x00,0x00,0x00}; memcpy(rows,g,9); break; }
        case '`': { static const uint8_t g[9]={0x30,0x18,0x0C,0x00,0x00,0x00,0x00,0x00,0x00}; memcpy(rows,g,9); break; }
        default: break;
    }
}

static uint32_t extract_native_font_bitmap(uint8_t out_glyphs[96][BW_GLYPH_H], int* out_native_count) {
    memset(out_glyphs, 0, 96 * BW_GLYPH_H);
    *out_native_count = 0;

    const uint8_t* te = *(const uint8_t* const*)0x004af8f0u;
    const uint8_t* ci = *(const uint8_t* const*)0x004af8f4u;
    uint8_t fh = *(const uint8_t*)0x004af8f8u;
    if (fh == 0 || fh > BW_GLYPH_H) fh = BW_GLYPH_H;

    MR_TEX_PAGE** pages = bw_tex_get_pages();
    int native_ok = 0;
    uint32_t sig = 2166136261u;
    sig = (sig ^ (uint32_t)(uintptr_t)te) * 16777619u;
    sig = (sig ^ (uint32_t)(uintptr_t)ci) * 16777619u;

    if (te && ci && pages) {
        uint8_t u0 = te[0x04];
        uint8_t v0 = te[0x05];
        uint8_t tpage_id = te[0x0a];
        sig = (sig ^ ((uint32_t)tpage_id << 16 | (uint32_t)u0 << 8 | v0)) * 16777619u;

        if (tpage_id < BW_NUM_TEX_PAGES && pages[tpage_id] != NULL) {
            const uint16_t* pix = pages[tpage_id]->pixels;
            int found = 0;
            for (int c = 0x21; c < 0x7F; c++) {
                int idx = c - 0x20;
                int gx = (int)u0 + (int)ci[idx * 4 + 0];
                int gy = (int)v0 + (int)ci[idx * 4 + 1];
                int gw = (int)ci[idx * 4 + 2];
                if (gw <= 0 || gw > BW_GLYPH_W) gw = BW_GLYPH_W;
                if (gx < 0 || gy < 0 || gx + gw > BW_TEX_PAGE_DIM || gy + fh > BW_TEX_PAGE_DIM) continue;

                uint8_t rows[BW_GLYPH_H];
                memset(rows, 0, sizeof(rows));
                int lit = 0;
                for (int py = 0; py < fh; py++) {
                    uint8_t row = 0;
                    for (int px = 0; px < gw; px++) {
                        uint16_t p = pix[(gy + py) * BW_TEX_PAGE_DIM + (gx + px)];
                        uint32_t r5 = (p >> 10) & 31u;
                        uint32_t g5 = (p >> 5) & 31u;
                        uint32_t b5 = p & 31u;
                        if (p != 0u && (r5 + g5 + b5 >= 10u)) {
                            row |= (uint8_t)(1u << (7 - px));
                            lit++;
                        }
                    }
                    rows[py] = row;
                    if (c == 'A' || c == '0' || c == 'M' || c == 'S') {
                        sig = (sig ^ row) * 16777619u;
                    }
                }
                if (lit > 0) {
                    memcpy(out_glyphs[idx], rows, BW_GLYPH_H);
                    found++;
                }
            }
            if (found >= 26) {
                native_ok = found;
            }
        }
    }

    /* Override punctuation glyphs where retail Beast Wars VRAM atlas stores foreign/corrupt symbols
     * (verified live: '%' -> accented 'a', '-' -> dotted mark in tpage 10) */
    {
        static const char k_override_syms[] = { '%', '-', '/', '>', '<', '&', ':' };
        for (size_t k = 0; k < sizeof(k_override_syms); k++) {
            char ch = k_override_syms[k];
            int idx = (unsigned char)ch - 0x20;
            get_fallback_glyph_8x9(ch, out_glyphs[idx]);
        }
    }

    /* Fill any missing symbols (or full atlas before VRAM font loads) with matching 8x9 glyphs */
    for (int i = 1; i < 95; i++) {
        int any = 0;
        for (int py = 0; py < BW_GLYPH_H; py++) any |= out_glyphs[i][py];
        if (!any) {
            char ch = (char)(0x20 + i);
            if (ch >= 'a' && ch <= 'z') {
                int uidx = (ch - 32) - 0x20;
                memcpy(out_glyphs[i], out_glyphs[uidx], BW_GLYPH_H);
                for (int py = 0; py < BW_GLYPH_H; py++) any |= out_glyphs[i][py];
            }
            if (!any) {
                get_fallback_glyph_8x9(ch, out_glyphs[i]);
            }
        }
    }

    *out_native_count = native_ok;
    return sig;
}

static void upload_atlas_rgba(GLuint* tex_id, const uint8_t* rgba) {
    if (*tex_id == 0) {
        glGenTextures(1, tex_id);
    }
    glBindTexture(GL_TEXTURE_2D, *tex_id);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, BW_ATLAS_W, BW_ATLAS_H, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
}

static void ensure_font_atlas(void) {
    static uint8_t glyphs[96][BW_GLYPH_H];
    int native_count = 0;

    /* Fast probe when already initialized with native font */
    const uint8_t* te = *(const uint8_t* const*)0x004af8f0u;
    const uint8_t* ci = *(const uint8_t* const*)0x004af8f4u;
    if (s_font_fill_tex != 0 && s_font_outline_tex != 0 && s_font_used_native && te && ci) {
        return;
    }

    uint32_t sig = extract_native_font_bitmap(glyphs, &native_count);
    if (s_font_fill_tex != 0 && s_font_outline_tex != 0 && sig == s_font_sig) {
        return;
    }
    s_font_sig = sig;
    s_font_used_native = (native_count >= 26) ? 1 : 0;

    if (!s_font_logged && (s_font_used_native || te == NULL)) {
        s_font_logged = s_font_used_native ? 1 : 0;
        ui_log("[UI-Font] Built %s font atlas (native_glyphs=%d, te=%p, tpage=%d, uv=%d,%d)\n",
               s_font_used_native ? "native BW MR_FONT" : "fallback 8x9",
               native_count, (const void*)te,
               te ? (int)te[0x0a] : -1,
               te ? (int)te[0x04] : -1,
               te ? (int)te[0x05] : -1);
    }

    static uint8_t fill_rgba[BW_ATLAS_W * BW_ATLAS_H * 4];
    static uint8_t out_rgba[BW_ATLAS_W * BW_ATLAS_H * 4];
    memset(fill_rgba, 0, sizeof(fill_rgba));
    memset(out_rgba, 0, sizeof(out_rgba));

    for (int idx = 0; idx < 96; idx++) {
        int col = idx % BW_ATLAS_COLS;
        int row = idx / BW_ATLAS_COLS;
        int bx = col * BW_CELL_W;
        int by = row * BW_CELL_H;

        uint8_t mask[BW_CELL_H][BW_CELL_W];
        memset(mask, 0, sizeof(mask));
        for (int py = 0; py < BW_GLYPH_H; py++) {
            uint8_t bits = glyphs[idx][py];
            for (int px = 0; px < BW_GLYPH_W; px++) {
                if (bits & (1u << (7 - px))) {
                    mask[BW_PAD_Y + py][BW_PAD_X + px] = 1;
                }
            }
        }

        for (int cy = 0; cy < BW_CELL_H; cy++) {
            for (int cx = 0; cx < BW_CELL_W; cx++) {
                int ax = bx + cx;
                int ay = by + cy;
                int off = (ay * BW_ATLAS_W + ax) * 4;
                if (mask[cy][cx]) {
                    fill_rgba[off + 0] = 255;
                    fill_rgba[off + 1] = 255;
                    fill_rgba[off + 2] = 255;
                    fill_rgba[off + 3] = 255;
                }
                int hit = 0;
                for (int dy = -1; dy <= 1 && !hit; dy++) {
                    int ny = cy + dy;
                    if (ny < 0 || ny >= BW_CELL_H) continue;
                    for (int dx = -1; dx <= 1; dx++) {
                        int nx = cx + dx;
                        if (nx < 0 || nx >= BW_CELL_W) continue;
                        if (mask[ny][nx]) { hit = 1; break; }
                    }
                }
                if (hit) {
                    out_rgba[off + 0] = 255;
                    out_rgba[off + 1] = 255;
                    out_rgba[off + 2] = 255;
                    out_rgba[off + 3] = 255;
                }
            }
        }
    }

    upload_atlas_rgba(&s_font_outline_tex, out_rgba);
    upload_atlas_rgba(&s_font_fill_tex, fill_rgba);
    glBindTexture(GL_TEXTURE_2D, 0);
}

void bw_overlay_shutdown(void) {
    if (s_font_outline_tex != 0) {
        glDeleteTextures(1, &s_font_outline_tex);
        s_font_outline_tex = 0;
    }
    if (s_font_fill_tex != 0) {
        glDeleteTextures(1, &s_font_fill_tex);
        s_font_fill_tex = 0;
    }
    s_font_sig = 0xFFFFFFFFu;
    s_font_used_native = 0;
    s_font_logged = 0;
}

static void draw_rect(float x, float y, float w, float h, float r, float g, float b, float a) {
    glDisable(GL_TEXTURE_2D);
    glColor4f(r, g, b, a);
    glBegin(GL_QUADS);
    glVertex2f(x, y);
    glVertex2f(x + w, y);
    glVertex2f(x + w, y + h);
    glVertex2f(x, y + h);
    glEnd();
}

static void emit_text_quads(float x, float y, float scale, const char* text) {
    float cx = x - (float)BW_PAD_X * scale;
    float qy = y - (float)BW_PAD_Y * scale;
    float qw = (float)BW_CELL_W * scale;
    float qh = (float)BW_CELL_H * scale;
    float adv = BW_FONT_ADV * scale;

    glBegin(GL_QUADS);
    for (const char* p = text; *p; p++) {
        unsigned char c = (unsigned char)*p;
        if (c >= 0x21 && c < 0x7F) {
            int idx = (int)c - 0x20;
            int col = idx % BW_ATLAS_COLS;
            int row = idx / BW_ATLAS_COLS;
            float u0 = (float)(col * BW_CELL_W) / (float)BW_ATLAS_W;
            float v0 = (float)(row * BW_CELL_H) / (float)BW_ATLAS_H;
            float u1 = (float)((col + 1) * BW_CELL_W) / (float)BW_ATLAS_W;
            float v1 = (float)((row + 1) * BW_CELL_H) / (float)BW_ATLAS_H;

            glTexCoord2f(u0, v0); glVertex2f(cx,      qy);
            glTexCoord2f(u1, v0); glVertex2f(cx + qw, qy);
            glTexCoord2f(u1, v1); glVertex2f(cx + qw, qy + qh);
            glTexCoord2f(u0, v1); glVertex2f(cx,      qy + qh);
        }
        cx += adv;
    }
    glEnd();
}

static void draw_text(float x, float y, float scale, const char* text, float r, float g, float b, float a) {
    if (!text || !text[0]) return;
    ensure_font_atlas();
    glEnable(GL_TEXTURE_2D);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);

    /* Pass 1: thick per-glyph black outline */
    glBindTexture(GL_TEXTURE_2D, s_font_outline_tex);
    glColor4f(0.0f, 0.0f, 0.0f, a);
    emit_text_quads(x, y, scale, text);

    /* Pass 2: crisp glyph fill */
    glBindTexture(GL_TEXTURE_2D, s_font_fill_tex);
    glColor4f(r, g, b, a);
    emit_text_quads(x, y, scale, text);

    glBindTexture(GL_TEXTURE_2D, 0);
    glDisable(GL_TEXTURE_2D);
}

static float measure_text_w(const char* text, float scale) {
    if (!text || !text[0]) return 0.0f;
    size_t n = strlen(text);
    return ((float)n * BW_FONT_ADV - 1.5f) * scale;
}

static void draw_text_right(float right_x, float y, float scale, const char* text, float r, float g, float b, float a) {
    draw_text(right_x - measure_text_w(text, scale), y, scale, text, r, g, b, a);
}

static void draw_text_center(float cx, float y, float scale, const char* text, float r, float g, float b, float a) {
    draw_text(cx - measure_text_w(text, scale) * 0.5f, y, scale, text, r, g, b, a);
}

static void draw_outlined_cursor(float mx, float my) {
    draw_rect(mx - 4.0f, my - 4.0f, 8.0f, 8.0f, 0.0f, 0.0f, 0.0f, 1.0f);
    draw_rect(mx - 2.5f, my - 2.5f, 5.0f, 5.0f, 1.0f, 0.91f, 0.28f, 1.0f);
}

static void draw_slider_bar(float x, float y, float w, float h, float frac, int sel) {
    if (frac < 0.0f) frac = 0.0f;
    if (frac > 1.0f) frac = 1.0f;
    draw_rect(x - 2.0f, y - 2.0f, w + 4.0f, h + 4.0f, 0.0f, 0.0f, 0.0f, 0.95f);
    draw_rect(x, y, w, h, 0.14f, 0.14f, 0.14f, 0.55f);
    float fw = w * frac;
    if (fw > 0.0f) {
        draw_rect(x, y, fw, h,
                  sel ? 1.00f : 0.96f,
                  sel ? 0.91f : 0.96f,
                  sel ? 0.28f : 0.96f,
                  1.0f);
    }
}

static void render_skirmish_hub(const BwSkirmishHudState* hud) {
    static const char* const diff_names[3] = { "EASY", "NORMAL", "HARD" };
    static const char* const kind_names[4] = { "OPEN", "HUMAN", "AI BOT", "CLOSED" };

    /* Float directly over the live scene: zero scrim, zero modal box, zero hint bar */
    draw_text_center(320.0f, 18.0f, 2.2f, "MULTIPLAYER", 1.00f, 0.91f, 0.28f, 1.0f);

    static const char* const k_tabs[3] = { "SKIRMISH", "HOST LAN", "JOIN LAN" };
    for (int t = 0; t < 3; t++) {
        float tx = 80.0f + (float)t * 160.0f;
        int act = (hud->hub_tab == t);
        if (act) {
            char buf[32];
            snprintf(buf, sizeof(buf), "> %s", k_tabs[t]);
            draw_text_center(tx + 78.0f, 50.0f, 1.45f, buf, 1.00f, 0.91f, 0.28f, 1.0f);
        } else {
            draw_text_center(tx + 78.0f, 50.0f, 1.45f, k_tabs[t], 0.85f, 0.85f, 0.85f, 1.0f);
        }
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
        snprintf(labels[0], 48, "FIGHTER");    snprintf(values[0], 48, "%s", g_bw_char_names[cidx]);
        snprintf(labels[1], 48, "ARENA");      snprintf(values[1], 48, "%s", g_bw_arenas[(unsigned)hud->selected_map % BW_ARENA_COUNT].name);
        snprintf(labels[2], 48, "FRAG LIMIT"); snprintf(values[2], 48, "%d", hud->frag_limit);
        snprintf(labels[3], 48, "BOT COUNT");  snprintf(values[3], 48, "%d", hud->num_bots);
        for (int b = 0; b < 3; b++) {
            snprintf(labels[4 + b], 48, "BOT %d", b + 1);
            if (b + 1 > hud->num_bots) {
                snprintf(values[4 + b], 48, "OFF");
            } else if (hud->bot_chars[b] < 0 || hud->bot_chars[b] >= BW_CHAR_COUNT) {
                snprintf(values[4 + b], 48, "RANDOM");
            } else {
                snprintf(values[4 + b], 48, "%s", g_bw_char_names[hud->bot_chars[b]]);
            }
        }
        snprintf(labels[7], 48, "BOT SKILL");   snprintf(values[7], 48, "%s", diff_names[(unsigned)hud->difficulty % 3u]);
        snprintf(labels[8], 48, "START MATCH"); is_action[8] = 2;
        snprintf(labels[9], 48, "BACK");        is_action[9] = 1;
    } else if (hud->hub_tab == 1) {
        static const char* const p2_pad_names[3] = { "AUTO", "P2 PAD 1", "2 PADS" };
        row_count = 10;
        snprintf(labels[0], 48, "FIGHTER");    snprintf(values[0], 48, "%s", g_bw_char_names[cidx]);
        snprintf(labels[1], 48, "ARENA");      snprintf(values[1], 48, "%s", g_bw_arenas[(unsigned)hud->selected_map % BW_ARENA_COUNT].name);
        snprintf(labels[2], 48, "FRAG LIMIT"); snprintf(values[2], 48, "%d", hud->frag_limit);
        for (int s = 1; s < BW_MAX_SLOTS; s++) {
            int k = hud->net_slot_kind[s] & 3;
            snprintf(labels[2 + s], 48, "PLAYER %d", s + 1);
            if (k == 1) {
                snprintf(values[2 + s], 48, "%s %dms", hud->net_slot_names[s], hud->net_slot_ping[s]);
            } else {
                snprintf(values[2 + s], 48, "%s", kind_names[k]);
            }
        }
        snprintf(labels[6], 48, "P2 INPUT");   snprintf(values[6], 48, "%s", p2_pad_names[(unsigned)hud->net_p2_pad_mode % 3u]);
        snprintf(labels[7], 48, "LAUNCH 2ND SCREEN"); is_action[7] = 1;
        snprintf(labels[8], 48, "START HOST"); is_action[8] = 2;
        snprintf(labels[9], 48, "BACK");       is_action[9] = 1;
    } else {
        row_count = 8;
        snprintf(labels[0], 48, "FIGHTER");   snprintf(values[0], 48, "%s", g_bw_char_names[cidx]);
        snprintf(labels[1], 48, "SERVER IP"); snprintf(values[1], 48, "%s%s", hud->net_ip_buf, hud->net_editing_ip ? "_" : "");
        snprintf(labels[2], 48, "CONNECT");   is_action[2] = 2;
        for (int r = 0; r < 4; r++) {
            snprintf(labels[3 + r], 48, "LAN GAME %d", r + 1);
            if (r < hud->lan_room_count) {
                snprintf(values[3 + r], 48, "%s", hud->lan_room_desc[r]);
            } else {
                snprintf(values[3 + r], 48, "SCANNING");
            }
        }
        snprintf(labels[7], 48, "BACK");      is_action[7] = 1;
    }

    const float font_sz = 1.55f;
    for (int i = 0; i < row_count; i++) {
        float ry = 82.0f + (float)i * 33.0f;
        int sel = (hud->hub_cursor == i);
        int dim = (hud->hub_tab == 0 && i >= 4 && i <= 6 && (i - 3) > hud->num_bots);
        float r = dim ? 0.70f : (sel ? 1.00f : 1.00f);
        float g = dim ? 0.72f : (sel ? 0.91f : 1.00f);
        float b = dim ? 0.76f : (sel ? 0.28f : 1.00f);
        if (is_action[i]) {
            if (sel) {
                char buf[64];
                snprintf(buf, sizeof(buf), "> %s", labels[i]);
                draw_text_center(320.0f, ry + 4.0f, font_sz, buf, r, g, b, 1.0f);
            } else {
                draw_text_center(320.0f, ry + 4.0f, font_sz, labels[i], r, g, b, 1.0f);
            }
        } else {
            if (sel) {
                draw_text(64.0f, ry + 4.0f, font_sz, ">", r, g, b, 1.0f);
            }
            draw_text(88.0f, ry + 4.0f, font_sz, labels[i], r, g, b, 1.0f);
            if (values[i][0]) {
                draw_text_right(556.0f, ry + 4.0f, font_sz, values[i], r, g, b, 1.0f);
            }
        }
    }

    if (hud->hub_tab != 0 && hud->net_status[0]) {
        draw_text_center(320.0f, 425.0f, 1.35f, hud->net_status, 1.00f, 1.00f, 1.00f, 1.0f);
    }
    if (hud->hub_mouse_valid) {
        draw_outlined_cursor(hud->hub_mouse_x, hud->hub_mouse_y);
    }
}

static void render_arena_hud(const BwSkirmishHudState* hud) {
    float ky = 10.0f;
    for (int i = 0; i < BW_KILL_FEED_COUNT; i++) {
        if (hud->kill_feed[i].ticks <= 0 || !hud->kill_feed[i].text[0]) continue;
        float fade = (hud->kill_feed[i].ticks < 30) ? ((float)hud->kill_feed[i].ticks / 30.0f) : 1.0f;
        float cr = 1.00f, cg = 1.00f, cb = 1.00f;
        if (hud->kill_feed[i].highlight == 1) { cr = 1.00f; cg = 0.91f; cb = 0.28f; }
        else if (hud->kill_feed[i].highlight == 2) { cr = 1.00f; cg = 0.46f; cb = 0.42f; }
        draw_text(14.0f, ky, 1.25f, hud->kill_feed[i].text, cr, cg, cb, fade);
        ky += 18.0f;
    }

    if (hud->match_over) {
        int ws = (hud->winner_slot >= 0 && hud->winner_slot < BW_MAX_SLOTS) ? hud->winner_slot : 0;
        char title_buf[64];
        snprintf(title_buf, sizeof(title_buf), "VICTORY %s",
                 hud->slot_names[ws][0] ? hud->slot_names[ws] : "PLAYER");
        draw_text_center(320.0f, 130.0f, 2.2f, title_buf, 1.00f, 0.91f, 0.28f, 1.0f);
    } else if (hud->prematch_ticks > 0) {
        int sec = (hud->prematch_ticks + 29) / 30;
        char pbuf[48];
        snprintf(pbuf, sizeof(pbuf), "MATCH STARTS IN %d", sec);
        draw_text_center(320.0f, 200.0f, 2.0f, pbuf, 1.00f, 0.91f, 0.28f, 1.0f);
    } else if (hud->prematch_ticks <= 0 && hud->prematch_ticks > -24) {
        draw_text_center(320.0f, 200.0f, 2.4f, "FIGHT!", 1.00f, 0.91f, 0.28f, 1.0f);
    } else if (hud->human_respawn_ticks > 0) {
        int sec = (hud->human_respawn_ticks + 29) / 30;
        char rbuf[48];
        snprintf(rbuf, sizeof(rbuf), "RESPAWNING IN %d", sec);
        draw_text_center(320.0f, 206.0f, 1.9f, rbuf, 1.00f, 1.00f, 1.00f, 1.0f);
    } else if (hud->human_spawn_prot_ticks > 0) {
        draw_text_center(320.0f, 430.0f, 1.35f, "SPAWN PROTECTION", 1.00f, 1.00f, 1.00f, 1.0f);
    }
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

    const char* title = "OPTIONS";
    if (st->mode == BW_UI_PAUSE)              title = "PAUSED";
    else if (st->mode == BW_UI_HUB)           title = "OPTIONS";
    else if (st->mode == BW_UI_DISPLAY)       title = "VIDEO";
    else if (st->mode == BW_UI_DISPLAY_WORLD) title = "CAMERA & HUD";
    else if (st->mode == BW_UI_GFX_FX)        title = "GRAPHICS";
    else if (st->mode == BW_UI_AUDIO)         title = "AUDIO";
    else if (st->mode == BW_UI_CONTROLS)      title = "CONTROLS";
    else if (st->mode == BW_UI_KEYBINDS_1)    title = "KEYBINDS 1/2";
    else if (st->mode == BW_UI_KEYBINDS_2)    title = "KEYBINDS 2/2";
    else if (st->mode == BW_UI_GAMEPLAY)      title = "GAMEPLAY";
    else if (st->mode == BW_UI_CHEATS)        title = "CHEATS";
    else if (st->mode == BW_UI_MODS)          title = "MODS";

    draw_text_center(320.0f, 38.0f, 2.4f, title, 1.00f, 0.91f, 0.28f, 1.0f);

    char labels[8][48];
    char values[8][48];
    float sliders[8];
    int centered[8];
    int row_count = 0;
    for (int i = 0; i < 8; i++) {
        labels[i][0] = '\0';
        values[i][0] = '\0';
        sliders[i] = -1.0f;
        centered[i] = 0;
    }

    static const char* const k_vmodes[3] = { "BORDERLESS", "WINDOWED", "FULLSCREEN" };
    static const char* const k_fogs[3]   = { "CLASSIC", "EXTENDED", "MAX" };
    static const char* const k_diffs[3]  = { "EASY", "NORMAL", "HARD" };
    static const char* const k_asps[3]   = { "4:3", "16:9", "STRETCH" };
    static const char* const k_fps[2]    = { "30 FPS", "60 FPS" };
    static const char* const k_blooms[3] = { "OFF", "LOW", "HIGH" };
    static const char* const k_asrc[3]   = { "AUTO", "PC CD", "PS1" };
    static const char* const k_mlook[3]  = { "OFF", "HOLD MMB", "FREE" };
    static const char* const k_fsrc[3]   = { "AUTO", "PC", "PS1" };
    static const char* const k_act_names[12] = {
        "FORWARD", "BACKWARD", "TURN LEFT", "TURN RIGHT",
        "STRAFE LEFT", "STRAFE RIGHT", "FIRE", "SPECIAL",
        "JUMP", "TRANSFORM", "CAMERA", "SIDESTEP"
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
        snprintf(labels[1], 48, "GRAPHICS"); snprintf(values[1], 48, fx_on ? "%d ON" : "CLASSIC", fx_on);
        snprintf(labels[2], 48, "AUDIO");    snprintf(values[2], 48, "%d%%", st->bgm_volume);
        snprintf(labels[3], 48, "CONTROLS"); snprintf(values[3], 48, "%s", st->modern_controls ? "MODERN" : "CLASSIC");
        snprintf(labels[4], 48, "GAMEPLAY");
        snprintf(labels[5], 48, "MODS");
        {
            const char* mp = st->mod_pack_label;
            if (!mp[0] || strcmp(mp, "STOCK (OFF)") == 0) mp = "STOCK";
            snprintf(values[5], 48, "%s", mp);
        }
        snprintf(labels[6], 48, "BACK");     centered[6] = 1;
    } else if (st->mode == BW_UI_DISPLAY) {
        row_count = 7;
        snprintf(labels[0], 48, "WINDOW");       snprintf(values[0], 48, "%s", k_vmodes[st->video_mode % 3]);
        snprintf(labels[1], 48, "RESOLUTION");   snprintf(values[1], 48, "%d X %d", st->width, st->height);
        snprintf(labels[2], 48, "DISPLAY");      snprintf(values[2], 48, "MONITOR %d", st->monitor_idx + 1);
        snprintf(labels[3], 48, "V-SYNC");       snprintf(values[3], 48, "%s", st->vsync ? "ON" : "OFF");
        snprintf(labels[4], 48, "FRAME RATE");   snprintf(values[4], 48, "%s", k_fps[(unsigned)st->fps_mode % 2u]);
        snprintf(labels[5], 48, "CAMERA & HUD"); centered[5] = 1;
        snprintf(labels[6], 48, "BACK");         centered[6] = 1;
    } else if (st->mode == BW_UI_DISPLAY_WORLD) {
        row_count = 7;
        snprintf(labels[0], 48, "ASPECT");         snprintf(values[0], 48, "%s", k_asps[(unsigned)st->aspect_mode % 3u]);
        snprintf(labels[1], 48, "TEXTURES");       snprintf(values[1], 48, "%s", st->texture_filter ? "SMOOTH" : "SHARP");
        snprintf(labels[2], 48, "HUD BOUNDS");     snprintf(values[2], 48, "%s", st->hud_layout ? "4:3 SAFE" : "EDGE");
        snprintf(labels[3], 48, "DRAW DIST");      snprintf(values[3], 48, "%s", k_fogs[st->fog_mode % 3]);
        snprintf(labels[4], 48, "HUD STYLE");      snprintf(values[4], 48, "%s", st->ps1_hud_contrast ? "PS1" : "PC");
        snprintf(labels[5], 48, "RESET DEFAULTS"); centered[5] = 1;
        snprintf(labels[6], 48, "BACK");           centered[6] = 1;
    } else if (st->mode == BW_UI_GFX_FX) {
        row_count = 6;
        snprintf(labels[0], 48, "ANTI-ALIASING");
        if (st->gfx_msaa > 0) snprintf(values[0], 48, "%dX", st->gfx_msaa);
        else                  snprintf(values[0], 48, "OFF");
        snprintf(labels[1], 48, "BLOOM");          snprintf(values[1], 48, "%s", k_blooms[(unsigned)st->gfx_bloom % 3u]);
        snprintf(labels[2], 48, "DYNAMIC LIGHTS"); snprintf(values[2], 48, "%s", st->gfx_lights ? "ON" : "OFF");
        snprintf(labels[3], 48, "ANISOTROPIC");
        if (st->gfx_aniso > 0) snprintf(values[3], 48, "%dX", st->gfx_aniso);
        else                   snprintf(values[3], 48, "OFF");
        snprintf(labels[4], 48, "RESET DEFAULTS"); centered[4] = 1;
        snprintf(labels[5], 48, "BACK");           centered[5] = 1;
    } else if (st->mode == BW_UI_AUDIO) {
        row_count = 4;
        snprintf(labels[0], 48, "MUSIC");      snprintf(values[0], 48, "%3d%%", st->bgm_volume); sliders[0] = (float)st->bgm_volume / 100.0f;
        snprintf(labels[1], 48, "SFX");        snprintf(values[1], 48, "%3d%%", st->sfx_volume); sliders[1] = (float)st->sfx_volume / 100.0f;
        snprintf(labels[2], 48, "SOUNDTRACK"); snprintf(values[2], 48, "%s", k_asrc[(unsigned)st->audio_source % 3u]);
        snprintf(labels[3], 48, "BACK");       centered[3] = 1;
    } else if (st->mode == BW_UI_CONTROLS) {
        row_count = 8;
        snprintf(labels[0], 48, "PRESET");         snprintf(values[0], 48, "%s", st->modern_controls ? "MODERN" : "CLASSIC");
        snprintf(labels[1], 48, "MOUSE LOOK");     snprintf(values[1], 48, "%s", k_mlook[(unsigned)st->mouse_look_mode % 3u]);
        snprintf(labels[2], 48, "LOOK SENS");      snprintf(values[2], 48, "%.1fX", st->mouse_sens); sliders[2] = (st->mouse_sens - 0.2f) / 3.8f;
        snprintf(labels[3], 48, "INVERT Y");       snprintf(values[3], 48, "%s", st->invert_y ? "ON" : "OFF");
        snprintf(labels[4], 48, "DEADZONE");       snprintf(values[4], 48, "%d%%", (int)(st->gamepad_deadzone * 100.0f + 0.5f)); sliders[4] = (st->gamepad_deadzone - 0.05f) / 0.45f;
        snprintf(labels[5], 48, "KEYBINDS");       centered[5] = 1;
        snprintf(labels[6], 48, "RESET DEFAULTS"); centered[6] = 1;
        snprintf(labels[7], 48, "BACK");           centered[7] = 1;
    } else if (st->mode == BW_UI_KEYBINDS_1) {
        row_count = 8;
        for (int i = 0; i < 6; i++) {
            snprintf(labels[i], 48, "%s", k_act_names[i]);
            if (st->listening_act == i) {
                snprintf(values[i], 48, "PRESS KEY");
            } else {
                format_vk_name(st->keybinds[i], values[i], sizeof(values[i]));
            }
        }
        snprintf(labels[6], 48, "NEXT PAGE"); centered[6] = 1;
        snprintf(labels[7], 48, "BACK");      centered[7] = 1;
    } else if (st->mode == BW_UI_KEYBINDS_2) {
        row_count = 8;
        for (int i = 0; i < 6; i++) {
            int act = i + 6;
            snprintf(labels[i], 48, "%s", k_act_names[act]);
            if (st->listening_act == act) {
                snprintf(values[i], 48, "PRESS KEY");
            } else {
                format_vk_name(st->keybinds[act], values[i], sizeof(values[i]));
            }
        }
        snprintf(labels[6], 48, "RESET DEFAULTS"); centered[6] = 1;
        snprintf(labels[7], 48, "BACK");           centered[7] = 1;
    } else if (st->mode == BW_UI_GAMEPLAY) {
        row_count = 8;
        snprintf(labels[0], 48, "SKIP INTROS");  snprintf(values[0], 48, "%s", st->skip_fmv ? "ON" : "OFF");
        snprintf(labels[1], 48, "CUTSCENES");    snprintf(values[1], 48, "%s", k_fsrc[(unsigned)st->fmv_source % 3u]);
        snprintf(labels[2], 48, "KILL FEED");    snprintf(values[2], 48, "%s", st->hud_kill_feed ? "ON" : "OFF");
        snprintf(labels[3], 48, "HIT MARKERS");  snprintf(values[3], 48, "%s", st->hud_hit_feedback ? "ON" : "OFF");
        snprintf(labels[4], 48, "DEFAULT BOTS"); snprintf(values[4], 48, "%d", st->default_bot_count);
        snprintf(labels[5], 48, "BOT SKILL");    snprintf(values[5], 48, "%s", k_diffs[st->default_bot_diff % 3]);
        snprintf(labels[6], 48, "CHEATS");       centered[6] = 1;
        snprintf(labels[7], 48, "BACK");         centered[7] = 1;
    } else if (st->mode == BW_UI_CHEATS) {
        row_count = 7;
        snprintf(labels[0], 48, "GOD MODE");     snprintf(values[0], 48, "%s", st->god_mode ? "ON" : "OFF");
        snprintf(labels[1], 48, "NO ENERGON");   snprintf(values[1], 48, "%s", st->no_energon_drain ? "ON" : "OFF");
        snprintf(labels[2], 48, "HEAL");         snprintf(values[2], 48, "APPLY");
        snprintf(labels[3], 48, "UNLOCK MAPS");  snprintf(values[3], 48, "APPLY");
        snprintf(labels[4], 48, "UNLOCK CAST");  snprintf(values[4], 48, "APPLY");
        snprintf(labels[5], 48, "DEBUG HUD");    snprintf(values[5], 48, "%s", st->dbg_hud_open ? "ON" : "OFF");
        snprintf(labels[6], 48, "BACK");         centered[6] = 1;
    } else if (st->mode == BW_UI_MODS) {
        row_count = 7;
        snprintf(labels[0], 48, "ACTIVE PACK");
        {
            const char* mp = st->mod_pack_label;
            if (!mp[0] || strcmp(mp, "STOCK (OFF)") == 0) mp = "STOCK";
            snprintf(values[0], 48, "%s", mp);
        }
        snprintf(labels[1], 48, "CUSTOM AUDIO");   snprintf(values[1], 48, "%s", st->mod_audio_enabled ? "ON" : "OFF");
        snprintf(labels[2], 48, "CUSTOM TEX");     snprintf(values[2], 48, "%s", st->mod_textures_enabled ? "ON" : "OFF");
        snprintf(labels[3], 48, "CUSTOM MODELS");  snprintf(values[3], 48, "%s", st->mod_mwd_enabled ? "ON" : "OFF");
        snprintf(labels[4], 48, "DUMP VOICES");    snprintf(values[4], 48, "EXPORT");
        snprintf(labels[5], 48, "DUMP TEXTURES");  snprintf(values[5], 48, "%s", st->mod_dump_textures ? "ON" : "OFF");
        snprintf(labels[6], 48, "BACK");           centered[6] = 1;
    }

    /* Synchronized with get_menu_layout() in settings_menu.c */
    float row_y0 = 110.0f;
    float row_step = 46.0f;
    float font_sz = 1.85f;
    if (st->mode == BW_UI_PAUSE || st->mode == BW_UI_AUDIO) {
        row_y0 = 148.0f; row_step = 54.0f; font_sz = 2.05f;
    } else if (st->mode == BW_UI_GFX_FX) {
        row_y0 = 122.0f; row_step = 48.0f; font_sz = 1.90f;
    } else if (st->mode == BW_UI_CONTROLS || st->mode == BW_UI_KEYBINDS_1 ||
               st->mode == BW_UI_KEYBINDS_2 || st->mode == BW_UI_GAMEPLAY) {
        row_y0 = 104.0f; row_step = 42.0f; font_sz = 1.75f;
    }

    for (int i = 0; i < row_count; i++) {
        float ry = row_y0 + (float)i * row_step;
        float ty = ry + (row_step - (float)BW_GLYPH_H * font_sz) * 0.5f;
        int sel = (st->cursor == i) ? 1 : 0;
        float tr = sel ? 1.00f : 1.00f;
        float tg = sel ? 0.91f : 1.00f;
        float tb = sel ? 0.28f : 1.00f;

        if (centered[i]) {
            if (sel) {
                char buf[64];
                snprintf(buf, sizeof(buf), "> %s", labels[i]);
                draw_text_center(320.0f, ty, font_sz, buf, tr, tg, tb, 1.0f);
            } else {
                draw_text_center(320.0f, ty, font_sz, labels[i], tr, tg, tb, 1.0f);
            }
        } else {
            if (sel) {
                draw_text(38.0f, ty, font_sz, ">", tr, tg, tb, 1.0f);
            }
            draw_text(64.0f, ty, font_sz, labels[i], tr, tg, tb, 1.0f);
            if (sliders[i] >= 0.0f) {
                float sy = ry + (row_step - 14.0f) * 0.5f;
                draw_slider_bar(342.0f, sy, 140.0f, 14.0f, sliders[i], sel);
                draw_text_right(584.0f, ty, font_sz, values[i], tr, tg, tb, 1.0f);
            } else if (values[i][0]) {
                draw_text_right(584.0f, ty, font_sz, values[i], tr, tg, tb, 1.0f);
            }
        }
    }

    if (st->mouse_valid) {
        draw_outlined_cursor(st->mouse_x, st->mouse_y);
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

    /* Centered 4:3 overlay viewport so menus, hitmarker, and kill feed stay unstretched */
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
        if (dir & BW_DMG_DIR_TOP)    draw_rect(0.0f,   0.0f,   640.0f, 34.0f,  0.94f, 0.06f, 0.04f, a);
        if (dir & BW_DMG_DIR_BOTTOM) draw_rect(0.0f,   446.0f, 640.0f, 34.0f,  0.94f, 0.06f, 0.04f, a);
        if (dir & BW_DMG_DIR_LEFT)   draw_rect(0.0f,   34.0f,  34.0f,  412.0f, 0.94f, 0.06f, 0.04f, a);
        if (dir & BW_DMG_DIR_RIGHT)  draw_rect(606.0f, 34.0f,  34.0f,  412.0f, 0.94f, 0.06f, 0.04f, a);
    }
    if (allow_hit_fx && hud->hit_confirm_ticks > 0 && hud->arena_active) {
        if (hud->hit_was_kill) {
            char kbuf[48];
            snprintf(kbuf, sizeof(kbuf), "FRAGGED %s", hud->hit_target_name);
            draw_text_center(320.0f, 44.0f, 1.55f, kbuf, 1.00f, 0.91f, 0.28f, 1.0f);
        }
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
        render_settings_menu(settings);
    } else if (hud->arena_active) {
        render_arena_hud(hud);
    } else if (hud->sound_menu_open) {
        int vol = hud->bgm_volume;
        if (vol < 0) vol = 0;
        if (vol > 100) vol = 100;
        char mhdr[48];
        snprintf(mhdr, sizeof(mhdr), "MUSIC %3d%%", vol);
        draw_text_center(320.0f, 24.0f, 1.7f, mhdr, 1.00f, 1.00f, 1.00f, 1.0f);
        draw_slider_bar(184.0f, 48.0f, 272.0f, 12.0f, (float)vol / 100.0f, 1);
    }
    if (hud->dbg_hud_open && !settings_open && !hud->hub_open) {
        float by = hud->arena_active ? 32.0f : 10.0f;
        uint8_t lvl = *(volatile uint8_t*)0x004bade5u;
        int16_t hp  = *(volatile int16_t*)(0x0050abe0u + 0x168u);
        int16_t px  = *(volatile int16_t*)(0x0050abe0u + 0x0e8u);
        int16_t py  = *(volatile int16_t*)(0x0050abe0u + 0x0eau);
        int16_t pz  = *(volatile int16_t*)(0x0050abe0u + 0x0ecu);
        char dbg1[96], dbg2[96];
        snprintf(dbg1, sizeof(dbg1), "DBG LVL:%u %s HP:%d GOD:%s %d,%d,%d",
                 (unsigned)lvl, (lvl >= 20 && lvl <= 39) ? "PRD" : "MAX",
                 (int)hp, hud->dbg_god_mode ? "ON" : "OFF", (int)px, (int)py, (int)pz);
        snprintf(dbg2, sizeof(dbg2), "F2:GOD F3:HEAL F4:UNLOCK F5/F6:LVL F7:FAC F8:HIDE");
        draw_text(14.0f, by,        1.15f, dbg1, 1.00f, 1.00f, 1.00f, 1.0f);
        draw_text(14.0f, by + 16.0f, 1.00f, dbg2, 1.00f, 1.00f, 1.00f, 1.0f);
    }
    if (hud->toast_ticks > 0) {
        const char* msg = hud->toast_text[0] ? hud->toast_text : "SAVED";
        draw_text_center(320.0f, 444.0f, 1.50f, msg, 1.00f, 0.91f, 0.28f, 1.0f);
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
