#ifndef BW_FMV_H
#define BW_FMV_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Callback registered by BWD3D16R.DLL to upload & present an RGB24 FMV frame (4:3 pillarboxed). */
typedef void (__cdecl *BwFmvPresentRgbFn)(const uint8_t* rgb24, int w, int h);

void bw_fmv_register_presenter(BwFmvPresentRgbFn fn);

/* Play a movie requested by BW.EXE (e.g. "D:\fmv\IN12_5.RPL") using either PC Escape 130 .RPL
 * (loose file, BW.iso, or BW.bin) or PS1 MDEC .STR (USA/PAL/JPN PS1 disc), respecting skip_fmv
 * and fmv_source settings. Returns 1 if played or cleanly skipped, 0 if no source found. */
int  bw_fmv_play(const char* bw_movie_path);

#ifdef __cplusplus
}
#endif

#endif /* BW_FMV_H */
