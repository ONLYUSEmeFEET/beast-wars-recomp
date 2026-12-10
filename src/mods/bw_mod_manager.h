#ifndef BW_MOD_MANAGER_H
#define BW_MOD_MANAGER_H

#include <stddef.h>
#include <stdint.h>

#define BW_MAX_MOD_PACKS 32

typedef struct BwModPackInfo {
    char id[128];          /* Folder name under mods/ */
    char name[96];         /* Display name from mod.ini (or folder name) */
    char author[64];
    char description[160];
} BwModPackInfo;

/* Scan mods/ directory on startup and sync with BwRuntimeConfig.active_mod_pack */
void bw_mods_init(void);

/* Rescan mods/ directory at runtime */
void bw_mods_rescan(void);

/* Base mods directory path (<exe_dir>\mods), created on demand */
const char* bw_mods_get_root(void);

/* Index 0 = STOCK (OFF), 1..count = discovered packs */
int bw_mods_get_pack_count(void);
const char* bw_mods_get_pack_display_name(int index);
const char* bw_mods_get_pack_id(int index);
int bw_mods_get_active_index(void);
void bw_mods_set_active_index(int index);

/* Resolve <mods_root>\<active_pack>\<subdir>\<filename>; returns 1 if file exists */
int bw_mods_resolve_file(const char* subdir, const char* filename,
                         char* out_path, size_t out_sz);

/* Resolve music track override: mods/<pack>/music/track_XX.{wav,ogg} */
int bw_mods_resolve_music_track(int track_num, char* out_path, size_t out_sz);

/* Resolve texture override: mods/<pack>/textures/page_XXXXXXXX.png */
int bw_mods_resolve_texture_page(uint32_t fnv1a_hash, char* out_path, size_t out_sz);

/* Get texture dump directory (<mods_root>\_dumped_textures) if dump toggle is active */
int bw_mods_get_texture_dump_dir(char* out_dir, size_t out_sz);

#endif /* BW_MOD_MANAGER_H */
