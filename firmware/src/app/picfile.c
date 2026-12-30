/* PICTURE's pure parts: see picfile.h */
#include "lib.h"
#include "picfile.h"

/* ------------------------------------------------------------ names */

static int number_of(const char *name, const char *pre, const char *ext)
{
    int n = 0;

    for (int i = 0; i < 3; i++)
        if ((name[i] & ~0x20) != pre[i])
            return -1;
    for (int i = 3; i < 8; i++) {
        if (name[i] < '0' || name[i] > '9')
            return -1;
        n = n * 10 + name[i] - '0';
    }
    for (int i = 0; i < 4; i++)
        if ((name[8 + i] == '.' ? '.' : name[8 + i] & ~0x20) != ext[i])
            return -1;
    return name[12] || !n ? -1 : n;
}

int pic_raw_number(const char *name)
{
    return number_of(name, "RAW", ".BIN");
}

static int clamp_no(int n)
{
    return n < 0 ? 0 : n > PIC_MAX_NO ? PIC_MAX_NO : n;
}

void pic_raw_name(char *out, int n)
{
    format(out, 13, "RAW%05d.BIN", clamp_no(n));
}

void pic_side_name(char *out, int n)
{
    format(out, 13, "RAW%05d.TXT", clamp_no(n));
}

int pic_dvp_number(const char *name)
{
    return number_of(name, "DVP", ".JPG");
}

void pic_dvp_name(char *out, int n)
{
    format(out, 13, "DVP%05d.JPG", clamp_no(n));
}

int pic_is_jpg(const char *name)
{
    int n = (int)strlen(name);

    if (n < 5 || n > 12)
        return 0;
    name += n - 4;
    return name[0] == '.' && (name[1] & ~0x20) == 'J' && (name[2] & ~0x20) == 'P' &&
           (name[3] & ~0x20) == 'G';
}

/* ------------------------------------------------------------ the data */

void pic_pn(uint8_t *out, int bits)
{
    uint8_t st = 0x7F;

    for (int i = 0; i < bits; i++) {
        uint8_t b = (uint8_t)(((st >> 3) ^ (st >> 6)) & 1);

        st = (uint8_t)(((st << 1) | b) & 0x7F);
        if (!(i & 7))
            out[i >> 3] = 0;
        out[i >> 3] |= (uint8_t)(b << (i & 7));
    }
}

static uint8_t pn72[9];                 /* the scrambler's first 72 bits (its first 24: the data frame's) */

void pic_data_reset(struct pic_data *d)
{
    memset(d, 0, sizeof *d);
    d->next = -1;
    pic_pn(pn72, 72);
}

static void descramble(uint8_t *to, const uint8_t *from, int n)
{
    for (int i = 0; i < n; i++)
        to[i] = from[i] ^ pn72[i];
}

/* a voice frame's 8 data bytes (the 5th, the mitigation byte, skipped) */
static int voice_data(uint8_t *to, const uint8_t *v)
{
    memcpy(to, v, 4);
    memcpy(to + 4, v + 5, 4);
    return 8;
}

static int block_done(struct pic_data *d, int block, const uint8_t *vb)
{
    int mh = d->slow[0], x = mh & 0x0F, len, cap = block == 1 ? 28 : 20, k = 0;
    uint8_t all[28];

    switch (mh >> 4) {
    case 0x3:                           /* simple data: x bytes, 1..5 */
        if (x < 1 || x > 5) {
            d->bad_blocks++;
            return PIC_D_BAD;
        }
        memcpy(d->out, &d->slow[1], (unsigned)x);
        d->out_n = x;
        d->out_block = block;
        d->simple_bytes += (uint32_t)x;
        return PIC_D_SIMPLE;
    case 0x8:
    case 0x9:                           /* fast data */
        len = (mh >> 4) == 0x8 ? x : 16 + x;
        if (len < 1 || len > cap || (block == 1 && !d->have_v0)) {
            d->bad_blocks++;
            return PIC_D_BAD;
        }
        all[k++] = d->slow[1];
        all[k++] = d->slow[2];
        all[k++] = d->slow[4];          /* slow[3]: the guard byte */
        all[k++] = d->slow[5];
        k += voice_data(all + k, d->va);
        k += voice_data(all + k, vb);
        if (block == 1)
            k += voice_data(all + k, d->v0);
        memcpy(d->out, all, (unsigned)len);
        d->out_n = len;
        d->out_block = block;
        d->fast_blocks++;
        d->fast_bytes += (uint32_t)len;
        return PIC_D_FAST;
    default:
        d->other_blocks++;
        return PIC_D_OTHER;
    }
}

int pic_data_frame(struct pic_data *d, int n, const uint8_t raw[12])
{
    uint8_t v[9];
    int follows = n == d->next;

    if (n < 0 || n > 20) {              /* not a frame number: the block given up */
        d->next = -1;
        return PIC_D_NONE;
    }
    d->frames++;
    d->next = (n + 1) % 21;
    descramble(v, raw, 9);
    if (n == 0) {                       /* its slow data the sync: its voice block 1's */
        memcpy(d->v0, v, 9);
        d->have_v0 = 1;
        return PIC_D_NONE;
    }
    if (n == 1 && !follows)
        d->have_v0 = 0;                 /* voice 0 not this superframe's */
    if (n & 1) {                        /* a block's first half */
        descramble(d->slow, raw + 9, 3);
        memcpy(d->va, v, 9);
        return PIC_D_NONE;
    }
    if (!follows)                       /* its first half missed */
        return PIC_D_NONE;
    descramble(d->slow + 3, raw + 9, 3);
    return block_done(d, n / 2, v);
}

/* ------------------------------------------------------------ sending */

#define TX_BLOCK 20                     /* bytes a block */
#define TX_RUN   21                     /* blocks of data between two pauses */
#define TX_PAUSE 3                      /* blocks of a pause */
#define GUARD    0x83                   /* the ID-52's guard and mitigation bytes */
#define MITIGATE 0x02

enum { TX_NONE, TX_DATA, TX_VOICE, TX_IDLE, TX_OVER };

void pic_tx_begin(struct pic_tx *t, const uint8_t *p, uint32_t n)
{
    memset(t, 0, sizeof *t);
    t->p = p;
    t->n = n;
    pic_pn(pn72, 72);
}

/* a voice frame of 8 data bytes, @d 0 filler */
static void tx_voice(uint8_t v[9], const uint8_t *d)
{
    memset(v, 0, 9);
    if (d) {
        memcpy(v, d, 4);
        memcpy(v + 5, d + 4, 4);
    }
    v[4] = MITIGATE;
    descramble(v, v, 9);                /* the same both ways */
}

/* what the block about to begin is */
static void tx_plan(struct pic_tx *t)
{
    if (t->talk && t->at < t->n) {
        t->kind = TX_VOICE;
        t->run = t->rest = 0;
        return;
    }
    if (t->kind == TX_IDLE && t->rest) {        /* the pause goes on */
        t->rest--;
        return;
    }
    if (t->at >= t->n) {
        t->kind = TX_OVER;
    } else if (t->run == TX_RUN) {
        t->kind = TX_IDLE;
        t->run = t->idle = 0;
        t->rest = TX_PAUSE - 1;
    } else {
        t->kind = TX_DATA;
        t->run++;
    }
}

/* the voice frame of a block without data */
static void tx_quiet(struct pic_tx *t, const uint8_t silence[9], uint8_t v[9])
{
    static const uint8_t idle[9] = { 0xF3, 0xCF, 0x38, 0xE2, 0xC7, 0x3C, 0x11, 0x45, 0x0C };
    int i = t->idle;

    memcpy(v, t->kind == TX_IDLE && i != 2 && i != 3 ? idle : silence, 9);
    t->idle++;
}

/* the block's bytes into its frames */
static void tx_block(struct pic_tx *t)
{
    uint8_t d[TX_BLOCK];
    uint32_t left = t->n - t->at, n = left < TX_BLOCK ? left : TX_BLOCK;

    memset(t->slow, 0x66, sizeof t->slow);      /* no data */
    if (t->kind == TX_VOICE) {
        for (n = 0; n < left && n < PIC_TX_VOICE_BYTES;) {
            t->slow[1 + n] = t->p[t->at + n];
            if (t->p[t->at + n++] == '\r')      /* a packet's end: the next one in a block of its own */
                break;
        }
        t->at += n;
        t->slow[0] = (uint8_t)(0x30 + n);
        return;
    }
    if (t->kind != TX_DATA)
        return;
    memset(d, 0, sizeof d);
    memcpy(d, t->p + t->at, n);
    t->at += n;
    t->slow[0] = (uint8_t)(n > 15 ? 0x90 + n - 16 : 0x80 + n);
    t->slow[1] = d[0];
    t->slow[2] = d[1];
    t->slow[3] = GUARD;
    t->slow[4] = d[2];
    t->slow[5] = d[3];
    tx_voice(t->va, d + 4);
    tx_voice(t->vb, d + 12);
}

void pic_tx_frame(struct pic_tx *t, const uint8_t voice[9], uint8_t f[12])
{
    static const uint8_t sync[3] = { 0x55, 0x2D, 0x16 };
    uint8_t v[9];
    int k = t->k;

    memcpy(v, voice, 9);
    t->k = (k + 1) % 21;
    if (!k || ((k & 1) && k > 1))       /* block 1's is known a frame before it */
        tx_plan(t);
    if (!k) {
        memcpy(f + 9, sync, 3);
        t->over = t->kind == TX_OVER;
        if (t->kind == TX_DATA)
            tx_voice(f, 0);
        else
            tx_quiet(t, v, f);
        return;
    }
    if (k & 1)
        tx_block(t);
    if (t->kind == TX_DATA)
        memcpy(f, k & 1 ? t->va : t->vb, 9);
    else
        tx_quiet(t, v, f);
    descramble(f + 9, t->slow + (k & 1 ? 0 : 3), 3);
    if (t->kind == TX_OVER && !(k & 1))
        t->done = 1;
}

uint32_t pic_tx_frames(uint32_t n)
{
    uint32_t b = (n + TX_BLOCK - 1) / TX_BLOCK, all = b + (b ? (b - 1) / TX_RUN * TX_PAUSE : 0) + 1;

    return 2 * all + (all + 9) / 10;
}

/* ------------------------------------------------------------ the ring */

int pic_ring_put(struct pic_ring *r, int type, const uint8_t *p, int len)
{
    uint32_t wr = r->wr, room;

    if (len < 0 || len > 255)
        return -1;
    room = r->n - (wr - r->rd);
    if (room < (uint32_t)len + 2) {
        r->lost++;
        return -1;
    }
    r->buf[wr & (r->n - 1)] = (uint8_t)type;
    r->buf[(wr + 1) & (r->n - 1)] = (uint8_t)len;
    for (int i = 0; i < len; i++)
        r->buf[(wr + 2 + (uint32_t)i) & (r->n - 1)] = p[i];
    __sync_synchronize();               /* the bytes, then the count */
    r->wr = wr + 2 + (uint32_t)len;
    return 0;
}

int pic_ring_take(struct pic_ring *r, uint8_t *out, int max)
{
    uint32_t rd = r->rd, have = r->wr - rd, len;

    __sync_synchronize();
    if (have < 2)
        return 0;
    len = r->buf[(rd + 1) & (r->n - 1)];
    if (have < len + 2)
        return 0;                       /* never: records go in whole */
    if ((int)len + 2 > max) {           /* too long for @out: dropped */
        r->rd = rd + len + 2;
        return 0;
    }
    for (uint32_t i = 0; i < len + 2; i++)
        out[i] = r->buf[(rd + i) & (r->n - 1)];
    __sync_synchronize();
    r->rd = rd + len + 2;
    return (int)len + 2;
}

void pic_ring_skip(struct pic_ring *r)
{
    r->rd = r->wr;
}

/* ------------------------------------------------------------ the sidecar */

static void field(char *out, const uint8_t *in, int n)
{
    int len = n;

    while (len > 0 && (in[len - 1] == ' ' || in[len - 1] == 0))
        len--;
    for (int i = 0; i < len; i++)
        out[i] = in[i] >= 0x20 && in[i] < 0x7F ? (char)in[i] : '?';
    out[len] = 0;
}

void pic_side_header(struct pic_side *s, const uint8_t *h)
{
    field(s->rpt2, h + 3, 8);
    field(s->rpt1, h + 11, 8);
    field(s->your, h + 19, 8);
    field(s->my, h + 27, 8);
    field(s->sfx, h + 35, 4);
}

int pic_side_text(char *out, int size, const struct pic_side *s)
{
    int n = 0;

#define ADD(...) do { if (n < size) n += format(out + n, size - n, __VA_ARGS__); } while (0)
    ADD("Open705 D-STAR capture %s\r\n", s->file);
    if (s->my[0])
        ADD("From: %s%s%s\r\nTo: %s\r\nRPT1: %s\r\nRPT2: %s\r\n", s->my, s->sfx[0] ? " /" : "", s->sfx,
            s->your, s->rpt1, s->rpt2);
    else
        ADD("From: unknown (no header heard)\r\n");
    ADD("Time: %s\r\n", s->when[0] ? s->when : "unknown (no GPS time)");
    ADD("Uptime at start: %lu ms\r\n", (unsigned long)s->uptime_ms);
    ADD("Frames: %lu\r\n", (unsigned long)s->frames);
    ADD("Fast data: %lu blocks, %lu bytes\r\n", (unsigned long)s->fast_blocks, (unsigned long)s->fast_bytes);
    ADD("Simple data: %lu bytes\r\n", (unsigned long)s->simple_bytes);
    ADD("Bad blocks: %lu\r\nRecords lost: %lu\r\n", (unsigned long)s->bad_blocks, (unsigned long)s->lost);
    ADD("The call as received, for analysis; its record format:\r\n"
        "src/app/picfile.h in ShackBox. A picture in it, sent by an Icom\r\n"
        "radio, is kept beside it as DVPnnnnn.JPG.\r\n");
#undef ADD
    if (n >= size)
        n = size - 1;
    return n < 0 ? 0 : n;
}

/* ------------------------------------------------------------ the viewer */

int pic_fit(int w, int h, int vw, int vh, int *ow, int *oh)
{
    if (w <= 0 || h <= 0 || w > 4096 || h > 4096 || vw <= 0 || vh <= 0)
        return -1;
    if (w <= vw && h <= vh) {
        *ow = w;
        *oh = h;
    } else if ((uint32_t)w * (uint32_t)vh >= (uint32_t)h * (uint32_t)vw) {    /* the width decides */
        *ow = vw;
        *oh = (int)((uint32_t)h * (uint32_t)vw / (uint32_t)w);
    } else {
        *oh = vh;
        *ow = (int)((uint32_t)w * (uint32_t)vh / (uint32_t)h);
    }
    if (*ow < 1)
        *ow = 1;
    if (*oh < 1)
        *oh = 1;
    return 0;
}
