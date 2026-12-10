#include "renderer/bw_mr_types.h"
#include <windows.h>
#include <GL/gl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wall"
#pragma GCC diagnostic ignored "-Wextra"
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STBI_NO_THREAD_LOCALS
#include "vendor/stb_image.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

#ifndef GL_TEXTURE_MAX_ANISOTROPY_EXT
#define GL_TEXTURE_MAX_ANISOTROPY_EXT     0x84FE
#define GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT 0x84FF
#endif
#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE                  0x812F
#endif

typedef void (APIENTRY *pfn_glGenerateMipmap_t)(GLenum);
typedef int  (__cdecl *pfn_ModResolveTex_t)(uint32_t hash, char* out_path, int out_sz);
typedef int  (__cdecl *pfn_ModGetTexDumpDir_t)(char* out_dir, int out_sz);

static pfn_glGenerateMipmap_t s_glGenerateMipmap = NULL;
static pfn_ModResolveTex_t    s_mod_resolve_tex = NULL;
static pfn_ModGetTexDumpDir_t s_mod_get_dump_dir = NULL;
static int   s_mod_funcs_resolved = 0;
static int   s_aniso_resolved = 0;
static float s_max_aniso = 1.0f;

static MR_TEX_PAGE  s_pages[BW_NUM_TEX_PAGES];
static MR_TEX_PAGE* s_page_ptrs[BW_NUM_TEX_PAGES];
static uint32_t     s_rgba_scratch[BW_TEX_PAGE_DIM * BW_TEX_PAGE_DIM];
static int          s_bilinear_filter = 0; /* 0 = Sharp GL_NEAREST (default), 1 = Bilinear GL_LINEAR */
static int          s_aniso_level = 0;     /* 0 = Off (default), 4, 8, 16 */

static void ensure_mod_funcs(void) {
    if (s_mod_funcs_resolved) return;
    HMODULE core = GetModuleHandleA("bw_mp_core.dll");
    if (!core) return;
    s_mod_funcs_resolved = 1;
    s_mod_resolve_tex  = (pfn_ModResolveTex_t)GetProcAddress(core, "BwCore_ModResolveTexture");
    s_mod_get_dump_dir = (pfn_ModGetTexDumpDir_t)GetProcAddress(core, "BwCore_ModGetTextureDumpDir");
}

static uint32_t fnv1a_u16_page(const uint16_t* pixels, size_t count) {
    uint32_t h = 2166136261u;
    const uint8_t* p = (const uint8_t*)pixels;
    size_t n = count * 2u;
    for (size_t i = 0; i < n; i++) {
        h ^= p[i];
        h *= 16777619u;
    }
    return h;
}

/* Minimal lossless RGBA PNG writer for texture dumping (uncompressed DEFLATE stored blocks) */
static uint32_t png_crc32(const uint8_t* data, size_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++) {
            crc = (crc & 1u) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
        }
    }
    return ~crc;
}

static void png_put_be32(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >>  8); p[3] = (uint8_t)(v);
}

static void png_write_chunk(FILE* f, const char type[4], const uint8_t* data, uint32_t len) {
    uint8_t hdr[8];
    png_put_be32(hdr, len);
    memcpy(hdr + 4, type, 4);
    fwrite(hdr, 1, 8, f);
    if (len > 0) fwrite(data, 1, len, f);
    uint8_t* crc_buf = (uint8_t*)malloc(4u + len);
    if (crc_buf) {
        memcpy(crc_buf, type, 4);
        if (len > 0) memcpy(crc_buf + 4, data, len);
        uint32_t crc = png_crc32(crc_buf, 4u + len);
        free(crc_buf);
        uint8_t cb[4];
        png_put_be32(cb, crc);
        fwrite(cb, 1, 4, f);
    }
}

static void dump_rgba_png_if_missing(const char* path, const uint32_t* rgba, int w, int h) {
    if (GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES) return;
    FILE* f = fopen(path, "wb");
    if (!f) return;

    static const uint8_t k_sig[8] = { 137, 80, 78, 71, 13, 10, 26, 10 };
    fwrite(k_sig, 1, 8, f);

    uint8_t ihdr[13];
    png_put_be32(ihdr + 0, (uint32_t)w);
    png_put_be32(ihdr + 4, (uint32_t)h);
    ihdr[8] = 8; ihdr[9] = 6; /* 8-bit RGBA */
    ihdr[10] = 0; ihdr[11] = 0; ihdr[12] = 0;
    png_write_chunk(f, "IHDR", ihdr, 13);

    size_t row_bytes = 1u + (size_t)w * 4u;
    size_t raw_len = row_bytes * (size_t)h;
    uint8_t* raw = (uint8_t*)malloc(raw_len);
    if (raw) {
        for (int y = 0; y < h; y++) {
            uint8_t* dst = raw + (size_t)y * row_bytes;
            dst[0] = 0; /* Filter: None */
            memcpy(dst + 1, rgba + (size_t)y * (size_t)w, (size_t)w * 4u);
        }
        /* Wrap in zlib stored blocks (max 65535 bytes each) */
        size_t nblocks = (raw_len + 65534u) / 65535u;
        size_t zcap = 2u + raw_len + nblocks * 5u + 4u;
        uint8_t* zbuf = (uint8_t*)malloc(zcap);
        if (zbuf) {
            size_t zp = 0;
            zbuf[zp++] = 0x78; zbuf[zp++] = 0x01;
            uint32_t s1 = 1u, s2 = 0u;
            size_t pos = 0;
            while (pos < raw_len) {
                size_t chunk = raw_len - pos;
                if (chunk > 65535u) chunk = 65535u;
                int last = (pos + chunk == raw_len) ? 1 : 0;
                zbuf[zp++] = (uint8_t)last;
                uint16_t cl = (uint16_t)chunk;
                uint16_t ncl = (uint16_t)(~cl);
                zbuf[zp++] = (uint8_t)(cl & 0xFF);  zbuf[zp++] = (uint8_t)(cl >> 8);
                zbuf[zp++] = (uint8_t)(ncl & 0xFF); zbuf[zp++] = (uint8_t)(ncl >> 8);
                memcpy(zbuf + zp, raw + pos, chunk);
                for (size_t k = 0; k < chunk; k++) {
                    s1 = (s1 + raw[pos + k]) % 65521u;
                    s2 = (s2 + s1) % 65521u;
                }
                zp += chunk;
                pos += chunk;
            }
            png_put_be32(zbuf + zp, (s2 << 16) | s1);
            zp += 4;
            png_write_chunk(f, "IDAT", zbuf, (uint32_t)zp);
            free(zbuf);
        }
        free(raw);
    }
    png_write_chunk(f, "IEND", NULL, 0);
    fclose(f);
}

static unsigned char* load_png_rgba(const char* path, int* out_w, int* out_h) {
    FILE* f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 8 || sz > 32 * 1024 * 1024) { fclose(f); return NULL; }
    unsigned char* buf = (unsigned char*)malloc((size_t)sz);
    if (!buf) { fclose(f); return NULL; }
    if (fread(buf, 1, (size_t)sz, f) != (size_t)sz) { free(buf); fclose(f); return NULL; }
    fclose(f);
    int comp = 0;
    unsigned char* rgba = stbi_load_from_memory(buf, (int)sz, out_w, out_h, &comp, 4);
    free(buf);
    return rgba;
}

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

void bw_tex_mark_all_dirty(void) {
    for (int i = 0; i < BW_NUM_TEX_PAGES; i++) {
        if (s_pages[i].gl_tex_id != 0) {
            s_pages[i].flags |= 1u;
        }
    }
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
    ensure_mod_funcs();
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
        uint32_t page_hash = fnv1a_u16_page(src, BW_TEX_PAGE_DIM * BW_TEX_PAGE_DIM);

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

        if (s_mod_get_dump_dir) {
            char dump_dir[512];
            if (s_mod_get_dump_dir(dump_dir, (int)sizeof(dump_dir))) {
                char dump_path[600];
                snprintf(dump_path, sizeof(dump_path), "%s\\page_%08x.png", dump_dir, (unsigned)page_hash);
                dump_rgba_png_if_missing(dump_path, s_rgba_scratch, BW_TEX_PAGE_DIM, BW_TEX_PAGE_DIM);
            }
        }

        glBindTexture(GL_TEXTURE_2D, (GLuint)s_pages[i].gl_tex_id);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

        int uploaded_mod = 0;
        if (s_mod_resolve_tex) {
            char mod_path[600];
            if (s_mod_resolve_tex(page_hash, mod_path, (int)sizeof(mod_path))) {
                int mw = 0, mh = 0;
                unsigned char* mrgba = load_png_rgba(mod_path, &mw, &mh);
                if (mrgba && mw > 0 && mh > 0) {
                    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, mw, mh,
                                 0, GL_RGBA, GL_UNSIGNED_BYTE, mrgba);
                    stbi_image_free(mrgba);
                    uploaded_mod = 1;
                }
            }
        }

        if (!uploaded_mod) {
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, BW_TEX_PAGE_DIM, BW_TEX_PAGE_DIM,
                         0, GL_RGBA, GL_UNSIGNED_BYTE, s_rgba_scratch);
        }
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
