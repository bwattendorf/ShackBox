/* CI-V (app/civ.c, app/civ_usb.c; docs/CIV.md): the frames as Icom's CI-V
 * reference lays them out, the parser against garbage, frames in pieces,
 * other addresses, our own echo, collisions (FC) and frames too long;
 * each command's reply bytes; the levels (14 01..03) the knob's own; the receive tuning it asks for, inside what
 * the radio can tune; every command that would key or touch transmit
 * answered NG with nothing asked of the radio, and a sweep of every
 * command and sub-command and a stream of random bytes that never tune
 * outside the radio's range, never touch the transmit state and never
 * crash; a reply that does not fit goes nowhere (never half a frame); the
 * setting's byte (OFF unless exactly ON) and the port turned on and off,
 * the USB cable attached again each time. The radio is stood in for: what
 * civ.c may call is all below, and none of it keys.
 *
 * The PTT (1C 00 01 / 00, Bruce 2026-12-18: PC TX only) goes to PC TX's
 * usb_tx_cat_ptt, stood in for here (test_usb_tx checks what it does):
 * answered OK only when it takes it, NG otherwise (CAT not on: the
 * default); no other value, length or sub-command reaches it, and civ.c
 * itself touches nothing of the transmit state. */
#include <stdio.h>
#include <stdlib.h>
#include "host.h"
#include "radio.h"
/* another task's turn right after civ.c's request */
static void (*after_mode)(void);
#define radio_request_mode(mode, f) (after_mode ? asked_then(mode, f) : (radio_request_mode)(mode, f))
static int asked_then(int mode, int f);
#include "../app/civ.c"
#undef radio_request_mode
#include "../app/civ_usb.c"

/* ------------------------------------------------- the radio, stood in for */

struct radio_state radio;
struct radio_tx_state radio_tx;
#include "radio_req.h"                  /* radio.c's own requests */
#define requests ((int)radio_want_seq)  /* the calls since fresh() */
#define req_hz radio_want_hz
#define req_mode radio_want_mode
static int dv_ok;                       /* the digital voice modes' program there */

/* a model of radio_band.c's radio_can_tune (tested there itself, in both
 * builds): 30 kHz up to but not including 470 MHz, a hole modelled; with
 * @model_800 one frequency above 470 MHz open, as the 800 MHz option opens
 * some, and the cellular segments never. CI-V must refuse what this
 * refuses, and ask nothing of the radio for it. */
static int model_800;

int radio_can_tune(uint32_t hz)
{
    if ((hz >= 824000000u && hz <= 849000000u) || (hz >= 869000000u && hz <= 894000000u))
        return 0;
    if (model_800 && hz == 860000000u)
        return 1;
    return hz >= 30000 && hz < 470000000 && !(hz > 200000000 && hz < 200000100);
}

int radio_mode_ok(int mode, uint32_t hz)
{
    if (mode < 0 || mode >= RADIO_MODES || !radio_can_tune(hz) || mode == RADIO_CWR)
        return 0;
    return RADIO_MODE_DV(mode) ? dv_ok : 1;
}

static int asked_then(int mode, int f)
{
    int r = radio_request_mode(mode, f);

    if (after_mode)
        after_mode();
    return r;
}

/* another task's turn, while a command is worked out */
static void (*meanwhile)(void);

int radio_mode_filter(int mode)
{
    if (meanwhile)
        meanwhile();
    return mode == RADIO_WFM || RADIO_MODE_DV(mode) ? -1 : 1;
}

/* as radio.c's: SSB five (two wide before stock's three), DV one, WFM none */
int radio_filter_count(int mode)
{
    return mode == RADIO_WFM ? 0 : RADIO_MODE_DV(mode) ? 1 : mode == RADIO_LSB || mode == RADIO_USB ? 5 : 3;
}

int radio_filter_slot(int mode, int f)
{
    int n = radio_filter_count(mode);

    if (f < 0 || f >= n)
        return -1;
    return n < 3 ? f : f - (n - 3) >= 0 ? f - (n - 3) : -1;
}

int radio_smeter_scaled(int m)
{
    return m;                           /* the field as the scaled value, for the sums */
}

/* the levels, as radio.c takes them (radio_poll(), radio_sql()) */
volatile int radio_want_volume = -1, radio_want_bt_volume = -1, radio_want_rf_gain = -1;
static int bt_alone;                    /* the headset alone has the audio */

int radio_af_is_bt(void)
{
    return bt_alone;
}

void radio_sql(int v)
{
    radio.sql = v < 0 ? 0 : v > 255 ? 255 : v;
}

/* PC TX's CAT PTT (usb_tx.c), stood in for: whether CAT is on, the calls */
static int cat_allowed, cat_on_page, cat_calls, cat_last = -1;

int usb_tx_cat_ptt(int ptt)
{
    cat_calls++;
    cat_last = ptt;
    return cat_allowed ? 0 : -1;
}

int usb_tx_cat_allowed(void)
{
    return cat_on_page;
}

/* MOD Input's PTT (mod_in.c), stood in for */
static int mod_takes, mod_calls, mod_last = -1;

int mod_in_pc_ptt(int on)
{
    mod_calls++;
    mod_last = on;
    return mod_takes ? 0 : -1;
}

/* ------------------------------------------------- the PC on the line */

static uint8_t got[4096];
static int got_n;
static int room = 1 << 30;              /* what the writer takes */
static int partial;                     /* a write of less than a whole reply */

static int pc(const void *p, int n)
{
    if (n > room)
        return 0;
    if (n < 6 || ((const uint8_t *)p)[n - 1] != CIV_EOM)
        partial++;
    for (int i = 0; i < n && got_n < (int)sizeof got; i++)
        got[got_n++] = ((const uint8_t *)p)[i];
    return n;
}

static struct civ c;

static void fresh(void)
{
    civ_init(&c, CIV_ADDR_DEFAULT, pc);
    got_n = 0;
    room = 1 << 30;
    radio_want_seq = want_done = named_seq = 0;
    radio_want_hz = 0;
    radio_want_mode = -1;
    radio_want_filter = radio_filter_before = -1;
    radio_cp_hand = 0;
    radio.hz = 14074000;
    radio.mode = RADIO_USB;
    radio.filter = 3;                   /* 2.4k, stock's FIL2 */
    radio.smeter = 0x100;
    radio.squelch_open = 0;
    radio.volume = 40;
    radio.bt_volume = 60;
    radio.rf_gain = 255;
    radio.sql = 0;
    radio_want_volume = radio_want_bt_volume = radio_want_rf_gain = -1;
    bt_alone = 0;
    radio_tx.on = 0;
}

static void feed(const uint8_t *p, int n)
{
    civ_feed(&c, p, n);
}

#define FEED(...) do { const uint8_t f_[] = { __VA_ARGS__ }; feed(f_, sizeof f_); } while (0)

/* the replies so far are exactly @want */
static int replied(const uint8_t *want, int n)
{
    if (got_n != n)
        return 0;
    for (int i = 0; i < n; i++)
        if (got[i] != want[i])
            return 0;
    return 1;
}

#define REPLIED(...) do { const uint8_t w_[] = { __VA_ARGS__ }; CHECK(replied(w_, sizeof w_)); } while (0)
#define OK_FRAME  0xFE, 0xFE, 0xE0, 0xA4, 0xFB, 0xFD
#define NG_FRAME  0xFE, 0xFE, 0xE0, 0xA4, 0xFA, 0xFD

/* ------------------------------------------------------------ the data */

static void test_bcd(void)
{
    uint8_t b[5];

    civ_bcd_freq(14074000, b);          /* 0014 074 000 Hz: 00 40 07 14 00 */
    CHECK(b[0] == 0x00 && b[1] == 0x40 && b[2] == 0x07 && b[3] == 0x14 && b[4] == 0x00);
    civ_bcd_freq(145500000, b);
    CHECK(b[0] == 0x00 && b[1] == 0x00 && b[2] == 0x50 && b[3] == 0x45 && b[4] == 0x01);
    civ_bcd_freq(470000000, b);
    CHECK(b[0] == 0x00 && b[1] == 0x00 && b[2] == 0x00 && b[3] == 0x70 && b[4] == 0x04);
    civ_bcd_freq(1234567890, b);
    CHECK(b[0] == 0x90 && b[1] == 0x78 && b[2] == 0x56 && b[3] == 0x34 && b[4] == 0x12);
    CHECK_EQ(civ_freq_of(b), 1234567890);
    srand(705);
    for (int i = 0; i < 100000; i++) {
        uint32_t hz = (uint32_t)rand() % 1000000000u;

        civ_bcd_freq(hz, b);
        if (civ_freq_of(b) != hz) {
            CHECK_EQ(civ_freq_of(b), hz);
            break;
        }
    }
    for (int k = 0; k < 5; k++)         /* a nibble over 9 anywhere: not a number */
        for (int bad = 0; bad < 2; bad++) {
            civ_bcd_freq(14074000, b);
            b[k] = bad ? (uint8_t)(b[k] | 0x0A) : (uint8_t)(b[k] | 0xA0);
            CHECK_EQ(civ_freq_of(b), -1);
        }
}

static void test_modes_and_meter(void)
{
    static const int code[RADIO_MODES] = { 0x00, 0x01, 0x03, 0x07, 0x04, 0x02, 0x05, 0x06, 0x17,
                                           0x05, 0x05, 0x05, 0x05, 0x05, 0x05,
                                           0x08 /* RTTY-R */, 0x01 /* FreeDV: USB */ };

    for (int m = 0; m < RADIO_MODES; m++)
        CHECK_EQ(civ_mode_code(m), code[m]);
    CHECK_EQ(civ_mode_code(-1), -1);
    CHECK_EQ(civ_mode_code(RADIO_MODES), -1);
    for (int m = 0; m <= RADIO_DV; m++)
        CHECK_EQ(civ_mode_of(code[m]), m);
    CHECK_EQ(civ_mode_of(0x08), RADIO_RTTYR);   /* RTTY-R: handled apart from the table */
    CHECK_EQ(civ_mode_of(0x12), -1);
    CHECK_EQ(civ_mode_of(0xFF), -1);

    CHECK_EQ(civ_smeter(-1), 0);
    CHECK_EQ(civ_smeter(0), 0);
    CHECK_EQ(civ_smeter(8191), 120);    /* S9: 0120 */
    CHECK_EQ(civ_smeter(16383), 241);   /* S9+60: 0241 */
    CHECK_EQ(civ_smeter(99999), 241);
    CHECK_EQ(civ_smeter(4096), 60);
    for (int s = 0, last = 0; s <= 16383; s++) {
        int v = civ_smeter(s);

        if (v < last || v > 241) {
            CHECK(v >= last && v <= 241);
            break;
        }
        last = v;
    }
}

static void test_addr(void)
{
    uint8_t a = CIV_ADDR_DEFAULT;

    CHECK_EQ(civ_addr_of(0), 0xA4);     /* older files, a reset */
    CHECK_EQ(civ_addr_of(0xE0), 0xA4);  /* a controller's */
    CHECK_EQ(civ_addr_of(0xFE), 0xA4);
    CHECK_EQ(civ_addr_of(0x94), 0x94);
    CHECK_EQ(civ_addr_of(0x01), 0x01);
    CHECK_EQ(civ_addr_of(0xDF), 0xDF);
    CHECK_EQ(civ_addr_of(-1), 0xA4);
    CHECK_EQ(civ_addr_of(300), 0xA4);
    for (int i = 0; i < 6; i++) {       /* the menu's round, back to A4 */
        a = civ_addr_next(a);
        CHECK(civ_addr_ok(a));
    }
    CHECK_EQ(a, 0xA4);
    CHECK_EQ(civ_addr_next(0x42), 0xA4);
    civ_init(&c, 0x00, pc);             /* not an address: A4 */
    CHECK_EQ(c.addr, 0xA4);
}

/* ------------------------------------------------------------ the frames */

static void test_frames(void)
{
    uint8_t r[64];

    /* the reference's example: read the frequency */
    fresh();
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x03, 0xFD);
    REPLIED(0xFE, 0xFE, 0xE0, 0xA4, 0x03, 0x00, 0x40, 0x07, 0x14, 0x00, 0xFD);
    CHECK_EQ(c.stats.frames, 1);

    /* garbage first (no FE in it), and a lone FE in it */
    fresh();
    FEED(0x00, 0x12, 0xFD, 0xFB, 0xFC, 0x55, 0xFE, 0x12, 0x03, 0xFD);
    CHECK_EQ(got_n, 0);
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x03, 0xFD);
    CHECK_EQ(got_n, 11);

    /* one byte at a time, and in every split of two */
    fresh();
    {
        static const uint8_t f[] = { 0xFE, 0xFE, 0xA4, 0xE0, 0x03, 0xFD };

        for (unsigned i = 0; i < sizeof f; i++)
            feed(f + i, 1);
        CHECK_EQ(got_n, 11);
        for (unsigned cut = 0; cut <= sizeof f; cut++) {
            got_n = 0;
            feed(f, cut);
            feed(f + cut, sizeof f - cut);
            CHECK_EQ(got_n, 11);
        }
    }

    /* more preamble than two: taken */
    fresh();
    FEED(0xFE, 0xFE, 0xFE, 0xFE, 0xFE, 0xA4, 0xE0, 0x03, 0xFD);
    CHECK_EQ(got_n, 11);

    /* not ours: another radio's, everyone's (00), our own echo, from 00 */
    fresh();
    FEED(0xFE, 0xFE, 0x94, 0xE0, 0x03, 0xFD);
    FEED(0xFE, 0xFE, 0x00, 0xE0, 0x03, 0xFD);
    FEED(0xFE, 0xFE, 0xE0, 0xA4, 0x03, 0x00, 0x40, 0x07, 0x14, 0x00, 0xFD);    /* our reply, echoed */
    FEED(0xFE, 0xFE, 0xA4, 0xA4, 0x03, 0xFD);
    FEED(0xFE, 0xFE, 0xA4, 0x00, 0x03, 0xFD);
    FEED(0xFE, 0xFE, 0xA4, 0x00, 0x05, 0x00, 0x00, 0x00, 0x07, 0x00, 0xFD);
    CHECK_EQ(got_n, 0);
    CHECK_EQ(requests, 0);
    CHECK_EQ(c.stats.other, 6);

    /* a collision: the jammer code drops the frame, the next is taken */
    fresh();
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x05, 0x00, 0x00, 0xFC, 0x07, 0x00, 0xFD);
    CHECK_EQ(got_n, 0);
    CHECK_EQ(requests, 0);
    CHECK_EQ(c.stats.collisions, 1);
    FEED(0xFC, 0xFC, 0xFC, 0xFD);
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x03, 0xFD);
    CHECK_EQ(got_n, 11);

    /* too short: dropped */
    fresh();
    FEED(0xFE, 0xFE, 0xFD);
    FEED(0xFE, 0xFE, 0xA4, 0xFD);
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0xFD);
    CHECK_EQ(got_n, 0);
    CHECK_EQ(c.stats.junk, 3);

    /* a new frame where one did not end: the first dropped */
    fresh();
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x05, 0x00, 0x00, 0xFE, 0xFE, 0xA4, 0xE0, 0x03, 0xFD);
    CHECK_EQ(got_n, 11);
    CHECK_EQ(requests, 0);
    CHECK_EQ(c.stats.junk, 1);

    /* the longest kept (CIV_MAX_FRAME bytes) is answered (NG: no such
     * command); one byte more and it is dropped whole, however long */
    for (int extra = 0; extra < 3; extra++) {
        int n = 0;

        fresh();
        r[n++] = 0xFE;
        r[n++] = 0xFE;
        r[n++] = 0xA4;
        r[n++] = 0xE0;
        r[n++] = 0x1A;
        while (n < 2 + CIV_MAX_FRAME + (extra ? extra * 10 - 9 : 0))
            r[n++] = 0x05;
        r[n++] = 0xFD;
        feed(r, n);
        if (!extra) {
            REPLIED(NG_FRAME);
        } else {
            CHECK_EQ(got_n, 0);
            CHECK_EQ(c.stats.junk, 1);
        }
        got_n = 0;
        FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x03, 0xFD);   /* and the next is fine */
        CHECK_EQ(got_n, 11);
    }

    /* a reply that does not fit is not sent, not even in part */
    fresh();
    room = 10;
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x03, 0xFD);
    CHECK_EQ(got_n, 0);
    CHECK_EQ(c.stats.dropped, 1);
    room = 1 << 30;
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x03, 0xFD);
    CHECK_EQ(got_n, 11);
    civ_init(&c, 0xA4, 0);              /* no writer at all: counted, no crash */
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x03, 0xFD);
    CHECK_EQ(c.stats.dropped, 1);
}

/* ------------------------------------------------------------ the commands */

static void test_read(void)
{
    fresh();
    radio.hz = 145500000;
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x03, 0xFD);
    REPLIED(0xFE, 0xFE, 0xE0, 0xA4, 0x03, 0x00, 0x00, 0x50, 0x45, 0x01, 0xFD);

    fresh();                            /* another controller's address: the reply to it */
    FEED(0xFE, 0xFE, 0xA4, 0xE1, 0x03, 0xFD);
    REPLIED(0xFE, 0xFE, 0xE1, 0xA4, 0x03, 0x00, 0x40, 0x07, 0x14, 0x00, 0xFD);

    fresh();
    radio.mode = RADIO_CW;
    radio.filter = 2;
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x04, 0xFD);
    REPLIED(0xFE, 0xFE, 0xE0, 0xA4, 0x04, 0x03, 0x03, 0xFD);
    got_n = 0;
    radio.mode = RADIO_WFM;
    radio.filter = -1;                  /* none: FIL1 */
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x04, 0xFD);
    REPLIED(0xFE, 0xFE, 0xE0, 0xA4, 0x04, 0x06, 0x01, 0xFD);
    got_n = 0;
    radio.mode = RADIO_DMR;             /* through FM's front end: FM */
    radio.filter = 0;
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x04, 0xFD);
    REPLIED(0xFE, 0xFE, 0xE0, 0xA4, 0x04, 0x05, 0x01, 0xFD);
    got_n = 0;
    /* SSB: stock's FIL1..3 after the two wide (5.0k, 4.0k: FIL1) */
    radio.mode = RADIO_USB;
    radio.filter = 3;                   /* 2.4k */
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x04, 0xFD);
    REPLIED(0xFE, 0xFE, 0xE0, 0xA4, 0x04, 0x01, 0x02, 0xFD);
    got_n = 0;
    radio.filter = 4;                   /* 1.8k */
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x04, 0xFD);
    REPLIED(0xFE, 0xFE, 0xE0, 0xA4, 0x04, 0x01, 0x03, 0xFD);
    got_n = 0;
    radio.filter = 0;                   /* 5.0k */
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x04, 0xFD);
    REPLIED(0xFE, 0xFE, 0xE0, 0xA4, 0x04, 0x01, 0x01, 0xFD);
    got_n = 0;
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x03, 0x00, 0xFD);    /* a read with data: NG */
    REPLIED(NG_FRAME);

    fresh();
    radio.smeter = 8191;
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x15, 0x02, 0xFD);
    REPLIED(0xFE, 0xFE, 0xE0, 0xA4, 0x15, 0x02, 0x01, 0x20, 0xFD);
    got_n = 0;
    radio.smeter = 16383;
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x15, 0x02, 0xFD);
    REPLIED(0xFE, 0xFE, 0xE0, 0xA4, 0x15, 0x02, 0x02, 0x41, 0xFD);
    got_n = 0;
    radio.smeter = -1;                  /* none yet: S0 */
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x15, 0x02, 0xFD);
    REPLIED(0xFE, 0xFE, 0xE0, 0xA4, 0x15, 0x02, 0x00, 0x00, 0xFD);
    got_n = 0;
    radio.squelch_open = 1;
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x15, 0x01, 0xFD);
    REPLIED(0xFE, 0xFE, 0xE0, 0xA4, 0x15, 0x01, 0x01, 0xFD);

    fresh();
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x19, 0x00, 0xFD);
    REPLIED(0xFE, 0xFE, 0xE0, 0xA4, 0x19, 0x00, 0xA4, 0xFD);
    civ_init(&c, 0x94, pc);             /* another address: answered there, not at A4 */
    got_n = 0;
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x19, 0x00, 0xFD);
    CHECK_EQ(got_n, 0);
    FEED(0xFE, 0xFE, 0x94, 0xE0, 0x19, 0x00, 0xFD);
    REPLIED(0xFE, 0xFE, 0xE0, 0x94, 0x19, 0x00, 0x94, 0xFD);

    fresh();                            /* transmitting? read only */
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x1C, 0x00, 0xFD);
    REPLIED(0xFE, 0xFE, 0xE0, 0xA4, 0x1C, 0x00, 0x00, 0xFD);
    got_n = 0;
    radio_tx.on = 1;
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x1C, 0x00, 0xFD);
    REPLIED(0xFE, 0xFE, 0xE0, 0xA4, 0x1C, 0x00, 0x01, 0xFD);

    fresh();                            /* VFO: A only */
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x07, 0xFD);
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x07, 0x00, 0xFD);
    REPLIED(OK_FRAME, OK_FRAME);
    got_n = 0;
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x07, 0x01, 0xFD);
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x07, 0xA0, 0xFD);
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x07, 0xB0, 0xFD);
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x08, 0xFD);           /* memory mode: not yet */
    REPLIED(NG_FRAME, NG_FRAME, NG_FRAME, NG_FRAME);
    CHECK_EQ(requests, 0);
}

/* the operator tunes away while CI-V's mode command is worked out */
static void he_leaves(void)
{
    radio_want_hz = radio.hz = 146520000;
    radio_want_mode = radio.mode = RADIO_FM;
    meanwhile = 0;
}

/* the mode, then the frequency, before the radio's turn: both; once it has
 * been there, and for a mode somebody else asked, the frequency alone */
static void test_mode_then_freq(void)
{
    static const uint8_t f7075[] = { 0xFE, 0xFE, 0xA4, 0xE0, 0x05, 0x00, 0x50, 0x07, 0x07, 0x00, 0xFD };

    fresh();                                                            /* on USB */
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x06, 0x03, 0x03, 0xFD);              /* CW FIL3 */
    feed(f7075, sizeof f7075);
    REPLIED(OK_FRAME, OK_FRAME);
    CHECK_EQ(req_hz, 7075000);
    CHECK_EQ(req_mode, RADIO_CW);
    CHECK(radio_want_filter == 2 || radio_filter_before == 2);          /* its filter not lost either */
    feed(f7075, sizeof f7075);                                          /* and again, still not taken */
    CHECK_EQ(req_mode, RADIO_CW);
    req_turn();
    CHECK_EQ(radio.mode, RADIO_CW);
    feed(f7075, sizeof f7075);                                          /* the radio in it: none named */
    CHECK_EQ(req_mode, -1);
    req_turn();
    radio.mode = RADIO_LSB;                                             /* and one chosen on the radio since stays */
    feed(f7075, sizeof f7075);
    CHECK_EQ(req_mode, -1);
    /* a code plug pick on its way (radio_request with its mode): not CI-V's */
    fresh();
    radio_request(146940000, RADIO_FM);
    feed(f7075, sizeof f7075);
    CHECK_EQ(req_hz, 7075000);
    CHECK_EQ(req_mode, -1);
    /* nor one CI-V asked before it */
    fresh();
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x06, 0x03, 0xFD);
    radio_request(146940000, RADIO_FM);
    feed(f7075, sizeof f7075);
    CHECK_EQ(req_mode, -1);
    /* where the mode just asked cannot be: NG, nothing asked */
    fresh();
    dv_ok = 1;
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x06, 0x17, 0xFD);                    /* DV */
    dv_ok = 0;
    got_n = 0;
    feed(f7075, sizeof f7075);
    REPLIED(NG_FRAME);
    CHECK_EQ(requests, 1);
}

/* the operator's own tuning as soon as CI-V's mode is asked (the first
 * moment another task may run): the filter that came with the mode is not
 * taken for his */
static void he_tunes(void)
{
    after_mode = 0;
    radio_request(146520000, RADIO_FM);
}

static void test_filter_with_mode(void)
{
    fresh();
    after_mode = he_tunes;
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x06, 0x03, 0x03, 0xFD);              /* CW FIL3 */
    REPLIED(OK_FRAME);
    CHECK(!after_mode);
    CHECK_EQ(req_hz, 146520000);
    CHECK_EQ(req_mode, RADIO_FM);
    CHECK_EQ(radio_want_filter, -1);                                    /* asked before: for where the radio was */
}

static void test_set(void)
{
    /* the frequency, through radio_request(), the mode kept */
    fresh();
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x05, 0x00, 0x50, 0x07, 0x07, 0x00, 0xFD);    /* 7.075 MHz */
    REPLIED(OK_FRAME);
    CHECK_EQ(requests, 1);
    CHECK_EQ(req_hz, 7075000);
    CHECK_EQ(req_mode, -1);
    /* outside what the radio tunes, not a number, the wrong length: NG, nothing asked */
    got_n = 0;
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x05, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFD);    /* 0 Hz */
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x05, 0x00, 0x00, 0x00, 0x00, 0x10, 0xFD);    /* 1 GHz */
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x05, 0x50, 0x00, 0x00, 0x00, 0x02, 0xFD);    /* 200.000050 MHz: a hole */
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x05, 0x00, 0x00, 0x00, 0x00, 0x99, 0xFD);    /* 9.9 GHz */
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x05, 0x0A, 0x50, 0x07, 0x07, 0x00, 0xFD);    /* not BCD */
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x05, 0x50, 0x07, 0x07, 0x00, 0xFD);          /* 4 bytes */
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x05, 0x00, 0x50, 0x07, 0x07, 0x00, 0x00, 0xFD);  /* 6 */
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x05, 0xFD);
    REPLIED(NG_FRAME, NG_FRAME, NG_FRAME, NG_FRAME, NG_FRAME, NG_FRAME, NG_FRAME, NG_FRAME);
    CHECK_EQ(requests, 1);
    /* the edges the radio covers, both ends */
    got_n = 0;
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x05, 0x00, 0x00, 0x03, 0x00, 0x00, 0xFD);    /* 30 kHz */
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x05, 0x99, 0x99, 0x99, 0x69, 0x04, 0xFD);    /* 469.999999 MHz */
    REPLIED(OK_FRAME, OK_FRAME);
    CHECK_EQ(req_hz, 469999999);        /* the last Hz (radio_band.c: below 470 MHz) */
    /* 00 (transceive): the same, no reply */
    fresh();
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x00, 0x00, 0x00, 0x50, 0x45, 0x01, 0xFD);
    CHECK_EQ(got_n, 0);
    CHECK_EQ(req_hz, 145500000);
    /* a frequency where the mode the radio is in cannot be: NG */
    fresh();
    radio.mode = RADIO_DV;
    dv_ok = 0;
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x05, 0x00, 0x00, 0x50, 0x45, 0x01, 0xFD);
    REPLIED(NG_FRAME);
    CHECK_EQ(requests, 0);

    /* the mode alone, the operator leaving that frequency (a receive-only
       code plug channel's) in the middle of it: the radio not brought back */
    fresh();
    radio_want_hz = radio.hz = 146940000;
    meanwhile = he_leaves;
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x06, 0x05, 0x02, 0xFD);              /* FM FIL2 */
    REPLIED(OK_FRAME);
    CHECK(!meanwhile);
    CHECK_EQ(requests, 1);
    CHECK_EQ(req_hz, 146520000);
    CHECK_EQ(req_mode, RADIO_FM);

    /* the mode, and the filter: at the frequency asked for last */
    fresh();
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x05, 0x00, 0x50, 0x07, 0x07, 0x00, 0xFD);
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x06, 0x00, 0x03, 0xFD);              /* LSB FIL3 */
    REPLIED(OK_FRAME, OK_FRAME);
    CHECK_EQ(requests, 2);
    CHECK_EQ(req_hz, 7075000);
    CHECK_EQ(req_mode, RADIO_LSB);
    CHECK_EQ(radio_want_filter, 4);     /* stock's FIL3, after SSB's two wide */
    CHECK_EQ(radio_cp_hand, 1);         /* a width by hand, for a code plug channel */
    radio_cp_hand = 0;
    got_n = 0;
    radio_want_filter = -1;
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x06, 0x03, 0xFD);                    /* CW, its filter kept */
    REPLIED(OK_FRAME);
    CHECK_EQ(req_mode, RADIO_CW);
    CHECK_EQ(radio_want_filter, -1);
    CHECK_EQ(radio_cp_hand, 0);         /* none asked */
    got_n = 0;
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x06, 0x06, 0x02, 0xFD);              /* WFM: no filter to set */
    REPLIED(OK_FRAME);
    CHECK_EQ(req_mode, RADIO_WFM);
    CHECK_EQ(radio_want_filter, -1);
    /* RTTY-R (08, receive only): now set, the upper sideband (radio.c) */
    got_n = 0;
    fresh();
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x06, 0x08, 0xFD);
    REPLIED(OK_FRAME);
    CHECK_EQ(req_mode, RADIO_RTTYR);
    /* modes not here, a filter not 1..3, CW-R (not yet), DV with no program, lengths */
    fresh();
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x06, 0x12, 0xFD);
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x06, 0x01, 0x00, 0xFD);
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x06, 0x01, 0x04, 0xFD);
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x06, 0x07, 0xFD);
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x06, 0x17, 0xFD);
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x06, 0xFD);
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x06, 0x01, 0x01, 0x01, 0xFD);
    REPLIED(NG_FRAME, NG_FRAME, NG_FRAME, NG_FRAME, NG_FRAME, NG_FRAME, NG_FRAME);
    CHECK_EQ(requests, 0);
    CHECK_EQ(radio_want_filter, -1);
    dv_ok = 1;
    got_n = 0;
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x06, 0x17, 0xFD);
    REPLIED(OK_FRAME);
    CHECK_EQ(req_mode, RADIO_DV);
    /* 01 (transceive): the same, no reply */
    fresh();
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x01, 0x05, 0x01, 0xFD);
    CHECK_EQ(got_n, 0);
    CHECK_EQ(req_mode, RADIO_FM);
    CHECK_EQ(radio_want_filter, 0);
}

static uint8_t tx_before[sizeof radio_tx];

static void tx_snap(void)
{
    const uint8_t *p = (const uint8_t *)&radio_tx;

    for (unsigned i = 0; i < sizeof radio_tx; i++)
        tx_before[i] = p[i];
}

static int tx_same(void)
{
    const uint8_t *p = (const uint8_t *)&radio_tx;

    for (unsigned i = 0; i < sizeof radio_tx; i++)
        if (tx_before[i] != p[i])
            return 0;
    return 1;
}

/* the levels, 14 01 AF, 14 02 RF gain, 14 03 SQL: the knob's own
 * variables, read and set, each alone; on the line four decimal digits */
static int levels_are(int af, int bt, int rf, int sql)
{
    return radio_want_volume == af && radio_want_bt_volume == bt && radio_want_rf_gain == rf && radio.sql == sql;
}

static void test_levels(void)
{
    static const uint8_t bad[][6] = {   /* what follows 14 03 (and 01, 02): count, bytes */
        { 1, 0x01 }, { 3, 0x00, 0x01, 0x00 }, { 4, 0x01, 0x00, 0x00, 0x00 },    /* not two bytes */
        { 2, 0x02, 0x56 }, { 2, 0x03, 0x00 }, { 2, 0x99, 0x99 }, { 2, 0x10, 0x00 },     /* over 0255 */
        { 2, 0x00, 0x0A }, { 2, 0x00, 0xA0 }, { 2, 0x0A, 0x00 }, { 2, 0xA0, 0x00 },     /* not digits */
    };

    fresh();                            /* read: what the radio has */
    radio.sql = 128;
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x14, 0x03, 0xFD);
    REPLIED(0xFE, 0xFE, 0xE0, 0xA4, 0x14, 0x03, 0x01, 0x28, 0xFD);
    got_n = 0;
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x14, 0x01, 0xFD);
    REPLIED(0xFE, 0xFE, 0xE0, 0xA4, 0x14, 0x01, 0x00, 0x40, 0xFD);
    got_n = 0;
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x14, 0x02, 0xFD);
    REPLIED(0xFE, 0xFE, 0xE0, 0xA4, 0x14, 0x02, 0x02, 0x55, 0xFD);
    CHECK(levels_are(-1, -1, -1, 128));

    for (int sub = 1; sub <= 3; sub++)  /* every level: set, and read back at once */
        for (int v = 0; v <= 255; v++) {
            const uint8_t hi = (uint8_t)(v / 100), lo = (uint8_t)(v / 10 % 10 * 16 + v % 10);

            fresh();
            tx_snap();
            FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x14, (uint8_t)sub, hi, lo, 0xFD);
            FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x14, (uint8_t)sub, 0xFD);
            REPLIED(OK_FRAME, 0xFE, 0xFE, 0xE0, 0xA4, 0x14, (uint8_t)sub, hi, lo, 0xFD);
            CHECK(levels_are(sub == 1 ? v : -1, -1, sub == 2 ? v : -1, sub == 3 ? v : 0));
            CHECK_EQ(requests, 0);
            CHECK(tx_same());
        }

    fresh();                            /* the headset alone has the audio: its level, as the knob */
    bt_alone = 1;
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x14, 0x01, 0xFD);
    REPLIED(0xFE, 0xFE, 0xE0, 0xA4, 0x14, 0x01, 0x00, 0x60, 0xFD);
    got_n = 0;
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x14, 0x01, 0x00, 0x99, 0xFD);
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x14, 0x01, 0xFD);
    REPLIED(OK_FRAME, 0xFE, 0xFE, 0xE0, 0xA4, 0x14, 0x01, 0x00, 0x99, 0xFD);
    CHECK(levels_are(-1, 99, -1, 0));

    for (int sub = 1; sub <= 3; sub++)
        for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++) {
            fresh();
            radio.sql = 77;
            FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x14, (uint8_t)sub);
            feed(bad[i] + 1, bad[i][0]);
            FEED(0xFD);
            REPLIED(NG_FRAME);
            CHECK(levels_are(-1, -1, -1, 77));
        }
    fresh();                            /* no sub-command */
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x14, 0xFD);
    REPLIED(NG_FRAME);

    /* 15 05: open, the tone squelch counted; read only */
    for (int open = 0; open <= 1; open++) {
        fresh();
        radio.squelch_open = open;
        FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x15, 0x05, 0xFD);
        REPLIED(0xFE, 0xFE, 0xE0, 0xA4, 0x15, 0x05, (uint8_t)open, 0xFD);
    }
    got_n = 0;
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x15, 0x05, 0x00, 0xFD);
    REPLIED(NG_FRAME);
    CHECK_EQ(radio.squelch_open, 1);
}

/* ------------------------------------------------------------ transmit */

static void test_transmit_refused(void)
{
    /* what keys, or changes what transmit may do: NG, nothing asked */
    static const uint8_t refused[][8] = {
        { 3, 0x1C, 0x00, 0x01 },        /* PTT on */
        { 3, 0x1C, 0x00, 0x00 },        /* PTT off: not taken either */
        { 3, 0x1C, 0x01, 0x01 },        /* the tuner on */
        { 3, 0x1C, 0x01, 0x02 },        /* tune */
        { 2, 0x1C, 0x01 },
        { 5, 0x17, 'C', 'Q', ' ', 'K' },    /* send CW */
        { 3, 0x28, 0x00, 0x01 },        /* TX voice memory */
        { 3, 0x16, 0x46, 0x01 },        /* VOX */
        { 4, 0x14, 0x0A, 0x02, 0x55 },  /* RF POWER */
        { 2, 0x14, 0x0A },
        { 4, 0x14, 0x0B, 0x01, 0x00 },  /* MIC GAIN */
        { 4, 0x14, 0x0E, 0x01, 0x00 },  /* COMP */
        { 4, 0x14, 0x16, 0x01, 0x00 },  /* VOX GAIN */
        { 2, 0x0F, 0x01 },              /* split */
        { 2, 0x0F, 0x11 },              /* duplex */
        { 5, 0x1A, 0x05, 0x01, 0x23, 0x01 },    /* a setting */
        { 3, 0x1A, 0x05, 0x00 },
        { 7, 0x1E, 0x01, 0x01, 0x00, 0x00, 0x00, 0x07 },    /* TX band edges */
        { 2, 0x1E, 0x00 },
        { 4, 0x24, 0x00, 0x00, 0x01 },  /* TX power setting */
        { 3, 0x22, 0x00, 0x41 },        /* DV data */
        { 2, 0x18, 0x01 },              /* power on */
        { 2, 0x18, 0x00 },              /* power off */
        { 2, 0x0E, 0x01 },              /* scan */
        { 3, 0x13, 0x00 },              /* speech */
        { 1, 0x09 },                    /* memory write */
        { 1, 0x0B },                    /* memory clear */
    };

    for (unsigned i = 0; i < sizeof refused / sizeof refused[0]; i++) {
        uint8_t f[16];
        int n = 0;

        fresh();
        tx_snap();
        f[n++] = 0xFE;
        f[n++] = 0xFE;
        f[n++] = 0xA4;
        f[n++] = 0xE0;
        for (int k = 0; k < refused[i][0]; k++)
            f[n++] = refused[i][1 + k];
        f[n++] = 0xFD;
        feed(f, n);
        REPLIED(NG_FRAME);
        CHECK_EQ(requests, 0);
        CHECK_EQ(radio_want_filter, -1);
        CHECK(levels_are(-1, -1, -1, 0));
        CHECK(tx_same());
    }
}

/* stock's undocumented service commands, 1A D0..EF (factory reset with no
 * password, service mode): every one NG, with no data after the sub and
 * with some, nothing asked, transmit untouched; and civ_service_sub()
 * names exactly them */
static void test_service_refused(void)
{
    for (int sub = 0; sub <= 0xFF; sub++)
        CHECK_EQ(civ_service_sub(0x1A, sub), sub >= 0xD0 && sub <= 0xEF);
    CHECK_EQ(civ_service_sub(0x1A, -1), 0);
    for (int cmd = 0; cmd <= 0xFF; cmd++)
        if (cmd != 0x1A)
            CHECK_EQ(civ_service_sub(cmd, 0xD0) | civ_service_sub(cmd, 0xE0) | civ_service_sub(cmd, 0xE1), 0);
    for (int sub = 0xD0; sub <= 0xEF; sub++)
        for (int extra = 0; extra <= 4; extra++) {
            uint8_t f[16];
            int n = 0;

            fresh();
            tx_snap();
            f[n++] = 0xFE;
            f[n++] = 0xFE;
            f[n++] = 0xA4;
            f[n++] = 0xE0;
            f[n++] = 0x1A;
            f[n++] = (uint8_t)sub;
            for (int k = 0; k < extra; k++)
                f[n++] = (uint8_t)(k == 0 ? 0x00 : 0x01 + k);   /* 1A E1 00 .., 1A D0 00 01 .. */
            f[n++] = 0xFD;
            feed(f, n);
            REPLIED(NG_FRAME);
            CHECK_EQ((int)c.stats.ng, 1);
            CHECK_EQ((int)c.stats.ok, 0);
            CHECK_EQ(requests, 0);
            CHECK_EQ(radio_want_filter, -1);
            CHECK(tx_same());
        }
}

/* every command and sub-command, with no data and with some; then random
 * bytes: nothing tuned outside the radio's range, nothing but 00/01/05/06
 * asks anything, the transmit state untouched, every reply whole */
static void test_sweep(void)
{
    static const uint8_t data[][3] = { { 0 }, { 1, 0x00 }, { 1, 0x01 }, { 2, 0x01, 0x02 }, { 1, 0x99 } };
    long frames = 0;

    fresh();
    radio_tx.on = 0;
    tx_snap();
    partial = 0;
    for (int cmd = 0; cmd < 0x100; cmd++)
        for (int sub = -1; sub < 0x100; sub++)
            for (unsigned d = 0; d < sizeof data / sizeof data[0]; d++) {
                uint8_t f[16];
                int n = 0, before = requests, level = cmd == 0x14 && sub >= 1 && sub <= 3;

                radio_want_volume = radio_want_bt_volume = radio_want_rf_gain = -1;
                radio.sql = 0;
                if (cmd >= 0xFC || sub >= 0xFC)
                    continue;
                f[n++] = 0xFE;
                f[n++] = 0xFE;
                f[n++] = 0xA4;
                f[n++] = 0xE0;
                f[n++] = (uint8_t)cmd;
                if (sub >= 0)
                    f[n++] = (uint8_t)sub;
                for (int k = 0; k < data[d][0]; k++)
                    f[n++] = data[d][1 + k];
                f[n++] = 0xFD;
                got_n = 0;
                feed(f, n);
                frames++;
                if (requests != before && !(cmd == 0x00 || cmd == 0x01 || cmd == 0x05 || cmd == 0x06)) {
                    CHECK(0);
                    return;
                }
                if (!level && !levels_are(-1, -1, -1, 0)) {     /* the levels: 14 01..03 alone */
                    CHECK(0);
                    return;
                }
                if (requests != before && !radio_can_tune(req_hz)) {
                    CHECK(radio_can_tune(req_hz));
                    return;
                }
                if (!tx_same() || partial) {
                    CHECK(tx_same() && !partial);
                    return;
                }
            }
    CHECK(frames > 300000);
    CHECK_EQ((long)c.stats.frames, frames);

    srand(1705);
    for (int round = 0; round < 2000000 / 256; round++) {
        uint8_t b[256];
        int before = requests;

        for (int i = 0; i < 256; i++) {
            int r = rand() % 16;

            /* framing bytes often, so that frames happen */
            b[i] = r == 0 ? 0xFE : r == 1 ? 0xFD : r == 2 ? 0xA4 : r == 3 ? 0xE0 : (uint8_t)rand();
        }
        got_n = 0;
        feed(b, 1 + rand() % 256);
        if (requests != before && !radio_can_tune(req_hz)) {
            CHECK(radio_can_tune(req_hz));
            return;
        }
        if (!tx_same() || partial) {
            CHECK(tx_same() && !partial);
            return;
        }
    }
    CHECK(c.stats.frames > (uint32_t)frames);   /* random frames did come through */
}

/* ------------------------------------------------------------ civ_usb.c */

static int usb_running = 1, usb_civ, usb_stops, usb_inits;
static uint8_t usb_in[256];
static int usb_in_n, usb_in_at;
static uint8_t usb_out[256];
static int usb_out_n;

void usb_civ_enable(int on_) { usb_civ = on_ != 0; }
void usb_stop(void) { usb_stops++; usb_running = 0; }
void usb_init(void) { usb_inits++; usb_running = 1; }

int usb_civ_read(uint8_t *buf, int max)
{
    int n = 0;

    while (n < max && usb_in_at < usb_in_n)
        buf[n++] = usb_in[usb_in_at++];
    return n;
}

int usb_civ_write(const void *buf, int n)
{
    if (usb_out_n + n > (int)sizeof usb_out)
        return 0;
    for (int i = 0; i < n; i++)
        usb_out[usb_out_n++] = ((const uint8_t *)buf)[i];
    return n;
}

static void test_civ_usb(void)
{
    struct settings s = { 0 };
    static const uint8_t ask[] = { 0xFE, 0xFE, 0xA4, 0xE0, 0x19, 0x00, 0xFD };
    uint8_t a;
    uint32_t fr, ngs;

    for (int v = 0; v < 256; v++)       /* ON only for exactly 1 */
        CHECK_EQ(civ_usb_on_of(v), v == CIV_USB_ON);

    fresh();
    civ_usb_load(&s);                   /* an older file, a reset: OFF, A4 */
    CHECK_EQ(usb_civ, 0);
    CHECK_EQ(civ_usb_state(&a, &fr, &ngs), 0);
    CHECK_EQ(a, 0xA4);
    for (unsigned i = 0; i < sizeof ask; i++)
        usb_in[i] = ask[i];
    usb_in_n = sizeof ask;
    usb_in_at = 0;
    civ_usb_poll();                     /* OFF: nothing read */
    CHECK_EQ(usb_in_at, 0);
    CHECK_EQ(usb_stops + usb_inits, 0);

    s.civ_usb = 0xFF;                   /* a damaged byte: OFF */
    civ_usb_load(&s);
    CHECK_EQ(usb_civ, 0);
    s.civ_usb = CIV_USB_ON;
    s.civ_addr = 0xE5;                  /* not an address: A4 */
    civ_usb_load(&s);
    CHECK_EQ(usb_civ, 1);
    CHECK_EQ(civ_usb_state(&a, &fr, &ngs), 1);
    CHECK_EQ(a, 0xA4);
    civ_usb_poll();
    {
        static const uint8_t want[] = { 0xFE, 0xFE, 0xE0, 0xA4, 0x19, 0x00, 0xA4, 0xFD };

        CHECK_EQ(usb_out_n, (int)sizeof want);
        for (unsigned i = 0; i < sizeof want && i < (unsigned)usb_out_n; i++)
            CHECK_EQ(usb_out[i], want[i]);
    }
    CHECK_EQ(usb_stops + usb_inits, 0);

    civ_usb_addr(0x94);                 /* the menu's address: taken at the next poll */
    usb_in_at = usb_out_n = 0;
    usb_in[2] = 0x94;
    civ_usb_poll();
    CHECK_EQ(usb_out_n, 8);
    CHECK_EQ(usb_out[3], 0x94);

    civ_usb_ask(1);                     /* ON already: USB left alone */
    civ_usb_poll();
    CHECK_EQ(usb_stops + usb_inits, 0);
    civ_usb_ask(0);                     /* OFF: detached, attached again without it */
    civ_usb_poll();
    CHECK_EQ(usb_stops, 1);
    CHECK_EQ(usb_inits, 1);
    CHECK_EQ(usb_civ, 0);
    CHECK(usb_running);
    usb_in_at = usb_out_n = 0;
    civ_usb_poll();
    CHECK_EQ(usb_in_at, 0);             /* nothing read while OFF */
    civ_usb_ask(1);
    civ_usb_poll();
    CHECK_EQ(usb_stops, 2);
    CHECK_EQ(usb_inits, 2);
    CHECK_EQ(usb_civ, 1);
    CHECK_EQ(civ_usb_state(&a, &fr, &ngs), 1);
    CHECK_EQ(a, 0x94);                  /* the address kept over it */
}

/* the PTT: to PC TX's CAT PTT, OK only if it takes it */
static void test_cat_ptt(void)
{
    static const uint8_t never[][8] = {
        { 3, 0x1C, 0x00, 0x02 },        /* not 00 or 01 */
        { 3, 0x1C, 0x00, 0xFF },
        { 4, 0x1C, 0x00, 0x01, 0x00 },  /* too long */
        { 3, 0x1C, 0x01, 0x01 },        /* the tuner */
        { 3, 0x1C, 0x01, 0x00 },
        { 2, 0x1C, 0x02 },
        { 3, 0x1C, 0x02, 0x01 },
    };

    /* CAT not on: NG, both ways */
    fresh();
    tx_snap();
    cat_allowed = cat_calls = 0;
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x1C, 0x00, 0x01, 0xFD);
    REPLIED(NG_FRAME);
    CHECK_EQ(cat_calls, 1);
    CHECK_EQ(cat_last, 1);
    got_n = 0;
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x1C, 0x00, 0x00, 0xFD);
    REPLIED(NG_FRAME);
    CHECK_EQ(cat_calls, 2);
    CHECK_EQ(cat_last, 0);
    CHECK(tx_same());
    CHECK_EQ(requests, 0);

    /* CAT on: OK, on and off */
    fresh();
    cat_allowed = 1;
    cat_calls = 0;
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x1C, 0x00, 0x01, 0xFD);
    REPLIED(OK_FRAME);
    CHECK_EQ(cat_calls, 1);
    CHECK_EQ(cat_last, 1);
    got_n = 0;
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x1C, 0x00, 0x00, 0xFD);
    REPLIED(OK_FRAME);
    CHECK_EQ(cat_calls, 2);
    CHECK_EQ(cat_last, 0);
    CHECK(tx_same());                   /* civ.c itself: nothing of the transmit state */
    CHECK_EQ(requests, 0);

    /* MOD Input at USB, PC TX's CAT not on: its PTT, on and off */
    fresh();
    cat_allowed = cat_on_page = mod_calls = 0;
    mod_takes = 1;
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x1C, 0x00, 0x01, 0xFD);
    REPLIED(OK_FRAME);
    CHECK_EQ(mod_calls, 1);
    CHECK_EQ(mod_last, 1);
    got_n = 0;
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x1C, 0x00, 0x00, 0xFD);
    REPLIED(OK_FRAME);
    CHECK_EQ(mod_calls, 2);
    CHECK_EQ(mod_last, 0);
    /* CAT on and PC TX refuses (its limits): never past it to MOD Input */
    fresh();
    cat_on_page = 1;
    mod_calls = 0;
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x1C, 0x00, 0x01, 0xFD);
    REPLIED(NG_FRAME);
    CHECK_EQ(mod_calls, 0);
    /* CAT on and PC TX takes it: MOD Input gets the let-go only */
    fresh();
    cat_allowed = 1;
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x1C, 0x00, 0x01, 0xFD);
    REPLIED(OK_FRAME);
    CHECK_EQ(mod_calls, 0);
    got_n = 0;
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x1C, 0x00, 0x00, 0xFD);
    REPLIED(OK_FRAME);
    CHECK_EQ(mod_calls, 1);
    CHECK_EQ(mod_last, 0);
    CHECK(tx_same());
    cat_on_page = mod_takes = 0;

    /* nothing else reaches it, CAT on or not: NG */
    for (unsigned i = 0; i < sizeof never / sizeof never[0]; i++) {
        uint8_t f[16];
        int n = 0;

        fresh();
        cat_calls = 0;
        f[n++] = 0xFE;
        f[n++] = 0xFE;
        f[n++] = 0xA4;
        f[n++] = 0xE0;
        for (int k = 0; k < never[i][0]; k++)
            f[n++] = never[i][1 + k];
        f[n++] = 0xFD;
        feed(f, n);
        REPLIED(NG_FRAME);
        CHECK_EQ(cat_calls, 0);
    }
    /* another radio's address, a radio's own frame: not ours, not taken */
    fresh();
    cat_calls = 0;
    FEED(0xFE, 0xFE, 0x94, 0xE0, 0x1C, 0x00, 0x01, 0xFD);
    FEED(0xFE, 0xFE, 0xA4, 0xA4, 0x1C, 0x00, 0x01, 0xFD);
    FEED(0xFE, 0xFE, 0xA4, 0x00, 0x1C, 0x00, 0x01, 0xFD);
    CHECK_EQ(got_n, 0);
    CHECK_EQ(cat_calls, 0);
    /* the read still answers */
    fresh();
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x1C, 0x00, 0xFD);
    REPLIED(0xFE, 0xFE, 0xE0, 0xA4, 0x1C, 0x00, 0x00, 0xFD);
    cat_allowed = 0;
    cat_calls = 0;
}

/* CI-V set-frequency above 470 MHz: what the radio refuses (the cellular
 * segments always, the rest unless the 800 MHz option opens it) is NG with
 * nothing asked of the radio; what it allows goes through. The radio's own
 * gate is tested in test_radio_band and test_rx800. */
static void test_rx800_cellular(void)
{
    model_800 = 1;
    /* 835 MHz (cellular band 1): NG, nothing asked */
    fresh();
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x05, 0x00, 0x00, 0x00, 0x35, 0x08, 0xFD);
    REPLIED(NG_FRAME);
    CHECK_EQ(requests, 0);
    /* 880 MHz (cellular band 2): NG, nothing asked */
    fresh();
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x05, 0x00, 0x00, 0x00, 0x80, 0x08, 0xFD);
    REPLIED(NG_FRAME);
    CHECK_EQ(requests, 0);
    /* 860 MHz (extended, between the two cellular bands): accepted */
    fresh();
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x05, 0x00, 0x00, 0x00, 0x60, 0x08, 0xFD);
    REPLIED(OK_FRAME);
    CHECK_EQ(requests, 1);
    CHECK_EQ(req_hz, 860000000);
    /* with the option off: the extended range is refused */
    model_800 = 0;
    fresh();
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x05, 0x00, 0x00, 0x00, 0x60, 0x08, 0xFD);
    REPLIED(NG_FRAME);
    CHECK_EQ(requests, 0);
    /* and the cellular block still holds with the option off */
    fresh();
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x05, 0x00, 0x00, 0x00, 0x35, 0x08, 0xFD);
    REPLIED(NG_FRAME);
    CHECK_EQ(requests, 0);
    /* 470.000 MHz itself is above the band table (radio_band.c < 470 MHz) */
    fresh();
    FEED(0xFE, 0xFE, 0xA4, 0xE0, 0x05, 0x00, 0x00, 0x00, 0x70, 0x04, 0xFD);
    REPLIED(NG_FRAME);
    CHECK_EQ(requests, 0);
}

int main(void)
{
    test_bcd();
    test_modes_and_meter();
    test_addr();
    test_frames();
    test_read();
    test_set();
    test_mode_then_freq();
    test_filter_with_mode();
    test_levels();
    test_rx800_cellular();
    test_transmit_refused();
    test_service_refused();
    test_cat_ptt();
    test_sweep();
    test_civ_usb();
    return check_done("test_civ");
}
