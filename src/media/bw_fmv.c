/*
 * Unified Pure C99 FMV Decoder & Player (Phase 5A):
 *   1. PC ARMovie / Escape 130 (.RPL) video + signed 16-bit LE PCM audio
 *      (auto-located from loose .RPL, BW.iso 2048-byte sectors, or BW.bin 2352-byte sectors).
 *   2. PlayStation 1 MDEC v2 (.STR) video + interleaved 4-bit XA-ADPCM audio
 *      (mapped from PC .RPL names to USA/PAL/JPN PS1 discs via ps1_disc + ps1_xa_audio).
 * Presents frames via BWD3D16R.DLL's OpenGL 3.3 presenter and audio via cdda_openal.c.
 */
#include "media/bw_fmv.h"
#include "core/bw_mp_core.h"
#include "ps1/ps1_disc.h"
#include "ps1/ps1_xa_audio.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static BwFmvPresentRgbFn s_present_rgb = NULL;

void bw_fmv_register_presenter(BwFmvPresentRgbFn fn) {
    s_present_rgb = fn;
}

static uint16_t u16le(const uint8_t* p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t u32le(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int seek64(FILE* f, uint64_t off) {
    return _fseeki64(f, (__int64)off, SEEK_SET);
}

static int file_exists_a(const char* path) {
    if (!path || !path[0]) return 0;
    DWORD attr = GetFileAttributesA(path);
    return (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY)) ? 1 : 0;
}

static const char* basename_of(const char* p) {
    if (!p) return "";
    const char* s1 = strrchr(p, '\\');
    const char* s2 = strrchr(p, '/');
    const char* s  = (s1 && s2) ? (s1 > s2 ? s1 : s2) : (s1 ? s1 : s2);
    return s ? (s + 1) : p;
}

static int ieq_iso(const char* name, size_t nlen, const char* target) {
    size_t tlen = strlen(target);
    if (nlen < tlen) return 0;
    for (size_t i = 0; i < tlen; i++) {
        if (toupper((unsigned char)name[i]) != toupper((unsigned char)target[i])) return 0;
    }
    return (nlen == tlen || name[tlen] == ';') ? 1 : 0;
}

/* Lazy user32 input/message pump so bw_mp_core.dll keeps zero static user32 imports */
typedef BOOL  (WINAPI *pfn_PeekMessageA)(LPMSG, HWND, UINT, UINT, UINT);
typedef BOOL  (WINAPI *pfn_TranslateMessage)(const MSG*);
typedef LRESULT (WINAPI *pfn_DispatchMessageA)(const MSG*);
typedef SHORT (WINAPI *pfn_GetAsyncKeyState)(int);

static pfn_PeekMessageA     p_fmv_PeekMessageA = NULL;
static pfn_TranslateMessage p_fmv_TranslateMessage = NULL;
static pfn_DispatchMessageA p_fmv_DispatchMessageA = NULL;
static pfn_GetAsyncKeyState p_fmv_GetAsyncKeyState = NULL;
static int s_fmv_user32_ready = 0;

static void ensure_fmv_user32(void) {
    if (s_fmv_user32_ready) return;
    s_fmv_user32_ready = 1;
    HMODULE u32 = GetModuleHandleA("user32.dll");
    if (!u32) u32 = LoadLibraryA("user32.dll");
    if (u32) {
        p_fmv_PeekMessageA     = (pfn_PeekMessageA)GetProcAddress(u32, "PeekMessageA");
        p_fmv_TranslateMessage = (pfn_TranslateMessage)GetProcAddress(u32, "TranslateMessage");
        p_fmv_DispatchMessageA = (pfn_DispatchMessageA)GetProcAddress(u32, "DispatchMessageA");
        p_fmv_GetAsyncKeyState = (pfn_GetAsyncKeyState)GetProcAddress(u32, "GetAsyncKeyState");
    }
}

static int fmv_poll_skip(uint32_t elapsed_ms) {
    ensure_fmv_user32();
    MSG msg;
    while (p_fmv_PeekMessageA && p_fmv_PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT) return 1;
        if (p_fmv_TranslateMessage) p_fmv_TranslateMessage(&msg);
        if (p_fmv_DispatchMessageA) p_fmv_DispatchMessageA(&msg);
    }
    {
        static uint8_t s_fmv_pad_prev = 0;
        bw_input_poll_gamepad_main_thread();
        uint32_t pad_ui = bw_input_get_gamepad_ui_mask();
        uint8_t pad_now = (pad_ui & (BW_PAD_UI_A | BW_PAD_UI_B | BW_PAD_UI_START)) ? 1u : 0u;
        int pad_edge = (pad_now && !s_fmv_pad_prev) ? 1 : 0;
        s_fmv_pad_prev = pad_now;
        if (elapsed_ms >= 250u && pad_edge) return 1;
    }
    if (elapsed_ms < 250u) return 0; /* Brief grace so launch Enter key doesn't instantly skip */
    if (p_fmv_GetAsyncKeyState) {
        if ((p_fmv_GetAsyncKeyState(VK_ESCAPE)  & 0x8000) ||
            (p_fmv_GetAsyncKeyState(VK_SPACE)   & 0x8000) ||
            (p_fmv_GetAsyncKeyState(VK_RETURN)  & 0x8000) ||
            (p_fmv_GetAsyncKeyState(VK_LBUTTON) & 0x8000)) {
            return 1;
        }
    }
    return 0;
}

/* ============================================================================
 * 1. PC ARMovie / Escape 130 (.RPL) Decoder (Video 130 + Signed 16-bit LE PCM)
 * ============================================================================ */
typedef struct {
    FILE*    f;
    int      sec_sz;   /* 0 = flat file, 2048 = ISO, 2352 = BIN */
    int      data_off; /* 0 = flat/ISO, 24 = Mode2/2352 */
    uint32_t file_lba;
    uint32_t file_size;
} RplSource;

static int rpl_src_read(const RplSource* src, uint32_t offset, uint8_t* dst, uint32_t len) {
    if (offset > src->file_size || len > src->file_size - offset) return 0;
    if (src->sec_sz == 0) {
        if (seek64(src->f, offset) != 0) return 0;
        return fread(dst, 1, len, src->f) == len;
    }
    uint32_t rem = len;
    uint32_t cur = offset;
    uint8_t sec[2048];
    while (rem > 0) {
        uint32_t s_idx  = cur / 2048u;
        uint32_t in_sec = cur % 2048u;
        uint32_t take   = 2048u - in_sec;
        if (take > rem) take = rem;
        uint64_t pos = (uint64_t)(src->file_lba + s_idx) * (uint64_t)src->sec_sz + (uint64_t)src->data_off;
        if (seek64(src->f, pos) != 0 || fread(sec, 1, 2048, src->f) != 2048) return 0;
        memcpy(dst, sec + in_sec, take);
        dst += take;
        cur += take;
        rem -= take;
    }
    return 1;
}

static int iso_find_entry(FILE* f, int sec_sz, int data_off, uint32_t dir_lba, uint32_t dir_size,
                          const char* target, uint32_t* out_lba, uint32_t* out_size, int* out_is_dir) {
    uint32_t nsec = (dir_size + 2047u) / 2048u;
    if (nsec > 32u) nsec = 32u;
    uint8_t sec[2048];
    for (uint32_t s = 0; s < nsec; s++) {
        uint64_t off = (uint64_t)(dir_lba + s) * (uint64_t)sec_sz + (uint64_t)data_off;
        if (seek64(f, off) != 0 || fread(sec, 1, 2048, f) != 2048) break;
        size_t pos = 0;
        while (pos + 33u <= 2048u) {
            uint8_t rlen = sec[pos];
            if (rlen == 0 || pos + rlen > 2048u) break;
            uint8_t nlen = sec[pos + 32];
            if (pos + 33u + nlen <= 2048u) {
                const char* nm = (const char*)(sec + pos + 33);
                if (ieq_iso(nm, nlen, target)) {
                    if (out_lba)    *out_lba    = u32le(sec + pos + 2);
                    if (out_size)   *out_size   = u32le(sec + pos + 10);
                    if (out_is_dir) *out_is_dir = (sec[pos + 25] & 2u) ? 1 : 0;
                    return 1;
                }
            }
            pos += rlen;
        }
    }
    return 0;
}

static int open_pc_rpl_from_iso(const char* img_path, int sec_sz, int data_off,
                                const char* rpl_base, RplSource* out) {
    FILE* f = fopen(img_path, "rb");
    if (!f) return 0;
    uint8_t pvd[2048];
    if (seek64(f, (uint64_t)16u * (uint64_t)sec_sz + (uint64_t)data_off) != 0 ||
        fread(pvd, 1, 2048, f) != 2048 || memcmp(pvd, "\x01""CD001", 6) != 0) {
        fclose(f);
        return 0;
    }
    uint32_t root_lba  = u32le(pvd + 156 + 2);
    uint32_t root_size = u32le(pvd + 156 + 10);

    static const char* const k_dirs[] = { "3DFX", "FMV", "MOVIES", NULL };
    uint32_t lba = 0, sz = 0;
    int is_dir = 0;
    for (int d = 0; k_dirs[d] != NULL; d++) {
        uint32_t dlba = 0, dsz = 0;
        if (iso_find_entry(f, sec_sz, data_off, root_lba, root_size, k_dirs[d], &dlba, &dsz, &is_dir) && is_dir) {
            if (iso_find_entry(f, sec_sz, data_off, dlba, dsz, rpl_base, &lba, &sz, &is_dir) && !is_dir && sz > 0) {
                out->f = f; out->sec_sz = sec_sz; out->data_off = data_off;
                out->file_lba = lba; out->file_size = sz;
                return 1;
            }
        }
    }
    if (iso_find_entry(f, sec_sz, data_off, root_lba, root_size, rpl_base, &lba, &sz, &is_dir) && !is_dir && sz > 0) {
        out->f = f; out->sec_sz = sec_sz; out->data_off = data_off;
        out->file_lba = lba; out->file_size = sz;
        return 1;
    }
    fclose(f);
    return 0;
}

static int locate_pc_rpl(const char* bw_movie_path, RplSource* out) {
    memset(out, 0, sizeof(*out));
    const BwRuntimeConfig* cfg = BwCore_GetConfig();
    const char* base = basename_of(bw_movie_path);
    if (!base || !base[0]) return 0;

    /* 0. If launched from a PC disc image (.iso/.bin/.mdf), probe it directly first */
    if (cfg && cfg->pc_disc_image[0] && file_exists_a(cfg->pc_disc_image)) {
        static const struct { int sec_sz; int data_off; } k_geoms[] = {
            { 2048,  0 },
            { 2352, 24 },
            { 2352, 16 },
            { 2448, 24 },
            { 2448, 16 },
        };
        for (int i = 0; i < (int)(sizeof(k_geoms) / sizeof(k_geoms[0])); i++) {
            if (open_pc_rpl_from_iso(cfg->pc_disc_image, k_geoms[i].sec_sz, k_geoms[i].data_off, base, out)) {
                return 1;
            }
        }
    }

    /* 1. Try loose .RPL in game_dir\fmv\, game_dir\3dfx\, or game_dir\ */
    if (cfg && cfg->game_dir[0]) {
        static const char* const k_sub[] = { "fmv\\", "3dfx\\", "" };
        for (int i = 0; i < 3; i++) {
            char cand[600];
            snprintf(cand, sizeof(cand), "%s\\%s%s", cfg->game_dir, k_sub[i], base);
            if (file_exists_a(cand)) {
                FILE* f = fopen(cand, "rb");
                if (f) {
                    _fseeki64(f, 0, SEEK_END);
                    __int64 fsz = _ftelli64(f);
                    _fseeki64(f, 0, SEEK_SET);
                    if (fsz > 1024 && fsz < 0x7FFFFFFFLL) {
                        out->f = f; out->sec_sz = 0; out->data_off = 0;
                        out->file_lba = 0; out->file_size = (uint32_t)fsz;
                        return 1;
                    }
                    fclose(f);
                }
            }
        }

        /* 2. Probe PC ISO / BIN disc images relative to game_dir */
        static const struct { const char* rel; int sec_sz; int data_off; } k_imgs[] = {
            { "..\\BW.iso", 2048, 0 },
            { "BW.iso", 2048, 0 },
            { "..\\Beast_Wars_ISO\\BW.bin", 2352, 24 },
            { "..\\Beast_Wars_ISO\\BW.bin", 2352, 16 },
            { "BW.bin", 2352, 24 }
        };
        for (int i = 0; i < (int)(sizeof(k_imgs) / sizeof(k_imgs[0])); i++) {
            char cand[600];
            snprintf(cand, sizeof(cand), "%s\\%s", cfg->game_dir, k_imgs[i].rel);
            if (file_exists_a(cand) && open_pc_rpl_from_iso(cand, k_imgs[i].sec_sz, k_imgs[i].data_off, base, out)) {
                return 1;
            }
        }
    }
    return 0;
}

typedef struct {
    const uint8_t* buf;
    uint32_t       bitpos;
    uint32_t       maxbits;
} EscBitReader;

static uint32_t esc_gb(EscBitReader* r, int n) {
    uint32_t v = 0;
    for (int i = 0; i < n; i++) {
        if (r->bitpos < r->maxbits) {
            uint32_t b = (r->buf[r->bitpos >> 3] >> (r->bitpos & 7u)) & 1u;
            v |= (b << i);
        }
        r->bitpos++;
    }
    return v;
}

static int8_t s_esc130_sign[64][4];
static int    s_esc130_ready = 0;

static void esc130_init_tables(void) {
    if (s_esc130_ready) return;
    s_esc130_ready = 1;
    static const int8_t vals[3] = { -1, 0, 1 };
    int idx = 0;
    for (int a = 0; a < 3; a++) {
        for (int b = 0; b < 3; b++) {
            for (int c = 0; c < 3; c++) {
                for (int d = 0; d < 3; d++) {
                    int8_t s0 = vals[a], s1 = vals[b], s2 = vals[c], s3 = vals[d];
                    int has_pos = (s0 > 0 || s1 > 0 || s2 > 0 || s3 > 0);
                    int has_neg = (s0 < 0 || s1 < 0 || s2 < 0 || s3 < 0);
                    if (has_pos && has_neg && idx < 64) {
                        s_esc130_sign[idx][0] = s0; s_esc130_sign[idx][1] = s1;
                        s_esc130_sign[idx][2] = s2; s_esc130_sign[idx][3] = s3;
                        idx++;
                    }
                }
            }
        }
    }
    for (int m = 1; m < 15 && idx < 64; m++) {
        s_esc130_sign[idx][0] = (int8_t)((m >> 0) & 1);
        s_esc130_sign[idx][1] = (int8_t)((m >> 1) & 1);
        s_esc130_sign[idx][2] = (int8_t)((m >> 2) & 1);
        s_esc130_sign[idx][3] = (int8_t)((m >> 3) & 1);
        idx++;
    }
}

static uint8_t clamp_u8_i(int v) {
    if (v < 0) return 0;
    if (v > 255) return 255;
    return (uint8_t)v;
}

static void esc130_decode_frame(const uint8_t* data, uint32_t size, int w, int h,
                                uint8_t* y_plane, uint8_t* cb_plane, uint8_t* cr_plane,
                                uint8_t* out_rgb) {
    static const int8_t  k_luma_adj[8] = { -4, -3, -2, -1, 1, 2, 3, 4 };
    static const uint8_t k_off_tbl[4]  = { 2, 4, 10, 20 };
    static const int8_t  k_cb_adj[8]   = {  1,  1,  0, -1, -1, -1,  0,  1 };
    static const int8_t  k_cr_adj[8]   = {  0,  1,  1,  1,  0, -1, -1, -1 };

    esc130_init_tables();
    if (size <= 16u) return;

    EscBitReader br;
    br.buf = data; br.bitpos = 16u * 8u; br.maxbits = size * 8u;

    int bw = w / 2, bh = h / 2;
    int cur_y = 0, cur_cb = 16, cur_cr = 16;
    int skip = -1;

    for (int by = 0; by < bh; by++) {
        for (int bx = 0; bx < bw; bx++) {
            if (skip == -1) {
                if (esc_gb(&br, 1) == 1u) {
                    skip = 0;
                } else {
                    uint32_t v = esc_gb(&br, 3);
                    if (v != 0u) skip = (int)v;
                    else {
                        v = esc_gb(&br, 8);
                        if (v != 0u) skip = (int)v + 7;
                        else         skip = (int)esc_gb(&br, 15) + 262;
                    }
                }
            }
            int y00 = (by * 2) * w + (bx * 2);
            int y01 = y00 + 1, y10 = y00 + w, y11 = y10 + 1;
            int ci  = by * bw + bx;

            if (skip > 0) {
                skip--;
                cur_y = y_plane[y00]; cur_cb = cb_plane[ci]; cur_cr = cr_plane[ci];
            } else {
                skip = -1;
                int py[4];
                if (esc_gb(&br, 1) == 1u) {
                    uint32_t pat = esc_gb(&br, 6);
                    uint32_t d   = esc_gb(&br, 2);
                    int base_y   = (int)esc_gb(&br, 5) * 2;
                    int off      = (int)k_off_tbl[d & 3u];
                    for (int k = 0; k < 4; k++) {
                        int v = base_y + (int)s_esc130_sign[pat & 63u][k] * off;
                        if (v < 0) v = 0;
                        if (v > 63) v = 63;
                        py[k] = v;
                    }
                    cur_y = base_y;
                } else {
                    if (esc_gb(&br, 1) == 1u) {
                        if (esc_gb(&br, 1) == 0u) cur_y += (int)k_luma_adj[esc_gb(&br, 3) & 7u];
                        else                      cur_y  = (int)esc_gb(&br, 6);
                        if (cur_y < 0) cur_y = 0;
                        if (cur_y > 63) cur_y = 63;
                    }
                    py[0] = py[1] = py[2] = py[3] = cur_y;
                }
                if (esc_gb(&br, 1) == 1u) {
                    if (esc_gb(&br, 1) == 0u) {
                        uint32_t ca = esc_gb(&br, 3) & 7u;
                        cur_cb += (int)k_cb_adj[ca];
                        cur_cr += (int)k_cr_adj[ca];
                    } else {
                        cur_cb = (int)esc_gb(&br, 5);
                        cur_cr = (int)esc_gb(&br, 5);
                    }
                    if (cur_cb < 0) cur_cb = 0;
                    if (cur_cb > 31) cur_cb = 31;
                    if (cur_cr < 0) cur_cr = 0;
                    if (cur_cr > 31) cur_cr = 31;
                }
                y_plane[y00] = (uint8_t)py[0]; y_plane[y01] = (uint8_t)py[1];
                y_plane[y10] = (uint8_t)py[2]; y_plane[y11] = (uint8_t)py[3];
                cb_plane[ci] = (uint8_t)cur_cb; cr_plane[ci] = (uint8_t)cur_cr;
            }
            int cb = ((int)cb_plane[ci] - 16) * 8;
            int cr = ((int)cr_plane[ci] - 16) * 8;
            int dr = (359 * cr) >> 8;
            int dg = (-88 * cb - 183 * cr) >> 8;
            int db = (454 * cb) >> 8;
            int y_idx[4] = { y00, y01, y10, y11 };
            for (int k = 0; k < 4; k++) {
                int yy = (int)y_plane[y_idx[k]] * 4;
                uint8_t* dst = out_rgb + (size_t)y_idx[k] * 3u;
                dst[0] = clamp_u8_i(yy + dr);
                dst[1] = clamp_u8_i(yy + dg);
                dst[2] = clamp_u8_i(yy + db);
            }
        }
    }
}

typedef struct { uint32_t offset, video_size, audio_size; } RplChunk;

static int play_pc_rpl(const char* bw_movie_path) {
    RplSource src;
    if (!locate_pc_rpl(bw_movie_path, &src)) return 0;

    uint8_t hdr[1024];
    if (!rpl_src_read(&src, 0, hdr, sizeof(hdr))) { fclose(src.f); return 0; }
    hdr[sizeof(hdr) - 1] = '\0';
    if (strncmp((const char*)hdr, "ARMovie", 7) != 0) { fclose(src.f); return 0; }

    char* lines[24];
    int nlines = 0;
    char* p = (char*)hdr;
    while (nlines < 24 && *p) {
        lines[nlines++] = p;
        char* nl = strchr(p, '\n');
        if (!nl) break;
        *nl = '\0';
        if (nl > p && nl[-1] == '\r') nl[-1] = '\0';
        p = nl + 1;
    }
    if (nlines < 18) { fclose(src.f); return 0; }

    int vfmt   = atoi(lines[4]);
    int width  = atoi(lines[5]);
    int height = atoi(lines[6]);
    double fps = atof(lines[8]);
    int arate  = atoi(lines[10]);
    int ach    = atoi(lines[11]);
    int abits  = atoi(lines[12]);
    int nch    = atoi(lines[14]);
    uint32_t cat_off = (uint32_t)strtoul(lines[17], NULL, 10);

    if (vfmt != 130 || width <= 0 || height <= 0 || width > 640 || height > 480 ||
        nch <= 0 || nch > 20000 || cat_off >= src.file_size) {
        fclose(src.f);
        return 0;
    }
    if (fps < 1.0 || fps > 60.0) fps = 25.0;

    uint32_t cat_len = src.file_size - cat_off;
    if (cat_len > 512u * 1024u) cat_len = 512u * 1024u;
    char* cat_buf = (char*)malloc(cat_len + 1u);
    if (!cat_buf || !rpl_src_read(&src, cat_off, (uint8_t*)cat_buf, cat_len)) {
        free(cat_buf); fclose(src.f); return 0;
    }
    cat_buf[cat_len] = '\0';

    RplChunk* chunks = (RplChunk*)calloc((size_t)nch, sizeof(RplChunk));
    if (!chunks) { free(cat_buf); fclose(src.f); return 0; }
    int parsed = 0;
    char* cp = cat_buf;
    while (parsed < nch && *cp) {
        while (*cp == '\r' || *cp == '\n' || *cp == ' ' || *cp == '\t') cp++;
        if (!*cp) break;
        unsigned long coff = 0, cvsz = 0, casz = 0;
        if (sscanf(cp, "%lu,%lu;%lu", &coff, &cvsz, &casz) == 3 ||
            sscanf(cp, "%lu , %lu ; %lu", &coff, &cvsz, &casz) == 3) {
            chunks[parsed].offset = (uint32_t)coff;
            chunks[parsed].video_size = (uint32_t)cvsz;
            chunks[parsed].audio_size = (uint32_t)casz;
            parsed++;
        }
        char* nl = strchr(cp, '\n');
        if (!nl) break;
        cp = nl + 1;
    }
    free(cat_buf);
    if (parsed <= 0) { free(chunks); fclose(src.f); return 0; }

    BwCore_Log("[FMV] Playing PC Escape 130 %s (%dx%d @ %.1f fps, %d frames, %d Hz %dch %dbit)\n",
               basename_of(bw_movie_path), width, height, fps, parsed, arate, ach, abits);

    /* Demux signed 16-bit LE PCM audio (never XOR 0x8000!) */
    if (arate > 0 && ach > 0 && abits == 16) {
        uint64_t total_ab = 0;
        for (int i = 0; i < parsed; i++) total_ab += chunks[i].audio_size;
        if (total_ab > 0 && total_ab <= 64ULL * 1024ULL * 1024ULL) {
            uint8_t* abuf = (uint8_t*)malloc((size_t)total_ab);
            if (abuf) {
                size_t aw = 0;
                for (int i = 0; i < parsed; i++) {
                    uint32_t asz = chunks[i].audio_size;
                    if (asz == 0 || aw + asz > (size_t)total_ab) continue;
                    uint32_t aoff = chunks[i].offset + chunks[i].video_size;
                    if (rpl_src_read(&src, aoff, abuf + aw, asz)) aw += asz;
                }
                size_t align = (size_t)ach * 2u;
                aw -= (aw % align);
                if (aw > 0) {
                    bw_cdda_play_pcm_oneshot((const int16_t*)abuf, aw / 2u, arate, ach == 2 ? 1 : 0);
                }
                free(abuf);
            }
        }
    }

    uint8_t* y_plane  = (uint8_t*)calloc((size_t)width * (size_t)height, 1);
    uint8_t* cb_plane = (uint8_t*)malloc((size_t)(width / 2) * (size_t)(height / 2));
    uint8_t* cr_plane = (uint8_t*)malloc((size_t)(width / 2) * (size_t)(height / 2));
    uint8_t* rgb      = (uint8_t*)calloc((size_t)width * (size_t)height * 3u, 1);
    uint32_t vcap = 262144u;
    uint8_t* vbuf = (uint8_t*)malloc(vcap);

    if (y_plane && cb_plane && cr_plane && rgb && vbuf) {
        memset(cb_plane, 16, (size_t)(width / 2) * (size_t)(height / 2));
        memset(cr_plane, 16, (size_t)(width / 2) * (size_t)(height / 2));

        DWORD t0 = GetTickCount();
        for (int i = 0; i < parsed; i++) {
            uint32_t elapsed = GetTickCount() - t0;
            if (fmv_poll_skip(elapsed)) break;
            uint32_t vsz = chunks[i].video_size;
            if (vsz > 0) {
                if (vsz > vcap) {
                    uint8_t* nv = (uint8_t*)realloc(vbuf, vsz);
                    if (!nv) break;
                    vbuf = nv; vcap = vsz;
                }
                if (rpl_src_read(&src, chunks[i].offset, vbuf, vsz)) {
                    esc130_decode_frame(vbuf, vsz, width, height, y_plane, cb_plane, cr_plane, rgb);
                    if (s_present_rgb) s_present_rgb(rgb, width, height);
                }
            }
            uint32_t target_ms = (uint32_t)((double)(i + 1) * 1000.0 / fps);
            while ((GetTickCount() - t0) < target_ms) {
                if (fmv_poll_skip(GetTickCount() - t0)) { i = parsed; break; }
                Sleep(2);
            }
        }
    }

    bw_cdda_stop_pcm_oneshot();
    free(vbuf); free(rgb); free(cr_plane); free(cb_plane); free(y_plane);
    free(chunks);
    fclose(src.f);
    return 1;
}

/* ============================================================================
 * 2. PlayStation 1 MDEC v2 (.STR) Decoder + Interleaved XA-ADPCM Audio
 * ============================================================================ */
static const uint8_t k_mdec_iq[64] = {
     2, 16, 19, 22, 26, 27, 29, 34, 16, 16, 22, 24, 27, 29, 34, 37,
    19, 22, 26, 27, 29, 34, 34, 38, 22, 22, 26, 27, 29, 34, 37, 40,
    22, 26, 27, 29, 32, 35, 40, 48, 26, 27, 29, 32, 35, 40, 48, 58,
    26, 27, 29, 34, 38, 46, 56, 69, 27, 29, 35, 38, 46, 56, 69, 83
};
static const uint8_t k_mdec_zz[64] = {
     0,  1,  8, 16,  9,  2,  3, 10, 17, 24, 32, 25, 18, 11,  4,  5,
    12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13,  6,  7, 14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51,
    58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63
};
typedef struct { uint16_t code; uint8_t bits, run, level; } MdecVlc;
static const MdecVlc k_mdec_vlc[] = {
    {0x0002,2,0xFF,0},{0x0003,2,0,1},{0x0003,3,1,1},{0x0004,4,0,2},{0x0005,4,2,1},
    {0x0005,5,0,3},{0x0006,5,4,1},{0x0007,5,3,1},{0x0001,6,0xFE,0},{0x0004,6,7,1},
    {0x0005,6,6,1},{0x0006,6,1,2},{0x0007,6,5,1},{0x0004,7,2,2},{0x0005,7,9,1},
    {0x0006,7,0,4},{0x0007,7,8,1},{0x0020,8,13,1},{0x0021,8,0,6},{0x0022,8,12,1},
    {0x0023,8,11,1},{0x0024,8,3,2},{0x0025,8,1,3},{0x0026,8,0,5},{0x0027,8,10,1},
    {0x0008,10,16,1},{0x0009,10,5,2},{0x000A,10,0,7},{0x000B,10,2,3},{0x000C,10,1,4},
    {0x000D,10,15,1},{0x000E,10,14,1},{0x000F,10,4,2},{0x0010,12,0,11},{0x0011,12,8,2},
    {0x0012,12,4,3},{0x0013,12,0,10},{0x0014,12,2,4},{0x0015,12,7,2},{0x0016,12,21,1},
    {0x0017,12,20,1},{0x0018,12,0,9},{0x0019,12,19,1},{0x001A,12,18,1},{0x001B,12,1,5},
    {0x001C,12,3,3},{0x001D,12,0,8},{0x001E,12,6,2},{0x001F,12,17,1},{0x0010,13,10,2},
    {0x0011,13,9,2},{0x0012,13,5,3},{0x0013,13,3,4},{0x0014,13,2,5},{0x0015,13,1,7},
    {0x0016,13,1,6},{0x0017,13,0,15},{0x0018,13,0,14},{0x0019,13,0,13},{0x001A,13,0,12},
    {0x001B,13,26,1},{0x001C,13,25,1},{0x001D,13,24,1},{0x001E,13,23,1},{0x001F,13,22,1},
    {0x0010,14,0,31},{0x0011,14,0,30},{0x0012,14,0,29},{0x0013,14,0,28},{0x0014,14,0,27},
    {0x0015,14,0,26},{0x0016,14,0,25},{0x0017,14,0,24},{0x0018,14,0,23},{0x0019,14,0,22},
    {0x001A,14,0,21},{0x001B,14,0,20},{0x001C,14,0,19},{0x001D,14,0,18},{0x001E,14,0,17},
    {0x001F,14,0,16},{0x0010,15,0,40},{0x0011,15,0,39},{0x0012,15,0,38},{0x0013,15,0,37},
    {0x0014,15,0,36},{0x0015,15,0,35},{0x0016,15,0,34},{0x0017,15,0,33},{0x0018,15,0,32},
    {0x0019,15,1,14},{0x001A,15,1,13},{0x001B,15,1,12},{0x001C,15,1,11},{0x001D,15,1,10},
    {0x001E,15,1,9},{0x001F,15,1,8},{0x0010,16,1,18},{0x0011,16,1,17},{0x0012,16,1,16},
    {0x0013,16,1,15},{0x0014,16,6,3},{0x0015,16,16,2},{0x0016,16,15,2},{0x0017,16,14,2},
    {0x0018,16,13,2},{0x0019,16,12,2},{0x001A,16,11,2},{0x001B,16,31,1},{0x001C,16,30,1},
    {0x001D,16,29,1},{0x001E,16,28,1},{0x001F,16,27,1}
};

typedef struct { uint8_t bits, run, level; } VlcLut;
static VlcLut s_mdec_lut[65536];
static float  s_mdec_cos[8][8];
static int    s_mdec_ready = 0;

static void mdec_init(void) {
    if (s_mdec_ready) return;
    s_mdec_ready = 1;
    memset(s_mdec_lut, 0, sizeof(s_mdec_lut));
    size_t n = sizeof(k_mdec_vlc) / sizeof(k_mdec_vlc[0]);
    for (size_t i = 0; i < n; i++) {
        uint32_t shift = 16u - k_mdec_vlc[i].bits;
        uint32_t start = (uint32_t)k_mdec_vlc[i].code << shift;
        uint32_t cnt   = 1u << shift;
        for (uint32_t k = 0; k < cnt; k++) {
            s_mdec_lut[start + k].bits  = k_mdec_vlc[i].bits;
            s_mdec_lut[start + k].run   = k_mdec_vlc[i].run;
            s_mdec_lut[start + k].level = k_mdec_vlc[i].level;
        }
    }
    const float inv_s2 = 0.7071067811865475f;
    for (int u = 0; u < 8; u++) {
        float cu = (u == 0) ? inv_s2 : 1.0f;
        for (int x = 0; x < 8; x++) {
            s_mdec_cos[u][x] = cu * 0.5f * cosf(((2.0f * (float)x + 1.0f) * (float)u * (float)M_PI) / 16.0f);
        }
    }
}

typedef struct { const uint8_t* data; size_t len, pos; uint32_t buf; int cnt; } MdecBs;
static void mbs_refill(MdecBs* r) {
    while (r->cnt <= 16) {
        uint16_t hw = (r->pos + 2 <= r->len) ? u16le(r->data + r->pos) : 0u;
        if (r->pos + 2 <= r->len) r->pos += 2;
        r->buf |= ((uint32_t)hw << (16 - r->cnt));
        r->cnt += 16;
    }
}
static uint32_t mbs_read(MdecBs* r, int n) {
    mbs_refill(r);
    uint32_t v = r->buf >> (32 - n);
    r->buf <<= n; r->cnt -= n;
    return v;
}
static int sext10(uint32_t v) { return (v & 0x200u) ? (int)(v | ~0x3FFu) : (int)v; }

static void idct8(const float in[64], float out[64]) {
    float tmp[64];
    for (int y = 0; y < 8; y++) {
        for (int x = 0; x < 8; x++) {
            float s = 0.0f;
            for (int u = 0; u < 8; u++) {
                float c = in[y * 8 + u];
                if (c != 0.0f) s += c * s_mdec_cos[u][x];
            }
            tmp[y * 8 + x] = s;
        }
    }
    for (int x = 0; x < 8; x++) {
        for (int y = 0; y < 8; y++) {
            float s = 0.0f;
            for (int v = 0; v < 8; v++) s += tmp[v * 8 + x] * s_mdec_cos[v][y];
            out[y * 8 + x] = s;
        }
    }
}

static int decode_mdec_blk(MdecBs* r, int q, float out[64]) {
    float coeff[64];
    memset(coeff, 0, sizeof(coeff));
    coeff[0] = (float)(sext10(mbs_read(r, 10)) * (int)k_mdec_iq[0]);
    int k = 0;
    while (k < 63) {
        mbs_refill(r);
        VlcLut e = s_mdec_lut[(r->buf >> 16) & 0xFFFFu];
        if (e.bits == 0) return 0;
        r->buf <<= e.bits; r->cnt -= e.bits;
        if (e.run == 0xFF) break;
        int run, lvl;
        if (e.run == 0xFE) {
            run = (int)mbs_read(r, 6);
            lvl = sext10(mbs_read(r, 10));
        } else {
            run = (int)e.run; lvl = (int)e.level;
            if (mbs_read(r, 1)) lvl = -lvl;
        }
        k += run + 1;
        if (k >= 64) break;
        int z = k_mdec_zz[k];
        int val = (q == 0) ? (lvl * 2) : ((lvl * (int)k_mdec_iq[z] * q) / 8);
        if (val > 1023) val = 1023;
        if (val < -1024) val = -1024;
        coeff[z] = (float)val;
    }
    idct8(coeff, out);
    return 1;
}

static int decode_mdec_v2_frame(const uint8_t* bs, size_t len, int w, int h, uint8_t* rgb) {
    if (len < 8 || u16le(bs + 2) != 0x3800u || u16le(bs + 6) != 2u) return 0;
    int q = (int)u16le(bs + 4);
    MdecBs r = { bs + 8, len - 8, 0, 0, 0 };
    int mc = (w + 15) / 16, mr = (h + 15) / 16;
    float cr[64], cb[64], yb[4][64];
    for (int mx = 0; mx < mc; mx++) {
        for (int my = 0; my < mr; my++) {
            decode_mdec_blk(&r, q, cr);
            decode_mdec_blk(&r, q, cb);
            for (int b = 0; b < 4; b++) decode_mdec_blk(&r, q, yb[b]);
            for (int dy = 0; dy < 16; dy++) {
                int py = my * 16 + dy;
                if (py >= h) break;
                uint8_t* row = rgb + ((size_t)py * (size_t)w + (size_t)(mx * 16)) * 3u;
                for (int dx = 0; dx < 16; dx++) {
                    if (mx * 16 + dx >= w) break;
                    float Y  = yb[(dy >> 3) * 2 + (dx >> 3)][(dy & 7) * 8 + (dx & 7)] + 128.0f;
                    float Cr = cr[(dy >> 1) * 8 + (dx >> 1)];
                    float Cb = cb[(dy >> 1) * 8 + (dx >> 1)];
                    row[dx * 3 + 0] = clamp_u8_i((int)(Y + 1.402f * Cr));
                    row[dx * 3 + 1] = clamp_u8_i((int)(Y - 0.344136f * Cb - 0.714136f * Cr));
                    row[dx * 3 + 2] = clamp_u8_i((int)(Y + 1.772f * Cb));
                }
            }
        }
    }
    return 1;
}

static const char* map_pc_rpl_to_ps1_str(const BwPs1Disc* disc, const char* rpl_base) {
    if (!disc || !rpl_base) return NULL;
    if (_stricmp(rpl_base, "HAS_ESC.RPL") == 0)  return "HASLOGO.STR";
    if (_stricmp(rpl_base, "MD12_5.RPL") == 0)   return "MDAV.STR";
    if (_stricmp(rpl_base, "PD12_5.RPL") == 0)   return "PDAV.STR";
    if (_stricmp(rpl_base, "CR12_5.RPL") == 0)   return "CREDAV.STR";
    if (_stricmp(rpl_base, "DEMO01.RPL") == 0)   return "D1AV.STR";
    if (_stricmp(rpl_base, "DEMO02.RPL") == 0)   return "D2AV.STR";
    if (_stricmp(rpl_base, "IN12_5.RPL") == 0)   return (disc->region == BW_PS1_REGION_JPN) ? "INJAPAV.STR" : "INTROAV.STR";
    if (_stricmp(rpl_base, "MV12_5.RPL") == 0)   return (disc->region == BW_PS1_REGION_JPN) ? "MVJAPAV.STR" : "MVAV.STR";
    if (_stricmp(rpl_base, "PV12_5.RPL") == 0)   return (disc->region == BW_PS1_REGION_JPN) ? "PVJAPAV.STR" : "PVAV.STR";
    if (_stricmp(rpl_base, "IN_FR.RPL") == 0 || _stricmp(rpl_base, "IN_GER.RPL") == 0) return "INGERFRN.STR";
    if (_stricmp(rpl_base, "IN_ITAL.RPL") == 0 || _stricmp(rpl_base, "IN_SPAN.RPL") == 0) return "INITASPN.STR";
    if (_stricmp(rpl_base, "MAXV_FR.RPL") == 0 || _stricmp(rpl_base, "MAXV_GER.RPL") == 0) return "MVGERFRN.STR";
    if (_stricmp(rpl_base, "MAXV_IT.RPL") == 0 || _stricmp(rpl_base, "MAXV_SPA.RPL") == 0) return "MVITASPN.STR";
    if (_stricmp(rpl_base, "PREDV_FR.RPL") == 0 || _stricmp(rpl_base, "PREDV_GE.RPL") == 0) return "PVGERFRN.STR";
    if (_stricmp(rpl_base, "PREDV_IT.RPL") == 0 || _stricmp(rpl_base, "PREDV_SP.RPL") == 0) return "PVITASPN.STR";
    return NULL;
}

static int play_ps1_str(const char* bw_movie_path) {
    const BwPs1Disc* disc = bw_cdda_get_ps1_disc();
    if (!disc || !disc->loaded) return 0;

    const char* str_name = map_pc_rpl_to_ps1_str(disc, basename_of(bw_movie_path));
    if (!str_name) return 0;
    const BwPs1FileEntry* ent = bw_ps1_disc_find(disc, str_name);
    if (!ent || ent->size < 2048u) return 0;

    FILE* f = fopen(disc->bin_path, "rb");
    if (!f) return 0;
    mdec_init();

    uint32_t nsecs = ent->size / 2048u;
    BwCore_Log("[FMV] Playing PS1 MDEC %s (%s, %u sectors)\n",
               str_name, bw_ps1_region_name(disc->region), (unsigned)nsecs);

    /* Pass 1: Demux interleaved XA audio */
    size_t cap = ((size_t)(nsecs / 6u) + 32u) * 18u * 224u;
    int16_t* pcm = (int16_t*)malloc(cap * sizeof(int16_t));
    size_t used = 0;
    int rate = 37800, is_stereo = 1, fmt_set = 0;
    int ol = 0, ool = 0, or_ = 0, oor = 0;
    uint8_t sec[2352];
    if (pcm && seek64(f, (uint64_t)ent->lba * 2352u) == 0) {
        for (uint32_t s = 0; s < nsecs; s++) {
            if (fread(sec, 1, 2352, f) != 2352) break;
            if ((sec[18] & 0x24u) != 0x24u) continue;
            if (!fmt_set) {
                is_stereo = (sec[19] & 0x01u) ? 1 : 0;
                rate      = (sec[19] & 0x04u) ? 18900 : 37800;
                fmt_set   = 1;
            }
            if (used + 18u * 224u > cap) {
                size_t nc = cap * 2u;
                int16_t* np = (int16_t*)realloc(pcm, nc * sizeof(int16_t));
                if (!np) break;
                pcm = np; cap = nc;
            }
            used += bw_ps1_xa_decode_sector(sec + 24, is_stereo, pcm + used, &ol, &ool, &or_, &oor);
        }
    }
    if (pcm && used > 0) {
        bw_cdda_play_pcm_oneshot(pcm, used, rate, is_stereo);
    }
    free(pcm);

    /* Pass 2: Assemble & decode MDEC video frames at 15 fps */
    uint8_t* fbuf = (uint8_t*)malloc(128u * 1024u);
    uint8_t* rgb  = (uint8_t*)calloc(320u * 240u * 3u, 1);
    if (fbuf && rgb && seek64(f, (uint64_t)ent->lba * 2352u) == 0) {
        uint32_t cur_fno = 0xFFFFFFFFu;
        int cur_chunks = 0, got_chunks = 0, fw = 320, fh = 240, frame_idx = 0;
        DWORD t0 = GetTickCount();

        for (uint32_t s = 0; s < nsecs; s++) {
            if (fread(sec, 1, 2352, f) != 2352) break;
            if ((sec[18] & 0x24u) == 0x24u) continue; /* audio sector */
            const uint8_t* p = sec + 24;
            if (u16le(p) != 0x0160u || u16le(p + 2) != 0x8001u) continue;
            uint16_t cid  = u16le(p + 4);
            uint16_t ccnt = u16le(p + 6);
            uint32_t fno  = u32le(p + 8);
            int w = (int)u16le(p + 16);
            int h = (int)u16le(p + 18);
            if (ccnt == 0 || cid >= ccnt || (size_t)ccnt * 2016u > 128u * 1024u) continue;

            if (fno != cur_fno) {
                cur_fno = fno; cur_chunks = ccnt; got_chunks = 0;
                fw = (w > 0 && w <= 320) ? w : 320;
                fh = (h > 0 && h <= 240) ? h : 240;
            }
            memcpy(fbuf + (size_t)cid * 2016u, p + 32, 2016u);
            got_chunks++;
            if (got_chunks >= cur_chunks) {
                if (decode_mdec_v2_frame(fbuf, (size_t)cur_chunks * 2016u, fw, fh, rgb)) {
                    if (s_present_rgb) s_present_rgb(rgb, fw, fh);
                }
                frame_idx++;
                uint32_t target_ms = (uint32_t)((double)frame_idx * 1000.0 / 15.0);
                while ((GetTickCount() - t0) < target_ms) {
                    if (fmv_poll_skip(GetTickCount() - t0)) { s = nsecs; break; }
                    Sleep(2);
                }
                if (fmv_poll_skip(GetTickCount() - t0)) break;
            }
        }
    }

    bw_cdda_stop_pcm_oneshot();
    free(rgb); free(fbuf);
    fclose(f);
    return 1;
}

int bw_fmv_play(const char* bw_movie_path) {
    const BwRuntimeConfig* cfg = BwCore_GetConfig();
    if (!cfg || cfg->skip_fmv || cfg->cli_verify_frames > 0) return 0;
    if (!bw_movie_path || !bw_movie_path[0]) return 0;

    if (cfg->fmv_source == BW_FMV_PS1_STR) {
        return play_ps1_str(bw_movie_path);
    }
    if (cfg->fmv_source == BW_FMV_PC_RPL) {
        return play_pc_rpl(bw_movie_path);
    }
    /* AUTO: prefer PC Escape 130 .RPL (loose or BW.iso/BW.bin), fall back to PS1 MDEC .STR */
    if (play_pc_rpl(bw_movie_path)) return 1;
    return play_ps1_str(bw_movie_path);
}
