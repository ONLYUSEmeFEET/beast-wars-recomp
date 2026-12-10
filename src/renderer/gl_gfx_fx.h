#ifndef BW_GL_GFX_FX_H
#define BW_GL_GFX_FX_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BW_GFX_MAX_LIGHTS 32

void bw_gfx_init(void);
void bw_gfx_shutdown(void);

/* Live config sync from BwRuntimeConfig */
void bw_gfx_set_config(int msaa_samples, int bloom_mode, int dynamic_lights);

/* Frame lifecycle (called from gl_renderer.c and gl_ot.c) */
void bw_gfx_begin_frame(int win_w, int win_h, float clear_r, float clear_g, float clear_b,
                        int in_3d_game, int allow_fbo);
int  bw_gfx_is_scene_fbo_active(void);
void bw_gfx_composite_scene(void);
void bw_gfx_bind_default_fbo(void);

/* Screen-space dynamic light registration from 3D world OT primitives (gl_ot.c)
 * u, v are normalized OpenGL screen UVs [0..1] (y=0 bottom, y=1 top) */
void bw_gfx_add_light(float u, float v, float radius, float r, float g, float b, float intensity);
int  bw_gfx_wants_lights(void);

#ifdef __cplusplus
}
#endif

#endif /* BW_GL_GFX_FX_H */
