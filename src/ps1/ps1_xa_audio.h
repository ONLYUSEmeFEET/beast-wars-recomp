#ifndef BW_PS1_XA_AUDIO_H
#define BW_PS1_XA_AUDIO_H

#include "ps1/ps1_disc.h"
#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Decode a single 4-bit XA-ADPCM audio sector (2324-byte Form 2 payload -> 18 sound groups)
 * into stereo or mono 16-bit signed PCM. Returns number of int16 samples written. */
size_t bw_ps1_xa_decode_sector(const uint8_t payload[2324], int is_stereo,
                               int16_t* dst,
                               int* old_l, int* older_l,
                               int* old_r, int* older_r);

/* Decode an entire XA channel (0..6) from AUDIO1.STR..AUDIO4.STR (audio_file_1_to_4 in 1..4)
 * into a heap-allocated int16_t PCM buffer (caller must free()).
 * Returns 1 on success, 0 on failure. */
int bw_ps1_xa_decode_channel(const BwPs1Disc* disc, int audio_file_1_to_4, int channel_0_to_6,
                             int16_t** out_pcm, size_t* out_samples, int* out_rate, int* out_stereo);

/* Map a PC CD-DA track number (2..12) to a PS1 (AUDIO1..4.STR, channel 0..6) pair. */
void bw_ps1_xa_map_cdda_track(int cdda_track, int* out_audio_file, int* out_channel);

#ifdef __cplusplus
}
#endif

#endif /* BW_PS1_XA_AUDIO_H */
