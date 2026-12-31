/*
 * Custom Audio / Voiceover Override Engine & Stock SFX Dumper (Phase 2)
 *   - Decodes .wav (pure C99 PCM) and .ogg (public-domain stb_vorbis.c)
 *   - Hooks BW.EXE MRSNDPlaySound (VA 0x00487420, Raw 0x086820) via 8-byte trampoline
 *   - Supports direct hex IDs (audio/sfx_XXXX.{wav,ogg}) & voices.ini friendly aliases
 *   - Exports loaded stock DirectSound VAB buffers to mods/_dumped_sfx/sfx_XXXX.wav
 */
#include "mods/bw_mod_audio.h"
#include "mods/bw_mod_manager.h"
#include "core/bw_mp_core.h"
#include <windows.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wall"
#pragma GCC diagnostic ignored "-Wextra"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wmaybe-uninitialized"
#endif
#define STB_VORBIS_NO_PUSHDATA_API
#include "vendor/stb_vorbis.c"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

/* Shared OpenAL handle from cdda_openal.c */
extern HMODULE bw_cdda_ensure_openal_mod(void);

typedef void (__cdecl *alGenSourcesFn_m)(int, unsigned int*);
typedef void (__cdecl *alDeleteSourcesFn_m)(int, const unsigned int*);
typedef void (__cdecl *alGenBuffersFn_m)(int, unsigned int*);
typedef void (__cdecl *alDeleteBuffersFn_m)(int, const unsigned int*);
typedef void (__cdecl *alBufferDataFn_m)(unsigned int, int, const void*, int, int);
typedef void (__cdecl *alSourceiFn_m)(unsigned int, int, int);
typedef void (__cdecl *alSourcefFn_m)(unsigned int, int, float);
typedef void (__cdecl *alSourcePlayFn_m)(unsigned int);
typedef void (__cdecl *alSourceStopFn_m)(unsigned int);

#define AL_MOD_MONO16   0x1101
#define AL_MOD_STEREO16 0x1103
#define AL_MOD_BUFFER   0x1009
#define AL_MOD_GAIN     0x100A
#define AL_MOD_LOOPING  0x1007

#define BW_SFX_POOL_SIZE  8
#define BW_SFX_CACHE_SIZE 64
#define BW_VOICE_ALIAS_MAX 256

typedef struct {
    uint16_t sfx_id;
    char     filename[128];
} VoiceAlias;

typedef struct {
    int          used;
    uint16_t     sfx_id;
    unsigned int al_buf;
} SfxCacheEntry;

static alGenSourcesFn_m    p_alGenSources_m;
static alDeleteSourcesFn_m p_alDeleteSources_m;
static alGenBuffersFn_m    p_alGenBuffers_m;
static alDeleteBuffersFn_m p_alDeleteBuffers_m;
static alBufferDataFn_m    p_alBufferData_m;
static alSourceiFn_m       p_alSourcei_m;
static alSourcefFn_m       p_alSourcef_m;
static alSourcePlayFn_m    p_alSourcePlay_m;
static alSourceStopFn_m    p_alSourceStop_m;

static int           s_oal_ready = 0;
static unsigned int  s_sfx_sources[BW_SFX_POOL_SIZE];
static int           s_sfx_next_src = 0;
static SfxCacheEntry s_sfx_cache[BW_SFX_CACHE_SIZE];
static int           s_sfx_cache_next = 0;

static VoiceAlias    s_aliases[BW_VOICE_ALIAS_MAX];
static int           s_alias_count = 0;
static int           s_alias_pack_idx = -1;

static uint8_t       s_logged_bits[65536 / 8];

#ifdef _MSC_VER
static int __declspec(naked) __declspec(noinline) orig_MRSNDPlaySound_tramp(
    uint32_t sfx_id, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4) {
    __asm {
        sub esp, 4
        mov eax, dword ptr ds:[0x004c4988]
        push 0x00487428
        ret
    }
}
#else
static int __attribute__((naked, noinline)) orig_MRSNDPlaySound_tramp(
    uint32_t sfx_id, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4) {
    (void)sfx_id; (void)a1; (void)a2; (void)a3; (void)a4;
    __asm__ volatile(
        "subl $4, %%esp\n\t"
        "movl 0x004c4988, %%eax\n\t"
        "pushl $0x00487428\n\t"
        "ret\n\t"
        ::: "memory"
    );
}
#endif

static uint16_t rd16(const uint8_t* p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t rd32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int decode_wav_file(const char* path, int16_t** out_pcm,
                           size_t* out_frames, int* out_channels, int* out_rate) {
    FILE* f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    long fsz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (fsz < 44 || fsz > 64 * 1024 * 1024) { fclose(f); return 0; }

    uint8_t* buf = (uint8_t*)malloc((size_t)fsz);
    if (!buf) { fclose(f); return 0; }
    if (fread(buf, 1, (size_t)fsz, f) != (size_t)fsz) { free(buf); fclose(f); return 0; }
    fclose(f);

    if (memcmp(buf, "RIFF", 4) != 0 || memcmp(buf + 8, "WAVE", 4) != 0) {
        free(buf);
        return 0;
    }

    int fmt_ok = 0, audio_fmt = 0, ch = 0, rate = 0, bps = 0;
    const uint8_t* data_ptr = NULL;
    uint32_t data_sz = 0;

    size_t pos = 12;
    while (pos + 8 <= (size_t)fsz) {
        const uint8_t* cid = buf + pos;
        uint32_t csz = rd32(buf + pos + 4);
        pos += 8;
        if (pos + csz > (size_t)fsz) break;
        if (memcmp(cid, "fmt ", 4) == 0 && csz >= 16) {
            audio_fmt = rd16(buf + pos + 0);
            ch        = rd16(buf + pos + 2);
            rate      = (int)rd32(buf + pos + 4);
            bps       = rd16(buf + pos + 14);
            fmt_ok    = 1;
        } else if (memcmp(cid, "data", 4) == 0) {
            data_ptr = buf + pos;
            data_sz  = csz;
        }
        pos += csz + (csz & 1u);
    }

    if (!fmt_ok || !data_ptr || data_sz == 0 || audio_fmt != 1 ||
        (ch != 1 && ch != 2) || (bps != 8 && bps != 16) || rate < 4000 || rate > 192000) {
        free(buf);
        return 0;
    }

    size_t total_samples = (bps == 16) ? (data_sz / 2u) : data_sz;
    int16_t* pcm = (int16_t*)malloc(total_samples * sizeof(int16_t));
    if (!pcm) { free(buf); return 0; }

    if (bps == 16) {
        memcpy(pcm, data_ptr, total_samples * sizeof(int16_t));
    } else {
        for (size_t i = 0; i < total_samples; i++) {
            pcm[i] = (int16_t)(((int)data_ptr[i] - 128) << 8);
        }
    }

    free(buf);
    *out_pcm      = pcm;
    *out_frames   = total_samples / (size_t)ch;
    *out_channels = ch;
    *out_rate     = rate;
    return 1;
}

int bw_mod_audio_decode_file(const char* path, int16_t** out_pcm,
                             size_t* out_frames, int* out_channels, int* out_rate) {
    if (!path || !path[0] || !out_pcm || !out_frames || !out_channels || !out_rate) return 0;
    size_t len = strlen(path);
    if (len >= 4 && _stricmp(path + len - 4, ".wav") == 0) {
        return decode_wav_file(path, out_pcm, out_frames, out_channels, out_rate);
    }
    if (len >= 4 && _stricmp(path + len - 4, ".ogg") == 0) {
        int ch = 0, rate = 0;
        short* decoded = NULL;
        int frames = stb_vorbis_decode_filename(path, &ch, &rate, &decoded);
        if (frames > 0 && decoded && (ch == 1 || ch == 2)) {
            *out_pcm      = (int16_t*)decoded;
            *out_frames   = (size_t)frames;
            *out_channels = ch;
            *out_rate     = rate;
            return 1;
        }
        if (decoded) free(decoded);
        return 0;
    }
    return 0;
}

static int ensure_sfx_openal(void) {
    if (s_oal_ready) return 1;
    HMODULE mod = bw_cdda_ensure_openal_mod();
    if (!mod) return 0;
    p_alGenSources_m    = (alGenSourcesFn_m)GetProcAddress(mod, "alGenSources");
    p_alDeleteSources_m = (alDeleteSourcesFn_m)GetProcAddress(mod, "alDeleteSources");
    p_alGenBuffers_m    = (alGenBuffersFn_m)GetProcAddress(mod, "alGenBuffers");
    p_alDeleteBuffers_m = (alDeleteBuffersFn_m)GetProcAddress(mod, "alDeleteBuffers");
    p_alBufferData_m    = (alBufferDataFn_m)GetProcAddress(mod, "alBufferData");
    p_alSourcei_m       = (alSourceiFn_m)GetProcAddress(mod, "alSourcei");
    p_alSourcef_m       = (alSourcefFn_m)GetProcAddress(mod, "alSourcef");
    p_alSourcePlay_m    = (alSourcePlayFn_m)GetProcAddress(mod, "alSourcePlay");
    p_alSourceStop_m    = (alSourceStopFn_m)GetProcAddress(mod, "alSourceStop");
    if (!p_alGenSources_m || !p_alGenBuffers_m || !p_alBufferData_m || !p_alSourcePlay_m) return 0;

    p_alGenSources_m(BW_SFX_POOL_SIZE, s_sfx_sources);
    s_oal_ready = 1;
    return 1;
}

static void clear_sfx_cache(void) {
    if (s_oal_ready && p_alSourceStop_m && p_alSourcei_m && p_alDeleteBuffers_m) {
        for (int i = 0; i < BW_SFX_POOL_SIZE; i++) {
            p_alSourceStop_m(s_sfx_sources[i]);
            p_alSourcei_m(s_sfx_sources[i], AL_MOD_BUFFER, 0);
        }
        for (int i = 0; i < BW_SFX_CACHE_SIZE; i++) {
            if (s_sfx_cache[i].used && s_sfx_cache[i].al_buf) {
                p_alDeleteBuffers_m(1, &s_sfx_cache[i].al_buf);
            }
        }
    }
    memset(s_sfx_cache, 0, sizeof(s_sfx_cache));
    s_sfx_cache_next = 0;
}

static void load_voices_ini_if_needed(void) {
    int cur_pack = bw_mods_get_active_index();
    if (cur_pack == s_alias_pack_idx) return;
    s_alias_pack_idx = cur_pack;
    s_alias_count = 0;
    clear_sfx_cache();

    char ini_path[600];
    if (!bw_mods_resolve_file("audio", "voices.ini", ini_path, sizeof(ini_path))) return;
    FILE* f = fopen(ini_path, "r");
    if (!f) return;
    char line[256];
    while (fgets(line, sizeof(line), f) && s_alias_count < BW_VOICE_ALIAS_MAX) {
        char* p = line;
        while (*p && isspace((unsigned char)*p)) p++;
        if (*p == '\0' || *p == '#' || *p == ';' || *p == '[') continue;
        char* eq = strchr(p, '=');
        if (!eq) continue;
        *eq = '\0';
        char* val = eq + 1;
        while (*val && isspace((unsigned char)*val)) val++;
        size_t vl = strlen(val);
        while (vl > 0 && isspace((unsigned char)val[vl - 1])) val[--vl] = '\0';
        if (!val[0]) continue;
        unsigned long id = strtoul(p, NULL, 16);
        s_aliases[s_alias_count].sfx_id = (uint16_t)(id & 0xFFFFu);
        snprintf(s_aliases[s_alias_count].filename, sizeof(s_aliases[s_alias_count].filename), "%s", val);
        s_alias_count++;
    }
    fclose(f);
    BwCore_Log("[Mods-Audio] Loaded %d voice alias(es) from %s\n", s_alias_count, ini_path);
}

void bw_mod_audio_reload_pack(void) {
    s_alias_pack_idx = -1;
    load_voices_ini_if_needed();
}

static int resolve_sfx_override(uint16_t sfx_id, char* out_path, size_t out_sz) {
    load_voices_ini_if_needed();
    for (int i = 0; i < s_alias_count; i++) {
        if (s_aliases[i].sfx_id == sfx_id) {
            if (bw_mods_resolve_file("audio", s_aliases[i].filename, out_path, out_sz)) return 1;
        }
    }
    char fname[64];
    snprintf(fname, sizeof(fname), "sfx_%04x.wav", (unsigned)sfx_id);
    if (bw_mods_resolve_file("audio", fname, out_path, out_sz)) return 1;
    snprintf(fname, sizeof(fname), "sfx_%04x.ogg", (unsigned)sfx_id);
    if (bw_mods_resolve_file("audio", fname, out_path, out_sz)) return 1;
    return 0;
}

static int play_custom_sfx(uint16_t sfx_id) {
    const BwRuntimeConfig* cfg = BwCore_GetConfig();
    if (!cfg || !cfg->mod_audio_enabled || bw_mods_get_active_index() <= 0) return 0;

    load_voices_ini_if_needed();
    unsigned int al_buf = 0;
    for (int i = 0; i < BW_SFX_CACHE_SIZE; i++) {
        if (s_sfx_cache[i].used && s_sfx_cache[i].sfx_id == sfx_id) {
            al_buf = s_sfx_cache[i].al_buf;
            break;
        }
    }

    if (!al_buf) {
        char path[600];
        if (!resolve_sfx_override(sfx_id, path, sizeof(path))) return 0;
        if (!ensure_sfx_openal()) return 0;

        int16_t* pcm = NULL;
        size_t frames = 0;
        int ch = 0, rate = 0;
        if (!bw_mod_audio_decode_file(path, &pcm, &frames, &ch, &rate) || !pcm || frames == 0) {
            return 0;
        }

        int slot = s_sfx_cache_next;
        s_sfx_cache_next = (s_sfx_cache_next + 1) % BW_SFX_CACHE_SIZE;
        if (s_sfx_cache[slot].used && s_sfx_cache[slot].al_buf) {
            for (int i = 0; i < BW_SFX_POOL_SIZE; i++) {
                p_alSourceStop_m(s_sfx_sources[i]);
                p_alSourcei_m(s_sfx_sources[i], AL_MOD_BUFFER, 0);
            }
            p_alDeleteBuffers_m(1, &s_sfx_cache[slot].al_buf);
        }
        p_alGenBuffers_m(1, &al_buf);
        p_alBufferData_m(al_buf, (ch == 2) ? AL_MOD_STEREO16 : AL_MOD_MONO16,
                         pcm, (int)(frames * (size_t)ch * sizeof(int16_t)), rate);
        free(pcm);

        s_sfx_cache[slot].used   = 1;
        s_sfx_cache[slot].sfx_id = sfx_id;
        s_sfx_cache[slot].al_buf = al_buf;
        BwCore_Log("[Mods-Audio] Loaded SFX override 0x%04X <- %s (%d Hz, %dch)\n",
                   (unsigned)sfx_id, path, rate, ch);
    }

    unsigned int src = s_sfx_sources[s_sfx_next_src];
    s_sfx_next_src = (s_sfx_next_src + 1) % BW_SFX_POOL_SIZE;
    float gain = (float)cfg->sfx_volume / 100.0f;
    {
        const char* ta = getenv("BW_TEST_AUDIO");
        if (cfg->cli_verify_frames > 0 && !(ta && strcmp(ta, "1") == 0)) {
            gain = 0.0f;
        }
    }
    if (gain < 0.0f) gain = 0.0f;
    if (gain > 1.0f) gain = 1.0f;

    p_alSourceStop_m(src);
    p_alSourcei_m(src, AL_MOD_BUFFER, (int)al_buf);
    p_alSourcei_m(src, AL_MOD_LOOPING, 0);
    p_alSourcef_m(src, AL_MOD_GAIN, gain);
    p_alSourcePlay_m(src);
    return 1;
}

static void log_triggered_sfx(uint16_t sfx_id) {
    if (s_logged_bits[sfx_id >> 3] & (1u << (sfx_id & 7u))) return;
    s_logged_bits[sfx_id >> 3] |= (uint8_t)(1u << (sfx_id & 7u));

    char dir[600], logp[640];
    CreateDirectoryA(bw_mods_get_root(), NULL);
    snprintf(dir, sizeof(dir), "%s\\_dumped_sfx", bw_mods_get_root());
    CreateDirectoryA(dir, NULL);
    snprintf(logp, sizeof(logp), "%s\\triggered_sfx.txt", dir);
    FILE* f = fopen(logp, "a");
    if (f) {
        fprintf(f, "0x%04X\n", (unsigned)sfx_id);
        fclose(f);
    }
}

static int __cdecl hook_MRSNDPlaySound(uint32_t sfx_id, uint32_t a1, uint32_t a2,
                                       uint32_t a3, uint32_t a4) {
    uint16_t id = (uint16_t)(sfx_id & 0xFFFFu);
    const BwRuntimeConfig* cfg = BwCore_GetConfig();
    if (cfg && cfg->mod_log_sfx) {
        log_triggered_sfx(id);
    }
    if (play_custom_sfx(id)) {
        return 1;
    }
    return orig_MRSNDPlaySound_tramp(sfx_id, a1, a2, a3, a4);
}

void bw_mod_audio_install_hooks(void) {
    /* MRSNDPlaySound at VA 0x00487420 (Raw 0x086820):
     *   83 ec 04           sub esp, 4
     *   a1 88 49 4c 00     mov eax, ds:0x004c4988 */
    static const uint8_t k_exp[8] = { 0x83, 0xEC, 0x04, 0xA1, 0x88, 0x49, 0x4C, 0x00 };
    const uintptr_t va = 0x00487420u;
    if (memcmp((const void*)va, k_exp, sizeof(k_exp)) != 0) {
        BwCore_Log("[Mods-Audio] MRSNDPlaySound prologue mismatch at 0x00487420 – hook skipped.\n");
        return;
    }

    bw_patch_verified_jmp(va, k_exp, 8, (void*)hook_MRSNDPlaySound);
    BwCore_Log("[Mods-Audio] Hooked MRSNDPlaySound (0x00487420) for custom audio/voiceovers.\n");
}

/* Minimal COM vtable structs for IDirectSoundBuffer (no dsound.lib import needed) */
typedef struct {
    DWORD dwSize;
    DWORD dwFlags;
    DWORD dwBufferBytes;
    DWORD dwUnlockTransferRate;
    DWORD dwPlayCpuOverhead;
} BW_DSBCAPS;

typedef HRESULT (WINAPI *DsbGetCapsFn)(void*, BW_DSBCAPS*);
typedef HRESULT (WINAPI *DsbGetFormatFn)(void*, WAVEFORMATEX*, DWORD, DWORD*);
typedef HRESULT (WINAPI *DsbLockFn)(void*, DWORD, DWORD, void**, DWORD*, void**, DWORD*, DWORD);
typedef HRESULT (WINAPI *DsbUnlockFn)(void*, void*, DWORD, void*, DWORD);

static void write_u16_f(FILE* f, uint16_t v) { uint8_t b[2] = { (uint8_t)v, (uint8_t)(v >> 8) }; fwrite(b, 1, 2, f); }
static void write_u32_f(FILE* f, uint32_t v) {
    uint8_t b[4] = { (uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24) };
    fwrite(b, 1, 4, f);
}

int bw_mod_audio_dump_stock_sfx(void) {
    const uint8_t* base = *(const uint8_t* const*)0x00513ac8u;
    uint32_t count      = *(const uint32_t*)0x00513b44u;
    if (!base || count == 0 || count > 4096u) {
        BwCore_Log("[Mods-Audio] Stock SFX table not yet loaded (base=%p count=%u).\n", (const void*)base, (unsigned)count);
        return 0;
    }

    CreateDirectoryA(bw_mods_get_root(), NULL);
    char dir[600];
    snprintf(dir, sizeof(dir), "%s\\_dumped_sfx", bw_mods_get_root());
    CreateDirectoryA(dir, NULL);

    int exported = 0;
    for (uint32_t i = 0; i < count; i++) {
        void* dsb = *(void* const*)(base + i * 0x20u + 0x18u);
        if (!dsb) continue;
        void** vtbl = *(void***)dsb;
        if (!vtbl) continue;

        DsbGetCapsFn   fn_caps   = (DsbGetCapsFn)vtbl[3];
        DsbGetFormatFn fn_fmt    = (DsbGetFormatFn)vtbl[5];
        DsbLockFn      fn_lock   = (DsbLockFn)vtbl[11];
        DsbUnlockFn    fn_unlock = (DsbUnlockFn)vtbl[19];

        BW_DSBCAPS caps;
        memset(&caps, 0, sizeof(caps));
        caps.dwSize = sizeof(caps);
        if (FAILED(fn_caps(dsb, &caps)) || caps.dwBufferBytes == 0 || caps.dwBufferBytes > 16u * 1024u * 1024u) {
            continue;
        }

        WAVEFORMATEX wfx;
        memset(&wfx, 0, sizeof(wfx));
        DWORD written = 0;
        if (FAILED(fn_fmt(dsb, &wfx, sizeof(wfx), &written))) continue;

        void *p1 = NULL, *p2 = NULL;
        DWORD n1 = 0, n2 = 0;
        if (FAILED(fn_lock(dsb, 0, caps.dwBufferBytes, &p1, &n1, &p2, &n2, 0))) continue;

        char outp[640];
        snprintf(outp, sizeof(outp), "%s\\sfx_%04x.wav", dir, (unsigned)i);
        FILE* f = fopen(outp, "wb");
        if (f) {
            uint32_t data_bytes = n1 + n2;
            fwrite("RIFF", 1, 4, f);
            write_u32_f(f, 36u + data_bytes);
            fwrite("WAVEfmt ", 1, 8, f);
            write_u32_f(f, 16u);
            write_u16_f(f, wfx.wFormatTag ? wfx.wFormatTag : 1u);
            write_u16_f(f, wfx.nChannels ? wfx.nChannels : 1u);
            write_u32_f(f, wfx.nSamplesPerSec ? wfx.nSamplesPerSec : 22050u);
            write_u32_f(f, wfx.nAvgBytesPerSec);
            write_u16_f(f, wfx.nBlockAlign);
            write_u16_f(f, wfx.wBitsPerSample ? wfx.wBitsPerSample : 16u);
            fwrite("data", 1, 4, f);
            write_u32_f(f, data_bytes);
            if (p1 && n1 > 0) fwrite(p1, 1, n1, f);
            if (p2 && n2 > 0) fwrite(p2, 1, n2, f);
            fclose(f);
            exported++;
        }
        fn_unlock(dsb, p1, n1, p2, n2);
    }

    BwCore_Log("[Mods-Audio] Exported %d stock SFX/Voice .wav files to %s\n", exported, dir);
    return exported;
}

void bw_mod_audio_shutdown(void) {
    clear_sfx_cache();
    if (s_oal_ready && p_alDeleteSources_m) {
        p_alDeleteSources_m(BW_SFX_POOL_SIZE, s_sfx_sources);
        memset(s_sfx_sources, 0, sizeof(s_sfx_sources));
    }
    s_oal_ready = 0;
}
