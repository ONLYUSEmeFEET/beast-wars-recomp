#ifndef BW_MR_TYPES_H
#define BW_MR_TYPES_H

#include <stdint.h>
#include <windows.h>

#define BW_NUM_TEX_PAGES 14
#define BW_TEX_PAGE_DIM  256

/*
 * Verified MR_TEX_PAGE layout (sizeof == 0x20088, BWD3D16R.DLL 0x100068bc & BW.EXE 0x004909ac):
 *   +0x00: uint32_t flags (bit 0 = dirty, bit 1 = has color-key alpha)
 *   +0x04: uint32_t reserved
 *   +0x08: uint16_t pixels[256 * 256] (0x20000 bytes, written by BW.EXE using win_ctx+0x2c..0x32 masks)
 *   +0x20008..+0x20087: renderer-private data (0x80 bytes)
 */
typedef struct MR_TEX_PAGE {
    uint32_t flags;
    uint32_t reserved;
    uint16_t pixels[BW_TEX_PAGE_DIM * BW_TEX_PAGE_DIM];
    uint32_t gl_tex_id;
    uint32_t priv_pad[31];
} MR_TEX_PAGE;

typedef int (__cdecl *MR_ALLOC_FN)(uint32_t size, const char* tag);
typedef void (__cdecl *MR_FREE_FN)(void* ptr);

typedef struct MR_HOST_CALLBACKS {
    void (__cdecl *stub0)(void);
    MR_ALLOC_FN alloc_mem;
    MR_FREE_FN  free_mem;
} MR_HOST_CALLBACKS;

/*
 * Verified 21-DWORD (0x54-byte) MR_RENDERER_VTABLE (all 17 active functions are __cdecl):
 */
typedef struct MR_RENDERER_VTABLE {
    MR_TEX_PAGE** tex_pages;                          /* +0x00: array of 14 non-NULL MR_TEX_PAGE* */
    int  (__cdecl *create_display)(void);             /* +0x04 */
    void (__cdecl *destroy_display)(void);            /* +0x08 */
    void (__cdecl *clear_viewport)(void);             /* +0x0c */
    void (__cdecl *wait_blit)(int arg);               /* +0x10 */
    void (__cdecl *flip_present)(void);               /* +0x14 */
    void (__cdecl *update_textures)(void);            /* +0x18 */
    void (__cdecl *slot_1c)(void);                    /* +0x1c */
    void (__cdecl *slot_20)(void);                    /* +0x20: no-op */
    void (__cdecl *set_palette_dirty)(void* arg);     /* +0x24 */
    void (__cdecl *set_bg_color)(uint8_t r, uint8_t g, uint8_t b); /* +0x28: BWD3D16R 0x100085a0 */
    int  (__cdecl *begin_scene)(void);                /* +0x2c */
    int  (__cdecl *end_scene)(void);                  /* +0x30 */
    void (__cdecl *draw_otag)(void* vp, void* ot_end);/* +0x34 */
    void (__cdecl *wndproc_hook)(HWND, UINT, WPARAM, LPARAM); /* +0x38 */
    void* glide_3c;                                   /* +0x3c: reserved/NULL */
    void* glide_40;                                   /* +0x40: reserved/NULL */
    void* glide_44;                                   /* +0x44: reserved/NULL */
    int  (__cdecl *init_renderer)(void* core_cfg);    /* +0x48 */
    void (__cdecl *shutdown_renderer)(void);          /* +0x4c */
    int  (__cdecl *blit_resource_bmp)(uint32_t param);/* +0x50: BWD3D16R 0x100087d0 */
} MR_RENDERER_VTABLE;

/* Shared renderer internal helpers */
void bw_tex_init(void);
void bw_tex_shutdown(void);
void bw_tex_upload_dirty(void);
void bw_tex_set_filter(int bilinear);
void bw_tex_set_anisotropy(int level);
void bw_tex_mark_all_dirty(void);
MR_TEX_PAGE** bw_tex_get_pages(void);
uint32_t bw_tex_get_gl_id(int page_idx);

void bw_ot_init(void);
void bw_ot_shutdown(void);
void bw_ot_set_display_modes(int aspect_mode, int hud_layout, int fog_mode, int ps1_hud_contrast);
void bw_ot_begin_scene(int win_w, int win_h, int logical_w, int logical_h);
int  bw_ot_get_virtual_width(void);
void bw_ot_draw(void* vp, void* ot_end);
void bw_ot_end_scene(void);
void bw_ot_get_stats(uint32_t* out_counts);

int  bw_capture_save_png(const char* path, int w, int h, const uint8_t* rgba_bottom_up);

#endif /* BW_MR_TYPES_H */
