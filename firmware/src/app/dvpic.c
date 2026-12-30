/* Icom's D-STAR pictures: see dvpic.h */
#include "lib.h"
#include "dvpic.h"

#define ESC 0xEF

/* a tile not here: six blocks of nothing */
static const uint8_t grey[4] = { 0x28, 0xA2, 0x8A, 0x00 };

/* ------------------------------------------------------------ T.81 Annex K */

/* K.3 to K.6: how many codes of 1..16 bits, then their values */
static const uint8_t dc_y[16 + 12] = {
    0, 1, 5, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11,
};
static const uint8_t dc_c[16 + 12] = {
    0, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11,
};
static const uint8_t ac_y[16 + 162] = {
    0, 2, 1, 3, 3, 2, 4, 3, 5, 5, 4, 4, 0, 0, 1, 0x7D,
    0x01, 0x02, 0x03, 0x00, 0x04, 0x11, 0x05, 0x12, 0x21, 0x31, 0x41, 0x06, 0x13, 0x51, 0x61, 0x07,
    0x22, 0x71, 0x14, 0x32, 0x81, 0x91, 0xA1, 0x08, 0x23, 0x42, 0xB1, 0xC1, 0x15, 0x52, 0xD1, 0xF0,
    0x24, 0x33, 0x62, 0x72, 0x82, 0x09, 0x0A, 0x16, 0x17, 0x18, 0x19, 0x1A, 0x25, 0x26, 0x27, 0x28,
    0x29, 0x2A, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3A, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49,
    0x4A, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5A, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69,
    0x6A, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7A, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89,
    0x8A, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9A, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0xA7,
    0xA8, 0xA9, 0xAA, 0xB2, 0xB3, 0xB4, 0xB5, 0xB6, 0xB7, 0xB8, 0xB9, 0xBA, 0xC2, 0xC3, 0xC4, 0xC5,
    0xC6, 0xC7, 0xC8, 0xC9, 0xCA, 0xD2, 0xD3, 0xD4, 0xD5, 0xD6, 0xD7, 0xD8, 0xD9, 0xDA, 0xE1, 0xE2,
    0xE3, 0xE4, 0xE5, 0xE6, 0xE7, 0xE8, 0xE9, 0xEA, 0xF1, 0xF2, 0xF3, 0xF4, 0xF5, 0xF6, 0xF7, 0xF8,
    0xF9, 0xFA,
};
static const uint8_t ac_c[16 + 162] = {
    0, 2, 1, 2, 4, 4, 3, 4, 7, 5, 4, 4, 0, 1, 2, 0x77,
    0x00, 0x01, 0x02, 0x03, 0x11, 0x04, 0x05, 0x21, 0x31, 0x06, 0x12, 0x41, 0x51, 0x07, 0x61, 0x71,
    0x13, 0x22, 0x32, 0x81, 0x08, 0x14, 0x42, 0x91, 0xA1, 0xB1, 0xC1, 0x09, 0x23, 0x33, 0x52, 0xF0,
    0x15, 0x62, 0x72, 0xD1, 0x0A, 0x16, 0x24, 0x34, 0xE1, 0x25, 0xF1, 0x17, 0x18, 0x19, 0x1A, 0x26,
    0x27, 0x28, 0x29, 0x2A, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3A, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48,
    0x49, 0x4A, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5A, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68,
    0x69, 0x6A, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7A, 0x82, 0x83, 0x84, 0x85, 0x86, 0x87,
    0x88, 0x89, 0x8A, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9A, 0xA2, 0xA3, 0xA4, 0xA5,
    0xA6, 0xA7, 0xA8, 0xA9, 0xAA, 0xB2, 0xB3, 0xB4, 0xB5, 0xB6, 0xB7, 0xB8, 0xB9, 0xBA, 0xC2, 0xC3,
    0xC4, 0xC5, 0xC6, 0xC7, 0xC8, 0xC9, 0xCA, 0xD2, 0xD3, 0xD4, 0xD5, 0xD6, 0xD7, 0xD8, 0xD9, 0xDA,
    0xE2, 0xE3, 0xE4, 0xE5, 0xE6, 0xE7, 0xE8, 0xE9, 0xEA, 0xF2, 0xF3, 0xF4, 0xF5, 0xF6, 0xF7, 0xF8,
    0xF9, 0xFA,
};
/* K.1 and K.2, row by row */
static const uint8_t q_y[64] = {
    16, 11, 10, 16, 24, 40, 51, 61, 12, 12, 14, 19, 26, 58, 60, 55,
    14, 13, 16, 24, 40, 57, 69, 56, 14, 17, 22, 29, 51, 87, 80, 62,
    18, 22, 37, 56, 68, 109, 103, 77, 24, 35, 55, 64, 81, 104, 113, 92,
    49, 64, 78, 87, 103, 121, 120, 101, 72, 92, 95, 98, 112, 100, 103, 99,
};
static const uint8_t q_c[64] = {
    17, 18, 24, 47, 99, 99, 99, 99, 18, 21, 26, 66, 99, 99, 99, 99,
    24, 26, 56, 99, 99, 99, 99, 99, 47, 66, 99, 99, 99, 99, 99, 99,
    99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99,
    99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99,
};

/* ------------------------------------------------------------ a tile's MCU */

struct bits {
    const uint8_t *p;
    int n, at;                          /* bytes; the next bit */
};

/* the next bit, or -1 at the end; a byte stuffed after 0xFF is passed */
static int bit(struct bits *b)
{
    int i = b->at >> 3, v;

    if (i >= b->n)
        return -1;
    v = b->p[i] >> (7 - (b->at & 7)) & 1;
    if (!(++b->at & 7) && b->p[i] == 0xFF)
        b->at += 8;
    return v;
}

/* a code's value from @t (counts, then values), or -1 */
static int symbol(struct bits *b, const uint8_t *t)
{
    int code = 0, first = 0, k = 16;

    for (int len = 0; len < 16; len++) {
        int v = bit(b);

        if (v < 0)
            return -1;
        code = code << 1 | v;
        if (code - first < t[len])
            return t[k + code - first];
        k += t[len];
        first = (first + t[len]) << 1;
    }
    return -1;
}

/* the @n bits after a code: the value they stand for (T.81 F.2.2.1), or
 * NO_BITS at the end */
#define NO_BITS 0x7FFFFFFF
static int value(struct bits *b, int n)
{
    int v = 0;

    for (int i = 0; i < n; i++) {
        int x = bit(b);

        if (x < 0)
            return NO_BITS;
        v = v << 1 | x;
    }
    return n && v < 1 << (n - 1) ? v - (1 << n) + 1 : v;
}

/* @p's six blocks into @coef (0: only looked at), in the file's order,
 * not yet scaled: 1 if it is one whole MCU and nothing else. The packet's
 * sum of 8 bits lets a damaged one in 256 through, and one bad code would
 * end the picture there in the viewer */
static int mcu(const uint8_t *p, int n, int16_t (*coef)[64])
{
    struct bits b = { p, n, 0 };

    for (int i = 0; i < n; i++)
        if (p[i] == 0xFF && (i + 1 >= n || p[++i]))
            return 0;                   /* a marker inside */
    if (coef)
        memset(coef, 0, 6 * sizeof coef[0]);
    for (int k = 0; k < 6; k++) {
        const uint8_t *dc = k < 4 ? dc_y : dc_c, *ac = k < 4 ? ac_y : ac_c;
        int s = symbol(&b, dc), v;

        if (s < 0 || (v = value(&b, s)) == NO_BITS)
            return 0;
        if (coef)
            coef[k][0] = (int16_t)(v + (k > 0 && k < 4 ? coef[k - 1][0] : 0));     /* from the one before */
        for (int i = 1; i < 64; i++) {
            if ((s = symbol(&b, ac)) < 0)
                return 0;
            if (!s)
                break;
            i += s >> 4;
            if (i > 63 || (v = value(&b, s & 15)) == NO_BITS)
                return 0;
            if (coef)
                coef[k][i] = (int16_t)v;
        }
    }
    while (b.at & 7)                    /* filled up with ones */
        if (bit(&b) != 1)
            return 0;
    return b.at >> 3 == n;
}

/* ------------------------------------------------------------ packets */

void dvp_rx_reset(struct dvp_rx *r)
{
    r->n = -1;
    r->good = r->bad = 0;
}

int dvp_format(int format, int *w, int *h, int *quality)
{
    int q = format & 3, s = format >> 3;

    if (format < 0 || format & 4 || q > 2 || s > 2)
        return -1;
    *w = 160 << s;
    *h = 120 << s;
    *quality = 25 * (q + 1);
    return 0;
}

static int hex(int c)
{
    return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

/* a name from @i up to its comma into @out: the place after it, or -1 */
static int name(const struct dvp_rx *r, int i, char *out)
{
    int k = 0;

    for (; i < r->n && r->buf[i] != ','; i++) {
        if (k >= DVP_CALL || r->buf[i] < 0x20 || r->buf[i] > 0x7E)
            return -1;
        out[k++] = (char)r->buf[i];
    }
    out[k] = 0;
    return i < r->n ? i + 1 : -1;
}

static int packet(struct dvp_rx *r, struct dvp_tile *t)
{
    static const char tag[] = "$$Pic,";
    int i = (int)sizeof tag - 1, k, o, w, h, q;
    uint8_t sum = 0;

    if (r->n < i || memcmp(r->buf, tag, (unsigned)i))
        return 0;
    if ((k = name(r, i, t->my)) < 0 || (k = name(r, k, t->to)) < 0 || k + 4 > r->n)
        return 0;
    for (int j = i; j < k + 2; j++)
        sum = (uint8_t)(sum + r->buf[j]);
    if (hex(r->buf[k + 2]) != sum >> 4 || hex(r->buf[k + 3]) != (sum & 15))
        return 0;
    t->nn[0] = (char)r->buf[k];
    t->nn[1] = (char)r->buf[k + 1];
    t->nn[2] = 0;
    o = k += 4;
    sum = 0;
    for (int j = k; j < r->n; j++) {    /* the escapes out, in place */
        uint8_t c = r->buf[j];

        if (c == ESC) {
            if (++j >= r->n)
                return 0;
            c = r->buf[j] ^ 0x80;
        }
        r->buf[o++] = c;
        sum = (uint8_t)(sum + c);
    }
    o -= k;
    if (o < 5 || (uint8_t)(sum - r->buf[k + o - 1]) != r->buf[k + o - 1])
        return 0;
    t->format = r->buf[k];
    t->x = r->buf[k + 1];
    t->y = r->buf[k + 2];
    t->data = &r->buf[k + 3];
    t->len = o - 4;
    if (dvp_format(t->format, &w, &h, &q) || t->x >= w / 16 || t->y >= (h + 15) / 16)
        return 0;
    return mcu(t->data, t->len, 0);
}

int dvp_rx_byte(struct dvp_rx *r, uint8_t c, struct dvp_tile *t)
{
    int ok;

    if (c == '$' && r->n != 1) {
        /* "$" is escaped inside a packet: one plain begins the next */
        if (r->n > 1)
            r->bad++;
        r->buf[0] = c;
        r->n = 1;
        return 0;
    }
    if (r->n < 0)
        return 0;
    if (c != '\r') {
        if (r->n >= DVP_PACKET) {
            r->bad++;
            r->n = -1;
            return 0;
        }
        r->buf[r->n++] = c;
        return 0;
    }
    ok = packet(r, t);
    if (ok)
        r->good++;
    else
        r->bad++;
    r->n = -1;
    return ok;
}

/* ------------------------------------------------------------ the picture */

void dvp_begin(struct dvp_pic *p, const struct dvp_tile *t, uint8_t *store, uint32_t size)
{
    memset(p, 0, sizeof *p);
    memcpy(p->my, t->my, sizeof p->my);
    memcpy(p->to, t->to, sizeof p->to);
    memcpy(p->nn, t->nn, sizeof p->nn);
    p->format = t->format;
    dvp_format(p->format, &p->w, &p->h, &p->quality);
    p->cols = p->w / 16;
    p->rows = (p->h + 15) / 16;
    p->store = store;
    p->size = size;
}

int dvp_same(const struct dvp_pic *p, const struct dvp_tile *t)
{
    return p->format == t->format && !strcmp(p->my, t->my) && !strcmp(p->to, t->to) && !strcmp(p->nn, t->nn);
}

int dvp_put(struct dvp_pic *p, const struct dvp_tile *t)
{
    uint32_t *at = &p->at[t->y * p->cols + t->x];

    if (*at)
        return 0;
    if ((uint32_t)t->len > p->size - p->used) {
        p->no_room++;
        return -1;
    }
    memcpy(p->store + p->used, t->data, (unsigned)t->len);
    *at = p->used << 12 | (uint32_t)t->len;
    p->used += (uint32_t)t->len;
    p->got++;
    return 1;
}

int dvp_merge(struct dvp_pic *p, const struct dvp_pic *from)
{
    struct dvp_tile t;
    int both = 0, differ = 0, n = 0;

    if (p->format != from->format || strcmp(p->my, from->my) || strcmp(p->to, from->to) || strcmp(p->nn, from->nn))
        return -1;
    for (int i = 0; i < p->cols * p->rows; i++) {
        uint32_t a = p->at[i], c = from->at[i];

        if (!a || !c)
            continue;
        both++;
        differ += (a & 0xFFF) != (c & 0xFFF) || memcmp(p->store + (a >> 12), from->store + (c >> 12), a & 0xFFF);
    }
    if (differ * 4 > both)
        return -1;
    for (int i = 0; i < p->cols * p->rows; i++) {
        if (p->at[i] || !from->at[i])
            continue;
        t.x = (uint8_t)(i % p->cols);
        t.y = (uint8_t)(i / p->cols);
        t.data = from->store + (from->at[i] >> 12);
        t.len = (int)(from->at[i] & 0xFFF);
        n += dvp_put(p, &t) > 0;
    }
    return n;
}

/* ------------------------------------------------------------ the pixels */

/* the next place in zigzag order */
static void zigzag(int *x, int *y)
{
    if ((*x + *y) & 1) {                /* down to the left */
        if (*y == 7)
            ++*x;
        else if (*x)
            --*x, ++*y;
        else
            ++*y;
    } else {                            /* up to the right */
        if (*x == 7)
            ++*y;
        else if (*y)
            ++*x, --*y;
        else
            ++*x;
    }
}

/* @q's value at @x, @y for @quality (the usual scaling) */
static int quant(const uint8_t *q, int x, int y, int quality)
{
    int scale = quality < 50 ? 5000 / quality : 200 - 2 * quality, v = (q[8 * y + x] * scale + 50) / 100;

    return v < 1 ? 1 : v > 255 ? 255 : v;
}

static int clip(int v, int most)
{
    return v < -most ? -most : v > most ? most : v;
}

/* cos((2x + 1) u pi / 16) / 2, over sqrt 2 more for u = 0, times 8192 */
static int basis(int x, int u)
{
    static const int16_t c[9] = { 4096, 4017, 3784, 3406, 2896, 2276, 1567, 799, 0 };
    int a = (2 * x + 1) * u & 31;

    if (!u)
        return 2896;
    if (a > 16)
        a = 32 - a;
    return a > 8 ? -c[16 - a] : c[a];
}

/* a block's coefficients (the file's order) to samples around 0, by T.81
 * A.3.3 in two passes; the limits only matter for values no picture has */
static void idct(const int16_t *coef, const uint8_t *q, int quality, int16_t out[64])
{
    int f[64], x = 0, y = 0;
    int16_t w[8][8];

    for (int i = 0; i < 64; i++, zigzag(&x, &y))
        f[8 * y + x] = clip(coef[i] * quant(q, x, y, quality), 16384);
    for (int i = 0; i < 64; i++)
        w[i >> 3][i & 7] = (int16_t)basis(i >> 3, i & 7);
    for (int r = 0; r < 8; r++) {       /* the rows, 8 times too big */
        int g[8];

        for (int i = 0; i < 8; i++) {
            int s = 0;

            for (int u = 0; u < 8; u++)
                s += w[i][u] * f[8 * r + u];
            g[i] = clip((s + 512) >> 10, 60000);
        }
        memcpy(f + 8 * r, g, sizeof g);
    }
    for (int c = 0; c < 8; c++)
        for (int i = 0; i < 8; i++) {
            int s = 32768;

            for (int u = 0; u < 8; u++)
                s += w[i][u] * f[8 * u + c];
            out[8 * i + c] = (int16_t)clip(s >> 16, 255);
        }
}

static uint8_t byte(int v)
{
    return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
}

int dvp_pixels(const struct dvp_pic *p, int i, uint8_t rgb[16 * 16 * 3])
{
    static int16_t coef[6][64], s[6][64];       /* one task's: the card's */

    if (i < 0 || i >= p->cols * p->rows || !p->at[i] || !mcu(p->store + (p->at[i] >> 12), (int)(p->at[i] & 0xFFF), coef))
        return 0;
    for (int k = 0; k < 6; k++)
        idct(coef[k], k < 4 ? q_y : q_c, p->quality, s[k]);
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++, rgb += 3) {
            int l = s[(y >> 3) * 2 + (x >> 3)][8 * (y & 7) + (x & 7)] + 128, at = 8 * (y >> 1) + (x >> 1);
            int cb = s[4][at], cr = s[5][at];

            rgb[0] = byte(l + ((359 * cr + 128) >> 8));         /* JFIF: 1.402, 0.344, 0.714, 1.772 */
            rgb[1] = byte(l - ((88 * cb + 183 * cr + 128) >> 8));
            rgb[2] = byte(l + ((454 * cb + 128) >> 8));
        }
    return 1;
}

/* ------------------------------------------------------------ sending */

struct put {
    uint8_t *p;
    int n, max, bits;                   /* bytes; of the one begun */
    uint32_t acc;
};

/* the low @n bits of @v, n <= 16; a 0 stuffed after each 0xFF */
static void put_bits(struct put *o, uint32_t v, int n)
{
    o->acc = o->acc << n | (v & ((1u << n) - 1));
    for (o->bits += n; o->bits >= 8; o->bits -= 8) {
        uint8_t c = (uint8_t)(o->acc >> (o->bits - 8));

        if (o->n < o->max)
            o->p[o->n] = c;
        o->n++;
        if (c == 0xFF) {
            if (o->n < o->max)
                o->p[o->n] = 0;
            o->n++;
        }
    }
}

/* @sym's code by @t (counts, then values) */
static void put_symbol(struct put *o, const uint8_t *t, int sym)
{
    int code = 0, k = 16;

    for (int len = 1; len <= 16; len++, code <<= 1)
        for (int i = 0; i < t[len - 1]; i++, code++, k++)
            if (t[k] == sym) {
                put_bits(o, (uint32_t)code, len);
                return;
            }
}

/* @v after @run zeros: its symbol, then its bits (T.81 F.1.2) */
static void put_value(struct put *o, const uint8_t *t, int run, int v)
{
    int a = v < 0 ? -v : v, s = 0;

    while (a >> s)
        s++;
    put_symbol(o, t, run << 4 | s);
    if (s)
        put_bits(o, (uint32_t)(v < 0 ? v - 1 : v), s);
}

/* a block's samples (around 0) as quantised coefficients in the file's
 * order, by T.81 A.3.3 in two passes */
static void fdct(const int16_t in[64], const uint8_t *q, int quality, int16_t out[64])
{
    int f[64], x = 0, y = 0;
    int16_t w[8][8];

    for (int i = 0; i < 64; i++)
        w[i >> 3][i & 7] = (int16_t)basis(i >> 3, i & 7);
    for (int r = 0; r < 8; r++)         /* the rows, 64 times too big */
        for (int u = 0; u < 8; u++) {
            int s = 64;

            for (int i = 0; i < 8; i++)
                s += w[i][u] * in[8 * r + i];
            f[8 * r + u] = s >> 7;
        }
    for (int i = 0; i < 64; i++, zigzag(&x, &y)) {
        int s = 0, d = quant(q, x, y, quality) << 19;

        for (int r = 0; r < 8; r++)
            s += w[r][y] * f[8 * r + x];
        out[i] = (int16_t)(s < 0 ? -((d / 2 - s) / d) : (s + d / 2) / d);
    }
}

int dvp_encode(const uint8_t rgb[16 * 16 * 3], int quality, uint8_t *out, int max)
{
    static int16_t s[6][64];            /* one task's: the card's */
    struct put o = { out, 0, max, 0, 0 };
    int last = 0;

    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) {
            const uint8_t *p = rgb + 3 * (16 * y + x);

            s[(y >> 3) * 2 + (x >> 3)][8 * (y & 7) + (x & 7)] =
                (int16_t)(((77 * p[0] + 150 * p[1] + 29 * p[2] + 128) >> 8) - 128);
        }
    for (int y = 0; y < 8; y++)         /* JFIF's colours, each the mean of four pixels */
        for (int x = 0; x < 8; x++) {
            int c[3] = { 0, 0, 0 };

            for (int k = 0; k < 4; k++)
                for (int j = 0; j < 3; j++)
                    c[j] += rgb[3 * (16 * (2 * y + k / 2) + 2 * x + k % 2) + j];
            s[4][8 * y + x] = (int16_t)clip((-43 * c[0] - 85 * c[1] + 128 * c[2] + 512) >> 10, 127);
            s[5][8 * y + x] = (int16_t)clip((128 * c[0] - 107 * c[1] - 21 * c[2] + 512) >> 10, 127);
        }
    for (int k = 0; k < 6; k++) {
        const uint8_t *ac = k < 4 ? ac_y : ac_c;
        int16_t c[64];
        int run = 0;

        fdct(s[k], k < 4 ? q_y : q_c, quality, c);
        put_value(&o, k < 4 ? dc_y : dc_c, 0, k < 4 ? c[0] - last : c[0]);
        last = c[0];
        for (int i = 1; i < 64; i++) {
            if (!c[i]) {
                run++;
                continue;
            }
            for (; run > 15; run -= 16)
                put_symbol(&o, ac, 0xF0);
            put_value(&o, ac, run, c[i]);
            run = 0;
        }
        if (run)
            put_symbol(&o, ac, 0);
    }
    if (o.bits)                         /* filled up with ones */
        put_bits(&o, 0xFF, 8 - o.bits);
    return o.n <= max ? o.n : 0;
}

static void put_byte(struct put *o, uint8_t c)
{
    if (o->n < o->max)
        o->p[o->n] = c;
    o->n++;
}

/* @c of the binary part; escaped: the bytes the ID-52 escapes, all of
 * them and no others in every packet recorded */
static void put_escaped(struct put *o, uint8_t c)
{
    static const uint8_t esc[] = { 0x00, 0x0D, 0x11, 0x13, 0x1A, '$', ',', 0xE7, ESC, 0xFD, 0xFE, 0xFF };

    for (unsigned i = 0; i < sizeof esc; i++)
        if (c == esc[i]) {
            put_byte(o, ESC);
            c ^= 0x80;
            break;
        }
    put_byte(o, c);
}

int dvp_packet(const struct dvp_tile *t, uint8_t *out, int max)
{
    static const char hexa[] = "0123456789ABCDEF";
    struct put o = { out, 0, max, 0, 0 };
    char names[2 * DVP_CALL + 8];
    int n = format(names, sizeof names, "%s,%s,%s", t->my, t->to, t->nn);
    uint8_t sum = 0;

    for (const char *s = "$$Pic,"; *s; s++)
        put_byte(&o, (uint8_t)*s);
    for (int i = 0; i < n; i++) {
        put_byte(&o, (uint8_t)names[i]);
        sum = (uint8_t)(sum + (uint8_t)names[i]);
    }
    put_byte(&o, (uint8_t)hexa[sum >> 4]);
    put_byte(&o, (uint8_t)hexa[sum & 15]);
    put_escaped(&o, t->format);
    put_escaped(&o, t->x);
    put_escaped(&o, t->y);
    sum = (uint8_t)(t->format + t->x + t->y);
    for (int i = 0; i < t->len; i++) {
        put_escaped(&o, t->data[i]);
        sum = (uint8_t)(sum + t->data[i]);
    }
    put_escaped(&o, sum);
    put_byte(&o, '\r');
    return o.n <= max ? o.n : 0;
}

/* ------------------------------------------------------------ the comment */

static const char said_from[] = "D-STAR picture from ";

void dvp_note(struct dvp_pic *p, const char *when)
{
    format(p->note, sizeof p->note, "%s%s to %s, %d of %d parts%s%s", said_from, p->my, p->to, p->got,
           p->cols * p->rows, when[0] ? ", " : "", when);
}

/* the text from @s up to @end into @out (@size): what follows @end, or 0 */
static const char *upto(const char *s, const char *end, char *out, int size)
{
    int n = 0, e = (int)strlen(end);

    while (s[n] && memcmp(s + n, end, (unsigned)e))     /* @s ends in zeros enough */
        n++;
    if (!s[n] || n >= size)
        return 0;
    memcpy(out, s, (unsigned)n);
    out[n] = 0;
    return s + n + e;
}

static const char *number(const char *s, int *n)
{
    int k = 0;

    for (*n = 0; *s >= '0' && *s <= '9' && k < 5; s++, k++)
        *n = *n * 10 + *s - '0';
    return k ? s : 0;
}

int dvp_read_note(const uint8_t *f, int n, struct dvp_said *s)
{
    char t[DVP_NOTE + 16];
    const char *p = t;
    int at = 2, len;

    memset(s, 0, sizeof *s);
    if (n < 4 || f[0] != 0xFF || f[1] != 0xD8)
        return 0;
    for (int i = 0; i < 2; i++) {       /* the first segment, or after it */
        if (at + 4 > n || f[at] != 0xFF)
            return 0;
        len = f[at + 2] << 8 | f[at + 3];
        if (f[at + 1] == 0xFE)
            break;
        at += 2 + len;
    }
    if (at + 4 > n || f[at] != 0xFF || f[at + 1] != 0xFE)
        return 0;
    len = (f[at + 2] << 8 | f[at + 3]) - 2;
    if (len < (int)sizeof said_from || len >= DVP_NOTE || at + 4 + len > n)
        return 0;
    memset(t, 0, sizeof t);
    memcpy(t, f + at + 4, (unsigned)len);
    for (int i = 0; i < len; i++)
        if (t[i] < 0x20 || t[i] > 0x7E)
            return 0;
    if (memcmp(p, said_from, sizeof said_from - 1) ||
        !(p = upto(p + sizeof said_from - 1, " to ", s->my, sizeof s->my)) ||
        !(p = upto(p, ", ", s->to, sizeof s->to)) || !(p = number(p, &s->got)) || memcmp(p, " of ", 4) ||
        !(p = number(p + 4, &s->all)) || memcmp(p, " parts", 6) || s->got > s->all || !s->all) {
        memset(s, 0, sizeof *s);
        return 0;
    }
    if (p[6] == ',' && p[7] == ' ')
        format(s->when, sizeof s->when, "%s", p + 8);
    return 1;
}

/* ------------------------------------------------------------ the JPEG */

static uint8_t *segment(uint8_t *o, int marker, int len)
{
    *o++ = 0xFF;
    *o++ = (uint8_t)marker;
    *o++ = (uint8_t)((len + 2) >> 8);
    *o++ = (uint8_t)(len + 2);
    return o;
}

static uint8_t *copy(uint8_t *o, const void *p, int n)
{
    memcpy(o, p, (unsigned)n);
    return o + n;
}

/* a quantisation table for @quality, in zigzag order */
static uint8_t *dqt(uint8_t *o, int id, const uint8_t *q, int quality)
{
    int x = 0, y = 0;

    o = segment(o, 0xDB, 65);
    *o++ = (uint8_t)id;
    for (int i = 0; i < 64; i++, zigzag(&x, &y))
        *o++ = (uint8_t)quant(q, x, y, quality);
    return o;
}

static uint8_t *dht(uint8_t *o, int id, const uint8_t *t, int n)
{
    o = segment(o, 0xC4, 1 + n);
    *o++ = (uint8_t)id;
    return copy(o, t, n);
}

void dvp_file(struct dvp_pic *p)
{
    static const uint8_t jfif[14] = { 'J', 'F', 'I', 'F', 0, 1, 1, 0, 0, 1, 0, 1, 0, 0 };
    static const uint8_t comps[9] = { 1, 0x22, 0, 2, 0x11, 1, 3, 0x11, 1 };
    static const uint8_t scan[10] = { 3, 1, 0x00, 2, 0x11, 3, 0x11, 0, 63, 0 };
    uint8_t *o = p->head;

    *o++ = 0xFF;
    *o++ = 0xD8;
    o = copy(segment(o, 0xE0, sizeof jfif), jfif, sizeof jfif);
    if (p->note[0]) {
        int n = (int)strlen(p->note);

        o = copy(segment(o, 0xFE, n), p->note, n);
    }
    o = dqt(o, 0, q_y, p->quality);
    o = dqt(o, 1, q_c, p->quality);
    o = segment(o, 0xC0, 6 + (int)sizeof comps);
    *o++ = 8;
    *o++ = (uint8_t)(p->h >> 8);
    *o++ = (uint8_t)p->h;
    *o++ = (uint8_t)(p->w >> 8);
    *o++ = (uint8_t)p->w;
    *o++ = 3;
    o = copy(o, comps, sizeof comps);
    o = dht(o, 0x00, dc_y, sizeof dc_y);
    o = dht(o, 0x10, ac_y, sizeof ac_y);
    o = dht(o, 0x01, dc_c, sizeof dc_c);
    o = dht(o, 0x11, ac_c, sizeof ac_c);
    o = segment(o, 0xDD, 2);            /* a restart after each MCU */
    *o++ = 0;
    *o++ = 1;
    o = copy(segment(o, 0xDA, sizeof scan), scan, sizeof scan);
    p->head_n = (int)(o - p->head);
    p->piece = 0;
    p->off = 0;
}

uint32_t dvp_size(const struct dvp_pic *p)
{
    uint32_t tiles = (uint32_t)(p->cols * p->rows);

    return (uint32_t)p->head_n + p->used + (tiles - (uint32_t)p->got) * sizeof grey + 2 * tiles;
}

int dvp_read(struct dvp_pic *p, uint8_t *out, int max)
{
    int n = 0, tiles = p->cols * p->rows;

    /* the pieces: 0 the headers, then for each tile its data (odd) and
     * the marker after it (even), the last one's EOI */
    while (n < max && p->piece <= 2 * tiles) {
        int k = (p->piece - 1) / 2;
        uint8_t mark[2] = { 0xFF, (uint8_t)(k == tiles - 1 ? 0xD9 : 0xD0 + (k & 7)) };
        const uint8_t *from = mark;
        uint32_t len = 2, c;

        if (!p->piece) {
            from = p->head;
            len = (uint32_t)p->head_n;
        } else if (p->piece & 1) {
            from = p->at[k] ? p->store + (p->at[k] >> 12) : grey;
            len = p->at[k] ? p->at[k] & 0xFFF : sizeof grey;
        }
        c = len - p->off;
        if (c > (uint32_t)(max - n))
            c = (uint32_t)(max - n);
        memcpy(out + n, from + p->off, c);
        n += (int)c;
        p->off += c;
        if (p->off == len) {
            p->off = 0;
            p->piece++;
        }
    }
    return n;
}
