#include "renderer/bw_mr_types.h"
#include <windows.h>
#include <GL/gl.h>
#include <string.h>

#ifndef GL_TEXTURE_MAX_ANISOTROPY_EXT
#define GL_TEXTURE_MAX_ANISOTROPY_EXT     0x84FE
#define GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT 0x84FF
#endif
#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE                  0x812F
#endif

typedef void (APIENTRY *pfn_glGenerateMipmap_t)(GLenum);
static pfn_glGenerateMipmap_t s_glGenerateMipmap = NULL;
static int   s_aniso_resolved = 0;
static float s_max_aniso = 1.0f;

static MR_TEX_PAGE  s_pages[BW_NUM_TEX_PAGES];
static MR_TEX_PAGE* s_page_ptrs[BW_NUM_TEX_PAGES];
static uint32_t     s_rgba_scratch[BW_TEX_PAGE_DIM * BW_TEX_PAGE_DIM];
static int          s_bilinear_filter = 0; /* 0 = Sharp GL_NEAREST (default), 1 = Bilinear GL_LINEAR */
static int          s_aniso_level = 0;     /* 0 = Off (default), 4, 8, 16 */

static void ensure_aniso_caps(void) {
    if (s_aniso_resolved) return;
    s_aniso_resolved = 1;
    s_glGenerateMipmap = (pfn_glGenerateMipmap_t)wglGetProcAddress("glGenerateMipmap");
    GLfloat max_a = 1.0f;
    glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &max_a);
    if (max_a >= 1.0f && max_a <= 64.0f) s_max_aniso = (float)max_a;
}

static void apply_tex_filter_params(int gen_mipmaps) {
    ensure_aniso_caps();
    int use_aniso = (s_aniso_level >= 4 && s_glGenerateMipmap != NULL) ? 1 : 0;
    if (use_aniso) {
        if (gen_mipmaps) {
            s_glGenerateMipmap(GL_TEXTURE_2D);
        }
        float req = (float)s_aniso_level;
        if (req > s_max_aniso) req = s_max_aniso;
        glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, req);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER,
                        s_bilinear_filter ? GL_LINEAR_MIPMAP_LINEAR : GL_NEAREST_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER,
                        s_bilinear_filter ? GL_LINEAR : GL_NEAREST);
    } else {
        glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, 1.0f);
        GLint filt = s_bilinear_filter ? GL_LINEAR : GL_NEAREST;
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filt);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filt);
    }
}

static void reapply_all_pages(int gen_mipmaps) {
    GLint prev_tex = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &prev_tex);
    for (int i = 0; i < BW_NUM_TEX_PAGES; i++) {
        if (s_pages[i].gl_tex_id != 0) {
            glBindTexture(GL_TEXTURE_2D, (GLuint)s_pages[i].gl_tex_id);
            apply_tex_filter_params(gen_mipmaps);
        }
    }
    glBindTexture(GL_TEXTURE_2D, (GLuint)prev_tex);
}

void bw_tex_set_filter(int bilinear) {
    int want = bilinear ? 1 : 0;
    if (want == s_bilinear_filter) return;
    s_bilinear_filter = want;
    reapply_all_pages(0);
}

void bw_tex_set_anisotropy(int level) {
    if (level != 4 && level != 8 && level != 16) level = 0;
    if (level == s_aniso_level) return;
    s_aniso_level = level;
    reapply_all_pages(level >= 4 ? 1 : 0);
}

void bw_tex_init(void) {
    memset(s_pages, 0, sizeof(s_pages));
    for (int i = 0; i < BW_NUM_TEX_PAGES; i++) {
        s_page_ptrs[i] = &s_pages[i];
        s_pages[i].gl_tex_id = 0;
    }
}

MR_TEX_PAGE** bw_tex_get_pages(void) {
    return s_page_ptrs;
}

uint32_t bw_tex_get_gl_id(int page_idx) {
    if (page_idx < 0 || page_idx >= BW_NUM_TEX_PAGES) return 0;
    return s_pages[page_idx].gl_tex_id;
}

void bw_tex_upload_dirty(void) {
    GLint prev_tex = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &prev_tex);

    for (int i = 0; i < BW_NUM_TEX_PAGES; i++) {
        if (!(s_pages[i].flags & 1u)) continue;
        s_pages[i].flags &= ~1u;

        if (s_pages[i].gl_tex_id == 0) {
            GLuint tid = 0;
            glGenTextures(1, &tid);
            s_pages[i].gl_tex_id = (uint32_t)tid;
        }

        const uint16_t* src = s_pages[i].pixels;
        for (int p = 0; p < BW_TEX_PAGE_DIM * BW_TEX_PAGE_DIM; p++) {
            uint16_t c = src[p];
            /* Color-key transparency: 0x0000 is transparent, all non-zero ARGB1555 pixels are opaque */
            uint8_t a = (c != 0u) ? 255u : 0u;
            uint8_t r = (uint8_t)(((c >> 10) & 0x1Fu) * 255u / 31u);
            uint8_t g = (uint8_t)(((c >>  5) & 0x1Fu) * 255u / 31u);
            uint8_t b = (uint8_t)(( c        & 0x1Fu) * 255u / 31u);
            s_rgba_scratch[p] = ((uint32_t)a << 24) | ((uint32_t)b << 16) |
                                ((uint32_t)g <<  8) |  (uint32_t)r;
        }

        glBindTexture(GL_TEXTURE_2D, (GLuint)s_pages[i].gl_tex_id);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, BW_TEX_PAGE_DIM, BW_TEX_PAGE_DIM,
                     0, GL_RGBA, GL_UNSIGNED_BYTE, s_rgba_scratch);
        apply_tex_filter_params(1);
    }

    glBindTexture(GL_TEXTURE_2D, (GLuint)prev_tex);
}

void bw_tex_shutdown(void) {
    glBindTexture(GL_TEXTURE_2D, 0);
    for (int i = 0; i < BW_NUM_TEX_PAGES; i++) {
        if (s_pages[i].gl_tex_id != 0) {
            GLuint tid = (GLuint)s_pages[i].gl_tex_id;
            glDeleteTextures(1, &tid);
            s_pages[i].gl_tex_id = 0;
        }
    }
}
