/*
 * Pure C99 RFC 1951 Raw-DEFLATE Decompressor (min_inflate.c)
 * Clean-room implementation for InstallShield 5.1 DATA1.CAB chunk extraction.
 */
#include "launcher/min_inflate.h"
#include <string.h>

#define MAX_BITS     15
#define MAX_LCODES   288
#define MAX_DCODES   32
#define MAX_CODES    (MAX_LCODES + MAX_DCODES)

typedef struct {
    const uint8_t* in;
    size_t         in_len;
    size_t         in_pos;
    uint32_t       bitbuf;
    int            bitcnt;

    uint8_t*       out;
    size_t         out_cap;
    size_t         out_pos;
} InfState;

typedef struct {
    uint16_t count[MAX_BITS + 1];
    uint16_t symbol[MAX_LCODES];
} HuffTable;

static int inf_bits(InfState* s, int need) {
    uint32_t val = s->bitbuf;
    while (s->bitcnt < need) {
        if (s->in_pos >= s->in_len) return -1;
        val |= ((uint32_t)s->in[s->in_pos++]) << s->bitcnt;
        s->bitcnt += 8;
    }
    s->bitbuf = val >> need;
    s->bitcnt -= need;
    return (int)(val & ((1u << need) - 1u));
}

static int huff_build(HuffTable* h, const uint8_t* lengths, int n) {
    uint16_t offs[MAX_BITS + 1];
    memset(h->count, 0, sizeof(h->count));
    for (int i = 0; i < n; i++) {
        if (lengths[i] > MAX_BITS) return 0;
        h->count[lengths[i]]++;
    }
    if (h->count[0] == n) return 1; /* Empty table allowed for unused dist tree */

    int left = 1;
    for (int len = 1; len <= MAX_BITS; len++) {
        left <<= 1;
        left -= h->count[len];
        if (left < 0) return 0; /* Over-subscribed */
    }

    offs[1] = 0;
    for (int len = 1; len < MAX_BITS; len++) {
        offs[len + 1] = (uint16_t)(offs[len] + h->count[len]);
    }
    for (int sym = 0; sym < n; sym++) {
        if (lengths[sym] != 0) {
            h->symbol[offs[lengths[sym]]++] = (uint16_t)sym;
        }
    }
    return 1;
}

static int huff_decode(InfState* s, const HuffTable* h) {
    int code = 0, first = 0, index = 0;
    for (int len = 1; len <= MAX_BITS; len++) {
        int bit = inf_bits(s, 1);
        if (bit < 0) return -1;
        code |= bit;
        int count = h->count[len];
        if (code - count < first) {
            return (int)h->symbol[index + (code - first)];
        }
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    return -1;
}

static int decode_block_codes(InfState* s, const HuffTable* lencode, const HuffTable* distcode) {
    static const uint16_t k_lens[29] = {
        3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
        35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258
    };
    static const uint8_t k_lext[29] = {
        0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
        3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0
    };
    static const uint16_t k_dists[30] = {
        1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
        257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145,
        8193, 12289, 16385, 24577
    };
    static const uint8_t k_dext[30] = {
        0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
        7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13
    };

    for (;;) {
        int sym = huff_decode(s, lencode);
        if (sym < 0) return 0;
        if (sym < 256) {
            if (s->out_pos >= s->out_cap) return 0;
            s->out[s->out_pos++] = (uint8_t)sym;
        } else if (sym == 256) {
            return 1;
        } else {
            sym -= 257;
            if (sym >= 29) return 0;
            int extra = k_lext[sym] ? inf_bits(s, k_lext[sym]) : 0;
            if (extra < 0) return 0;
            size_t len = (size_t)k_lens[sym] + (size_t)extra;

            int dsym = huff_decode(s, distcode);
            if (dsym < 0 || dsym >= 30) return 0;
            int dextra = k_dext[dsym] ? inf_bits(s, k_dext[dsym]) : 0;
            if (dextra < 0) return 0;
            size_t dist = (size_t)k_dists[dsym] + (size_t)dextra;

            if (dist == 0 || dist > s->out_pos || s->out_pos + len > s->out_cap) return 0;
            while (len--) {
                s->out[s->out_pos] = s->out[s->out_pos - dist];
                s->out_pos++;
            }
        }
    }
}

static int decode_stored(InfState* s) {
    s->bitbuf = 0;
    s->bitcnt = 0;
    if (s->in_pos + 4 > s->in_len) return 0;
    uint16_t len  = (uint16_t)s->in[s->in_pos] | ((uint16_t)s->in[s->in_pos + 1] << 8);
    uint16_t nlen = (uint16_t)s->in[s->in_pos + 2] | ((uint16_t)s->in[s->in_pos + 3] << 8);
    s->in_pos += 4;
    if ((uint16_t)(~len) != nlen) return 0;
    if (s->in_pos + len > s->in_len || s->out_pos + len > s->out_cap) return 0;
    memcpy(s->out + s->out_pos, s->in + s->in_pos, len);
    s->in_pos += len;
    s->out_pos += len;
    return 1;
}

static int decode_fixed(InfState* s) {
    uint8_t lengths[288];
    int i = 0;
    for (; i < 144; i++) lengths[i] = 8;
    for (; i < 256; i++) lengths[i] = 9;
    for (; i < 280; i++) lengths[i] = 7;
    for (; i < 288; i++) lengths[i] = 8;
    HuffTable lencode, distcode;
    if (!huff_build(&lencode, lengths, 288)) return 0;
    for (i = 0; i < 30; i++) lengths[i] = 5;
    if (!huff_build(&distcode, lengths, 30)) return 0;
    return decode_block_codes(s, &lencode, &distcode);
}

static int decode_dynamic(InfState* s) {
    static const uint8_t k_order[19] = {
        16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15
    };
    int nlen  = inf_bits(s, 5);
    int ndist = inf_bits(s, 5);
    int ncode = inf_bits(s, 4);
    if (nlen < 0 || ndist < 0 || ncode < 0) return 0;
    nlen += 257;
    ndist += 1;
    ncode += 4;
    if (nlen > MAX_LCODES || ndist > MAX_DCODES) return 0;

    uint8_t clens[19];
    memset(clens, 0, sizeof(clens));
    for (int i = 0; i < ncode; i++) {
        int v = inf_bits(s, 3);
        if (v < 0) return 0;
        clens[k_order[i]] = (uint8_t)v;
    }

    HuffTable ctable;
    if (!huff_build(&ctable, clens, 19)) return 0;

    uint8_t lengths[MAX_CODES];
    int total = nlen + ndist;
    int idx = 0;
    while (idx < total) {
        int sym = huff_decode(s, &ctable);
        if (sym < 0) return 0;
        if (sym < 16) {
            lengths[idx++] = (uint8_t)sym;
        } else {
            uint8_t val = 0;
            int rep = 0;
            if (sym == 16) {
                if (idx == 0) return 0;
                val = lengths[idx - 1];
                int e = inf_bits(s, 2);
                if (e < 0) return 0;
                rep = 3 + e;
            } else if (sym == 17) {
                int e = inf_bits(s, 3);
                if (e < 0) return 0;
                rep = 3 + e;
            } else if (sym == 18) {
                int e = inf_bits(s, 7);
                if (e < 0) return 0;
                rep = 11 + e;
            } else {
                return 0;
            }
            if (idx + rep > total) return 0;
            while (rep--) lengths[idx++] = val;
        }
    }

    if (lengths[256] == 0) return 0; /* End-of-block symbol must have a code */

    HuffTable lencode, distcode;
    if (!huff_build(&lencode, lengths, nlen)) return 0;
    if (!huff_build(&distcode, lengths + nlen, ndist)) return 0;
    return decode_block_codes(s, &lencode, &distcode);
}

int bw_inflate_raw(const uint8_t* src, size_t src_len,
                   uint8_t* dst, size_t dst_cap, size_t* out_len) {
    if (!src || !dst || !out_len) return 0;
    InfState s;
    memset(&s, 0, sizeof(s));
    s.in = src;
    s.in_len = src_len;
    s.out = dst;
    s.out_cap = dst_cap;

    int last = 0;
    do {
        last = inf_bits(&s, 1);
        int type = inf_bits(&s, 2);
        if (last < 0 || type < 0) return 0;
        int ok = 0;
        if (type == 0) ok = decode_stored(&s);
        else if (type == 1) ok = decode_fixed(&s);
        else if (type == 2) ok = decode_dynamic(&s);
        if (!ok) return 0;
    } while (!last);

    *out_len = s.out_pos;
    return 1;
}
