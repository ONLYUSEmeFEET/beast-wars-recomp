/*
 * Pure C99 Retail PC Disc Image & InstallShield 5.1 DATA1.CAB Extractor
 * Supports .iso (2048), .bin/.cue (2352), and .mdf/.mds (2448) retail 1998 PC discs.
 * Zero external DLL dependencies; uses clean-room RFC 1951 raw DEFLATE (min_inflate.c).
 */
#include "launcher/pc_disc_extract.h"
#include "launcher/min_inflate.h"
#include <windows.h>
#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint16_t rd_u16(const uint8_t* p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t rd_u32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int file_exists_local(const char* p) {
    if (!p || !p[0]) return 0;
    DWORD a = GetFileAttributesA(p);
    return (a != INVALID_FILE_ATTRIBUTES) && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

static const char* path_ext(const char* path) {
    if (!path) return "";
    const char* dot = strrchr(path, '.');
    const char* s1  = strrchr(path, '\\');
    const char* s2  = strrchr(path, '/');
    const char* sep = (s1 && s2) ? (s1 > s2 ? s1 : s2) : (s1 ? s1 : s2);
    if (!dot || (sep && dot < sep)) return "";
    return dot;
}

int bw_is_disc_image_path(const char* path) {
    const char* ext = path_ext(path);
    return (_stricmp(ext, ".iso") == 0 ||
            _stricmp(ext, ".bin") == 0 ||
            _stricmp(ext, ".cue") == 0 ||
            _stricmp(ext, ".mdf") == 0 ||
            _stricmp(ext, ".mds") == 0) ? 1 : 0;
}

static void dir_of_path(const char* path, char* out, size_t out_sz) {
    snprintf(out, out_sz, "%s", path);
    char* s1 = strrchr(out, '\\');
    char* s2 = strrchr(out, '/');
    char* sep = (s1 && s2) ? (s1 > s2 ? s1 : s2) : (s1 ? s1 : s2);
    if (sep) *sep = '\0';
    else out[0] = '\0';
}

static void swap_ext(const char* path, const char* new_ext, char* out, size_t out_sz) {
    snprintf(out, out_sz, "%s", path);
    char* dot = strrchr(out, '.');
    char* s1  = strrchr(out, '\\');
    char* s2  = strrchr(out, '/');
    char* sep = (s1 && s2) ? (s1 > s2 ? s1 : s2) : (s1 ? s1 : s2);
    if (dot && (!sep || dot > sep)) {
        *dot = '\0';
    }
    size_t cur = strlen(out);
    snprintf(out + cur, out_sz - cur, "%s", new_ext);
}

static int parse_cue_first_bin(const char* cue_path, char* out_bin, size_t out_sz) {
    FILE* f = fopen(cue_path, "r");
    if (!f) return 0;
    char base[600];
    dir_of_path(cue_path, base, sizeof(base));
    char line[512];
    int ok = 0;
    while (fgets(line, sizeof(line), f)) {
        char* p = line;
        while (*p && isspace((unsigned char)*p)) p++;
        if (_strnicmp(p, "FILE ", 5) == 0) {
            char* q1 = strchr(p, '"');
            char* q2 = q1 ? strchr(q1 + 1, '"') : NULL;
            char fname[256] = "";
            if (q1 && q2) {
                size_t len = (size_t)(q2 - (q1 + 1));
                if (len >= sizeof(fname)) len = sizeof(fname) - 1;
                memcpy(fname, q1 + 1, len);
                fname[len] = '\0';
            } else {
                p += 5;
                while (*p && isspace((unsigned char)*p)) p++;
                size_t i = 0;
                while (*p && !isspace((unsigned char)*p) && i + 1 < sizeof(fname)) {
                    fname[i++] = *p++;
                }
                fname[i] = '\0';
            }
            if (fname[0]) {
                if (base[0]) snprintf(out_bin, out_sz, "%s\\%s", base, fname);
                else snprintf(out_bin, out_sz, "%s", fname);
                ok = file_exists_local(out_bin);
                break;
            }
        }
    }
    fclose(f);
    return ok;
}

int bw_resolve_disc_data_path(const char* input_path,
                              char* out_data_path, size_t out_data_sz,
                              char* out_cue_or_mds, size_t out_cue_sz) {
    if (!input_path || !input_path[0] || !out_data_path) return 0;
    out_data_path[0] = '\0';
    if (out_cue_or_mds && out_cue_sz > 0) out_cue_or_mds[0] = '\0';

    const char* ext = path_ext(input_path);
    if (_stricmp(ext, ".cue") == 0) {
        if (!parse_cue_first_bin(input_path, out_data_path, out_data_sz)) {
            swap_ext(input_path, ".bin", out_data_path, out_data_sz);
        }
        if (out_cue_or_mds && out_cue_sz > 0) {
            snprintf(out_cue_or_mds, out_cue_sz, "%s", input_path);
        }
        return file_exists_local(out_data_path);
    }
    if (_stricmp(ext, ".mds") == 0) {
        swap_ext(input_path, ".mdf", out_data_path, out_data_sz);
        if (out_cue_or_mds && out_cue_sz > 0) {
            snprintf(out_cue_or_mds, out_cue_sz, "%s", input_path);
        }
        return file_exists_local(out_data_path);
    }
    if (_stricmp(ext, ".bin") == 0) {
        snprintf(out_data_path, out_data_sz, "%s", input_path);
        if (out_cue_or_mds && out_cue_sz > 0) {
            char cand[600];
            swap_ext(input_path, ".cue", cand, sizeof(cand));
            if (file_exists_local(cand)) snprintf(out_cue_or_mds, out_cue_sz, "%s", cand);
        }
        return file_exists_local(out_data_path);
    }
    if (_stricmp(ext, ".mdf") == 0) {
        snprintf(out_data_path, out_data_sz, "%s", input_path);
        if (out_cue_or_mds && out_cue_sz > 0) {
            char cand[600];
            swap_ext(input_path, ".mds", cand, sizeof(cand));
            if (file_exists_local(cand)) snprintf(out_cue_or_mds, out_cue_sz, "%s", cand);
        }
        return file_exists_local(out_data_path);
    }
    if (_stricmp(ext, ".iso") == 0) {
        snprintf(out_data_path, out_data_sz, "%s", input_path);
        return file_exists_local(out_data_path);
    }
    return 0;
}

typedef struct {
    FILE*    f;
    uint32_t sec_sz;
    uint32_t data_off;
    uint32_t cab_lba;
    uint32_t cab_size;
} IsoCabStream;

static int iso_read_sector(FILE* f, uint32_t sec_sz, uint32_t data_off,
                           uint32_t lba, uint8_t out2048[2048]) {
    uint64_t off = (uint64_t)lba * (uint64_t)sec_sz + (uint64_t)data_off;
    if (_fseeki64(f, (__int64)off, SEEK_SET) != 0) return 0;
    return fread(out2048, 1, 2048, f) == 2048;
}

static int cab_stream_read(const IsoCabStream* st, uint32_t offset, uint8_t* dst, uint32_t len) {
    if (offset > st->cab_size || len > st->cab_size - offset) return 0;
    uint8_t sec[2048];
    uint32_t cur = offset;
    uint32_t rem = len;
    while (rem > 0) {
        uint32_t lba = st->cab_lba + (cur / 2048u);
        uint32_t in_sec = cur % 2048u;
        uint32_t take = 2048u - in_sec;
        if (take > rem) take = rem;
        if (!iso_read_sector(st->f, st->sec_sz, st->data_off, lba, sec)) return 0;
        memcpy(dst, sec + in_sec, take);
        dst += take;
        cur += take;
        rem -= take;
    }
    return 1;
}

static int iso_name_eq(const char* iso_name, size_t nlen, const char* target) {
    size_t tlen = strlen(target);
    if (nlen < tlen) return 0;
    for (size_t i = 0; i < tlen; i++) {
        if (toupper((unsigned char)iso_name[i]) != toupper((unsigned char)target[i])) return 0;
    }
    return (nlen == tlen || iso_name[tlen] == ';') ? 1 : 0;
}

static int iso_find_root_file(FILE* f, uint32_t sec_sz, uint32_t data_off,
                              uint32_t root_lba, uint32_t root_size,
                              const char* target, uint32_t* out_lba, uint32_t* out_size) {
    uint32_t nsec = (root_size + 2047u) / 2048u;
    if (nsec == 0 || nsec > 64u) return 0;
    uint8_t sec[2048];
    for (uint32_t s = 0; s < nsec; s++) {
        if (!iso_read_sector(f, sec_sz, data_off, root_lba + s, sec)) return 0;
        uint32_t pos = 0;
        while (pos < 2048u) {
            uint8_t rec_len = sec[pos];
            if (rec_len == 0) break;
            if (pos + rec_len > 2048u) break;
            uint8_t nlen = sec[pos + 32];
            if (pos + 33u + nlen <= 2048u && !(sec[pos + 25] & 0x02u)) {
                if (iso_name_eq((const char*)(sec + pos + 33), nlen, target)) {
                    *out_lba  = rd_u32(sec + pos + 2);
                    *out_size = rd_u32(sec + pos + 10);
                    return 1;
                }
            }
            pos += rec_len;
        }
    }
    return 0;
}

static int extract_is5_file(const IsoCabStream* st, uint32_t data_off,
                            uint32_t comp_size, uint32_t exp_size,
                            uint16_t flags, const char* dst_path) {
    FILE* out = fopen(dst_path, "wb");
    if (!out) return 0;

    int ok = 1;
    if (!(flags & 0x0004u)) {
        /* Uncompressed */
        uint8_t buf[16384];
        uint32_t pos = 0;
        while (pos < exp_size) {
            uint32_t take = exp_size - pos;
            if (take > sizeof(buf)) take = sizeof(buf);
            if (!cab_stream_read(st, data_off + pos, buf, take) ||
                fwrite(buf, 1, take, out) != take) {
                ok = 0;
                break;
            }
            pos += take;
        }
    } else {
        /* InstallShield 5.1 chunked raw DEFLATE: repeated [uint16_le clen][raw deflate] */
        uint8_t* comp_buf = (uint8_t*)malloc(65536u);
        uint8_t* dec_buf  = (uint8_t*)malloc(65536u);
        if (!comp_buf || !dec_buf) {
            free(comp_buf);
            free(dec_buf);
            fclose(out);
            return 0;
        }
        uint32_t pos = 0;
        uint32_t total_out = 0;
        while (pos < comp_size) {
            uint8_t hdr[2];
            if (pos + 2u > comp_size || !cab_stream_read(st, data_off + pos, hdr, 2u)) {
                ok = 0;
                break;
            }
            pos += 2u;
            uint16_t clen = rd_u16(hdr);
            if (clen == 0 || pos + clen > comp_size) {
                ok = 0;
                break;
            }
            if (!cab_stream_read(st, data_off + pos, comp_buf, clen)) {
                ok = 0;
                break;
            }
            pos += clen;
            size_t dlen = 0;
            if (!bw_inflate_raw(comp_buf, clen, dec_buf, 65536u, &dlen)) {
                ok = 0;
                break;
            }
            if (fwrite(dec_buf, 1, dlen, out) != dlen) {
                ok = 0;
                break;
            }
            total_out += (uint32_t)dlen;
        }
        free(comp_buf);
        free(dec_buf);
        if (ok && total_out != exp_size) ok = 0;
    }

    fclose(out);
    if (!ok) DeleteFileA(dst_path);
    return ok;
}

static void build_cache_sig(const char* data_path, char* out, size_t out_sz) {
    WIN32_FILE_ATTRIBUTE_DATA st;
    if (GetFileAttributesExA(data_path, GetFileExInfoStandard, &st)) {
        snprintf(out, out_sz, "%s|%lu|%lu|%lu|%lu\n",
                 data_path,
                 (unsigned long)st.nFileSizeHigh, (unsigned long)st.nFileSizeLow,
                 (unsigned long)st.ftLastWriteTime.dwHighDateTime,
                 (unsigned long)st.ftLastWriteTime.dwLowDateTime);
    } else {
        snprintf(out, out_sz, "%s|0|0|0|0\n", data_path);
    }
}

int bw_extract_pc_disc(const char* data_path, const char* runtime_dir,
                       char* err_buf, size_t err_sz) {
    char dst_exe[600], dst_mwd[600], dst_saves[600], cache_path[600];
    snprintf(dst_exe,    sizeof(dst_exe),    "%s\\BW.EXE",       runtime_dir);
    snprintf(dst_mwd,    sizeof(dst_mwd),    "%s\\BEASTRES.MWD", runtime_dir);
    snprintf(dst_saves,  sizeof(dst_saves),  "%s\\SAVES",        runtime_dir);
    snprintf(cache_path, sizeof(cache_path), "%s\\.disc_cache",  runtime_dir);

    char want_sig[700];
    build_cache_sig(data_path, want_sig, sizeof(want_sig));

    if (file_exists_local(dst_exe) && file_exists_local(dst_mwd) && file_exists_local(cache_path)) {
        FILE* cf = fopen(cache_path, "r");
        if (cf) {
            char got_sig[700] = "";
            if (fgets(got_sig, sizeof(got_sig), cf) && strcmp(got_sig, want_sig) == 0) {
                fclose(cf);
                return 1; /* Cache hit! */
            }
            fclose(cf);
        }
    }

    FILE* f = fopen(data_path, "rb");
    if (!f) {
        if (err_buf) snprintf(err_buf, err_sz, "Could not open disc image:\n%s", data_path);
        return 0;
    }

    /* Probe ISO9660 PVD at LBA 16 across standard sector geometries */
    static const struct { uint32_t sec_sz; uint32_t data_off; } k_geoms[] = {
        { 2048u,  0u }, /* .iso */
        { 2352u, 24u }, /* .bin Mode 2 Form 1 */
        { 2352u, 16u }, /* .bin Mode 1 */
        { 2448u, 24u }, /* .mdf Mode 2 Form 1 + 96B subchannel */
        { 2448u, 16u }, /* .mdf Mode 1 + 96B subchannel */
    };
    uint8_t pvd[2048];
    uint32_t sec_sz = 0, data_off = 0;
    for (int i = 0; i < (int)(sizeof(k_geoms) / sizeof(k_geoms[0])); i++) {
        if (iso_read_sector(f, k_geoms[i].sec_sz, k_geoms[i].data_off, 16u, pvd) &&
            pvd[0] == 1u && memcmp(pvd + 1, "CD001", 5) == 0) {
            sec_sz   = k_geoms[i].sec_sz;
            data_off = k_geoms[i].data_off;
            break;
        }
    }
    if (!sec_sz) {
        fclose(f);
        if (err_buf) snprintf(err_buf, err_sz, "Unrecognized disc image (no ISO9660 PVD found):\n%s", data_path);
        return 0;
    }

    uint32_t root_lba  = rd_u32(pvd + 156 + 2);
    uint32_t root_size = rd_u32(pvd + 156 + 10);

    uint32_t cab_lba = 0, cab_size = 0;
    if (!iso_find_root_file(f, sec_sz, data_off, root_lba, root_size, "DATA1.CAB", &cab_lba, &cab_size) ||
        cab_size < 0x400u) {
        fclose(f);
        if (err_buf) snprintf(err_buf, err_sz, "DATA1.CAB not found on PC disc image:\n%s", data_path);
        return 0;
    }

    IsoCabStream st;
    st.f        = f;
    st.sec_sz   = sec_sz;
    st.data_off = data_off;
    st.cab_lba  = cab_lba;
    st.cab_size = cab_size;

    uint8_t hdr[32];
    if (!cab_stream_read(&st, 0, hdr, sizeof(hdr)) || memcmp(hdr, "ISc(", 4) != 0) {
        fclose(f);
        if (err_buf) snprintf(err_buf, err_sz, "DATA1.CAB is not a valid InstallShield 5 archive.");
        return 0;
    }
    uint32_t cab_off = rd_u32(hdr + 0x0C);
    uint32_t cab_sz  = rd_u32(hdr + 0x10);
    if (cab_sz < 0x40u || cab_sz > 2u * 1024u * 1024u || cab_off + cab_sz > cab_size) {
        fclose(f);
        if (err_buf) snprintf(err_buf, err_sz, "Invalid InstallShield 5 CabDescriptor bounds.");
        return 0;
    }

    uint8_t* cd = (uint8_t*)malloc(cab_sz);
    if (!cd || !cab_stream_read(&st, cab_off, cd, cab_sz)) {
        free(cd);
        fclose(f);
        if (err_buf) snprintf(err_buf, err_sz, "Failed to read InstallShield 5 CabDescriptor.");
        return 0;
    }

    uint32_t ft_off   = rd_u32(cd + 0x0C);
    uint32_t ft_size  = rd_u32(cd + 0x14);
    uint32_t dir_cnt  = rd_u32(cd + 0x1C);
    uint32_t file_cnt = rd_u32(cd + 0x28);
    if (ft_size < 16u || ft_size > 4u * 1024u * 1024u ||
        cab_off + ft_off + ft_size > cab_size || dir_cnt > 1024u || file_cnt == 0 || file_cnt > 4096u) {
        free(cd);
        fclose(f);
        if (err_buf) snprintf(err_buf, err_sz, "Invalid InstallShield 5 file table.");
        return 0;
    }

    uint8_t* ft = (uint8_t*)malloc(ft_size);
    if (!ft || !cab_stream_read(&st, cab_off + ft_off, ft, ft_size)) {
        free(ft);
        free(cd);
        fclose(f);
        if (err_buf) snprintf(err_buf, err_sz, "Failed to read InstallShield 5 file table.");
        return 0;
    }
    size_t ft_max = (size_t)ft_size;

    int got_exe = 0, got_mwd = 0;
    for (uint32_t i = 0; i < file_cnt; i++) {
        size_t ptr_off = (size_t)(dir_cnt + i) * 4u;
        if (ptr_off + 4u > ft_max) break;
        uint32_t ent_off = rd_u32(ft + ptr_off);
        if ((size_t)ent_off + 42u > ft_max) continue;

        const uint8_t* e = ft + ent_off;
        uint32_t name_off  = rd_u32(e + 0x00);
        uint16_t flags     = rd_u16(e + 0x08);
        uint32_t exp_size  = rd_u32(e + 0x0A);
        uint32_t comp_size = rd_u32(e + 0x0E);
        uint32_t f_dataoff = rd_u32(e + 0x26);
        if ((size_t)name_off >= ft_max) continue;

        const char* fname = (const char*)(ft + name_off);
        if (_stricmp(fname, "bw.exe") == 0) {
            if (!extract_is5_file(&st, f_dataoff, comp_size, exp_size, flags, dst_exe)) {
                free(ft); free(cd); fclose(f);
                if (err_buf) snprintf(err_buf, err_sz, "Failed to extract BW.EXE from DATA1.CAB.");
                return 0;
            }
            got_exe = 1;
        } else if (_stricmp(fname, "beastres.mwd") == 0) {
            if (!extract_is5_file(&st, f_dataoff, comp_size, exp_size, flags, dst_mwd)) {
                free(ft); free(cd); fclose(f);
                if (err_buf) snprintf(err_buf, err_sz, "Failed to extract BEASTRES.MWD from DATA1.CAB.");
                return 0;
            }
            got_mwd = 1;
        } else if (_stricmp(fname, "saves") == 0 && !file_exists_local(dst_saves)) {
            extract_is5_file(&st, f_dataoff, comp_size, exp_size, flags, dst_saves);
            SetFileAttributesA(dst_saves, FILE_ATTRIBUTE_NORMAL);
        }
    }

    free(ft);
    free(cd);
    fclose(f);

    if (!got_exe || !got_mwd) {
        if (err_buf) snprintf(err_buf, err_sz, "DATA1.CAB did not contain BW.EXE and BEASTRES.MWD.");
        return 0;
    }

    FILE* cf = fopen(cache_path, "w");
    if (cf) {
        fputs(want_sig, cf);
        fclose(cf);
    }
    return 1;
}
