#ifndef BW_PC_DISC_EXTRACT_H
#define BW_PC_DISC_EXTRACT_H

#include <stddef.h>

/* Returns 1 if path looks like a PC disc image (.iso, .bin, .cue, .mdf, .mds). */
int bw_is_disc_image_path(const char* path);

/*
 * Resolves a user-supplied disc image path (.cue/.bin/.iso/.mdf/.mds) into:
 *   - out_data_path:  the actual sector image file (.iso / .bin / .mdf)
 *   - out_cue_or_mds: matching .cue or .mds track sheet if present (empty string if none)
 * Returns 1 if out_data_path exists on disk, 0 otherwise.
 */
int bw_resolve_disc_data_path(const char* input_path,
                              char* out_data_path, size_t out_data_sz,
                              char* out_cue_or_mds, size_t out_cue_sz);

/*
 * Extracts BW.EXE, BEASTRES.MWD, and (if absent) SAVES from a retail PC disc image
 * (.iso / .bin / .mdf) via ISO9660 + InstallShield 5.1 DATA1.CAB into runtime_dir.
 * Uses runtime_dir\.disc_cache so repeat launches complete in <1 ms.
 * Returns 1 on success, 0 on failure (writing a human-readable message to err_buf).
 */
int bw_extract_pc_disc(const char* data_path, const char* runtime_dir,
                       char* err_buf, size_t err_sz);

#endif /* BW_PC_DISC_EXTRACT_H */
