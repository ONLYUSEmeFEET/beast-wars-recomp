/*
 * OpenAL-soft CD-DA Redbook Audio Shim (Phase 2A)
 * Hooks WINMM.dll!mciSendCommandA (IAT 0x00526628, __stdcall) in BW.EXE.
 * Dynamically loads OpenAL32.dll (staged from soft_oal.dll) outside DllMain.
 * Streams Tracks 02..12 from BW.CUE / BW.BIN when present; returns silent
 * success (0) when no CD-DA source is configured or --mute-bgm is active.
 */
#include "core/bw_mp_core.h"
#include "ps1/ps1_disc.h"
#include "ps1/ps1_xa_audio.h"
#include "mods/bw_mod_manager.h"
#include "mods/bw_mod_audio.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

/* Minimal MCI constants so we do not pull in winmm.dll static imports */
#define BW_MCI_OPEN       0x0803u
#define BW_MCI_CLOSE      0x0804u
#define BW_MCI_PLAY       0x0806u
#define BW_MCI_STOP       0x0808u
#define BW_MCI_PAUSE      0x0809u
#define BW_MCI_SET        0x080Du
#define BW_MCI_STATUS     0x0814u
#define BW_MCI_FROM       0x00000004u
#define BW_MCI_TO         0x00000008u
#define BW_MCI_STATUS_ITEM 0x00000100u
#define BW_MCI_STATUS_LENGTH 0x00000001u
#define BW_MCI_STATUS_POSITION 0x00000002u
#define BW_MCI_STATUS_NUMBER_OF_TRACKS 0x00000003u
#define BW_MCI_STATUS_MODE 0x00000004u
#define BW_MCI_STATUS_READY 0x00000007u
#define BW_MCI_MODE_STOP   525u
#define BW_MCI_MODE_PLAY   526u

typedef struct { DWORD_PTR dwCallback; UINT wDeviceID; } BW_MCI_OPEN_PARMS;
typedef struct { DWORD_PTR dwCallback; DWORD dwFrom; DWORD dwTo; } BW_MCI_PLAY_PARMS;
typedef struct { DWORD_PTR dwCallback; DWORD_PTR dwReturn; DWORD dwItem; DWORD dwTrack; } BW_MCI_STATUS_PARMS;

/* Dynamic OpenAL-soft function pointers (zero static OpenAL32.dll import) */
typedef void* (__cdecl *alcOpenDeviceFn)(const char*);
typedef void* (__cdecl *alcCreateContextFn)(void*, const int*);
typedef int   (__cdecl *alcMakeContextCurrentFn)(void*);
typedef void  (__cdecl *alcDestroyContextFn)(void*);
typedef int   (__cdecl *alcCloseDeviceFn)(void*);
typedef void  (__cdecl *alGenSourcesFn)(int, unsigned int*);
typedef void  (__cdecl *alDeleteSourcesFn)(int, const unsigned int*);
typedef void  (__cdecl *alGenBuffersFn)(int, unsigned int*);
typedef void  (__cdecl *alDeleteBuffersFn)(int, const unsigned int*);
typedef void  (__cdecl *alBufferDataFn)(unsigned int, int, const void*, int, int);
typedef void  (__cdecl *alSourceiFn)(unsigned int, int, int);
typedef void  (__cdecl *alSourcefFn)(unsigned int, int, float);
typedef void  (__cdecl *alSourcePlayFn)(unsigned int);
typedef void  (__cdecl *alSourceStopFn)(unsigned int);

#define AL_FORMAT_MONO16   0x1101
#define AL_FORMAT_STEREO16 0x1103
#define AL_BUFFER          0x1009
#define AL_GAIN            0x100A
#define AL_LOOPING         0x1007

static HMODULE s_oal_mod = NULL;
static void*   s_al_dev = NULL;
static void*   s_al_ctx = NULL;
static unsigned int s_al_src = 0;
static unsigned int s_al_buf = 0;

static alcOpenDeviceFn         p_alcOpenDevice;
static alcCreateContextFn      p_alcCreateContext;
static alcMakeContextCurrentFn p_alcMakeContextCurrent;
static alcDestroyContextFn     p_alcDestroyContext;
static alcCloseDeviceFn        p_alcCloseDevice;
static alGenSourcesFn          p_alGenSources;
static alDeleteSourcesFn       p_alDeleteSources;
static alGenBuffersFn          p_alGenBuffers;
static alDeleteBuffersFn       p_alDeleteBuffers;
static alBufferDataFn          p_alBufferData;
static alSourceiFn             p_alSourcei;
static alSourcefFn             p_alSourcef;
static alSourcePlayFn          p_alSourcePlay;
static alSourceStopFn          p_alSourceStop;

typedef struct {
    int valid;
    uint32_t start_lba;
    uint32_t end_lba;
    uint64_t start_off;
    uint32_t sec_sz;
} CddaTrack;

static CddaTrack s_tracks[32];
static int       s_num_tracks = 12;
static char      s_bin_path[600] = "";
static int       s_cue_loaded = 0;
static int       s_playing = 0;
static int       s_current_track = 0;
static int       s_loaded_buf_track = 0;
static int       s_loaded_buf_source = -1;
static int       s_bgm_volume = -1;
static int       s_oal_attempted = 0;
static BwPs1Disc s_ps1_disc;
static int       s_ps1_probed = 0;

static void probe_ps1_disc_once(void) {
    if (s_ps1_probed) return;
    s_ps1_probed = 1;
    const BwRuntimeConfig* cfg = BwCore_GetConfig();
    if (!cfg) return;
    if (bw_ps1_disc_auto_open(&s_ps1_disc, cfg->ps1_disc, cfg->game_dir)) {
        BwCore_Log("[PS1] Mounted PS1 disc: %s (%s, %d files)\n",
                   bw_ps1_region_name(s_ps1_disc.region), s_ps1_disc.bin_path, s_ps1_disc.file_count);
    }
}

const BwPs1Disc* bw_cdda_get_ps1_disc(void) {
    probe_ps1_disc_once();
    return s_ps1_disc.loaded ? &s_ps1_disc : NULL;
}

static int file_exists_a(const char* path) {
    if (!path || !path[0]) return 0;
    DWORD attr = GetFileAttributesA(path);
    return (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY)) ? 1 : 0;
}

static void parse_cue_once(void) {
    if (s_cue_loaded) return;
    s_cue_loaded = 1;
    const BwRuntimeConfig* cfg = BwCore_GetConfig();
    if (!cfg) return;
    if (s_bgm_volume < 0) s_bgm_volume = cfg->bgm_volume;

    char cue_path[600] = "";
    if (cfg->cdda_cue[0] && file_exists_a(cfg->cdda_cue)) {
        snprintf(cue_path, sizeof(cue_path), "%s", cfg->cdda_cue);
    } else if (cfg->game_dir[0]) {
        /* Probe %game_dir%\BW.cue, sibling ..\Beast_Wars_ISO\BW.cue, parent ..\BW.cue, and PS1 USA .cue */
        static const char* const k_rel_cands[] = {
            "BW.cue",
            "..\\Beast_Wars_ISO\\BW.cue",
            "..\\BW.cue",
            "..\\..\\psone discs\\Beast Wars - Transformers (USA)\\Beast Wars - Transformers (USA).cue"
        };
        for (int i = 0; i < (int)(sizeof(k_rel_cands) / sizeof(k_rel_cands[0])); i++) {
            char cand[600];
            snprintf(cand, sizeof(cand), "%s\\%s", cfg->game_dir, k_rel_cands[i]);
            if (file_exists_a(cand)) {
                snprintf(cue_path, sizeof(cue_path), "%s", cand);
                break;
            }
        }
    }
    if (!cue_path[0] && file_exists_a("BW.cue")) {
        snprintf(cue_path, sizeof(cue_path), "BW.cue");
    }
    if (!cue_path[0]) {
        BwCore_Log("[CD-DA] No BW.cue/.mds found (set cdda_cue in beastwars.ini to enable Redbook music).\n");
        return;
    }

    /* Check for Alcohol 120% .MDS track descriptor alongside .MDF */
    size_t clen = strlen(cue_path);
    if (clen >= 4 && _stricmp(cue_path + clen - 4, ".mds") == 0) {
        FILE* mf = fopen(cue_path, "rb");
        if (!mf) return;
        fseek(mf, 0, SEEK_END);
        long msz = ftell(mf);
        fseek(mf, 0, SEEK_SET);
        if (msz < 0x80 || msz > 1024 * 1024) { fclose(mf); return; }
        uint8_t* d = (uint8_t*)malloc((size_t)msz);
        if (!d) { fclose(mf); return; }
        if (fread(d, 1, (size_t)msz, mf) != (size_t)msz || memcmp(d, "MEDIA DESCRIPTOR", 16) != 0) {
            free(d); fclose(mf); return;
        }
        fclose(mf);

        /* Resolve sibling .mdf path */
        snprintf(s_bin_path, sizeof(s_bin_path), "%s", cue_path);
        memcpy(s_bin_path + clen - 4, ".mdf", 4);
        if (!file_exists_a(s_bin_path)) {
            s_bin_path[0] = '\0';
            free(d);
            return;
        }

        uint32_t sess_off = *(const uint32_t*)(d + 0x50);
        if (sess_off + 24u <= (uint32_t)msz) {
            uint8_t  nall = d[sess_off + 10];
            uint32_t boff = *(const uint32_t*)(d + sess_off + 20);
            int max_track = 0;
            for (uint32_t i = 0; i < nall; i++) {
                uint32_t o = boff + i * 80u;
                if (o + 48u > (uint32_t)msz) break;
                uint8_t  point   = d[o + 4];
                uint16_t sec_sz  = *(const uint16_t*)(d + o + 16);
                uint32_t slba    = *(const uint32_t*)(d + o + 36);
                uint64_t soff    = *(const uint64_t*)(d + o + 40);
                if (point >= 1 && point < 32 && (sec_sz == 2352u || sec_sz == 2448u)) {
                    s_tracks[point].valid     = 1;
                    s_tracks[point].start_lba = slba;
                    s_tracks[point].start_off = soff;
                    s_tracks[point].sec_sz    = sec_sz;
                    if ((int)point > max_track) max_track = (int)point;
                }
            }
            if (max_track >= 2) {
                s_num_tracks = max_track;
                WIN32_FILE_ATTRIBUTE_DATA fa;
                uint64_t fbytes = 0;
                if (GetFileAttributesExA(s_bin_path, GetFileExInfoStandard, &fa)) {
                    fbytes = ((uint64_t)fa.nFileSizeHigh << 32) | fa.nFileSizeLow;
                }
                for (int t = 1; t <= max_track; t++) {
                    if (!s_tracks[t].valid) continue;
                    if (t < max_track && s_tracks[t + 1].valid) {
                        s_tracks[t].end_lba = s_tracks[t + 1].start_lba;
                    } else if (fbytes > s_tracks[t].start_off && s_tracks[t].sec_sz > 0) {
                        s_tracks[t].end_lba = s_tracks[t].start_lba +
                            (uint32_t)((fbytes - s_tracks[t].start_off) / s_tracks[t].sec_sz);
                    }
                }
                BwCore_Log("[CD-DA] Loaded MDS (%d tracks, sec=%u) MDF=%s\n",
                           max_track, (unsigned)s_tracks[2].sec_sz, s_bin_path);
            }
        }
        free(d);
        return;
    }

    FILE* f = fopen(cue_path, "r");
    if (!f) return;

    /* Base directory of .cue */
    char base_dir[600];
    snprintf(base_dir, sizeof(base_dir), "%s", cue_path);
    char* slash = strrchr(base_dir, '\\');
    if (!slash) slash = strrchr(base_dir, '/');
    if (slash) *slash = '\0'; else base_dir[0] = '\0';

    char line[512];
    int cur_track = 0;
    int max_track = 0;
    while (fgets(line, sizeof(line), f)) {
        char* p = line;
        while (*p && isspace((unsigned char)*p)) p++;
        if (_strnicmp(p, "FILE ", 5) == 0) {
            char* q1 = strchr(p, '"');
            char* q2 = q1 ? strchr(q1 + 1, '"') : NULL;
            if (q1 && q2) {
                *q2 = '\0';
                if (base_dir[0]) snprintf(s_bin_path, sizeof(s_bin_path), "%s\\%s", base_dir, q1 + 1);
                else snprintf(s_bin_path, sizeof(s_bin_path), "%s", q1 + 1);
            }
        } else if (_strnicmp(p, "TRACK ", 6) == 0) {
            cur_track = atoi(p + 6);
            if (cur_track > max_track && cur_track < 32) max_track = cur_track;
        } else if (_strnicmp(p, "INDEX 01 ", 9) == 0 && cur_track >= 1 && cur_track < 32) {
            int m = 0, s = 0, fr = 0;
            if (sscanf(p + 9, "%d:%d:%d", &m, &s, &fr) == 3) {
                s_tracks[cur_track].valid = 1;
                s_tracks[cur_track].start_lba = (uint32_t)((m * 60 + s) * 75 + fr);
                s_tracks[cur_track].start_off = (uint64_t)s_tracks[cur_track].start_lba * 2352u;
                s_tracks[cur_track].sec_sz = 2352u;
            }
        }
    }
    fclose(f);

    if (max_track >= 2 && s_bin_path[0]) {
        s_num_tracks = max_track;
        WIN32_FILE_ATTRIBUTE_DATA fa;
        uint32_t total_sectors = 0;
        if (GetFileAttributesExA(s_bin_path, GetFileExInfoStandard, &fa)) {
            uint64_t bytes = ((uint64_t)fa.nFileSizeHigh << 32) | fa.nFileSizeLow;
            total_sectors = (uint32_t)(bytes / 2352u);
        }
        for (int t = 1; t <= max_track; t++) {
            if (!s_tracks[t].valid) continue;
            if (t < max_track && s_tracks[t + 1].valid) {
                s_tracks[t].end_lba = s_tracks[t + 1].start_lba;
            } else {
                s_tracks[t].end_lba = total_sectors;
            }
        }
        BwCore_Log("[CD-DA] Loaded CUE (%d tracks) BIN=%s\n", max_track, s_bin_path);
    }
}

static int ensure_openal(void) {
    if (s_al_ctx) return 1;
    if (s_oal_attempted) return 0;
    s_oal_attempted = 1;

    s_oal_mod = LoadLibraryA("OpenAL32.dll");
    if (!s_oal_mod) return 0;

    p_alcOpenDevice         = (alcOpenDeviceFn)GetProcAddress(s_oal_mod, "alcOpenDevice");
    p_alcCreateContext      = (alcCreateContextFn)GetProcAddress(s_oal_mod, "alcCreateContext");
    p_alcMakeContextCurrent = (alcMakeContextCurrentFn)GetProcAddress(s_oal_mod, "alcMakeContextCurrent");
    p_alcDestroyContext     = (alcDestroyContextFn)GetProcAddress(s_oal_mod, "alcDestroyContext");
    p_alcCloseDevice        = (alcCloseDeviceFn)GetProcAddress(s_oal_mod, "alcCloseDevice");
    p_alGenSources          = (alGenSourcesFn)GetProcAddress(s_oal_mod, "alGenSources");
    p_alDeleteSources       = (alDeleteSourcesFn)GetProcAddress(s_oal_mod, "alDeleteSources");
    p_alGenBuffers          = (alGenBuffersFn)GetProcAddress(s_oal_mod, "alGenBuffers");
    p_alDeleteBuffers       = (alDeleteBuffersFn)GetProcAddress(s_oal_mod, "alDeleteBuffers");
    p_alBufferData          = (alBufferDataFn)GetProcAddress(s_oal_mod, "alBufferData");
    p_alSourcei             = (alSourceiFn)GetProcAddress(s_oal_mod, "alSourcei");
    p_alSourcef             = (alSourcefFn)GetProcAddress(s_oal_mod, "alSourcef");
    p_alSourcePlay          = (alSourcePlayFn)GetProcAddress(s_oal_mod, "alSourcePlay");
    p_alSourceStop          = (alSourceStopFn)GetProcAddress(s_oal_mod, "alSourceStop");

    if (!p_alcOpenDevice || !p_alcCreateContext || !p_alcMakeContextCurrent ||
        !p_alGenSources || !p_alGenBuffers || !p_alBufferData || !p_alSourcePlay) {
        return 0;
    }

    s_al_dev = p_alcOpenDevice(NULL);
    if (!s_al_dev) return 0;
    s_al_ctx = p_alcCreateContext(s_al_dev, NULL);
    if (!s_al_ctx) {
        p_alcCloseDevice(s_al_dev);
        s_al_dev = NULL;
        return 0;
    }
    p_alcMakeContextCurrent(s_al_ctx);
    p_alGenSources(1, &s_al_src);
    p_alGenBuffers(1, &s_al_buf);
    BwCore_Log("[CD-DA] OpenAL-soft device active.\n");
    return 1;
}

HMODULE bw_cdda_ensure_openal_mod(void) {
    if (!ensure_openal()) return NULL;
    return s_oal_mod;
}

static int is_test_audio_enabled(void) {
    const char* v = getenv("BW_TEST_AUDIO");
    return (v && strcmp(v, "1") == 0) ? 1 : 0;
}

static void play_track(int track) {
    const BwRuntimeConfig* cfg = BwCore_GetConfig();
    if (!cfg) return;
    if (s_bgm_volume < 0) s_bgm_volume = cfg->bgm_volume;
    s_current_track = track;
    if (cfg->cli_mute_bgm || (cfg->cli_verify_frames > 0 && !is_test_audio_enabled()) || s_bgm_volume <= 0) {
        s_playing = 1;
        return;
    }
    parse_cue_once();
    probe_ps1_disc_once();

    /* Check active mod pack music override first (mods/<pack>/music/track_XX.{wav,ogg}) */
    char mod_track_path[600] = "";
    if (bw_mods_resolve_music_track(track, mod_track_path, sizeof(mod_track_path))) {
        if (!ensure_openal()) return;
        int16_t* pcm = NULL;
        size_t frames = 0;
        int ch = 0, rate = 0;
        if (bw_mod_audio_decode_file(mod_track_path, &pcm, &frames, &ch, &rate) && pcm && frames > 0) {
            p_alSourceStop(s_al_src);
            p_alSourcei(s_al_src, AL_BUFFER, 0);
            p_alBufferData(s_al_buf, (ch == 2) ? AL_FORMAT_STEREO16 : AL_FORMAT_MONO16,
                           pcm, (int)(frames * (size_t)ch * sizeof(int16_t)), rate);
            p_alSourcei(s_al_src, AL_BUFFER, (int)s_al_buf);
            p_alSourcei(s_al_src, AL_LOOPING, 1);
            p_alSourcef(s_al_src, AL_GAIN, (float)s_bgm_volume / 100.0f);
            p_alSourcePlay(s_al_src);
            s_loaded_buf_track = track;
            s_loaded_buf_source = 2;
            s_playing = 1;
            BwCore_Log("[Mods-Music] Playing track %d <- %s (%d Hz, %dch, vol=%d%%)\n",
                       track, mod_track_path, rate, ch, s_bgm_volume);
            free(pcm);
            return;
        }
    }

    int has_cdda = (track >= 2 && track < 32 && s_tracks[track].valid && s_bin_path[0]) ? 1 : 0;
    int has_xa   = s_ps1_disc.loaded ? 1 : 0;
    int use_xa   = 0;
    if (cfg->audio_source == BW_AUDIO_PS1_XA) {
        use_xa = has_xa ? 1 : 0;
    } else if (cfg->audio_source == BW_AUDIO_PC_CDDA) {
        use_xa = 0;
    } else {
        /* AUTO: prefer PC CD-DA when available, fall back to PS1 XA */
        use_xa = (!has_cdda && has_xa) ? 1 : 0;
    }

    if (!use_xa && !has_cdda) {
        s_playing = 1;
        return;
    }
    if (!ensure_openal()) return;

    if (s_loaded_buf_track == track && s_loaded_buf_source == use_xa && s_al_buf != 0) {
        p_alSourceStop(s_al_src);
        p_alSourcei(s_al_src, AL_BUFFER, (int)s_al_buf);
        p_alSourcei(s_al_src, AL_LOOPING, 1);
        p_alSourcef(s_al_src, AL_GAIN, (float)s_bgm_volume / 100.0f);
        p_alSourcePlay(s_al_src);
        s_playing = 1;
        BwCore_Log("[%s] Playing cached track %d (vol=%d%%)\n", use_xa ? "PS1-XA" : "CD-DA", track, s_bgm_volume);
        return;
    }

    if (use_xa) {
        int af = 1, ch = 0;
        bw_ps1_xa_map_cdda_track(track, &af, &ch);
        int16_t* pcm = NULL;
        size_t samples = 0;
        int rate = 37800, is_stereo = 1;
        if (bw_ps1_xa_decode_channel(&s_ps1_disc, af, ch, &pcm, &samples, &rate, &is_stereo) && pcm && samples > 0) {
            p_alSourceStop(s_al_src);
            p_alSourcei(s_al_src, AL_BUFFER, 0);
            p_alBufferData(s_al_buf, is_stereo ? AL_FORMAT_STEREO16 : AL_FORMAT_MONO16,
                           pcm, (int)(samples * sizeof(int16_t)), rate);
            p_alSourcei(s_al_src, AL_BUFFER, (int)s_al_buf);
            p_alSourcei(s_al_src, AL_LOOPING, 1);
            p_alSourcef(s_al_src, AL_GAIN, (float)s_bgm_volume / 100.0f);
            p_alSourcePlay(s_al_src);
            s_loaded_buf_track = track;
            s_loaded_buf_source = 1;
            s_playing = 1;
            BwCore_Log("[PS1-XA] Playing track %d -> AUDIO%d.STR ch %d (%u samples @ %d Hz, vol=%d%%)\n",
                       track, af, ch, (unsigned)samples, rate, s_bgm_volume);
            free(pcm);
        }
        return;
    }

    uint32_t sectors = s_tracks[track].end_lba > s_tracks[track].start_lba
                     ? (s_tracks[track].end_lba - s_tracks[track].start_lba) : 0;
    if (sectors == 0 || sectors > 60000u) return;

    FILE* f = fopen(s_bin_path, "rb");
    if (!f) return;
    uint32_t sec_sz = s_tracks[track].sec_sz ? s_tracks[track].sec_sz : 2352u;
    uint64_t byte_off = s_tracks[track].start_off;
    size_t byte_len = (size_t)sectors * 2352u;
    if (_fseeki64(f, (__int64)byte_off, SEEK_SET) != 0) { fclose(f); return; }

    uint8_t* pcm = (uint8_t*)malloc(byte_len);
    if (!pcm) { fclose(f); return; }
    size_t got = 0;
    if (sec_sz == 2352u) {
        got = fread(pcm, 1, byte_len, f);
    } else {
        /* Strided read for 2448-byte .MDF sectors (2352 PCM + 96 subchannel) */
        uint8_t raw[2448];
        for (uint32_t s = 0; s < sectors; s++) {
            if (fread(raw, 1, sec_sz, f) != sec_sz) break;
            memcpy(pcm + got, raw, 2352u);
            got += 2352u;
        }
    }
    fclose(f);

    if (got > 0) {
        p_alSourceStop(s_al_src);
        p_alSourcei(s_al_src, AL_BUFFER, 0);
        p_alBufferData(s_al_buf, AL_FORMAT_STEREO16, pcm, (int)got, 44100);
        p_alSourcei(s_al_src, AL_BUFFER, (int)s_al_buf);
        p_alSourcei(s_al_src, AL_LOOPING, 1);
        p_alSourcef(s_al_src, AL_GAIN, (float)s_bgm_volume / 100.0f);
        p_alSourcePlay(s_al_src);
        s_loaded_buf_track = track;
        s_loaded_buf_source = 0;
        s_playing = 1;
        BwCore_Log("[CD-DA] Playing track %d (%u sectors, vol=%d%%)\n", track, (unsigned)sectors, s_bgm_volume);
    }
    free(pcm);
}

int bw_cdda_get_volume(void) {
    if (s_bgm_volume < 0) {
        const BwRuntimeConfig* cfg = BwCore_GetConfig();
        s_bgm_volume = cfg ? cfg->bgm_volume : 100;
    }
    return s_bgm_volume;
}

int bw_cdda_get_track_count(void) {
    parse_cue_once();
    return s_bin_path[0] ? s_num_tracks : 0;
}

void bw_cdda_set_volume(int vol_0_100) {
    if (vol_0_100 < 0) vol_0_100 = 0;
    if (vol_0_100 > 100) vol_0_100 = 100;
    int prev = bw_cdda_get_volume();
    s_bgm_volume = vol_0_100;
    if (s_al_ctx && p_alSourcef) {
        p_alSourcef(s_al_src, AL_GAIN, (float)s_bgm_volume / 100.0f);
        if (s_bgm_volume == 0 && p_alSourceStop) {
            p_alSourceStop(s_al_src);
        }
    }
    if (prev == 0 && s_bgm_volume > 0 && s_current_track >= 2) {
        play_track(s_current_track);
    }
    /* Persist updated bgm_volume back to beastwars.ini when not running automated QA */
    const BwRuntimeConfig* cfg = BwCore_GetConfig();
    if (cfg && !cfg->cli_multi_instance && cfg->cli_verify_frames == 0 && !cfg->cli_mute_bgm) {
        BwRuntimeConfig updated = *cfg;
        updated.bgm_volume = s_bgm_volume;
        bw_config_save(&updated, NULL);
    }
}

void bw_cdda_ensure_arena_bgm(int arena_idx) {
    const BwRuntimeConfig* cfg = BwCore_GetConfig();
    if (!cfg || cfg->cli_mute_bgm || (cfg->cli_verify_frames > 0 && !is_test_audio_enabled())) return;
    parse_cue_once();
    int track = 2 + (arena_idx >= 0 ? (arena_idx % 10) : 0);
    if (track > s_num_tracks) track = 2;
    if (!s_playing || s_current_track != track) {
        play_track(track);
    }
}

void bw_cdda_stop_bgm(void) {
    s_playing = 0;
    s_current_track = 0;
    if (s_al_ctx && p_alSourceStop) p_alSourceStop(s_al_src);
}

DWORD WINAPI bw_hook_mci_send_command(UINT id, UINT msg, DWORD_PTR fdw, DWORD_PTR param) {
    (void)id;
    switch (msg) {
        case BW_MCI_OPEN:
            if (param) ((BW_MCI_OPEN_PARMS*)param)->wDeviceID = 1;
            parse_cue_once();
            return 0;
        case BW_MCI_CLOSE:
        case BW_MCI_STOP:
        case BW_MCI_PAUSE:
            /* Ignore redundant post-load MCI_STOP from BW.EXE while actively inside a 3D level */
            if (msg == BW_MCI_STOP && s_playing && *(volatile int16_t*)0x00508c8cu == 2) {
                return 0;
            }
            s_playing = 0;
            if (s_al_ctx && p_alSourceStop) p_alSourceStop(s_al_src);
            return 0;
        case BW_MCI_PLAY: {
            int track = 2;
            if ((fdw & BW_MCI_FROM) && param) {
                track = (int)(((BW_MCI_PLAY_PARMS*)param)->dwFrom & 0xFFu);
            }
            play_track(track);
            return 0;
        }
        case BW_MCI_SET:
            return 0;
        case BW_MCI_STATUS:
            if (param) {
                BW_MCI_STATUS_PARMS* sp = (BW_MCI_STATUS_PARMS*)param;
                if (sp->dwItem == BW_MCI_STATUS_NUMBER_OF_TRACKS) {
                    sp->dwReturn = (DWORD_PTR)s_num_tracks;
                } else if (sp->dwItem == BW_MCI_STATUS_MODE) {
                    sp->dwReturn = s_playing ? BW_MCI_MODE_PLAY : BW_MCI_MODE_STOP;
                } else if (sp->dwItem == BW_MCI_STATUS_READY) {
                    sp->dwReturn = 1;
                } else {
                    sp->dwReturn = 0;
                }
            }
            return 0;
        default:
            return 0;
    }
}

void bw_cdda_on_source_changed(void) {
    s_loaded_buf_track = 0;
    s_loaded_buf_source = -1;
    if (s_playing && s_current_track >= 2) {
        play_track(s_current_track);
    }
}

int bw_cdda_play_pcm_oneshot(const int16_t* pcm, size_t samples, int sample_rate, int is_stereo) {
    const BwRuntimeConfig* cfg = BwCore_GetConfig();
    if (!pcm || samples == 0 || sample_rate <= 0) return 0;
    if (cfg && cfg->cli_mute_bgm) return 1;
    if (!ensure_openal()) return 0;
    int vol = bw_cdda_get_volume();
    p_alSourceStop(s_al_src);
    p_alSourcei(s_al_src, AL_BUFFER, 0);
    p_alBufferData(s_al_buf, is_stereo ? AL_FORMAT_STEREO16 : AL_FORMAT_MONO16,
                   pcm, (int)(samples * sizeof(int16_t)), sample_rate);
    p_alSourcei(s_al_src, AL_BUFFER, (int)s_al_buf);
    p_alSourcei(s_al_src, AL_LOOPING, 0);
    p_alSourcef(s_al_src, AL_GAIN, (float)(vol > 0 ? vol : 80) / 100.0f);
    p_alSourcePlay(s_al_src);
    s_loaded_buf_track = 0;
    s_loaded_buf_source = -1;
    s_playing = 0;
    return 1;
}

void bw_cdda_stop_pcm_oneshot(void) {
    if (s_al_ctx && p_alSourceStop) {
        p_alSourceStop(s_al_src);
        p_alSourcei(s_al_src, AL_BUFFER, 0);
    }
    s_loaded_buf_track = 0;
    s_loaded_buf_source = -1;
    s_playing = 0;
}

void bw_cdda_init_hook(void) {
    /* Verified IAT slot for WINMM.dll!mciSendCommandA in BW.EXE: VA 0x00526628 */
    bw_patch_iat(0x00526628u, (void*)bw_hook_mci_send_command, NULL);
}

void bw_cdda_shutdown(void) {
    bw_mod_audio_shutdown();
    if (s_al_ctx) {
        if (p_alSourceStop) p_alSourceStop(s_al_src);
        if (p_alDeleteSources && s_al_src) p_alDeleteSources(1, &s_al_src);
        if (p_alDeleteBuffers && s_al_buf) p_alDeleteBuffers(1, &s_al_buf);
        /* Mandatory OpenAL-soft clean teardown: detach context BEFORE destroy/close */
        if (p_alcMakeContextCurrent) p_alcMakeContextCurrent(NULL);
        if (p_alcDestroyContext) p_alcDestroyContext(s_al_ctx);
        s_al_ctx = NULL;
    }
    if (s_al_dev && p_alcCloseDevice) {
        p_alcCloseDevice(s_al_dev);
        s_al_dev = NULL;
    }
    if (s_oal_mod) {
        FreeLibrary(s_oal_mod);
        s_oal_mod = NULL;
    }
}
