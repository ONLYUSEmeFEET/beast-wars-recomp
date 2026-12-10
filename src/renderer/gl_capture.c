/*
 * Minimal zero-dependency lossless PNG writer (uncompressed zlib stored blocks)
 * for Phase 2A --verify-frames & recomp-visual-scout PNG capture.
 */
#include "renderer/bw_mr_types.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t crc32_update(uint32_t crc, const uint8_t* buf, size_t len) {
    static uint32_t tbl[256];
    static int inited = 0;
    if (!inited) {
        for (uint32_t n = 0; n < 256; n++) {
            uint32_t c = n;
            for (int k = 0; k < 8; k++) c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            tbl[n] = c;
        }
        inited = 1;
    }
    uint32_t c = crc ^ 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) c = tbl[(c ^ buf[i]) & 0xFFu] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

static void write_be32(FILE* f, uint32_t v) {
    uint8_t b[4] = { (uint8_t)(v >> 24), (uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)v };
    fwrite(b, 1, 4, f);
}

static void write_chunk(FILE* f, const char type[4], const uint8_t* data, uint32_t len) {
    write_be32(f, len);
    fwrite(type, 1, 4, f);
    if (len > 0) fwrite(data, 1, len, f);
    uint32_t crc = crc32_update(0, (const uint8_t*)type, 4);
    if (len > 0) crc = crc32_update(crc, data, len);
    write_be32(f, crc);
}

int bw_capture_save_png(const char* path, int w, int h, const uint8_t* rgba_bottom_up) {
    if (!path || w <= 0 || h <= 0 || !rgba_bottom_up) return 0;
    FILE* f = fopen(path, "wb");
    if (!f) return 0;

    static const uint8_t sig[8] = { 137, 80, 78, 71, 13, 10, 26, 10 };
    fwrite(sig, 1, 8, f);

    uint8_t ihdr[13];
    ihdr[0] = (uint8_t)(w >> 24); ihdr[1] = (uint8_t)(w >> 16);
    ihdr[2] = (uint8_t)(w >> 8);  ihdr[3] = (uint8_t)w;
    ihdr[4] = (uint8_t)(h >> 24); ihdr[5] = (uint8_t)(h >> 16);
    ihdr[6] = (uint8_t)(h >> 8);  ihdr[7] = (uint8_t)h;
    ihdr[8] = 8; ihdr[9] = 6; ihdr[10] = 0; ihdr[11] = 0; ihdr[12] = 0; /* 8-bit RGBA */
    write_chunk(f, "IHDR", ihdr, 13);

    size_t row_bytes = (size_t)w * 4u + 1u;
    size_t raw_size = row_bytes * (size_t)h;
    size_t num_blocks = (raw_size + 65534u) / 65535u;
    size_t zlib_size = 2u + raw_size + num_blocks * 5u + 4u;
    uint8_t* zbuf = (uint8_t*)malloc(zlib_size);
    if (!zbuf) { fclose(f); return 0; }

    /* Build raw scanlines (top-down) and Adler-32 */
    uint8_t* raw = (uint8_t*)malloc(raw_size);
    if (!raw) { free(zbuf); fclose(f); return 0; }

    uint32_t s1 = 1, s2 = 0;
    for (int y = 0; y < h; y++) {
        uint8_t* dst = raw + (size_t)y * row_bytes;
        const uint8_t* src = rgba_bottom_up + (size_t)(h - 1 - y) * (size_t)w * 4u;
        dst[0] = 0; /* filter: None */
        memcpy(dst + 1, src, (size_t)w * 4u);
        /* Force opaque alpha (0xFF) so screenshots match the opaque Windows OpenGL framebuffer
         * instead of compositing low-alpha sky/horizon pixels against a white PNG viewer background. */
        for (int x = 0; x < w; x++) {
            dst[1 + (size_t)x * 4u + 3u] = 0xFFu;
        }
        for (size_t i = 0; i < row_bytes; i++) {
            s1 = (s1 + dst[i]) % 65521u;
            s2 = (s2 + s1) % 65521u;
        }
    }

    size_t zp = 0;
    zbuf[zp++] = 0x78; zbuf[zp++] = 0x01; /* zlib header */
    size_t off = 0;
    while (off < raw_size) {
        size_t chunk = raw_size - off;
        if (chunk > 65535u) chunk = 65535u;
        uint8_t last = (off + chunk == raw_size) ? 1u : 0u;
        zbuf[zp++] = last;
        zbuf[zp++] = (uint8_t)(chunk & 0xFFu);
        zbuf[zp++] = (uint8_t)((chunk >> 8) & 0xFFu);
        uint16_t nlen = (uint16_t)(~chunk);
        zbuf[zp++] = (uint8_t)(nlen & 0xFFu);
        zbuf[zp++] = (uint8_t)((nlen >> 8) & 0xFFu);
        memcpy(zbuf + zp, raw + off, chunk);
        zp += chunk;
        off += chunk;
    }
    uint32_t adler = (s2 << 16) | s1;
    zbuf[zp++] = (uint8_t)(adler >> 24);
    zbuf[zp++] = (uint8_t)(adler >> 16);
    zbuf[zp++] = (uint8_t)(adler >> 8);
    zbuf[zp++] = (uint8_t)adler;

    write_chunk(f, "IDAT", zbuf, (uint32_t)zp);
    write_chunk(f, "IEND", NULL, 0);

    free(raw);
    free(zbuf);
    fclose(f);
    return 1;
}
