/* CI-V (civ.h, docs/CIV.md): the frames, and the few commands a PC needs
 * to follow and tune the receiver. The only ways out to the radio are
 * radio_request_hz() and _mode(), as the pages tune it, the AF/RF-SQL
 * knob's three levels (set_level), and the PTT (1C 00 01/00) handed to PC TX
 * (usb_tx_cat_ptt) or MOD Input (mod_in_pc_ptt), which key only when the operator has turned CAT on
 * on the PC TX page, through gen_tx and tx_guard. */
#include "civ.h"
#include "radio.h"
#include "mod_in.h"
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

/* 05 / 00: 0 done, -1 not */
static int set_freq(const uint8_t *d, int n)
{
    int64_t hz;

    if (n != 5 || (hz = civ_freq_of(d)) <= 0 || hz > 0xFFFFFFFFll)
        return -1;
    if (!radio_can_tune((uint32_t)hz) || !radio_request_hz((uint32_t)hz))       /* in the mode just asked, too */
        return -1;
    return 0;
}

/* 06 / 01: the mode, and FIL1..3 if given (stock's three: in SSB the
 * ones after the two wide); 0 done, -1 not */
static int set_mode(const uint8_t *d, int n)
{
    int mode, f = -1;

    if (n < 1 || n > 2 || (mode = civ_mode_of(d[0])) < 0)
        return -1;
    if (n == 2 && (d[1] < 1 || d[1] > 3))
        return -1;
    if (n == 2 && radio_mode_filter(mode) >= 0)
        f = d[1] - 1 + (radio_filter_count(mode) > 3 ? radio_filter_count(mode) - 3 : 0);  /* SSB: after the two wide */
    if (!radio_request_mode(mode, f))   /* there or not: where the radio is as it is asked; the filter with it */
        return -1;
    return 0;
}

/* 14 01..03: the AF gain (the headset's own while it alone has the audio),
 * the RF gain and SQL, 0..255, the last asked: the AF/RF-SQL knob's own
 * (radio_ui.c); -1 another level */
static int level(int sub)
{
    int want;

    switch (sub) {
    case 0x01:
        if (radio_af_is_bt())
            return (want = radio_want_bt_volume) >= 0 ? want : radio.bt_volume;
        return (want = radio_want_volume) >= 0 ? want : radio.volume;
    case 0x02:
        return (want = radio_want_rf_gain) >= 0 ? want : radio.rf_gain;
    case 0x03:
        return radio.sql;
    }
    return -1;
}

/* ... and set to the four digits at @d (02 55: 255), as the knob sets them,
 * saved with them (main.c put_dials); 0 done, -1 not */
static int set_level(int sub, const uint8_t *d)
{
    int v;

    if ((d[0] & 15) > 9 || d[0] >> 4 > 9 || (d[1] & 15) > 9 || d[1] >> 4 > 9)
        return -1;
    v = (d[0] >> 4) * 1000 + (d[0] & 15) * 100 + (d[1] >> 4) * 10 + (d[1] & 15);
    if (v > 255 || sub < 0x01 || sub > 0x03)
        return -1;
    if (sub == 0x03)
        radio_sql(v);
    else if (sub == 0x02)
        radio_want_rf_gain = v;
    else if (radio_af_is_bt())
        radio_want_bt_volume = v;
    else
        radio_want_volume = v;
    return 0;
}

/* @v (0..9999) as two bytes of four digits: 0241 is 02 41 */
static void bcd4(int v, uint8_t out[2])
{
    out[0] = (uint8_t)((v / 1000) << 4 | v / 100 % 10);
    out[1] = (uint8_t)((v / 10 % 10) << 4 | v % 10);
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
    case 0x14:                          /* levels: AF, RF gain and SQL; the others, transmit's among them, not here */
        if (n == 1 && level(d[0]) >= 0) {
            b[0] = 0x14;
            b[1] = d[0];
            bcd4(level(d[0]), b + 2);
            reply(c, from, b, 4);
            return;
        }
        if (n == 3 && set_level(d[0], d + 1) == 0) {
            ok(c, from);
            return;
        }
        break;
    case 0x15:                          /* meters: read only */
        if (n == 1 && (d[0] == 0x01 || d[0] == 0x05)) {     /* 05: the tone squelch counted; 01 here too */
            b[0] = 0x15;
            b[1] = d[0];
            b[2] = radio.squelch_open ? 0x01 : 0x00;
            reply(c, from, b, 3);
            return;
        }
        if (n == 1 && d[0] == 0x02) {
            b[0] = 0x15;
            b[1] = 0x02;
            bcd4(civ_smeter(radio.smeter), b + 2);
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
    case 0x1C:                          /* transmitting?, and the PTT for PC TX or MOD Input */
        if (n == 1 && d[0] == 0x00) {
            b[0] = 0x1C;
            b[1] = 0x00;
            b[2] = radio_tx.on ? 0x01 : 0x00;
            reply(c, from, b, 3);
            return;
        }
        /* 01 on, 00 off: PC TX's own checks (usb_tx.h CAT PTT); NG unless
           the operator turned CAT on on the PC TX page */
        if (n == 2 && d[0] == 0x00 && d[1] <= 0x01) {
            int took = usb_tx_cat_ptt(d[1]) == 0;

            /* MOD Input at USB: the PTT with the PC's sound (mod_in.h), but
               never past PC TX's limits while its CAT is on; the let-go to
               both */
            if (!d[1] || (!took && !usb_tx_cat_allowed()))
                took |= mod_in_pc_ptt(d[1]) == 0;
            if (took) {
                ok(c, from);
                return;
            }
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
