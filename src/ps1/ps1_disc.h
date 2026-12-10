#ifndef BW_PS1_DISC_H
#define BW_PS1_DISC_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum BwPs1Region {
    BW_PS1_REGION_NONE = 0,
    BW_PS1_REGION_USA  = 1, /* SLUS_005.08 */
    BW_PS1_REGION_PAL  = 2, /* SLES_007.09 (En/Fr/De/Es/It) */
    BW_PS1_REGION_JPN  = 3  /* SLPS_010.76 */
} BwPs1Region;

typedef struct BwPs1FileEntry {
    char     name[32];
    uint32_t lba;
    uint32_t size;
} BwPs1FileEntry;

#define BW_PS1_MAX_FILES 64

typedef struct BwPs1Disc {
    int            loaded;
    BwPs1Region    region;
    char           cue_path[512];
    char           bin_path[512];
    char           boot_exe[32];
    int            file_count;
    BwPs1FileEntry files[BW_PS1_MAX_FILES];
} BwPs1Disc;

/* Open a PS1 .cue or Track 1 .bin disc image, detect region (USA/PAL/JPN), and index ISO9660 root. */
int  bw_ps1_disc_open(BwPs1Disc* disc, const char* cue_or_bin_path);

/* Auto-probe configured ps1_disc or sibling resources/psone discs/ folders (USA -> PAL -> JPN). */
int  bw_ps1_disc_auto_open(BwPs1Disc* disc, const char* explicit_path, const char* game_dir);

/* Lookup a file (case-insensitive, ignores ';1' version suffix) in the indexed PS1 disc root. */
const BwPs1FileEntry* bw_ps1_disc_find(const BwPs1Disc* disc, const char* name);

/* Return short display label for region ("USA", "PAL", "JPN", "NONE"). */
const char* bw_ps1_region_name(BwPs1Region r);

#ifdef __cplusplus
}
#endif

#endif /* BW_PS1_DISC_H */
