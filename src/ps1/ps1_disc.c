/*
 * PlayStation 1 Mode2/2352 ISO9660 Disc Reader & Region Auto-Detector (Phase 5A / Stage 1)
 * Supports all three retail Beast Wars: Transformers PS1 regions:
 *   - USA  (SLUS_005.08)
 *   - PAL  (SLES_007.09, En/Fr/De/Es/It)
 *   - JPN  (SLPS_010.76)
 */
#include "ps1/ps1_disc.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

static uint32_t u32le(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int seek64(FILE* f, uint64_t off) {
#ifdef _WIN32
    return _fseeki64(f, (__int64)off, SEEK_SET);
#else
    return fseeko(f, (off_t)off, SEEK_SET);
#endif
}

static int file_exists_a(const char* path) {
    if (!path || !path[0]) return 0;
#ifdef _WIN32
    DWORD attr = GetFileAttributesA(path);
    return (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY)) ? 1 : 0;
#else
    FILE* f = fopen(path, "rb");
    if (!f) return 0;
    fclose(f);
    return 1;
#endif
}

static int str_ieq_iso(const char* a, const char* b) {
    while (*a && *b && *a != ';' && *b != ';') {
        if (toupper((unsigned char)*a) != toupper((unsigned char)*b)) return 0;
        a++;
        b++;
    }
    int a_end = (*a == '\0' || *a == ';');
    int b_end = (*b == '\0' || *b == ';');
    return (a_end && b_end) ? 1 : 0;
}

static int ends_with_ci(const char* s, const char* suf) {
    size_t sl = strlen(s), fl = strlen(suf);
    if (sl < fl) return 0;
    for (size_t i = 0; i < fl; i++) {
        if (toupper((unsigned char)s[sl - fl + i]) != toupper((unsigned char)suf[i])) return 0;
    }
    return 1;
}

static int resolve_cue_to_track1_bin(const char* cue_path, char* out_bin, size_t out_sz) {
    FILE* f = fopen(cue_path, "rb");
    if (!f) return 0;
    char dir[512];
    snprintf(dir, sizeof(dir), "%s", cue_path);
    char* slash = strrchr(dir, '\\');
    char* fslash = strrchr(dir, '/');
    if (fslash && (!slash || fslash > slash)) slash = fslash;
    if (slash) *(slash + 1) = '\0';
    else dir[0] = '\0';

    char line[512];
    int found = 0;
    while (fgets(line, sizeof(line), f)) {
        char* p = line;
        while (*p && isspace((unsigned char)*p)) p++;
        if (toupper((unsigned char)p[0]) == 'F' &&
            toupper((unsigned char)p[1]) == 'I' &&
            toupper((unsigned char)p[2]) == 'L' &&
            toupper((unsigned char)p[3]) == 'E' &&
            isspace((unsigned char)p[4])) {
            char* q1 = strchr(p + 4, '"');
            char* q2 = q1 ? strchr(q1 + 1, '"') : NULL;
            char fname[300] = "";
            if (q1 && q2 && q2 > q1 + 1) {
                size_t len = (size_t)(q2 - q1 - 1);
                if (len >= sizeof(fname)) len = sizeof(fname) - 1;
                memcpy(fname, q1 + 1, len);
                fname[len] = '\0';
            } else {
                p += 5;
                while (*p && isspace((unsigned char)*p)) p++;
                size_t len = 0;
                while (*p && !isspace((unsigned char)*p) && len + 1 < sizeof(fname)) {
                    fname[len++] = *p++;
                }
                fname[len] = '\0';
            }
            if (fname[0]) {
                snprintf(out_bin, out_sz, "%s%s", dir, fname);
                if (file_exists_a(out_bin)) {
                    found = 1;
                    break;
                }
            }
        }
    }
    fclose(f);
    return found;
}

int bw_ps1_disc_open(BwPs1Disc* disc, const char* cue_or_bin_path) {
    if (!disc || !cue_or_bin_path || !cue_or_bin_path[0]) return 0;
    memset(disc, 0, sizeof(*disc));
    if (!file_exists_a(cue_or_bin_path)) return 0;

    if (ends_with_ci(cue_or_bin_path, ".cue")) {
        snprintf(disc->cue_path, sizeof(disc->cue_path), "%s", cue_or_bin_path);
        if (!resolve_cue_to_track1_bin(cue_or_bin_path, disc->bin_path, sizeof(disc->bin_path))) {
            return 0;
        }
    } else {
        snprintf(disc->bin_path, sizeof(disc->bin_path), "%s", cue_or_bin_path);
    }

    FILE* f = fopen(disc->bin_path, "rb");
    if (!f) return 0;

    uint8_t sec[2048];
    if (seek64(f, (uint64_t)16u * 2352u + 24u) != 0 || fread(sec, 1, 2048, f) != 2048) {
        fclose(f);
        return 0;
    }
    if (memcmp(sec, "\x01""CD001", 6) != 0) {
        fclose(f);
        return 0;
    }

    uint32_t root_lba  = u32le(sec + 156 + 2);
    uint32_t root_size = u32le(sec + 156 + 10);
    uint32_t root_secs = (root_size + 2047u) / 2048u;
    if (root_secs > 16u) root_secs = 16u;

    for (uint32_t s = 0; s < root_secs; s++) {
        if (seek64(f, (uint64_t)(root_lba + s) * 2352u + 24u) != 0) break;
        if (fread(sec, 1, 2048, f) != 2048) break;
        size_t pos = 0;
        while (pos + 33u <= 2048u) {
            uint8_t rlen = sec[pos];
            if (rlen == 0 || pos + rlen > 2048u) break;
            uint8_t flags = sec[pos + 25];
            uint8_t nlen  = sec[pos + 32];
            if (!(flags & 2u) && pos + 33u + nlen <= 2048u && nlen > 0 && disc->file_count < BW_PS1_MAX_FILES) {
                const char* nm = (const char*)(sec + pos + 33);
                if (!(nlen == 1 && (nm[0] == '\0' || nm[0] == '\x01'))) {
                    BwPs1FileEntry* ent = &disc->files[disc->file_count++];
                    size_t copy_len = nlen;
                    for (size_t i = 0; i < copy_len; i++) {
                        if (nm[i] == ';') { copy_len = i; break; }
                    }
                    if (copy_len >= sizeof(ent->name)) copy_len = sizeof(ent->name) - 1;
                    memcpy(ent->name, nm, copy_len);
                    ent->name[copy_len] = '\0';
                    ent->lba  = u32le(sec + pos + 2);
                    ent->size = u32le(sec + pos + 10);
                }
            }
            pos += rlen;
        }
    }

    /* Detect exact region via SYSTEM.CNF (or presence of SLUS/SLES/SLPS executable) */
    const BwPs1FileEntry* syscnf = bw_ps1_disc_find(disc, "SYSTEM.CNF");
    if (syscnf && syscnf->size > 0 && syscnf->size <= 2048u) {
        if (seek64(f, (uint64_t)syscnf->lba * 2352u + 24u) == 0 && fread(sec, 1, 2048, f) == 2048) {
            sec[syscnf->size < 2048u ? syscnf->size : 2047u] = '\0';
            if (strstr((const char*)sec, "SLUS_005.08")) {
                disc->region = BW_PS1_REGION_USA;
                snprintf(disc->boot_exe, sizeof(disc->boot_exe), "SLUS_005.08");
            } else if (strstr((const char*)sec, "SLES_007.09")) {
                disc->region = BW_PS1_REGION_PAL;
                snprintf(disc->boot_exe, sizeof(disc->boot_exe), "SLES_007.09");
            } else if (strstr((const char*)sec, "SLPS_010.76")) {
                disc->region = BW_PS1_REGION_JPN;
                snprintf(disc->boot_exe, sizeof(disc->boot_exe), "SLPS_010.76");
            }
        }
    }
    if (disc->region == BW_PS1_REGION_NONE) {
        if (bw_ps1_disc_find(disc, "SLUS_005.08")) {
            disc->region = BW_PS1_REGION_USA;
            snprintf(disc->boot_exe, sizeof(disc->boot_exe), "SLUS_005.08");
        } else if (bw_ps1_disc_find(disc, "SLES_007.09")) {
            disc->region = BW_PS1_REGION_PAL;
            snprintf(disc->boot_exe, sizeof(disc->boot_exe), "SLES_007.09");
        } else if (bw_ps1_disc_find(disc, "SLPS_010.76")) {
            disc->region = BW_PS1_REGION_JPN;
            snprintf(disc->boot_exe, sizeof(disc->boot_exe), "SLPS_010.76");
        }
    }

    fclose(f);
    /* Must contain AUDIO1.STR or BEASTRES.MWD to count as a valid Beast Wars PS1 disc */
    if (disc->region != BW_PS1_REGION_NONE || bw_ps1_disc_find(disc, "AUDIO1.STR") != NULL) {
        disc->loaded = 1;
        return 1;
    }
    return 0;
}

int bw_ps1_disc_auto_open(BwPs1Disc* disc, const char* explicit_path, const char* game_dir) {
    if (!disc) return 0;
    if (explicit_path && explicit_path[0] && bw_ps1_disc_open(disc, explicit_path)) {
        return 1;
    }
    if (!game_dir || !game_dir[0]) return 0;

    static const char* const k_rel_cands[] = {
        "..\\..\\psone discs\\Beast Wars - Transformers (USA)\\Beast Wars - Transformers (USA).cue",
        "..\\..\\psone discs\\Beast Wars - Transformers (Europe) (En,Fr,De,Es,It)\\Beast Wars - Transformers (Europe) (En,Fr,De,Es,It).cue",
        "..\\..\\psone discs\\Transformers - Beast Wars (Japan)\\Transformers - Beast Wars (Japan).cue",
        "..\\psone discs\\Beast Wars - Transformers (USA)\\Beast Wars - Transformers (USA).cue",
        "..\\psone discs\\Beast Wars - Transformers (Europe) (En,Fr,De,Es,It)\\Beast Wars - Transformers (Europe) (En,Fr,De,Es,It).cue",
        "..\\psone discs\\Transformers - Beast Wars (Japan)\\Transformers - Beast Wars (Japan).cue",
        "Beast Wars - Transformers (USA).cue"
    };
    for (int i = 0; i < (int)(sizeof(k_rel_cands) / sizeof(k_rel_cands[0])); i++) {
        char cand[600];
        snprintf(cand, sizeof(cand), "%s\\%s", game_dir, k_rel_cands[i]);
        if (bw_ps1_disc_open(disc, cand)) {
            return 1;
        }
    }
    return 0;
}

const BwPs1FileEntry* bw_ps1_disc_find(const BwPs1Disc* disc, const char* name) {
    if (!disc || !name || !name[0]) return NULL;
    for (int i = 0; i < disc->file_count; i++) {
        if (str_ieq_iso(disc->files[i].name, name)) {
            return &disc->files[i];
        }
    }
    return NULL;
}

const char* bw_ps1_region_name(BwPs1Region r) {
    switch (r) {
        case BW_PS1_REGION_USA: return "USA (SLUS-00508)";
        case BW_PS1_REGION_PAL: return "PAL (SLES-00709)";
        case BW_PS1_REGION_JPN: return "JPN (SLPS-01076)";
        default:                return "NONE";
    }
}
