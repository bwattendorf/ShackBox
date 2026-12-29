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

static int skip(struct bits *b, int n)
{
    while (n-- > 0)
        if (bit(b) < 0)
            return -1;
    return 0;
}

/* 1 if @p is one whole MCU and nothing else: the packet's sum of 8 bits
 * lets a damaged one in 256 through, and one bad code would end the
 * picture there in the viewer */
static int mcu_ok(const uint8_t *p, int n)
{
    struct bits b = { p, n, 0 };

    for (int i = 0; i < n; i++)
        if (p[i] == 0xFF && (i + 1 >= n || p[++i]))
            return 0;                   /* a marker inside */
    for (int k = 0; k < 6; k++) {
        const uint8_t *dc = k < 4 ? dc_y : dc_c, *ac = k < 4 ? ac_y : ac_c;
        int s = symbol(&b, dc);

        if (s < 0 || skip(&b, s))
            return 0;
        for (int i = 1; i < 64; i++) {
            if ((s = symbol(&b, ac)) < 0)
                return 0;
            if (!s)
                break;
            i += s >> 4;
            if (i > 63 || skip(&b, s & 15))
                return 0;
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
    return mcu_ok(t->data, t->len);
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

/* a quantisation table for @quality (the usual scaling), in zigzag order */
static uint8_t *dqt(uint8_t *o, int id, const uint8_t *q, int quality)
{
    int scale = quality < 50 ? 5000 / quality : 200 - 2 * quality, x = 0, y = 0;

    o = segment(o, 0xDB, 65);
    *o++ = (uint8_t)id;
    for (int i = 0; i < 64; i++) {
        int v = (q[8 * y + x] * scale + 50) / 100;

        *o++ = (uint8_t)(v < 1 ? 1 : v > 255 ? 255 : v);
        if ((x + y) & 1) {              /* down to the left */
            if (y == 7)
                x++;
            else if (x)
                x--, y++;
            else
                y++;
        } else {                        /* up to the right */
            if (x == 7)
                y++;
            else if (y)
                x++, y--;
            else
                x++;
        }
    }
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
