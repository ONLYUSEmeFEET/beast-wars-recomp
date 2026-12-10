#ifndef BW_MOD_AUDIO_H
#define BW_MOD_AUDIO_H

#include <stddef.h>
#include <stdint.h>

/* Decode a .wav (8/16-bit PCM) or .ogg (Vorbis) file into heap-allocated 16-bit signed LE PCM.
 * Caller must free(*out_pcm). Returns 1 on success, 0 on failure. */
int bw_mod_audio_decode_file(const char* path, int16_t** out_pcm,
                             size_t* out_frames, int* out_channels, int* out_rate);

/* Install guarded MRSNDPlaySound (0x00487420) detour for custom SFX & Voiceovers. */
void bw_mod_audio_install_hooks(void);

/* Invalidate cached SFX buffers & voices.ini aliases (called when switching mod packs). */
void bw_mod_audio_reload_pack(void);

/* Dump all currently loaded stock DirectSound SFX/Voice buffers to mods/_dumped_sfx/sfx_XXXX.wav.
 * Returns number of .wav files written. */
int bw_mod_audio_dump_stock_sfx(void);

/* Clean up OpenAL SFX sources/buffers before OpenAL context shutdown. */
void bw_mod_audio_shutdown(void);

#endif /* BW_MOD_AUDIO_H */
