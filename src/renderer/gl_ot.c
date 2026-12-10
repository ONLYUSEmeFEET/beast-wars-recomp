/*
 * OpenGL DrawOTag Primitive Rasterizer (19 verified opcodes 0x00..0x12)
 * Walks Millennium MR_OT linked list (next = *(uint32_t*)node, skip if next & 1).
 */
#include "renderer/bw_mr_types.h"
#include "renderer/gl_gfx_fx.h"
#include <windows.h>
#include <GL/gl.h>
#include <stdlib.h>
#include <string.h>

#ifndef GL_FUNC_ADD
#define GL_FUNC_ADD              0x8006
#endif
#ifndef GL_FUNC_REVERSE_SUBTRACT
#define GL_FUNC_REVERSE_SUBTRACT 0x800B
#endif
typedef void (APIENTRY *pfn_glBlendEquation_t)(GLenum);
static pfn_glBlendEquation_t s_glBlendEquation = NULL;
static int s_blend_eq_resolved = 0;

static int s_win_w = 640;
static int s_win_h = 480;
static int s_log_w = 640;
static int s_log_h = 480;
static int s_vp_x  = 0;
static int s_vp_y  = 0;
static int s_vp_w  = 640;
static int s_vp_h  = 480;
static uint32_t s_prims_this_frame = 0;
static uint32_t s_op_counts[256];
static uint32_t s_current_tpage = 0;
static int      s_aspect_mode = 0; /* 0 = Classic 4:3, 1 = Hor+ Widescreen, 2 = Stretch 16:9 */
static int      s_hud_layout  = 0; /* 0 = Edge-Anchored, 1 = 4:3 Safe-Zone */
static int      s_fog_mode    = 0; /* 0 = Classic 1998, 1 = Extended, 2 = Clear */
static int      s_ps1_hud     = 0; /* 1 = Opaque PS1 HUD contrast */
static int      s_is_hud_ot   = 0; /* 1 while drawing 2D HUD viewport DAT_004f8920 */
static int      s_expand_sky  = 0; /* 1 while drawing 3D world OT in Hor+ Widescreen */

void bw_ot_set_display_modes(int aspect_mode, int hud_layout, int fog_mode, int ps1_hud_contrast) {
    if (aspect_mode < 0) aspect_mode = 0;
    if (aspect_mode > 2) aspect_mode = 2;
    s_aspect_mode = aspect_mode;
    s_hud_layout  = hud_layout ? 1 : 0;
    if (fog_mode < 0) fog_mode = 0;
    if (fog_mode > 2) fog_mode = 2;
    s_fog_mode = fog_mode;
    s_ps1_hud  = ps1_hud_contrast ? 1 : 0;
}

int bw_ot_get_virtual_width(void) {
    return s_log_w;
}

void bw_ot_get_stats(uint32_t* out_counts) {
    if (out_counts) memcpy(out_counts, s_op_counts, sizeof(s_op_counts));
}

void bw_ot_init(void) {
    s_prims_this_frame = 0;
    s_current_tpage = 0;
    memset(s_op_counts, 0, sizeof(s_op_counts));
}

void bw_ot_shutdown(void) {
    glBindTexture(GL_TEXTURE_2D, 0);
}

void bw_ot_begin_scene(int win_w, int win_h, int logical_w, int logical_h) {
    s_win_w = win_w > 0 ? win_w : 640;
    s_win_h = win_h > 0 ? win_h : 480;
    s_log_w = logical_w > 0 ? logical_w : 640;
    s_log_h = logical_h > 0 ? logical_h : 480;
    s_prims_this_frame = 0;
    s_current_tpage = 0;

    if (!s_blend_eq_resolved) {
        s_blend_eq_resolved = 1;
        s_glBlendEquation = (pfn_glBlendEquation_t)wglGetProcAddress("glBlendEquation");
    }

    int16_t gs = *(volatile int16_t*)0x00508c8cu;
    int in_3d_game = (gs == 2 || gs == 4) ? 1 : 0;
    if (s_aspect_mode == 1 && in_3d_game && s_win_w * 3 > s_win_h * 4) {
        /* True Hor+ Widescreen: 1:1 square pixels on a wider virtual canvas (W_virt x 480) */
        int vw = (int)((480.0f * (float)s_win_w / (float)s_win_h) + 0.5f);
        vw = (vw + 1) & ~1;
        if (vw < 640)  vw = 640;
        if (vw > 1280) vw = 1280;
        s_log_w = vw;
        s_log_h = 480;
        s_vp_x = 0;
        s_vp_y = 0;
        s_vp_w = s_win_w;
        s_vp_h = s_win_h;
    } else if (s_aspect_mode == 2 && in_3d_game) {
        /* Stretch 16:9 fill during 3D gameplay (Frontend stays 4:3) */
        s_vp_x = 0;
        s_vp_y = 0;
        s_vp_w = s_win_w;
        s_vp_h = s_win_h;
    } else {
        /* 4:3 pillarboxed viewport inside native window */
        int target_w = s_win_w;
        int target_h = (s_win_w * 3) / 4;
        if (target_h > s_win_h) {
            target_h = s_win_h;
            target_w = (s_win_h * 4) / 3;
        }
        s_vp_w = target_w > 0 ? target_w : s_win_w;
        s_vp_h = target_h > 0 ? target_h : s_win_h;
        s_vp_x = (s_win_w - s_vp_w) / 2;
        s_vp_y = (s_win_h - s_vp_h) / 2;
    }

    /* Do NOT glClear here! mr_clear_viewport() clears once per frame; BW.EXE runs multiple
     * BeginScene/DrawOTag passes per frame (e.g. Beast Wars logo + flames + menu text). */
    glViewport(s_vp_x, s_vp_y, s_vp_w, s_vp_h);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0.0, (double)s_log_w, (double)s_log_h, 0.0, -1.0, 1.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glEnable(GL_ALPHA_TEST);
    glAlphaFunc(GL_GREATER, 0.01f);
}

/* Retail BWD3D16R.DLL (0x10001000):
 *   - Bit 9  (0x00200): SKIP_CLIP_TEST (NOT alpha!)
 *   - Bit 18 (0x40000): ALPHABLENDENABLE (tpage>>8 == 1 -> additive ONE/ONE, else SRC_ALPHA/ONE_MINUS_SRC_ALPHA)
 */
static float apply_blend_mode(uint32_t code, uint32_t tpage_word, uint8_t prim_a0) {
    if ((code & 0x40000u) == 0u) {
        glDisable(GL_BLEND);
        if (s_glBlendEquation) s_glBlendEquation(GL_FUNC_ADD);
        return 1.0f;
    }
    glEnable(GL_BLEND);
    uint32_t mode = (tpage_word >> 8) & 0xFFu;
    if (mode == 1u) {
        /* PS1 ABR 1: Additive (dst + src) */
        if (s_glBlendEquation) s_glBlendEquation(GL_FUNC_ADD);
        glBlendFunc(GL_ONE, GL_ONE);
        return 1.0f;
    }
    if (mode == 2u) {
        /* PS1 ABR 2: Subtractive (dst - src) */
        if (s_glBlendEquation) {
            s_glBlendEquation(GL_FUNC_REVERSE_SUBTRACT);
            glBlendFunc(GL_ONE, GL_ONE);
            return 1.0f;
        }
        glBlendFunc(GL_ZERO, GL_ONE_MINUS_SRC_COLOR);
        return 1.0f;
    }
    if (mode == 3u) {
        /* PS1 ABR 3: Quarter additive (dst + 0.25*src) */
        if (s_glBlendEquation) s_glBlendEquation(GL_FUNC_ADD);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE);
        return 0.25f;
    }
    /* PS1 ABR 0: SRC_ALPHA / INV_SRC_ALPHA using actual prim_a0 (verified in MRD3D16R.DLL) */
    if (s_glBlendEquation) s_glBlendEquation(GL_FUNC_ADD);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    if (s_ps1_hud && s_is_hud_ot) {
        return 0.94f;
    }
    if (prim_a0 >= 0x40u) {
        return (float)prim_a0 / 255.0f;
    }
    return 0.68f;
}

/* Untextured primitives (F3/F4/G3/G4/LINE/TILE) use raw 0..255 vertex colors in retail MRD3D16R.DLL
 * (verified in quarrel07/frogger-pc-decomp/MRD3D/mr_d3d_render2.c: NO 2x MRColour_remap!).
 * Only textured primitives (FT3/FT4/GT3/GT4/SPRT) use 2x MRColour_remap (128 = 1.0). */
static inline float untex_col(uint8_t c) {
    return (float)c / 255.0f;
}

static inline float psx_col(uint8_t c) {
    /* PS1 / Millennium textured neutral lighting is 128 (0x80) = 1.0; clamp at 1.0 */
    float f = (float)c / 128.0f;
    if (f > 1.0f) f = 1.0f;
    /* Extended / Clear draw-distance fog lift: gently lifts distance-darkened 3D terrain vertices
     * without clipping bright colors or changing pure black (c == 0) sky/cutout pixels. */
    if (s_fog_mode > 0 && c > 2u) {
        float lift = (s_fog_mode == 2) ? 0.34f : 0.18f;
        f = f + (1.0f - f) * lift;
        if (f > 1.0f) f = 1.0f;
    }
    return f;
}

static inline void inset_sprite_uv(float* u0, float* u1) {
    const float eps = 0.35f / 256.0f;
    if (*u1 - *u0 > 2.0f * eps) {
        *u0 += eps;
        *u1 -= eps;
    } else if (*u0 - *u1 > 2.0f * eps) {
        *u0 -= eps;
        *u1 += eps;
    }
}

static void bind_tpage(uint32_t tpage_word, int textured) {
    if (!textured) {
        glDisable(GL_TEXTURE_2D);
        glDisable(GL_ALPHA_TEST);
        return;
    }
    int page_idx = (int)(tpage_word & 0x0Fu);
    uint32_t tid = bw_tex_get_gl_id(page_idx);
    if (tid != 0) {
        glEnable(GL_TEXTURE_2D);
        glEnable(GL_ALPHA_TEST);
        glBindTexture(GL_TEXTURE_2D, (GLuint)tid);
    } else {
        glDisable(GL_TEXTURE_2D);
        glDisable(GL_ALPHA_TEST);
    }
}

static void maybe_emit_dynamic_light(int cx, int cy, int span_px,
                                     uint8_t r8, uint8_t g8, uint8_t b8,
                                     int is_additive) {
    if (s_is_hud_ot || !bw_gfx_wants_lights()) return;
    if (s_win_w <= 0 || s_win_h <= 0 || s_log_w <= 0 || s_log_h <= 0) return;

    float r = (float)r8 / 255.0f;
    float g = (float)g8 / 255.0f;
    float b = (float)b8 / 255.0f;
    float peak = r > g ? (r > b ? r : b) : (g > b ? g : b);

    if (is_additive) {
        /* Additive projectiles, lasers, explosions, Energon pickups */
        if (peak < 0.25f || span_px < 2 || span_px > 260) return;
        float norm_r = r / peak, norm_g = g / peak, norm_b = b / peak;
        float rad = 0.08f + ((float)span_px / 480.0f) * 0.45f;
        float u = ((float)s_vp_x + ((float)cx / (float)s_log_w) * (float)s_vp_w) / (float)s_win_w;
        float v = ((float)s_vp_y + (1.0f - (float)cy / (float)s_log_h) * (float)s_vp_h) / (float)s_win_h;
        bw_gfx_add_light(u, v, rad, norm_r, norm_g, norm_b, 0.55f + peak * 0.45f);
    } else {
        /* Saturated green acid pools or bright orange/red lava hazards */
        int is_acid = (g8 > 140u && g8 > (uint8_t)(r8 + 45u) && g8 > (uint8_t)(b8 + 45u));
        int is_lava = (r8 > 180u && g8 < 130u && b8 < 60u);
        if ((is_acid || is_lava) && span_px >= 12 && span_px <= 220) {
            float u = ((float)s_vp_x + ((float)cx / (float)s_log_w) * (float)s_vp_w) / (float)s_win_w;
            float v = ((float)s_vp_y + (1.0f - (float)cy / (float)s_log_h) * (float)s_vp_h) / (float)s_win_h;
            if (is_acid) bw_gfx_add_light(u, v, 0.14f, 0.25f, 1.00f, 0.30f, 0.36f);
            else         bw_gfx_add_light(u, v, 0.16f, 1.00f, 0.42f, 0.12f, 0.40f);
        }
    }
}

static void emit_prim(const uint8_t* p, int off_x, int off_y) {
    uint32_t code = *(const uint32_t*)(p + 0x04);
    uint8_t op = (uint8_t)(code & 0xFFu);
    /* Only SPRT (0x10) inherits s_current_tpage from DR_TPAGE (0x11); textured polys carry their own
     * tpage at +0x08; untextured polys (F3/F4/G3/G4/TILE/LINE) have NO tpage and must use ABR 0
     * (standard SRC_ALPHA/INV_SRC_ALPHA), never a stale additive s_current_tpage from earlier sprites!
     * (Fixes stacked 5-layer SP/MP enemy health bars in FUN_00456a20 blowing out to solid yellow-white!) */
    uint32_t tpage_for_blend = (op == 0x10u) ? s_current_tpage : 0u;
    uint8_t prim_a0 = p[0x0b];
    if (op == 0x02 || op == 0x03 || op == 0x06 || op == 0x07 || op == 0x12) {
        tpage_for_blend = *(const uint32_t*)(p + 0x08);
        prim_a0 = p[0x0f];
    }
    float alpha = apply_blend_mode(code, tpage_for_blend, prim_a0);
    int is_additive_fx = ((code & 0x40000u) != 0u && ((tpage_for_blend >> 8) & 0xFFu) == 1u) ? 1 : 0;
    /* Prevent BW.EXE's ambient Energon radiation overlay (DAT_004d3418 / DAT_004eead0) from
     * visually hiding the empty portion of the player's Energon bar in high-radiation levels! */
    uintptr_t pva = (uintptr_t)p;
    if (s_is_hud_ot && ((pva >= 0x004d3418u && pva < 0x004d3478u) ||
                        (pva >= 0x004eead0u && pva < 0x004eeb30u))) {
        glEnable(GL_BLEND);
        if (s_glBlendEquation) s_glBlendEquation(GL_FUNC_ADD);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        alpha = 0.25f;
    }
    s_prims_this_frame++;
    s_op_counts[op]++;

    switch (op) {
        case 0x00: { /* POLY_F3: flat triangle */
            bind_tpage(0, 0);
            glColor4f(untex_col(p[0x08]), untex_col(p[0x09]), untex_col(p[0x0a]), alpha);
            glBegin(GL_TRIANGLES);
            glVertex2i(*(const int16_t*)(p + 0x0c) + off_x, *(const int16_t*)(p + 0x0e) + off_y);
            glVertex2i(*(const int16_t*)(p + 0x10) + off_x, *(const int16_t*)(p + 0x12) + off_y);
            glVertex2i(*(const int16_t*)(p + 0x14) + off_x, *(const int16_t*)(p + 0x16) + off_y);
            glEnd();
            break;
        }
        case 0x01: { /* POLY_F4: flat quad */
            bind_tpage(0, 0);
            glColor4f(untex_col(p[0x08]), untex_col(p[0x09]), untex_col(p[0x0a]), alpha);
            int x0 = *(const int16_t*)(p + 0x0c) + off_x, y0 = *(const int16_t*)(p + 0x0e) + off_y;
            int x1 = *(const int16_t*)(p + 0x10) + off_x, y1 = *(const int16_t*)(p + 0x12) + off_y;
            int x2 = *(const int16_t*)(p + 0x14) + off_x, y2 = *(const int16_t*)(p + 0x16) + off_y;
            int x3 = *(const int16_t*)(p + 0x18) + off_x, y3 = *(const int16_t*)(p + 0x1a) + off_y;
            if (s_expand_sky && x0 <= 0 && x2 <= 0 && x1 >= 638 && x3 >= 638) {
                x1 = s_log_w; x3 = s_log_w;
            }
            glBegin(GL_TRIANGLES);
            glVertex2i(x0, y0); glVertex2i(x1, y1); glVertex2i(x2, y2);
            glVertex2i(x1, y1); glVertex2i(x3, y3); glVertex2i(x2, y2);
            glEnd();
            break;
        }
        case 0x02: { /* POLY_FT3: flat textured triangle */
            bind_tpage(*(const uint32_t*)(p + 0x08), 1);
            glColor4f(psx_col(p[0x0c]), psx_col(p[0x0d]), psx_col(p[0x0e]), alpha);
            glBegin(GL_TRIANGLES);
            glTexCoord2f(p[0x14] / 256.0f, p[0x15] / 256.0f);
            glVertex2i(*(const int16_t*)(p + 0x10) + off_x, *(const int16_t*)(p + 0x12) + off_y);
            glTexCoord2f(p[0x1c] / 256.0f, p[0x1d] / 256.0f);
            glVertex2i(*(const int16_t*)(p + 0x18) + off_x, *(const int16_t*)(p + 0x1a) + off_y);
            glTexCoord2f(p[0x24] / 256.0f, p[0x25] / 256.0f);
            glVertex2i(*(const int16_t*)(p + 0x20) + off_x, *(const int16_t*)(p + 0x22) + off_y);
            glEnd();
            break;
        }
        case 0x03: { /* POLY_FT4: flat textured quad */
            bind_tpage(*(const uint32_t*)(p + 0x08), 1);
            glColor4f(psx_col(p[0x0c]), psx_col(p[0x0d]), psx_col(p[0x0e]), alpha);
            int x0 = *(const int16_t*)(p + 0x10) + off_x, y0 = *(const int16_t*)(p + 0x12) + off_y;
            int x1 = *(const int16_t*)(p + 0x18) + off_x, y1 = *(const int16_t*)(p + 0x1a) + off_y;
            int x2 = *(const int16_t*)(p + 0x20) + off_x, y2 = *(const int16_t*)(p + 0x22) + off_y;
            int x3 = *(const int16_t*)(p + 0x28) + off_x, y3 = *(const int16_t*)(p + 0x2a) + off_y;
            float u0 = p[0x14] / 256.0f, v0 = p[0x15] / 256.0f;
            float u1 = p[0x1c] / 256.0f, v1 = p[0x1d] / 256.0f;
            float u2 = p[0x24] / 256.0f, v2 = p[0x25] / 256.0f;
            float u3 = p[0x2c] / 256.0f, v3 = p[0x2d] / 256.0f;
            if (y0 == y1 && y2 == y3 && x0 == x2 && x1 == x3) {
                /* 2D axis-aligned HUD/font sprite: inset UV by 0.35 texel to prevent atlas edge bleed */
                inset_sprite_uv(&u0, &u1); u2 = u0; u3 = u1;
                inset_sprite_uv(&v0, &v2); v1 = v0; v3 = v2;
            }
            glBegin(GL_TRIANGLES);
            glTexCoord2f(u0, v0); glVertex2i(x0, y0);
            glTexCoord2f(u1, v1); glVertex2i(x1, y1);
            glTexCoord2f(u2, v2); glVertex2i(x2, y2);
            glTexCoord2f(u1, v1); glVertex2i(x1, y1);
            glTexCoord2f(u3, v3); glVertex2i(x3, y3);
            glTexCoord2f(u2, v2); glVertex2i(x2, y2);
            glEnd();
            if (!s_is_hud_ot && bw_gfx_wants_lights()) {
                int cx = (x0 + x1 + x2 + x3) >> 2;
                int cy = (y0 + y1 + y2 + y3) >> 2;
                int sp = abs(x1 - x0) + abs(y2 - y0);
                maybe_emit_dynamic_light(cx, cy, sp, p[0x0c], p[0x0d], p[0x0e], is_additive_fx);
            }
            break;
        }
        case 0x04: { /* POLY_G3: gouraud triangle */
            bind_tpage(0, 0);
            glBegin(GL_TRIANGLES);
            glColor4f(untex_col(p[0x08]), untex_col(p[0x09]), untex_col(p[0x0a]), alpha);
            glVertex2i(*(const int16_t*)(p + 0x0c) + off_x, *(const int16_t*)(p + 0x0e) + off_y);
            glColor4f(untex_col(p[0x10]), untex_col(p[0x11]), untex_col(p[0x12]), alpha);
            glVertex2i(*(const int16_t*)(p + 0x14) + off_x, *(const int16_t*)(p + 0x16) + off_y);
            glColor4f(untex_col(p[0x18]), untex_col(p[0x19]), untex_col(p[0x1a]), alpha);
            glVertex2i(*(const int16_t*)(p + 0x1c) + off_x, *(const int16_t*)(p + 0x1e) + off_y);
            glEnd();
            break;
        }
        case 0x05: { /* POLY_G4: gouraud quad */
            bind_tpage(0, 0);
            int x0 = *(const int16_t*)(p + 0x0c) + off_x, y0 = *(const int16_t*)(p + 0x0e) + off_y;
            int x1 = *(const int16_t*)(p + 0x14) + off_x, y1 = *(const int16_t*)(p + 0x16) + off_y;
            int x2 = *(const int16_t*)(p + 0x1c) + off_x, y2 = *(const int16_t*)(p + 0x1e) + off_y;
            int x3 = *(const int16_t*)(p + 0x24) + off_x, y3 = *(const int16_t*)(p + 0x26) + off_y;
            if (s_expand_sky && x0 <= 0 && x2 <= 0 && x1 >= 638 && x3 >= 638) {
                x1 = s_log_w; x3 = s_log_w;
            }
            glBegin(GL_TRIANGLES);
            glColor4f(untex_col(p[0x08]), untex_col(p[0x09]), untex_col(p[0x0a]), alpha); glVertex2i(x0, y0);
            glColor4f(untex_col(p[0x10]), untex_col(p[0x11]), untex_col(p[0x12]), alpha); glVertex2i(x1, y1);
            glColor4f(untex_col(p[0x18]), untex_col(p[0x19]), untex_col(p[0x1a]), alpha); glVertex2i(x2, y2);
            glColor4f(untex_col(p[0x10]), untex_col(p[0x11]), untex_col(p[0x12]), alpha); glVertex2i(x1, y1);
            glColor4f(untex_col(p[0x20]), untex_col(p[0x21]), untex_col(p[0x22]), alpha); glVertex2i(x3, y3);
            glColor4f(untex_col(p[0x18]), untex_col(p[0x19]), untex_col(p[0x1a]), alpha); glVertex2i(x2, y2);
            glEnd();
            break;
        }
        case 0x06: { /* POLY_GT3: gouraud textured triangle */
            bind_tpage(*(const uint32_t*)(p + 0x08), 1);
            glBegin(GL_TRIANGLES);
            glColor4f(psx_col(p[0x0c]), psx_col(p[0x0d]), psx_col(p[0x0e]), alpha);
            glTexCoord2f(p[0x14] / 256.0f, p[0x15] / 256.0f);
            glVertex2i(*(const int16_t*)(p + 0x10) + off_x, *(const int16_t*)(p + 0x12) + off_y);
            glColor4f(psx_col(p[0x18]), psx_col(p[0x19]), psx_col(p[0x1a]), alpha);
            glTexCoord2f(p[0x20] / 256.0f, p[0x21] / 256.0f);
            glVertex2i(*(const int16_t*)(p + 0x1c) + off_x, *(const int16_t*)(p + 0x1e) + off_y);
            glColor4f(psx_col(p[0x24]), psx_col(p[0x25]), psx_col(p[0x26]), alpha);
            glTexCoord2f(p[0x2c] / 256.0f, p[0x2d] / 256.0f);
            glVertex2i(*(const int16_t*)(p + 0x28) + off_x, *(const int16_t*)(p + 0x2a) + off_y);
            glEnd();
            break;
        }
        case 0x07: { /* POLY_GT4: gouraud textured quad */
            bind_tpage(*(const uint32_t*)(p + 0x08), 1);
            int x0 = *(const int16_t*)(p + 0x10) + off_x, y0 = *(const int16_t*)(p + 0x12) + off_y;
            int x1 = *(const int16_t*)(p + 0x1c) + off_x, y1 = *(const int16_t*)(p + 0x1e) + off_y;
            int x2 = *(const int16_t*)(p + 0x28) + off_x, y2 = *(const int16_t*)(p + 0x2a) + off_y;
            int x3 = *(const int16_t*)(p + 0x34) + off_x, y3 = *(const int16_t*)(p + 0x36) + off_y;
            float u0 = p[0x14] / 256.0f, v0 = p[0x15] / 256.0f;
            float u1 = p[0x20] / 256.0f, v1 = p[0x21] / 256.0f;
            float u2 = p[0x2c] / 256.0f, v2 = p[0x2d] / 256.0f;
            float u3 = p[0x38] / 256.0f, v3 = p[0x39] / 256.0f;
            glBegin(GL_TRIANGLES);
            glColor4f(psx_col(p[0x0c]), psx_col(p[0x0d]), psx_col(p[0x0e]), alpha); glTexCoord2f(u0, v0); glVertex2i(x0, y0);
            glColor4f(psx_col(p[0x18]), psx_col(p[0x19]), psx_col(p[0x1a]), alpha); glTexCoord2f(u1, v1); glVertex2i(x1, y1);
            glColor4f(psx_col(p[0x24]), psx_col(p[0x25]), psx_col(p[0x26]), alpha); glTexCoord2f(u2, v2); glVertex2i(x2, y2);
            glColor4f(psx_col(p[0x18]), psx_col(p[0x19]), psx_col(p[0x1a]), alpha); glTexCoord2f(u1, v1); glVertex2i(x1, y1);
            glColor4f(psx_col(p[0x30]), psx_col(p[0x31]), psx_col(p[0x32]), alpha); glTexCoord2f(u3, v3); glVertex2i(x3, y3);
            glColor4f(psx_col(p[0x24]), psx_col(p[0x25]), psx_col(p[0x26]), alpha); glTexCoord2f(u2, v2); glVertex2i(x2, y2);
            glEnd();
            if (!s_is_hud_ot && bw_gfx_wants_lights()) {
                int cx = (x0 + x1 + x2 + x3) >> 2;
                int cy = (y0 + y1 + y2 + y3) >> 2;
                int sp = abs(x1 - x0) + abs(y2 - y0);
                maybe_emit_dynamic_light(cx, cy, sp, p[0x0c], p[0x0d], p[0x0e], is_additive_fx);
            }
            break;
        }
        case 0x08: case 0x09: case 0x0a: { /* LINE_F2/3/4 (crosshair, radar outline, lock-on reticle) */
            bind_tpage(0, 0);
            glColor4f(psx_col(p[0x08]), psx_col(p[0x09]), psx_col(p[0x0a]), alpha);
            int nverts = (op == 0x08) ? 2 : (op == 0x09 ? 3 : 4);
            glBegin(GL_LINE_STRIP);
            for (int i = 0; i < nverts; i++) {
                glVertex2i(*(const int16_t*)(p + 0x0c + i * 4) + off_x,
                           *(const int16_t*)(p + 0x0e + i * 4) + off_y);
            }
            glEnd();
            break;
        }
        case 0x0b: case 0x0c: case 0x0d: { /* LINE_G2/3/4 */
            bind_tpage(0, 0);
            int nverts = (op == 0x0b) ? 2 : (op == 0x0c ? 3 : 4);
            glBegin(GL_LINE_STRIP);
            for (int i = 0; i < nverts; i++) {
                const uint8_t* c = p + 0x08 + i * 8;
                glColor4f(psx_col(c[0]), psx_col(c[1]), psx_col(c[2]), alpha);
                glVertex2i(*(const int16_t*)(c + 4) + off_x, *(const int16_t*)(c + 6) + off_y);
            }
            glEnd();
            break;
        }
        case 0x0e: /* TILE: flat rectangle (verified from BWD3D16R.DLL 0x10005530) */
        case 0x0f: { /* TILE / Flat rect */
            bind_tpage(0, 0);
            glColor4f(untex_col(p[0x08]), untex_col(p[0x09]), untex_col(p[0x0a]), alpha);
            int x = *(const int16_t*)(p + 0x0c) + off_x;
            int y = *(const int16_t*)(p + 0x0e) + off_y;
            int w = *(const int16_t*)(p + 0x10);
            int h = *(const int16_t*)(p + 0x12);
            glBegin(GL_QUADS);
            glVertex2i(x, y); glVertex2i(x + w, y);
            glVertex2i(x + w, y + h); glVertex2i(x, y + h);
            glEnd();
            break;
        }
        case 0x10: { /* SPRT: free-size 2D textured sprite using s_current_tpage (BWD3D16R.DLL 0x100058c0) */
            bind_tpage(s_current_tpage, 1);
            glColor4f(psx_col(p[0x08]), psx_col(p[0x09]), psx_col(p[0x0a]), alpha);
            int x = *(const int16_t*)(p + 0x0c) + off_x;
            int y = *(const int16_t*)(p + 0x0e) + off_y;
            int w = *(const int16_t*)(p + 0x14);
            int h = *(const int16_t*)(p + 0x16);
            float u0 = (float)p[0x10] / 256.0f;
            float v0 = (float)p[0x11] / 256.0f;
            float u1 = (float)((int)p[0x10] + w) / 256.0f;
            float v1 = (float)((int)p[0x11] + h) / 256.0f;
            inset_sprite_uv(&u0, &u1);
            inset_sprite_uv(&v0, &v1);
            glBegin(GL_QUADS);
            glTexCoord2f(u0, v0); glVertex2i(x, y);
            glTexCoord2f(u1, v0); glVertex2i(x + w, y);
            glTexCoord2f(u1, v1); glVertex2i(x + w, y + h);
            glTexCoord2f(u0, v1); glVertex2i(x, y + h);
            glEnd();
            break;
        }
        case 0x11: { /* DR_TPAGE: set active texture page for subsequent 0x10 SPRT prims (BWD3D16R.DLL 0x10006040) */
            s_current_tpage = *(const uint32_t*)(p + 0x08);
            break;
        }
        case 0x12: { /* 2D Textured Sprite / Quad */
            bind_tpage(*(const uint32_t*)(p + 0x08), 1);
            glColor4f(psx_col(p[0x0c]), psx_col(p[0x0d]), psx_col(p[0x0e]), alpha);
            int x0 = *(const int16_t*)(p + 0x10) + off_x, y0 = *(const int16_t*)(p + 0x12) + off_y;
            int x1 = *(const int16_t*)(p + 0x18) + off_x, y1 = *(const int16_t*)(p + 0x1a) + off_y;
            int x2 = *(const int16_t*)(p + 0x20) + off_x, y2 = *(const int16_t*)(p + 0x22) + off_y;
            int x3 = *(const int16_t*)(p + 0x28) + off_x, y3 = *(const int16_t*)(p + 0x2a) + off_y;
            float u0 = p[0x14] / 256.0f, v0 = p[0x15] / 256.0f;
            float u1 = p[0x1c] / 256.0f, v1 = p[0x1d] / 256.0f;
            float u2 = p[0x24] / 256.0f, v2 = p[0x25] / 256.0f;
            float u3 = p[0x2c] / 256.0f, v3 = p[0x2d] / 256.0f;
            if (y0 == y1 && y2 == y3 && x0 == x2 && x1 == x3) {
                /* 2D axis-aligned HUD/font sprite: inset UV by 0.35 texel to prevent atlas edge bleed */
                inset_sprite_uv(&u0, &u1); u2 = u0; u3 = u1;
                inset_sprite_uv(&v0, &v2); v1 = v0; v3 = v2;
            }
            glBegin(GL_TRIANGLES);
            glTexCoord2f(u0, v0); glVertex2i(x0, y0);
            glTexCoord2f(u1, v1); glVertex2i(x1, y1);
            glTexCoord2f(u2, v2); glVertex2i(x2, y2);
            glTexCoord2f(u1, v1); glVertex2i(x1, y1);
            glTexCoord2f(u3, v3); glVertex2i(x3, y3);
            glTexCoord2f(u2, v2); glVertex2i(x2, y2);
            glEnd();
            if (!s_is_hud_ot && bw_gfx_wants_lights()) {
                int cx = (x0 + x1 + x2 + x3) >> 2;
                int cy = (y0 + y1 + y2 + y3) >> 2;
                int sp = abs(x1 - x0) + abs(y2 - y0);
                maybe_emit_dynamic_light(cx, cy, sp, p[0x0c], p[0x0d], p[0x0e], is_additive_fx);
            }
            break;
        }
        default:
            break;
    }
}

void bw_ot_draw(void* vp, void* ot_end) {
    if (!ot_end) return;
    /* In Hor+ Widescreen (s_log_w > 640):
     *   - DAT_004f8920 is BW.EXE's 2D HUD viewport: center inside 4:3 safe-zone when hud_layout == 1.
     *   - DAT_004f8a50 is BW.EXE's 3D world viewport: expand full-screen sky/fade quads to s_log_w. */
    int off_x = 0, off_y = 0;
    void* hud_vp   = *(void* volatile*)0x004f8920u;
    void* world_vp = *(void* volatile*)0x004f8a50u;
    if (s_log_w > 640 && s_hud_layout == 1 && vp != NULL && vp == hud_vp) {
        off_x = (s_log_w - 640) / 2;
    }
    s_is_hud_ot  = (vp != NULL && vp == hud_vp) ? 1 : 0;
    s_expand_sky = (s_log_w > 640 && vp != NULL && vp == world_vp) ? 1 : 0;
    /* Pre-HUD Composite: resolve MSAA + Bloom + Dynamic Lights onto FBO 0 BEFORE 2D HUD draws! */
    if (s_is_hud_ot && bw_gfx_is_scene_fbo_active()) {
        bw_gfx_composite_scene();
    }

    uintptr_t node = (uintptr_t)ot_end;
    int guard = 0;
    while (node != 0 && guard++ < 65536) {
        uint32_t next = *(const uint32_t*)node;
        if (next == 0xFFFFFFFFu || next == 0u || next == 0x00FFFFFFu) break;
        if (!(next & 1u)) {
            emit_prim((const uint8_t*)node, off_x, off_y);
        }
        uintptr_t next_ptr = (uintptr_t)(next & ~1u);
        if (next_ptr == node) break;
        node = next_ptr;
    }
}

void bw_ot_end_scene(void) {
    if (s_glBlendEquation) s_glBlendEquation(GL_FUNC_ADD);
    glFlush();
}
