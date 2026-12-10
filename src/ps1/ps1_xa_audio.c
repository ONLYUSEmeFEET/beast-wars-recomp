/*
 * Native PlayStation 1 Mode2/2352 Form2 XA-ADPCM Decoder (Phase 5A / Stage 1)
 * Decodes AUDIO1.STR..AUDIO4.STR (4 files x 7 channels, 37.8 kHz stereo 4-bit ADPCM,
 * 8-way sector interleave) directly from USA/PAL/JPN PS1 .bin/.cue disc images.
 */
#include "ps1/ps1_xa_audio.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int seek64(FILE* f, uint64_t off) {
#ifdef _WIN32
    return _fseeki64(f, (__int64)off, SEEK_SET);
#else
    return fseeko(f, (off_t)off, SEEK_SET);
#endif
}

static int16_t clamp_s16(int v) {
    if (v >  32767) return  32767;
    if (v < -32768) return -32768;
    return (int16_t)v;
}

static void decode_xa_group_4bit_stereo(const uint8_t grp[128], int16_t* dst,
                                        int* old_l, int* older_l,
                                        int* old_r, int* older_r) {
    static const int k_pos[4] = { 0, 60, 115,  98 };
    static const int k_neg[4] = { 0,  0, -52, -55 };

    const uint8_t* data = grp + 16;
    int ol = *old_l, ool = *older_l;
    int or_ = *old_r, oor = *older_r;

    for (int p = 0; p < 4; p++) {
        uint8_t pl = grp[4 + p * 2];
        uint8_t pr = grp[4 + p * 2 + 1];
        int rl = pl & 0x0F; if (rl > 12) rl = 9;
        int rr = pr & 0x0F; if (rr > 12) rr = 9;
        int sl = 12 - rl;
        int sr = 12 - rr;
        int fl = (pl >> 4) & 0x03;
        int fr = (pr >> 4) & 0x03;

        for (int s = 0; s < 28; s++) {
            uint8_t b = data[s * 4 + p];
            int nl = (int)((int8_t)((b & 0x0Fu) << 4)) >> 4;
            int nr = (int)((int8_t)(b & 0xF0u)) >> 4;

            int vl = (nl << sl) + ((ol * k_pos[fl] + ool * k_neg[fl] + 32) >> 6);
            int vr = (nr << sr) + ((or_ * k_pos[fr] + oor * k_neg[fr] + 32) >> 6);
            vl = clamp_s16(vl);
            vr = clamp_s16(vr);

            ool = ol;  ol  = vl;
            oor = or_; or_ = vr;

            *dst++ = (int16_t)vl;
            *dst++ = (int16_t)vr;
        }
    }

    *old_l = ol;  *older_l = ool;
    *old_r = or_; *older_r = oor;
}

static void decode_xa_group_4bit_mono(const uint8_t grp[128], int16_t* dst,
                                      int* old_m, int* older_m) {
    static const int k_pos[4] = { 0, 60, 115,  98 };
    static const int k_neg[4] = { 0,  0, -52, -55 };

    const uint8_t* data = grp + 16;
    int om = *old_m, oom = *older_m;
    for (int su = 0; su < 8; su++) {
        uint8_t pm = grp[4 + su];
        int rm = pm & 0x0F; if (rm > 12) rm = 9;
        int sm = 12 - rm;
        int fm = (pm >> 4) & 0x03;
        int byte_ofs = su >> 1;
        int hi_nib   = su & 1;

        for (int s = 0; s < 28; s++) {
            uint8_t b = data[s * 4 + byte_ofs];
            int nm = hi_nib ? ((int)((int8_t)(b & 0xF0u)) >> 4)
                            : ((int)((int8_t)((b & 0x0Fu) << 4)) >> 4);
            int vm = (nm << sm) + ((om * k_pos[fm] + oom * k_neg[fm] + 32) >> 6);
            vm = clamp_s16(vm);
            oom = om; om = vm;
            *dst++ = (int16_t)vm;
        }
    }
    *old_m = om; *older_m = oom;
}

size_t bw_ps1_xa_decode_sector(const uint8_t payload[2324], int is_stereo,
                               int16_t* dst,
                               int* old_l, int* older_l,
                               int* old_r, int* older_r) {
    size_t written = 0;
    for (int g = 0; g < 18; g++) {
        const uint8_t* grp = payload + g * 128;
        if (is_stereo) {
            decode_xa_group_4bit_stereo(grp, dst + written, old_l, older_l, old_r, older_r);
            written += 4u * 28u * 2u; /* 224 int16 samples (112 stereo frames) */
        } else {
            decode_xa_group_4bit_mono(grp, dst + written, old_l, older_l);
            written += 8u * 28u;      /* 224 int16 mono samples */
        }
    }
    return written;
}

int bw_ps1_xa_decode_channel(const BwPs1Disc* disc, int audio_file_1_to_4, int channel_0_to_6,
                             int16_t** out_pcm, size_t* out_samples, int* out_rate, int* out_stereo) {
    if (!disc || !disc->loaded || !out_pcm || !out_samples) return 0;
    if (audio_file_1_to_4 < 1 || audio_file_1_to_4 > 4 || channel_0_to_6 < 0 || channel_0_to_6 > 31) return 0;

    char fname[32];
    snprintf(fname, sizeof(fname), "AUDIO%d.STR", audio_file_1_to_4);
    const BwPs1FileEntry* ent = bw_ps1_disc_find(disc, fname);
    if (!ent || ent->size < 2048u) return 0;

    FILE* f = fopen(disc->bin_path, "rb");
    if (!f) return 0;

    uint32_t lba   = ent->lba;
    uint32_t nsecs = ent->size / 2048u;
    uint32_t stride = 1u;
    uint32_t start  = 0u;
    uint8_t  sec[2352];

    /* Probe fast 8-way interleave (AUDIO1..4.STR use channels 0..6 + 1 null sector) */
    if ((uint32_t)channel_0_to_6 < nsecs &&
        seek64(f, (uint64_t)(lba + (uint32_t)channel_0_to_6) * 2352u) == 0 &&
        fread(sec, 1, 2352, f) == 2352 &&
        (sec[18] & 0x24u) == 0x24u &&
        (int)sec[17] == channel_0_to_6) {
        start  = (uint32_t)channel_0_to_6;
        stride = 8u;
    }

    uint32_t max_aud_secs = (stride == 8u) ? ((nsecs - start + 7u) / 8u) : ((nsecs + 7u) / 8u + 64u);
    if (max_aud_secs > 8192u) max_aud_secs = 8192u;

    size_t cap_samples = (size_t)max_aud_secs * 18u * 8u * 28u;
    int16_t* pcm = (int16_t*)malloc(cap_samples * sizeof(int16_t));
    if (!pcm) {
        fclose(f);
        return 0;
    }

    size_t written = 0;
    int sample_rate = 37800;
    int is_stereo   = 1;
    int got_header  = 0;
    int old_l = 0, older_l = 0, old_r = 0, older_r = 0;

    for (uint32_t s = start; s < nsecs; s += stride) {
        if (seek64(f, (uint64_t)(lba + s) * 2352u) != 0) break;
        if (fread(sec, 1, 2352, f) != 2352) break;

        uint8_t ch = sec[17];
        uint8_t sm = sec[18];
        uint8_t ci = sec[19];
        if ((sm & 0x24u) != 0x24u) {
            if (stride == 8u && (sm & 0x80u)) break;
            continue;
        }
        if ((int)ch != channel_0_to_6) continue;
        if (!got_header) {
            is_stereo   = (ci & 0x01u) ? 1 : 0;
            sample_rate = (ci & 0x04u) ? 18900 : 37800;
            got_header  = 1;
        }
        if (written + 18u * 8u * 28u > cap_samples) break;
        written += bw_ps1_xa_decode_sector(sec + 24, is_stereo, pcm + written,
                                           &old_l, &older_l, &old_r, &older_r);
        if (sm & 0x80u) break; /* EOF flag */
    }
    fclose(f);

    /* Trim trailing silence so seamless OpenAL looping has zero dead gap */
    while (written >= 2048u) {
        int peak = 0;
        for (size_t i = written - 1024u; i < written; i++) {
            int a = pcm[i] < 0 ? -pcm[i] : pcm[i];
            if (a > peak) peak = a;
        }
        if (peak > 48) break;
        written -= 1024u;
    }

    if (written < 1024u) {
        free(pcm);
        return 0;
    }

    *out_pcm     = pcm;
    *out_samples = written;
    if (out_rate)   *out_rate   = sample_rate;
    if (out_stereo) *out_stereo = is_stereo;
    return 1;
}

void bw_ps1_xa_map_cdda_track(int cdda_track, int* out_audio_file, int* out_channel) {
    /* PC CD-DA Tracks 02..12 (11 tracks) -> PS1 AUDIO1..2.STR channels 0..6
     * (AUDIO1.STR ch 0..6 = 7 main campaign/menu themes; AUDIO2.STR ch 0..3 = remaining 4 themes) */
    int idx = cdda_track - 2;
    if (idx < 0) idx = 0;
    idx %= 28;
    if (out_audio_file) *out_audio_file = (idx / 7) + 1;
    if (out_channel)    *out_channel    = idx % 7;
}
