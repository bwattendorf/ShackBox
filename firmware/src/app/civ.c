/* CI-V (civ.h, docs/CIV.md): the frames, and the few commands a PC needs
 * to follow and tune the receiver. Nothing here changes a setting: the
 * only ways out to the radio are radio_request() and radio_want_filter,
 * as the pages tune it, and the PTT (1C 00 01/00) handed to PC TX
 * (usb_tx_cat_ptt), which keys only when the operator has turned CAT on
 * on the PC TX page, through gen_tx and tx_guard. */
#include "civ.h"
#include "radio.h"
#include "usb_tx.h"

enum { ST_IDLE, ST_PRE, ST_BODY };

void civ_init(struct civ *c, uint8_t addr, civ_writer out)
{
    uint8_t *p = (uint8_t *)c;

    for (unsigned i = 0; i < sizeof *c; i++)
        p[i] = 0;
    c->addr = civ_addr_ok(addr) ? addr : CIV_ADDR_DEFAULT;
    c->out = out;
}

int civ_addr_ok(int a)
{
    return a >= 0x01 && a <= 0xDF;
}

uint8_t civ_addr_of(int saved)
{
    return civ_addr_ok(saved) ? (uint8_t)saved : CIV_ADDR_DEFAULT;
}

uint8_t civ_addr_next(uint8_t a)
{
    /* the IC-705's, then the IC-7300, IC-9700, IC-7610, IC-7100 and IC-7000's */
    static const uint8_t list[] = { 0xA4, 0x94, 0xA2, 0x98, 0x88, 0x70 };
    int n = sizeof list / sizeof list[0];

    for (int i = 0; i < n; i++)
        if (list[i] == a)
            return list[(i + 1) % n];
    return list[0];                     /* another (the console's): back to A4 */
}

/* ------------------------------------------------------------- the data */

void civ_bcd_freq(uint32_t hz, uint8_t out[5])
{
    for (int i = 0; i < 5; i++) {
        uint8_t lo = hz % 10, hi;

        hz /= 10;
        hi = hz % 10;
        hz /= 10;
        out[i] = (uint8_t)(hi << 4 | lo);
    }
}

int64_t civ_freq_of(const uint8_t in[5])
{
    int64_t hz = 0;

    for (int i = 4; i >= 0; i--) {
        int hi = in[i] >> 4, lo = in[i] & 15;

        if (hi > 9 || lo > 9)
            return -1;
        hz = hz * 100 + hi * 10 + lo;
    }
    return hz;
}

/* Icom's mode codes, in RADIO_* order up to DV; the other digital voice
 * modes are received through FM's front end and read as FM (05); FreeDV,
 * an audio modem on the upper sideband, reads as USB (01) */
static const uint8_t mode_codes[] = {
    [RADIO_LSB] = 0x00, [RADIO_USB] = 0x01, [RADIO_CW] = 0x03, [RADIO_CWR] = 0x07,
    [RADIO_RTTY] = 0x04, [RADIO_AM] = 0x02, [RADIO_FM] = 0x05, [RADIO_WFM] = 0x06,
    [RADIO_DV] = 0x17,
};

int civ_mode_code(int mode)
{
    if (mode < 0 || mode >= RADIO_MODES)
        return -1;
    if (mode < (int)sizeof mode_codes)
        return mode_codes[mode];
    if (mode == RADIO_RTTYR)            /* RTTY-R: Icom's 08 (not in the table: its index is past the DV modes) */
        return 0x08;
    if (RADIO_MODE_FDV(mode))
        return mode_codes[RADIO_USB];
    return 0x05;
}

int civ_mode_of(int code)
{
    if (code == 0x08)                   /* RTTY-R: handled apart from the table (see civ_mode_code) */
        return RADIO_RTTYR;
    for (int m = 0; m < (int)sizeof mode_codes; m++)
        if (mode_codes[m] == code)
            return m;
    return -1;                          /* the others: none here */
}

int civ_smeter(int field)
{
    int s;

    if (field < 0)
        return 0;
    s = radio_smeter_scaled(field);     /* 0 S0, 8191 S9, 16383 S9+60 */
    if (s <= 0)
        return 0;
    if (s <= 8191)
        return s * 120 / 8191;
    if (s >= 16383)
        return 241;
    return 120 + (s - 8191) * 121 / 8192;
}

/* ----------------------------------------------------------- the replies */

static void reply(struct civ *c, uint8_t to, const uint8_t *body, int n)
{
    uint8_t f[CIV_MAX_REPLY];
    int k = 0;

    f[k++] = CIV_PREAMBLE;
    f[k++] = CIV_PREAMBLE;
    f[k++] = to;
    f[k++] = c->addr;
    for (int i = 0; i < n && k < CIV_MAX_REPLY - 1; i++)
        f[k++] = body[i];
    f[k++] = CIV_EOM;
    if (!c->out || c->out(f, k) != k)
        c->stats.dropped++;
}

static void ok(struct civ *c, uint8_t to)
{
    uint8_t b = CIV_OK;

    c->stats.ok++;
    reply(c, to, &b, 1);
}

static void ng(struct civ *c, uint8_t to)
{
    uint8_t b = CIV_NG;

    c->stats.ng++;
    reply(c, to, &b, 1);
}

/* where the radio is, or is about to be (a request not yet taken) */
static uint32_t hz_now(void)
{
    return radio_want_hz ? radio_want_hz : radio.hz;
}

static int mode_now(void)
{
    return radio_want_mode >= 0 ? radio_want_mode : radio.mode;
}

/* 05 / 00: 0 done, -1 not */
static int set_freq(const uint8_t *d, int n)
{
    int64_t hz;

    if (n != 5 || (hz = civ_freq_of(d)) <= 0 || hz > 0xFFFFFFFFll)
        return -1;
    if (!radio_can_tune((uint32_t)hz) || !radio_mode_ok(mode_now(), (uint32_t)hz))
        return -1;
    radio_request((uint32_t)hz, -1);
    return 0;
}

/* 06 / 01: the mode, and FIL1..3 if given (stock's three: in SSB the
 * ones after the two wide); 0 done, -1 not */
static int set_mode(const uint8_t *d, int n)
{
    int mode, f = -1;
    uint32_t hz = hz_now();

    if (n < 1 || n > 2 || (mode = civ_mode_of(d[0])) < 0)
        return -1;
    if (n == 2 && (d[1] < 1 || d[1] > 3))
        return -1;
    if (!radio_mode_ok(mode, hz))
        return -1;
    if (n == 2 && radio_mode_filter(mode) >= 0)
        f = d[1] - 1 + (radio_filter_count(mode) > 3 ? radio_filter_count(mode) - 3 : 0);  /* SSB: after the two wide */
    radio_request(hz, mode);
    if (f >= 0) {
        radio_want_filter = f;          /* radio_poll(): after the mode */
        radio_cp_hand = 1;              /* on a code plug channel: its own until the next pick */
    }
    return 0;
}

int civ_service_sub(int cmd, int sub)
{
    return cmd == 0x1A && sub >= 0xD0 && sub <= 0xEF;
}

static void command(struct civ *c, uint8_t from, uint8_t cmd, const uint8_t *d, int n)
{
    uint8_t b[CIV_MAX_REPLY];

    c->stats.frames++;
    if (civ_service_sub(cmd, n > 0 ? d[0] : -1)) {
        ng(c, from);                    /* stock's service commands: never, first of all */
        return;
    }
    switch (cmd) {
    case 0x00:                          /* the frequency, as a transceive frame: no reply */
        set_freq(d, n);
        return;
    case 0x01:                          /* the mode, the same */
        set_mode(d, n);
        return;
    case 0x03:                          /* read the frequency */
        if (n)
            break;
        b[0] = 0x03;
        civ_bcd_freq(radio.hz, b + 1);
        reply(c, from, b, 6);
        return;
    case 0x04: {                        /* read the mode and filter */
        int code = civ_mode_code(radio.mode), f = radio_filter_slot(radio.mode, radio.filter);

        if (n || code < 0)
            break;
        b[0] = 0x04;
        b[1] = (uint8_t)code;
        b[2] = (uint8_t)(f >= 0 && f <= 2 ? f + 1 : 1);     /* SSB's wide ones (no slot): FIL1 */
        reply(c, from, b, 3);
        return;
    }
    case 0x05:
        if (set_freq(d, n))
            break;
        ok(c, from);
        return;
    case 0x06:
        if (set_mode(d, n))
            break;
        ok(c, from);
        return;
    case 0x07:                          /* VFO mode, VFO A: what there is */
        if (n == 0 || (n == 1 && d[0] == 0x00)) {
            ok(c, from);
            return;
        }
        break;                          /* VFO B, A=B, exchange: not here */
    case 0x15:                          /* meters: read only */
        if (n == 1 && d[0] == 0x01) {
            b[0] = 0x15;
            b[1] = 0x01;
            b[2] = radio.squelch_open ? 0x01 : 0x00;
            reply(c, from, b, 3);
            return;
        }
        if (n == 1 && d[0] == 0x02) {
            int s = civ_smeter(radio.smeter);

            b[0] = 0x15;
            b[1] = 0x02;
            b[2] = (uint8_t)(s / 100);  /* 0241 as 02 41 */
            b[3] = (uint8_t)((s / 10 % 10) << 4 | s % 10);
            reply(c, from, b, 4);
            return;
        }
        break;
    case 0x19:                          /* the transceiver's ID: its address */
        if (n == 1 && d[0] == 0x00) {
            b[0] = 0x19;
            b[1] = 0x00;
            b[2] = c->addr;
            reply(c, from, b, 3);
            return;
        }
        break;
    case 0x1C:                          /* transmitting?, and the PTT for PC TX only */
        if (n == 1 && d[0] == 0x00) {
            b[0] = 0x1C;
            b[1] = 0x00;
            b[2] = radio_tx.on ? 0x01 : 0x00;
            reply(c, from, b, 3);
            return;
        }
        /* 01 on, 00 off: PC TX's own checks (usb_tx.h CAT PTT); NG unless
           the operator turned CAT on on the PC TX page */
        if (n == 2 && d[0] == 0x00 && d[1] <= 0x01 && usb_tx_cat_ptt(d[1]) == 0) {
            ok(c, from);
            return;
        }
        break;
    }
    ng(c, from);                        /* anything else, transmit's above all */
}

/* a whole frame in buf: to, from, cmd, data */
static void frame(struct civ *c)
{
    uint8_t to = c->buf[0], from = c->buf[1];

    if (c->over || c->n < 3) {
        c->stats.junk++;
        return;
    }
    /* ours only: not everyone's (00), not our own echo, and not one a
     * radio sent (a controller's address is never a radio's) */
    if (to != c->addr || from == c->addr || from == 0x00) {
        c->stats.other++;
        return;
    }
    command(c, from, c->buf[2], c->buf + 3, c->n - 3);
}

void civ_feed(struct civ *c, const uint8_t *p, int n)
{
    for (int i = 0; i < n; i++) {
        uint8_t ch = p[i];

        switch (c->st) {
        case ST_IDLE:                   /* anything but a preamble: not ours */
            if (ch == CIV_PREAMBLE)
                c->st = ST_PRE;
            break;
        case ST_PRE:
            if (ch == CIV_PREAMBLE) {
                c->st = ST_BODY;
                c->n = 0;
                c->over = 0;
            } else {
                c->st = ST_IDLE;
            }
            break;
        default:                        /* in a frame */
            if (ch == CIV_PREAMBLE) {
                if (c->n) {             /* a new frame where this one did not end */
                    c->stats.junk++;
                    c->st = ST_PRE;
                }                       /* else: more preamble, taken */
            } else if (ch == CIV_JAM) {
                c->stats.collisions++;
                c->st = ST_IDLE;
            } else if (ch == CIV_EOM) {
                frame(c);
                c->st = ST_IDLE;
            } else if (c->n < CIV_MAX_FRAME) {
                c->buf[c->n++] = ch;
            } else {
                c->over = 1;
            }
            break;
        }
    }
}
