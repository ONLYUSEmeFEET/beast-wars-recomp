#ifndef BW_MIN_INFLATE_H
#define BW_MIN_INFLATE_H

#include <stddef.h>
#include <stdint.h>

/*
 * Pure C99 RFC 1951 raw-DEFLATE decompressor (zero external dependencies).
 * Returns 1 on success (writing exact decompressed byte count to *out_len), 0 on error.
 */
int bw_inflate_raw(const uint8_t* src, size_t src_len,
                   uint8_t* dst, size_t dst_cap, size_t* out_len);

#endif /* BW_MIN_INFLATE_H */
