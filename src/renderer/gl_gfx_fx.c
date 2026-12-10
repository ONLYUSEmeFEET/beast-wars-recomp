/*
 * BWD3D16R.DLL – OpenGL Graphics FX Pipeline (Core HD Suite)
 *   1. Hardware MSAA renderbuffer FBO (0 / 2 / 4 / 8x)
 *   2. Half-res 2-pass separable Gaussian Emissive Bloom (Off / Subtle / High, pre-HUD)
 *   3. Screen-space Dynamic Point Lights (projectiles, explosions, pickups, lava/acid)
 *
 * Strictly preserves all OpenGL state across passes and deletes all GL objects
 * cleanly before WGL context destruction.
 */
#include "renderer/gl_gfx_fx.h"
#include <windows.h>
#include <GL/gl.h>
#include <math.h>
#include <string.h>

/* GL 3.0+ constants not in MinGW's legacy <GL/gl.h> */
#ifndef GL_FRAMEBUFFER
#define GL_FRAMEBUFFER                   0x8D40
#define GL_READ_FRAMEBUFFER              0x8CA8
#define GL_DRAW_FRAMEBUFFER              0x8CA9
#define GL_FRAMEBUFFER_BINDING           0x8CA6
#define GL_READ_FRAMEBUFFER_BINDING      0x8CAA
#define GL_DRAW_FRAMEBUFFER_BINDING      0x8CA6
#define GL_RENDERBUFFER                  0x8D41
#define GL_COLOR_ATTACHMENT0             0x8CE0
#define GL_DEPTH_ATTACHMENT              0x8D00
#define GL_DEPTH_COMPONENT24             0x81A6
#define GL_FRAMEBUFFER_COMPLETE          0x8CD5
#define GL_MAX_SAMPLES                   0x8D57
#define GL_MULTISAMPLE                   0x809D
#define GL_CLAMP_TO_EDGE                 0x812F
#define GL_TEXTURE0                      0x84C0
#define GL_TEXTURE1                      0x84C1
#define GL_ACTIVE_TEXTURE                0x84E0
#define GL_CURRENT_PROGRAM               0x8B8D
#define GL_ARRAY_BUFFER_BINDING          0x8894
#define GL_ELEMENT_ARRAY_BUFFER_BINDING  0x8895
#define GL_VERTEX_SHADER                 0x8B31
#define GL_FRAGMENT_SHADER               0x8B30
#define GL_COMPILE_STATUS                0x8B81
#define GL_LINK_STATUS                   0x8B82
#endif

typedef void   (APIENTRY *pfn_glGenFramebuffers_t)(GLsizei, GLuint*);
typedef void   (APIENTRY *pfn_glDeleteFramebuffers_t)(GLsizei, const GLuint*);
typedef void   (APIENTRY *pfn_glBindFramebuffer_t)(GLenum, GLuint);
typedef GLenum (APIENTRY *pfn_glCheckFramebufferStatus_t)(GLenum);
typedef void   (APIENTRY *pfn_glFramebufferTexture2D_t)(GLenum, GLenum, GLenum, GLuint, GLint);
typedef void   (APIENTRY *pfn_glFramebufferRenderbuffer_t)(GLenum, GLenum, GLenum, GLuint);
typedef void   (APIENTRY *pfn_glBlitFramebuffer_t)(GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum);
typedef void   (APIENTRY *pfn_glGenRenderbuffers_t)(GLsizei, GLuint*);
typedef void   (APIENTRY *pfn_glDeleteRenderbuffers_t)(GLsizei, const GLuint*);
typedef void   (APIENTRY *pfn_glBindRenderbuffer_t)(GLenum, GLuint);
typedef void   (APIENTRY *pfn_glRenderbufferStorage_t)(GLenum, GLenum, GLsizei, GLsizei);
typedef void   (APIENTRY *pfn_glRenderbufferStorageMultisample_t)(GLenum, GLsizei, GLenum, GLsizei, GLsizei);
typedef void   (APIENTRY *pfn_glActiveTexture_t)(GLenum);
typedef GLuint (APIENTRY *pfn_glCreateShader_t)(GLenum);
typedef void   (APIENTRY *pfn_glDeleteShader_t)(GLuint);
typedef void   (APIENTRY *pfn_glShaderSource_t)(GLuint, GLsizei, const char* const*, const GLint*);
typedef void   (APIENTRY *pfn_glCompileShader_t)(GLuint);
typedef void   (APIENTRY *pfn_glGetShaderiv_t)(GLuint, GLenum, GLint*);
typedef GLuint (APIENTRY *pfn_glCreateProgram_t)(void);
typedef void   (APIENTRY *pfn_glDeleteProgram_t)(GLuint);
typedef void   (APIENTRY *pfn_glAttachShader_t)(GLuint, GLuint);
typedef void   (APIENTRY *pfn_glLinkProgram_t)(GLuint);
typedef void   (APIENTRY *pfn_glGetProgramiv_t)(GLuint, GLenum, GLint*);
typedef void   (APIENTRY *pfn_glUseProgram_t)(GLuint);
typedef GLint  (APIENTRY *pfn_glGetUniformLocation_t)(GLuint, const char*);
typedef void   (APIENTRY *pfn_glUniform1i_t)(GLint, GLint);
typedef void   (APIENTRY *pfn_glUniform1f_t)(GLint, GLfloat);
typedef void   (APIENTRY *pfn_glUniform2f_t)(GLint, GLfloat, GLfloat);
typedef void   (APIENTRY *pfn_glUniform4fv_t)(GLint, GLsizei, const GLfloat*);

static pfn_glGenFramebuffers_t                p_glGenFramebuffers;
static pfn_glDeleteFramebuffers_t             p_glDeleteFramebuffers;
static pfn_glBindFramebuffer_t                p_glBindFramebuffer;
static pfn_glCheckFramebufferStatus_t         p_glCheckFramebufferStatus;
static pfn_glFramebufferTexture2D_t           p_glFramebufferTexture2D;
static pfn_glFramebufferRenderbuffer_t        p_glFramebufferRenderbuffer;
static pfn_glBlitFramebuffer_t                p_glBlitFramebuffer;
static pfn_glGenRenderbuffers_t               p_glGenRenderbuffers;
static pfn_glDeleteRenderbuffers_t            p_glDeleteRenderbuffers;
static pfn_glBindRenderbuffer_t               p_glBindRenderbuffer;
static pfn_glRenderbufferStorage_t            p_glRenderbufferStorage;
static pfn_glRenderbufferStorageMultisample_t p_glRenderbufferStorageMultisample;
static pfn_glActiveTexture_t                  p_glActiveTexture;
static pfn_glCreateShader_t                   p_glCreateShader;
static pfn_glDeleteShader_t                   p_glDeleteShader;
static pfn_glShaderSource_t                   p_glShaderSource;
static pfn_glCompileShader_t                  p_glCompileShader;
static pfn_glGetShaderiv_t                    p_glGetShaderiv;
static pfn_glCreateProgram_t                  p_glCreateProgram;
static pfn_glDeleteProgram_t                  p_glDeleteProgram;
static pfn_glAttachShader_t                   p_glAttachShader;
static pfn_glLinkProgram_t                    p_glLinkProgram;
static pfn_glGetProgramiv_t                   p_glGetProgramiv;
static pfn_glUseProgram_t                     p_glUseProgram;
static pfn_glGetUniformLocation_t             p_glGetUniformLocation;
static pfn_glUniform1i_t                      p_glUniform1i;
static pfn_glUniform1f_t                      p_glUniform1f;
static pfn_glUniform2f_t                      p_glUniform2f;
static pfn_glUniform4fv_t                     p_glUniform4fv;

static int    s_fbo_caps = 0;
static int    s_shader_caps = 0;
static int    s_max_samples = 0;

/* Live settings */
static int    s_cfg_msaa   = 0;
static int    s_cfg_bloom  = 0;
static int    s_cfg_lights = 0;

/* Framebuffers & textures */
static int    s_fb_w = 0, s_fb_h = 0, s_fb_samples = 0;
static GLuint s_msaa_fbo = 0, s_msaa_color_rbo = 0, s_msaa_depth_rbo = 0;
static GLuint s_scene_fbo = 0, s_scene_tex = 0, s_scene_depth_rbo = 0;
static GLuint s_bloom_fbo[2] = { 0, 0 };
static GLuint s_bloom_tex[2] = { 0, 0 };
static int    s_bloom_w = 0, s_bloom_h = 0;

/* Shaders */
static GLuint s_prog_blur = 0;
static GLuint s_prog_comp = 0;
static GLint  u_blur_tex = -1, u_blur_dir = -1, u_blur_thresh = -1;
static GLint  u_comp_scene = -1, u_comp_bloom = -1;
static GLint  u_comp_bloom_str = -1, u_comp_aspect = -1;
static GLint  u_comp_light_cnt = -1, u_comp_light_pos = -1, u_comp_light_col = -1;

/* Per-frame state */
static int    s_scene_active = 0;
static int    s_frame_in_3d = 0;
static int    s_frame_msaa = 0;
static int    s_frame_bloom = 0;
static int    s_frame_lights = 0;
static int    s_light_count = 0;
static float  s_light_pos_rad[BW_GFX_MAX_LIGHTS * 4]; /* x, y, radius, unused */
static float  s_light_col_int[BW_GFX_MAX_LIGHTS * 4]; /* r, g, b, intensity */

/* GLSL 1.20 fullscreen quad shaders (works on all WGL compatibility contexts) */
static const char* s_fsq_vs =
    "#version 120\n"
    "varying vec2 vUV;\n"
    "void main() {\n"
    "    vUV = gl_MultiTexCoord0.xy;\n"
    "    gl_Position = gl_Vertex;\n"
    "}\n";

static const char* s_blur_fs =
    "#version 120\n"
    "varying vec2 vUV;\n"
    "uniform sampler2D uTex;\n"
    "uniform vec2 uDir;\n"
    "uniform float uThreshold;\n"
    "vec3 sampleEmissive(vec2 uv) {\n"
    "    vec3 c = texture2D(uTex, clamp(uv, vec2(0.001), vec2(0.999))).rgb;\n"
    "    if (uThreshold > 0.0) {\n"
    "        float peak = max(c.r, max(c.g, c.b));\n"
    "        float knee = smoothstep(uThreshold, uThreshold + 0.22, peak);\n"
    "        return c * knee;\n"
    "    }\n"
    "    return c;\n"
    "}\n"
    "void main() {\n"
    "    vec3 sum = sampleEmissive(vUV) * 0.227027;\n"
    "    sum += (sampleEmissive(vUV + uDir * 1.384615) + sampleEmissive(vUV - uDir * 1.384615)) * 0.316216;\n"
    "    sum += (sampleEmissive(vUV + uDir * 3.230769) + sampleEmissive(vUV - uDir * 3.230769)) * 0.070270;\n"
    "    gl_FragColor = vec4(sum, 1.0);\n"
    "}\n";

static const char* s_comp_fs =
    "#version 120\n"
    "varying vec2 vUV;\n"
    "uniform sampler2D uScene;\n"
    "uniform sampler2D uBloom;\n"
    "uniform float uBloomStrength;\n"
    "uniform float uAspect;\n"
    "uniform int   uLightCount;\n"
    "uniform vec4  uLightPosRad[32];\n"
    "uniform vec4  uLightColInt[32];\n"
    "void main() {\n"
    "    vec4 base = texture2D(uScene, vUV);\n"
    "    vec3 col = base.rgb;\n"
    "    if (uLightCount > 0) {\n"
    "        vec3 lightAcc = vec3(0.0);\n"
    "        for (int i = 0; i < 32; i++) {\n"
    "            if (i >= uLightCount) break;\n"
    "            vec2 d = vUV - uLightPosRad[i].xy;\n"
    "            d.x *= uAspect;\n"
    "            float r = max(uLightPosRad[i].z, 0.01);\n"
    "            float dist = length(d) / r;\n"
    "            if (dist < 1.0) {\n"
    "                float att = 1.0 - dist * dist;\n"
    "                att = att * att * uLightColInt[i].a;\n"
    "                lightAcc += uLightColInt[i].rgb * att;\n"
    "            }\n"
    "        }\n"
    "        float luma = max(col.r, max(col.g, col.b));\n"
    "        float envMask = smoothstep(0.015, 0.09, luma);\n"
    "        col = col * (vec3(1.0) + lightAcc * 0.80) + lightAcc * (0.14 * envMask + 0.04);\n"
    "    }\n"
    "    if (uBloomStrength > 0.0) {\n"
    "        vec3 bl = texture2D(uBloom, vUV).rgb;\n"
    "        col += bl * uBloomStrength;\n"
    "    }\n"
    "    gl_FragColor = vec4(clamp(col, 0.0, 1.0), 1.0);\n"
    "}\n";

static GLuint compile_program(const char* vs_src, const char* fs_src) {
    if (!s_shader_caps) return 0;
    GLuint vs = p_glCreateShader(GL_VERTEX_SHADER);
    p_glShaderSource(vs, 1, &vs_src, NULL);
    p_glCompileShader(vs);
    GLint ok = 0;
    p_glGetShaderiv(vs, GL_COMPILE_STATUS, &ok);
    if (!ok) { p_glDeleteShader(vs); return 0; }

    GLuint fs = p_glCreateShader(GL_FRAGMENT_SHADER);
    p_glShaderSource(fs, 1, &fs_src, NULL);
    p_glCompileShader(fs);
    p_glGetShaderiv(fs, GL_COMPILE_STATUS, &ok);
    if (!ok) { p_glDeleteShader(vs); p_glDeleteShader(fs); return 0; }

    GLuint prog = p_glCreateProgram();
    p_glAttachShader(prog, vs);
    p_glAttachShader(prog, fs);
    p_glLinkProgram(prog);
    p_glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    p_glDeleteShader(vs);
    p_glDeleteShader(fs);
    if (!ok) { p_glDeleteProgram(prog); return 0; }
    return prog;
}

static void destroy_fbos(void) {
    if (!s_fbo_caps) return;
    p_glBindFramebuffer(GL_FRAMEBUFFER, 0);
    p_glBindRenderbuffer(GL_RENDERBUFFER, 0);
    glBindTexture(GL_TEXTURE_2D, 0);

    if (s_msaa_fbo)       { p_glDeleteFramebuffers(1, &s_msaa_fbo); s_msaa_fbo = 0; }
    if (s_msaa_color_rbo) { p_glDeleteRenderbuffers(1, &s_msaa_color_rbo); s_msaa_color_rbo = 0; }
    if (s_msaa_depth_rbo) { p_glDeleteRenderbuffers(1, &s_msaa_depth_rbo); s_msaa_depth_rbo = 0; }

    if (s_scene_fbo)      { p_glDeleteFramebuffers(1, &s_scene_fbo); s_scene_fbo = 0; }
    if (s_scene_tex)      { glDeleteTextures(1, &s_scene_tex); s_scene_tex = 0; }
    if (s_scene_depth_rbo){ p_glDeleteRenderbuffers(1, &s_scene_depth_rbo); s_scene_depth_rbo = 0; }

    for (int i = 0; i < 2; i++) {
        if (s_bloom_fbo[i]) { p_glDeleteFramebuffers(1, &s_bloom_fbo[i]); s_bloom_fbo[i] = 0; }
        if (s_bloom_tex[i]) { glDeleteTextures(1, &s_bloom_tex[i]); s_bloom_tex[i] = 0; }
    }
    s_fb_w = 0; s_fb_h = 0; s_fb_samples = 0;
    s_bloom_w = 0; s_bloom_h = 0;
}

static int ensure_fbos(int w, int h, int samples) {
    if (!s_fbo_caps || w <= 0 || h <= 0) return 0;
    if (samples > s_max_samples) samples = s_max_samples;
    if (samples < 2) samples = 0;

    if (w == s_fb_w && h == s_fb_h && samples == s_fb_samples && s_scene_fbo != 0) {
        return 1;
    }
    destroy_fbos();

    GLint prev_tex = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &prev_tex);

    /* 1. Single-sample scene color FBO */
    p_glGenFramebuffers(1, &s_scene_fbo);
    glGenTextures(1, &s_scene_tex);
    glBindTexture(GL_TEXTURE_2D, s_scene_tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);

    p_glGenRenderbuffers(1, &s_scene_depth_rbo);
    p_glBindRenderbuffer(GL_RENDERBUFFER, s_scene_depth_rbo);
    p_glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, w, h);

    p_glBindFramebuffer(GL_FRAMEBUFFER, s_scene_fbo);
    p_glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s_scene_tex, 0);
    p_glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, s_scene_depth_rbo);
    if (p_glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        glBindTexture(GL_TEXTURE_2D, (GLuint)prev_tex);
        destroy_fbos();
        return 0;
    }

    /* 2. Optional MSAA FBO */
    if (samples >= 2 && p_glRenderbufferStorageMultisample) {
        p_glGenFramebuffers(1, &s_msaa_fbo);
        p_glGenRenderbuffers(1, &s_msaa_color_rbo);
        p_glBindRenderbuffer(GL_RENDERBUFFER, s_msaa_color_rbo);
        p_glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_RGBA8, w, h);

        p_glGenRenderbuffers(1, &s_msaa_depth_rbo);
        p_glBindRenderbuffer(GL_RENDERBUFFER, s_msaa_depth_rbo);
        p_glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_DEPTH_COMPONENT24, w, h);

        p_glBindFramebuffer(GL_FRAMEBUFFER, s_msaa_fbo);
        p_glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, s_msaa_color_rbo);
        p_glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, s_msaa_depth_rbo);
        if (p_glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
            p_glDeleteFramebuffers(1, &s_msaa_fbo); s_msaa_fbo = 0;
            p_glDeleteRenderbuffers(1, &s_msaa_color_rbo); s_msaa_color_rbo = 0;
            p_glDeleteRenderbuffers(1, &s_msaa_depth_rbo); s_msaa_depth_rbo = 0;
            samples = 0;
        }
    }

    /* 3. Half-res ping-pong Bloom FBOs */
    int bw = w / 2; if (bw < 64) bw = 64;
    int bh = h / 2; if (bh < 48) bh = 48;
    for (int i = 0; i < 2; i++) {
        p_glGenFramebuffers(1, &s_bloom_fbo[i]);
        glGenTextures(1, &s_bloom_tex[i]);
        glBindTexture(GL_TEXTURE_2D, s_bloom_tex[i]);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, bw, bh, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);

        p_glBindFramebuffer(GL_FRAMEBUFFER, s_bloom_fbo[i]);
        p_glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s_bloom_tex[i], 0);
    }

    p_glBindFramebuffer(GL_FRAMEBUFFER, 0);
    p_glBindRenderbuffer(GL_RENDERBUFFER, 0);
    glBindTexture(GL_TEXTURE_2D, (GLuint)prev_tex);

    s_fb_w = w; s_fb_h = h; s_fb_samples = samples;
    s_bloom_w = bw; s_bloom_h = bh;
    return 1;
}

static void draw_fsq(void) {
    glBegin(GL_QUADS);
    glTexCoord2f(0.0f, 0.0f); glVertex2f(-1.0f, -1.0f);
    glTexCoord2f(1.0f, 0.0f); glVertex2f( 1.0f, -1.0f);
    glTexCoord2f(1.0f, 1.0f); glVertex2f( 1.0f,  1.0f);
    glTexCoord2f(0.0f, 1.0f); glVertex2f(-1.0f,  1.0f);
    glEnd();
}

void bw_gfx_init(void) {
    p_glGenFramebuffers                = (pfn_glGenFramebuffers_t)wglGetProcAddress("glGenFramebuffers");
    p_glDeleteFramebuffers             = (pfn_glDeleteFramebuffers_t)wglGetProcAddress("glDeleteFramebuffers");
    p_glBindFramebuffer                = (pfn_glBindFramebuffer_t)wglGetProcAddress("glBindFramebuffer");
    p_glCheckFramebufferStatus         = (pfn_glCheckFramebufferStatus_t)wglGetProcAddress("glCheckFramebufferStatus");
    p_glFramebufferTexture2D           = (pfn_glFramebufferTexture2D_t)wglGetProcAddress("glFramebufferTexture2D");
    p_glFramebufferRenderbuffer        = (pfn_glFramebufferRenderbuffer_t)wglGetProcAddress("glFramebufferRenderbuffer");
    p_glBlitFramebuffer                = (pfn_glBlitFramebuffer_t)wglGetProcAddress("glBlitFramebuffer");
    p_glGenRenderbuffers               = (pfn_glGenRenderbuffers_t)wglGetProcAddress("glGenRenderbuffers");
    p_glDeleteRenderbuffers            = (pfn_glDeleteRenderbuffers_t)wglGetProcAddress("glDeleteRenderbuffers");
    p_glBindRenderbuffer               = (pfn_glBindRenderbuffer_t)wglGetProcAddress("glBindRenderbuffer");
    p_glRenderbufferStorage            = (pfn_glRenderbufferStorage_t)wglGetProcAddress("glRenderbufferStorage");
    p_glRenderbufferStorageMultisample = (pfn_glRenderbufferStorageMultisample_t)wglGetProcAddress("glRenderbufferStorageMultisample");
    p_glActiveTexture                  = (pfn_glActiveTexture_t)wglGetProcAddress("glActiveTexture");

    p_glCreateShader       = (pfn_glCreateShader_t)wglGetProcAddress("glCreateShader");
    p_glDeleteShader       = (pfn_glDeleteShader_t)wglGetProcAddress("glDeleteShader");
    p_glShaderSource       = (pfn_glShaderSource_t)wglGetProcAddress("glShaderSource");
    p_glCompileShader      = (pfn_glCompileShader_t)wglGetProcAddress("glCompileShader");
    p_glGetShaderiv        = (pfn_glGetShaderiv_t)wglGetProcAddress("glGetShaderiv");
    p_glCreateProgram      = (pfn_glCreateProgram_t)wglGetProcAddress("glCreateProgram");
    p_glDeleteProgram      = (pfn_glDeleteProgram_t)wglGetProcAddress("glDeleteProgram");
    p_glAttachShader       = (pfn_glAttachShader_t)wglGetProcAddress("glAttachShader");
    p_glLinkProgram        = (pfn_glLinkProgram_t)wglGetProcAddress("glLinkProgram");
    p_glGetProgramiv       = (pfn_glGetProgramiv_t)wglGetProcAddress("glGetProgramiv");
    p_glUseProgram         = (pfn_glUseProgram_t)wglGetProcAddress("glUseProgram");
    p_glGetUniformLocation = (pfn_glGetUniformLocation_t)wglGetProcAddress("glGetUniformLocation");
    p_glUniform1i          = (pfn_glUniform1i_t)wglGetProcAddress("glUniform1i");
    p_glUniform1f          = (pfn_glUniform1f_t)wglGetProcAddress("glUniform1f");
    p_glUniform2f          = (pfn_glUniform2f_t)wglGetProcAddress("glUniform2f");
    p_glUniform4fv         = (pfn_glUniform4fv_t)wglGetProcAddress("glUniform4fv");

    s_fbo_caps = (p_glGenFramebuffers && p_glDeleteFramebuffers && p_glBindFramebuffer &&
                  p_glCheckFramebufferStatus && p_glFramebufferTexture2D && p_glFramebufferRenderbuffer &&
                  p_glBlitFramebuffer && p_glGenRenderbuffers && p_glDeleteRenderbuffers &&
                  p_glBindRenderbuffer && p_glRenderbufferStorage) ? 1 : 0;

    s_shader_caps = (p_glActiveTexture && p_glCreateShader && p_glDeleteShader && p_glShaderSource &&
                     p_glCompileShader && p_glGetShaderiv && p_glCreateProgram && p_glDeleteProgram &&
                     p_glAttachShader && p_glLinkProgram && p_glGetProgramiv && p_glUseProgram &&
                     p_glGetUniformLocation && p_glUniform1i && p_glUniform1f && p_glUniform2f &&
                     p_glUniform4fv) ? 1 : 0;

    s_max_samples = 0;
    if (s_fbo_caps && p_glRenderbufferStorageMultisample) {
        GLint ms = 0;
        glGetIntegerv(GL_MAX_SAMPLES, &ms);
        if (ms > 8) ms = 8;
        if (ms < 0) ms = 0;
        s_max_samples = (int)ms;
    }

    if (s_shader_caps) {
        s_prog_blur = compile_program(s_fsq_vs, s_blur_fs);
        if (s_prog_blur) {
            u_blur_tex    = p_glGetUniformLocation(s_prog_blur, "uTex");
            u_blur_dir    = p_glGetUniformLocation(s_prog_blur, "uDir");
            u_blur_thresh = p_glGetUniformLocation(s_prog_blur, "uThreshold");
        }
        s_prog_comp = compile_program(s_fsq_vs, s_comp_fs);
        if (s_prog_comp) {
            u_comp_scene     = p_glGetUniformLocation(s_prog_comp, "uScene");
            u_comp_bloom     = p_glGetUniformLocation(s_prog_comp, "uBloom");
            u_comp_bloom_str = p_glGetUniformLocation(s_prog_comp, "uBloomStrength");
            u_comp_aspect    = p_glGetUniformLocation(s_prog_comp, "uAspect");
            u_comp_light_cnt = p_glGetUniformLocation(s_prog_comp, "uLightCount");
            u_comp_light_pos = p_glGetUniformLocation(s_prog_comp, "uLightPosRad");
            u_comp_light_col = p_glGetUniformLocation(s_prog_comp, "uLightColInt");
        }
    }
    s_scene_active = 0;
    s_light_count = 0;
}

void bw_gfx_shutdown(void) {
    if (s_shader_caps && p_glUseProgram) {
        p_glUseProgram(0);
    }
    destroy_fbos();
    if (s_prog_blur) { p_glDeleteProgram(s_prog_blur); s_prog_blur = 0; }
    if (s_prog_comp) { p_glDeleteProgram(s_prog_comp); s_prog_comp = 0; }
    s_scene_active = 0;
    s_light_count = 0;
    s_fbo_caps = 0;
    s_shader_caps = 0;
}

void bw_gfx_set_config(int msaa_samples, int bloom_mode, int dynamic_lights) {
    if (msaa_samples != 2 && msaa_samples != 4 && msaa_samples != 8) msaa_samples = 0;
    if (bloom_mode < 0) bloom_mode = 0;
    if (bloom_mode > 2) bloom_mode = 2;
    s_cfg_msaa   = msaa_samples;
    s_cfg_bloom  = bloom_mode;
    s_cfg_lights = dynamic_lights ? 1 : 0;
}

void bw_gfx_begin_frame(int win_w, int win_h, float clear_r, float clear_g, float clear_b,
                        int in_3d_game, int allow_fbo) {
    s_scene_active = 0;
    s_light_count = 0;
    s_frame_in_3d = in_3d_game ? 1 : 0;

    int want_msaa   = (s_cfg_msaa >= 2 && s_max_samples >= 2) ? s_cfg_msaa : 0;
    int want_bloom  = (s_frame_in_3d && s_cfg_bloom > 0 && s_prog_blur && s_prog_comp) ? s_cfg_bloom : 0;
    int want_lights = (s_frame_in_3d && s_cfg_lights && s_prog_comp) ? 1 : 0;

    s_frame_msaa   = want_msaa;
    s_frame_bloom  = want_bloom;
    s_frame_lights = want_lights;

    if (!allow_fbo || !s_fbo_caps || (want_msaa == 0 && want_bloom == 0 && want_lights == 0)) {
        if (s_fbo_caps) p_glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glClearColor(clear_r, clear_g, clear_b, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        return;
    }

    if (!ensure_fbos(win_w, win_h, want_msaa)) {
        p_glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glClearColor(clear_r, clear_g, clear_b, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        return;
    }

    GLuint target_fbo = (s_msaa_fbo && s_fb_samples >= 2) ? s_msaa_fbo : s_scene_fbo;
    p_glBindFramebuffer(GL_FRAMEBUFFER, target_fbo);
    if (target_fbo == s_msaa_fbo) {
        glEnable(GL_MULTISAMPLE);
    } else {
        glDisable(GL_MULTISAMPLE);
    }
    glClearColor(clear_r, clear_g, clear_b, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    s_scene_active = 1;
}

int bw_gfx_is_scene_fbo_active(void) {
    return s_scene_active;
}

void bw_gfx_bind_default_fbo(void) {
    s_scene_active = 0;
    if (s_fbo_caps && p_glBindFramebuffer) {
        p_glBindFramebuffer(GL_FRAMEBUFFER, 0);
    }
    glDisable(GL_MULTISAMPLE);
}

int bw_gfx_wants_lights(void) {
    return (s_scene_active && s_frame_lights) ? 1 : 0;
}

void bw_gfx_add_light(float u, float v, float radius, float r, float g, float b, float intensity) {
    if (!s_scene_active || !s_frame_lights) return;
    if (u < -0.15f || u > 1.15f || v < -0.15f || v > 1.15f) return;
    if (radius < 0.04f) radius = 0.04f;
    if (radius > 0.32f) radius = 0.32f;
    if (intensity > 1.35f) intensity = 1.35f;

    /* Coalesce nearby lights so multi-poly explosions stay 1 smooth glow */
    for (int i = 0; i < s_light_count; i++) {
        float dx = s_light_pos_rad[i * 4 + 0] - u;
        float dy = s_light_pos_rad[i * 4 + 1] - v;
        if (dx * dx + dy * dy < 0.0036f) { /* ~0.06 UV radius */
            s_light_pos_rad[i * 4 + 0] = (s_light_pos_rad[i * 4 + 0] + u) * 0.5f;
            s_light_pos_rad[i * 4 + 1] = (s_light_pos_rad[i * 4 + 1] + v) * 0.5f;
            if (radius > s_light_pos_rad[i * 4 + 2]) s_light_pos_rad[i * 4 + 2] = radius;
            float ni = s_light_col_int[i * 4 + 3] + intensity * 0.25f;
            if (ni > 1.45f) ni = 1.45f;
            s_light_col_int[i * 4 + 3] = ni;
            s_light_col_int[i * 4 + 0] = (s_light_col_int[i * 4 + 0] + r) * 0.5f;
            s_light_col_int[i * 4 + 1] = (s_light_col_int[i * 4 + 1] + g) * 0.5f;
            s_light_col_int[i * 4 + 2] = (s_light_col_int[i * 4 + 2] + b) * 0.5f;
            return;
        }
    }
    if (s_light_count >= BW_GFX_MAX_LIGHTS) return;
    int idx = s_light_count++;
    s_light_pos_rad[idx * 4 + 0] = u;
    s_light_pos_rad[idx * 4 + 1] = v;
    s_light_pos_rad[idx * 4 + 2] = radius;
    s_light_pos_rad[idx * 4 + 3] = 0.0f;
    s_light_col_int[idx * 4 + 0] = r;
    s_light_col_int[idx * 4 + 1] = g;
    s_light_col_int[idx * 4 + 2] = b;
    s_light_col_int[idx * 4 + 3] = intensity;
}

void bw_gfx_composite_scene(void) {
    if (!s_scene_active || !s_fbo_caps) return;
    s_scene_active = 0;

    /* Fast path: MSAA-only (no Bloom, no Dynamic Lights) -> direct blit to FBO 0! */
    int use_shader = ((s_frame_bloom > 0 && s_prog_blur && s_prog_comp) ||
                      (s_frame_lights && s_light_count > 0 && s_prog_comp)) ? 1 : 0;

    if (!use_shader) {
        GLuint src_fbo = (s_msaa_fbo && s_fb_samples >= 2) ? s_msaa_fbo : s_scene_fbo;
        p_glBindFramebuffer(GL_READ_FRAMEBUFFER, src_fbo);
        p_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
        p_glBlitFramebuffer(0, 0, s_fb_w, s_fb_h, 0, 0, s_fb_w, s_fb_h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        p_glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glDisable(GL_MULTISAMPLE);
        return;
    }

    /* Resolve MSAA -> single-sample s_scene_fbo first */
    if (s_msaa_fbo && s_fb_samples >= 2) {
        p_glBindFramebuffer(GL_READ_FRAMEBUFFER, s_msaa_fbo);
        p_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, s_scene_fbo);
        p_glBlitFramebuffer(0, 0, s_fb_w, s_fb_h, 0, 0, s_fb_w, s_fb_h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    }

    /* Save full OpenGL state (including VBO/EBO/program/texture/viewport) */
    GLint prev_vp[4] = { 0 };
    GLint prev_prog = 0, prev_active_tex = GL_TEXTURE0, prev_tex0 = 0, prev_tex1 = 0;
    GLint prev_vbo = 0, prev_ebo = 0;
    GLboolean prev_blend = glIsEnabled(GL_BLEND);
    GLboolean prev_depth = glIsEnabled(GL_DEPTH_TEST);
    GLboolean prev_alpha = glIsEnabled(GL_ALPHA_TEST);
    GLboolean prev_cull  = glIsEnabled(GL_CULL_FACE);
    GLboolean prev_tex2d = glIsEnabled(GL_TEXTURE_2D);

    glGetIntegerv(GL_VIEWPORT, prev_vp);
    glGetIntegerv(GL_CURRENT_PROGRAM, &prev_prog);
    glGetIntegerv(GL_ACTIVE_TEXTURE, &prev_active_tex);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &prev_vbo);
    glGetIntegerv(GL_ELEMENT_ARRAY_BUFFER_BINDING, &prev_ebo);
    p_glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &prev_tex0);
    p_glActiveTexture(GL_TEXTURE1);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &prev_tex1);

    glDisable(GL_MULTISAMPLE);
    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_ALPHA_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_TEXTURE_2D);

    /* 1. Optional 2-pass half-res separable Gaussian Emissive Bloom */
    float bloom_strength = 0.0f;
    if (s_frame_bloom > 0 && s_prog_blur && s_bloom_fbo[0] && s_bloom_fbo[1]) {
        float thresh = (s_frame_bloom == 2) ? 0.68f : 0.78f;
        bloom_strength = (s_frame_bloom == 2) ? 0.76f : 0.42f;

        glViewport(0, 0, s_bloom_w, s_bloom_h);
        p_glUseProgram(s_prog_blur);
        p_glActiveTexture(GL_TEXTURE0);
        p_glUniform1i(u_blur_tex, 0);

        /* Pass 1: Extract bright emissives + Horizontal Gaussian blur */
        p_glBindFramebuffer(GL_FRAMEBUFFER, s_bloom_fbo[0]);
        glBindTexture(GL_TEXTURE_2D, s_scene_tex);
        p_glUniform2f(u_blur_dir, 1.0f / (float)s_bloom_w, 0.0f);
        p_glUniform1f(u_blur_thresh, thresh);
        draw_fsq();

        /* Pass 2: Vertical Gaussian blur */
        p_glBindFramebuffer(GL_FRAMEBUFFER, s_bloom_fbo[1]);
        glBindTexture(GL_TEXTURE_2D, s_bloom_tex[0]);
        p_glUniform2f(u_blur_dir, 0.0f, 1.0f / (float)s_bloom_h);
        p_glUniform1f(u_blur_thresh, 0.0f);
        draw_fsq();
    }

    /* 2. Final Composite onto default backbuffer (FBO 0) */
    p_glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, s_fb_w, s_fb_h);
    p_glUseProgram(s_prog_comp);

    p_glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, s_scene_tex);
    p_glUniform1i(u_comp_scene, 0);

    p_glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, s_bloom_tex[1] ? s_bloom_tex[1] : s_scene_tex);
    p_glUniform1i(u_comp_bloom, 1);

    p_glUniform1f(u_comp_bloom_str, bloom_strength);
    p_glUniform1f(u_comp_aspect, (s_fb_h > 0) ? ((float)s_fb_w / (float)s_fb_h) : 1.3333f);
    p_glUniform1i(u_comp_light_cnt, s_frame_lights ? s_light_count : 0);
    if (s_frame_lights && s_light_count > 0) {
        p_glUniform4fv(u_comp_light_pos, s_light_count, s_light_pos_rad);
        p_glUniform4fv(u_comp_light_col, s_light_count, s_light_col_int);
    }
    draw_fsq();

    /* Restore full OpenGL state */
    p_glUseProgram((GLuint)prev_prog);
    p_glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, (GLuint)prev_tex1);
    p_glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, (GLuint)prev_tex0);
    p_glActiveTexture((GLenum)prev_active_tex);
    glViewport(prev_vp[0], prev_vp[1], prev_vp[2], prev_vp[3]);
    if (prev_blend) glEnable(GL_BLEND);      else glDisable(GL_BLEND);
    if (prev_depth) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST);
    if (prev_alpha) glEnable(GL_ALPHA_TEST); else glDisable(GL_ALPHA_TEST);
    if (prev_cull)  glEnable(GL_CULL_FACE);  else glDisable(GL_CULL_FACE);
    if (prev_tex2d) glEnable(GL_TEXTURE_2D); else glDisable(GL_TEXTURE_2D);
    (void)prev_vbo;
    (void)prev_ebo;
}
