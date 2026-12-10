/*
 * Multi-Pack Mod Manager (Phase 2)
 * Discovers mods/<pack_name>/ packs, parses mod.ini metadata, and resolves
 * Audio/Voiceover, Music, HD Texture, and BEASTRES.MWD overrides cleanly.
 */
#include "mods/bw_mod_manager.h"
#include "core/bw_mp_core.h"
#include <windows.h>
#include <ctype.h>
#include <stdio.h>
#include <string.h>

static BwModPackInfo s_packs[BW_MAX_MOD_PACKS];
static int           s_pack_count = 0;
static int           s_active_idx = 0; /* 0 = STOCK (OFF), 1..s_pack_count = s_packs[idx-1] */
static char          s_mods_root[512] = "";
static int           s_inited = 0;

static void trim_ws(char* s) {
    char* p = s;
    while (*p && isspace((unsigned char)*p)) p++;
    if (p != s) memmove(s, p, strlen(p) + 1);
    size_t n = strlen(s);
    while (n > 0 && isspace((unsigned char)s[n - 1])) s[--n] = '\0';
}

static int file_exists_mod(const char* p) {
    if (!p || !p[0]) return 0;
    DWORD a = GetFileAttributesA(p);
    return (a != INVALID_FILE_ATTRIBUTES) && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

static void parse_mod_ini(const char* ini_path, BwModPackInfo* info) {
    FILE* f = fopen(ini_path, "r");
    if (!f) return;
    char line[256];
    while (fgets(line, sizeof(line), f)) {
        char* eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        char* k = line;
        char* v = eq + 1;
        trim_ws(k);
        trim_ws(v);
        /* Strip optional quotes */
        size_t vl = strlen(v);
        if (vl >= 2 && v[0] == '"' && v[vl - 1] == '"') {
            v[vl - 1] = '\0';
            v++;
        }
        if (_stricmp(k, "name") == 0 && v[0]) {
            snprintf(info->name, sizeof(info->name), "%s", v);
        } else if (_stricmp(k, "author") == 0 && v[0]) {
            snprintf(info->author, sizeof(info->author), "%s", v);
        } else if (_stricmp(k, "description") == 0 && v[0]) {
            snprintf(info->description, sizeof(info->description), "%s", v);
        }
    }
    fclose(f);
}

const char* bw_mods_get_root(void) {
    if (!s_mods_root[0]) {
        const BwRuntimeConfig* cfg = BwCore_GetConfig();
        if (cfg && cfg->mods_root[0]) {
            snprintf(s_mods_root, sizeof(s_mods_root), "%s", cfg->mods_root);
        } else {
            snprintf(s_mods_root, sizeof(s_mods_root), "..\\mods");
        }
    }
    return s_mods_root;
}

void bw_mods_rescan(void) {
    s_pack_count = 0;
    s_active_idx = 0;

    const char* root = bw_mods_get_root();
    CreateDirectoryA(root, NULL);

    char pattern[600];
    snprintf(pattern, sizeof(pattern), "%s\\*", root);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
            if (fd.cFileName[0] == '.' || fd.cFileName[0] == '_') continue; /* skip ., .., _dumped_* */
            if (s_pack_count >= BW_MAX_MOD_PACKS) break;

            BwModPackInfo* p = &s_packs[s_pack_count++];
            memset(p, 0, sizeof(*p));
            snprintf(p->id, sizeof(p->id), "%s", fd.cFileName);
            snprintf(p->name, sizeof(p->name), "%s", fd.cFileName);

            char ini[640];
            snprintf(ini, sizeof(ini), "%s\\%s\\mod.ini", root, fd.cFileName);
            parse_mod_ini(ini, p);
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }

    const BwRuntimeConfig* cfg = BwCore_GetConfig();
    if (cfg && cfg->active_mod_pack[0]) {
        for (int i = 0; i < s_pack_count; i++) {
            if (_stricmp(s_packs[i].id, cfg->active_mod_pack) == 0) {
                s_active_idx = i + 1;
                break;
            }
        }
    }

    BwCore_Log("[Mods] Scanned '%s': %d pack(s) found, active=%s\n",
               root, s_pack_count, bw_mods_get_pack_display_name(s_active_idx));
}

void bw_mods_init(void) {
    if (s_inited) return;
    s_inited = 1;
    bw_mods_rescan();
}

int bw_mods_get_pack_count(void) {
    if (!s_inited) bw_mods_init();
    return s_pack_count;
}

const char* bw_mods_get_pack_display_name(int index) {
    if (!s_inited) bw_mods_init();
    if (index <= 0 || index > s_pack_count) return "STOCK (OFF)";
    return s_packs[index - 1].name;
}

const char* bw_mods_get_pack_id(int index) {
    if (!s_inited) bw_mods_init();
    if (index <= 0 || index > s_pack_count) return "";
    return s_packs[index - 1].id;
}

int bw_mods_get_active_index(void) {
    if (!s_inited) bw_mods_init();
    return s_active_idx;
}

void bw_mods_set_active_index(int index) {
    if (!s_inited) bw_mods_init();
    if (index < 0 || index > s_pack_count) index = 0;
    s_active_idx = index;
    BwRuntimeConfig* cfg = BwCore_GetConfigMut();
    if (cfg) {
        if (index == 0) cfg->active_mod_pack[0] = '\0';
        else snprintf(cfg->active_mod_pack, sizeof(cfg->active_mod_pack), "%s", s_packs[index - 1].id);
        if (!cfg->cli_multi_instance && cfg->cli_verify_frames == 0) {
            bw_config_save(cfg, NULL);
        }
    }
    BwCore_Log("[Mods] Active pack set to: %s\n", bw_mods_get_pack_display_name(s_active_idx));
}

int bw_mods_resolve_file(const char* subdir, const char* filename,
                         char* out_path, size_t out_sz) {
    if (!s_inited) bw_mods_init();
    if (s_active_idx <= 0 || s_active_idx > s_pack_count) return 0;
    if (!filename || !filename[0] || !out_path) return 0;

    if (subdir && subdir[0]) {
        snprintf(out_path, out_sz, "%s\\%s\\%s\\%s",
                 bw_mods_get_root(), s_packs[s_active_idx - 1].id, subdir, filename);
    } else {
        snprintf(out_path, out_sz, "%s\\%s\\%s",
                 bw_mods_get_root(), s_packs[s_active_idx - 1].id, filename);
    }
    if (file_exists_mod(out_path)) return 1;
    out_path[0] = '\0';
    return 0;
}

int bw_mods_resolve_music_track(int track_num, char* out_path, size_t out_sz) {
    const BwRuntimeConfig* cfg = BwCore_GetConfig();
    if (!cfg || !cfg->mod_audio_enabled) return 0;
    char name[64];
    snprintf(name, sizeof(name), "track_%02d.wav", track_num);
    if (bw_mods_resolve_file("music", name, out_path, out_sz)) return 1;
    snprintf(name, sizeof(name), "track_%02d.ogg", track_num);
    if (bw_mods_resolve_file("music", name, out_path, out_sz)) return 1;
    return 0;
}

int bw_mods_resolve_texture_page(uint32_t fnv1a_hash, char* out_path, size_t out_sz) {
    const BwRuntimeConfig* cfg = BwCore_GetConfig();
    if (!cfg || !cfg->mod_textures_enabled) return 0;
    char name[64];
    snprintf(name, sizeof(name), "page_%08x.png", (unsigned)fnv1a_hash);
    return bw_mods_resolve_file("textures", name, out_path, out_sz);
}

int bw_mods_get_texture_dump_dir(char* out_dir, size_t out_sz) {
    const BwRuntimeConfig* cfg = BwCore_GetConfig();
    if (!cfg || !cfg->mod_dump_textures) return 0;
    snprintf(out_dir, out_sz, "%s\\_dumped_textures", bw_mods_get_root());
    CreateDirectoryA(bw_mods_get_root(), NULL);
    CreateDirectoryA(out_dir, NULL);
    return 1;
}

/* Exported for BWD3D16R.DLL (gl_textures.c) */
__declspec(dllexport) int __cdecl BwCore_ModResolveTexture(uint32_t hash, char* out_path, int out_sz) {
    if (!out_path || out_sz <= 0) return 0;
    return bw_mods_resolve_texture_page(hash, out_path, (size_t)out_sz);
}

__declspec(dllexport) int __cdecl BwCore_ModGetTextureDumpDir(char* out_dir, int out_sz) {
    if (!out_dir || out_sz <= 0) return 0;
    return bw_mods_get_texture_dump_dir(out_dir, (size_t)out_sz);
}
