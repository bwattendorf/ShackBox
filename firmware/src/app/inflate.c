/* Deflate unpacked as it comes: see inflate.h */
#include "inflate.h"
#include "lib.h"

enum { S_WRAP, S_BLOCK, S_STORED, S_CODES, S_MATCH, S_END };

void inflate_init(struct inflate *z, int (*next)(void *ctx), void *ctx)
{
    memset(z, 0, sizeof *z);
    z->next = next;
    z->ctx = ctx;
}

/* @n bits (16 at most), the first the lowest; below 0 the input's end */
static int32_t take(struct inflate *z, int n)
{
    uint32_t v;

    while (z->nbits < n) {
        int c = z->next(z->ctx);

        if (c < 0)
            return z->err = INF_INPUT;
        z->bits |= (uint32_t)(c & 0xFF) << z->nbits;
        z->nbits += 8;
    }
    v = z->bits & ((1u << n) - 1);
    z->bits >>= n;
    z->nbits -= n;
    return (int32_t)v;
}

/* the code of the lengths @len[0..n): 0, or INF_BAD more codes than there
 * are; *@left the codes unused */
static int codes(struct inf_codes *h, const uint8_t *len, int n, int *left)
{
    uint16_t at[16];
    int room = 1;

    memset(h, 0, sizeof *h);
    for (int i = 0; i < n; i++)
        h->count[len[i]]++;
    h->count[0] = 0;
    for (int l = 1; l < 16; l++) {
        room = room * 2 - h->count[l];
        if (room < 0)
            return INF_BAD;
    }
    *left = room;
    at[1] = 0;
    for (int l = 1; l < 15; l++)
        at[l + 1] = (uint16_t)(at[l] + h->count[l]);
    for (int i = 0; i < n; i++)
        if (len[i])
            h->sym[at[len[i]]++] = (uint16_t)i;
    return 0;
}

/* the next symbol of @h, below 0: INF_* */
static int symbol(struct inflate *z, const struct inf_codes *h)
{
    int code = 0, first = 0, at = 0;

    for (int l = 1; l < 16; l++) {
        int32_t b = take(z, 1);

        if (b < 0)
            return b;
        code |= b;
        if (code - first < h->count[l])
            return h->sym[at + code - first];
        at += h->count[l];
        first = (first + h->count[l]) << 1;
        code <<= 1;
    }
    return z->err = INF_BAD;
}

static int fixed_codes(struct inflate *z)
{
    uint8_t len[288];
    int left;

    for (int i = 0; i < 288; i++)
        len[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
    codes(&z->lit, len, 288, &left);
    for (int i = 0; i < 30; i++)
        len[i] = 5;
    codes(&z->dst, len, 30, &left);
    return 0;
}

static int own_codes(struct inflate *z)
{
    static const uint8_t order[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
    uint8_t len[320];
    int32_t nl = take(z, 5), nd = nl < 0 ? nl : take(z, 5), nc = nd < 0 ? nd : take(z, 4);
    int left, n = 0;

    if (nc < 0)
        return z->err;
    nl += 257, nd += 1, nc += 4;
    if (nl > 286 || nd > 30)
        return z->err = INF_BAD;
    memset(len, 0, sizeof len);
    for (int i = 0; i < nc; i++) {
        int32_t v = take(z, 3);

        if (v < 0)
            return z->err;
        len[order[i]] = (uint8_t)v;
    }
    if (codes(&z->lit, len, 19, &left) || left)
        return z->err = INF_BAD;
    while (n < nl + nd) {
        int s = symbol(z, &z->lit), prev = 0;
        int32_t k;

        if (s < 0)
            return z->err;
        if (s < 16) {
            len[n++] = (uint8_t)s;
            continue;
        }
        if (s == 16) {
            if (!n)
                return z->err = INF_BAD;
            prev = len[n - 1];
        }
        k = s == 16 ? take(z, 2) : s == 17 ? take(z, 3) : take(z, 7);
        if (k < 0)
            return z->err;
        k += s == 18 ? 11 : 3;
        if (n + k > nl + nd)
            return z->err = INF_BAD;
        while (k--)
            len[n++] = (uint8_t)prev;
    }
    if (!len[256])                      /* no end of the block */
        return z->err = INF_BAD;
    /* the distances: none at all, or one code of one bit, may leave codes unused */
    if (codes(&z->dst, len + nl, nd, &left) || (left && left != 1 << 15 && !(left == 1 << 14 && z->dst.count[1] == 1)))
        return z->err = INF_BAD;
    if (codes(&z->lit, len, nl, &left) || left)
        return z->err = INF_BAD;
    return 0;
}

static int block(struct inflate *z)
{
    int32_t kind;

    if (z->last) {
        z->state = S_END;
        return 0;
    }
    if ((z->last = take(z, 1)) < 0 || (kind = take(z, 2)) < 0)
        return z->err;
    if (kind == 0) {
        int32_t n, inv;

        z->bits >>= z->nbits & 7;       /* to the next whole byte */
        z->nbits -= z->nbits & 7;
        if ((n = take(z, 16)) < 0 || (inv = take(z, 16)) < 0)
            return z->err;
        if ((n ^ inv) != 0xFFFF)
            return z->err = INF_BAD;
        z->len = (uint32_t)n;
        z->state = S_STORED;
        return 0;
    }
    if (kind == 3)
        return z->err = INF_BAD;
    if (kind == 1 ? fixed_codes(z) : own_codes(z))
        return z->err;
    z->state = S_CODES;
    return 0;
}

static void put(struct inflate *z, uint8_t *out, uint32_t *n, uint8_t c)
{
    z->win[z->at] = c;
    z->at = (z->at + 1) & (INF_WINDOW - 1);
    z->total++;
    out[(*n)++] = c;
}

int inflate_read(struct inflate *z, uint8_t *out, uint32_t room)
{
    static const uint16_t lbase[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67,
                                        83, 99, 115, 131, 163, 195, 227, 258 };
    static const uint8_t lmore[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5,
                                       5, 5, 0 };
    static const uint16_t dbase[30] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513,
                                        769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577 };
    uint32_t n = 0;

    if (room > 0x7fffffffu)
        room = 0x7fffffffu;
    while (n < room && !z->err && z->state != S_END) {
        int s;
        int32_t v;

        switch (z->state) {
        case S_WRAP: {
            int32_t a = take(z, 8), b = a < 0 ? a : take(z, 8);

            if (b < 0)
                break;
            if ((a & 15) != 8 || a >> 4 > 7 || (a << 8 | b) % 31 || b & 0x20)
                z->err = INF_BAD;       /* not zlib's, or a dictionary asked for */
            z->state = S_BLOCK;
            break;
        }
        case S_BLOCK:
            block(z);
            break;
        case S_STORED:
            if (!z->len) {
                z->state = S_BLOCK;
                break;
            }
            if ((v = take(z, 8)) < 0)
                break;
            z->len--;
            put(z, out, &n, (uint8_t)v);
            break;
        case S_CODES:
            if ((s = symbol(z, &z->lit)) < 0)
                break;
            if (s < 256) {
                put(z, out, &n, (uint8_t)s);
                break;
            }
            if (s == 256) {
                z->state = S_BLOCK;
                break;
            }
            if ((s -= 257) >= 29) {
                z->err = INF_BAD;
                break;
            }
            if ((v = take(z, lmore[s])) < 0)
                break;
            z->len = lbase[s] + (uint32_t)v;
            if ((s = symbol(z, &z->dst)) < 0)
                break;
            if (s >= 30) {
                z->err = INF_BAD;
                break;
            }
            if ((v = take(z, s < 2 ? 0 : s / 2 - 1)) < 0)
                break;
            z->dist = dbase[s] + (uint32_t)v;
            if (z->dist > z->total || z->dist > INF_WINDOW) {
                z->err = INF_BAD;       /* before the first byte */
                break;
            }
            z->state = S_MATCH;
            break;
        default:                        /* S_MATCH */
            put(z, out, &n, z->win[(z->at - z->dist) & (INF_WINDOW - 1)]);
            if (!--z->len)
                z->state = S_CODES;
            break;
        }
    }
    return n ? (int)n : z->err;
}
