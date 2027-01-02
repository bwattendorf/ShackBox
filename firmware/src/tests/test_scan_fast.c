/* scan_fast: how fast the scans are, and what they miss (app/scan_look.h,
 * drivers/rx_look.h), against a simulated radio: a SIMULATION, its delays
 * are the code's where the code has them and guesses where it has not
 * (the sub-CPU, the front end: LO_LAG_MS, RELAY_MS).
 *
 * Real code in it: the scans (scanner.c, scan.c), the DSP's FM and AM
 * receivers and its tone decoder (dsp/nfm.c, am.c, tonesq.c) on made-up IQ
 * at 48 kHz, the squelch's parts (fm_sql.c, tone_sql.c), the readings'
 * dates (rx_look.c). Made up here: the two tasks (radio.c's turn, five
 * waits of 2 ms and only while the gui task sleeps; the gui task's loop),
 * squelch() (radio.c's rules), the S-meter's calibration.
 *
 * Each case runs BEFORE, by the fixed times alone, and NOW. BEFORE twice:
 * with the scan's turn in the gui task's 100 ms tick, as the firmware's
 * code was (2.2 channels a second here), and in every loop of it: the best
 * the fixed times could do (3.1 to 3.8), which NOW is compared with. The
 * radio did 3.2 (measured 2027-01-01, 92 channels). Counted:
 * channels a second; looks at a channel with a signal on it all the time
 * that ended without hearing it; transmissions never heard; signals said
 * to be heard that were not there. */
#include <math.h>
#include <stdio.h>
#include "host.h"
#include "board.h"
#include "fm_sql.h"
#include "lib.h"
#include "radio.h"
#include "rx_look.h"
#include "scan.h"
#include "scan_look.h"
#include "scanner.h"
#include "tone_sql.h"
#include "../dsp/rx.h"
#include "../dsp/filt.h"
#include "../dsp/tonesq.h"

#define LO_LAG_MS 5                     /* the sub-CPU, its LO and the FPGA's receiver: a guess */
#define RELAY_MS 20                     /* another band: nothing heard so long: a guess */
#define LO_SEND_MS 4                    /* sublink.c send_frame(): its own waits */
#define SIGMA 0.002                     /* the noise, each of I and Q */
#define FM_SQL 64                       /* SQL 25 %: 6 dB of quieting */
#define AM_SQL 150

/* ---- what is on the air ---- */
struct tx {
    uint32_t hz;
    double cn;                          /* dB over the noise in 15 kHz */
    uint32_t from, to;                  /* ms */
    int tone;                           /* its CTCSS tone, 0.1 Hz; 0 none */
    int heard;
    int looks, missed;
};

static struct {
    int old;                            /* BEFORE: 1 the scan's turn each 100 ms, 2 each loop */
    int render;                         /* the gui task's loop takes this long, ms (and up to half more) */
    int redraw;                         /* ... and so long more when the scope is drawn for another channel */
    int every;                          /* drawn in each 100 ms tick, not as scan_draw_due() says */
    int lo_lag, late_pct;               /* of the DSP's words come after the ARM's wait */
    int words;                          /* the DSP's words come */
    int no_carrier;                     /* a DSP program without AM's carrier reading (#288) */
    int sql, tone;                      /* tone: TSQL on this one, 0.1 Hz */
    struct tx tx[64];
    int n_tx;
} setup;

static struct {
    uint32_t now;                       /* ms */
    /* the radio as the firmware sees it */
    uint32_t hz, want_hz, sub_hz, sub_sent, sub_sent_at;
    int mode, want_mode, band, asked;
    int quiet, carrier, smeter, meter_new, open;
    struct fm_sql sq;
    struct tone_gate gate;
    uint32_t sq_hz, sq_at;
    int sq_mode, tone_reading;
    uint32_t tone_at;
    struct rx_look at;
    struct radio_look look;
    uint32_t poll_at;                   /* when the DSP was last polled */
    int waiting;                        /* a word lies in its output */
    uint32_t word;
    int dsp_steps, dsp_due, gui_busy, gui_sleep, gui_phase, gui_wait, tick_at;
    /* where it really is */
    uint32_t rf_hz, rf_next, rf_at, deaf_to;
    const struct rx_machine *rx;
    double ph, tone_ph, voice_ph;
    float p_sum;
    int p_n, field;
    /* counted */
    int tunes, heard, false_heard, turns;
    uint32_t drawn_hz, turn_at;         /* the scope is drawn for; the radio task's last turn */
    int drawn, late;                    /* times drawn; turns over 85 ms after the one before (scope_rx.c) */
    struct scan_draw draw;
    int on_it;                          /* the channel tuned has tx[on_it] all the time since; -1 */
} r;

static struct scanner_list list;
static struct scanner sc;
static struct scan vs;

static uint32_t seed = 1;
static float noise[1 << 14];

static uint32_t rnd(void)
{
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed;
}

static void noise_make(void)
{
    for (unsigned i = 0; i < sizeof noise / sizeof noise[0]; i++) {
        double a = ((rnd() >> 8) + 0.5) / 16777216.0, b = (rnd() >> 8) / 16777216.0;

        noise[i] = (float)(SIGMA * sqrt(-2.0 * log(a)) * cos(2.0 * M_PI * b));
    }
}

static int band_of(uint32_t hz)
{
    return hz < 30000000u ? 9 : hz < 137000000u ? 25 : hz < 200000000u ? 26 : 28;
}

static struct tx *tx_at(uint32_t hz, uint32_t t)
{
    for (int i = 0; i < setup.n_tx; i++)
        if (setup.tx[i].hz == hz && t >= setup.tx[i].from && t < setup.tx[i].to)
            return &setup.tx[i];
    return 0;
}

static void machine(int mode)
{
    struct rx_setup s = { RX_FM, -7500.0f, 7500.0f, 0.0f, 0.3f, LP_SHARP };

    r.rx = &rx_nfm;
    if (mode == RADIO_AM) {
        s.mode = RX_AM;
        s.lo = -4500.0f;
        s.hi = 4500.0f;
        r.rx = &rx_am;
    }
    r.rx->reset(&s);
}

/* a millisecond of the DSP */
static void dsp_ms(void)
{
    struct tx *t = r.now < r.deaf_to ? 0 : tx_at(r.rf_hz, r.now);
    double car = t ? sqrt(pow(10.0, t->cn / 10.0) * 2.0 * SIGMA * SIGMA * 15000.0 / 48000.0) : 0.0;
    int am = r.rx == &rx_am;

    for (int k = 0; k < 48; k++) {
        struct rx_frame f = { 0, 0, 0, 0 };
        double i = 0.0, q = 0.0;

        if (t) {
            double v;

            r.voice_ph += 2.0 * M_PI * 1000.0 / 48000.0;
            v = sin(r.voice_ph);
            if (t->tone)
                r.tone_ph += 2.0 * M_PI * t->tone / 10.0 / 48000.0;
            if (!am)
                r.ph += 2.0 * M_PI * (3000.0 * v + (t->tone ? 600.0 * sin(r.tone_ph) : 0.0)) / 48000.0;
            i = car * (am ? 1.0 + 0.5 * v : 1.0) * cos(r.ph);
            q = car * (am ? 1.0 + 0.5 * v : 1.0) * sin(r.ph);
        }
        i += noise[rnd() >> 18];
        q += noise[rnd() >> 18];
        i = i > 0.99 ? 0.99 : i < -0.99 ? -0.99 : i;
        q = q > 0.99 ? 0.99 : q < -0.99 ? -0.99 : q;
        f.i = (int)(i * 2147483647.0);
        f.q = (int)(-q * 2147483647.0);
        r.rx->frame(&f);
        r.p_sum += r.rx->power();
        if (++r.p_n == 480) {           /* dsp/status.c status_frame() */
            double s = 5.184 * 10.0 * log10(r.p_sum / 480.0 + 1e-20) + 575.0;

            r.field = s < 0.0 ? 0 : s > 1023.0 ? 1023 : (int)s;
            r.p_sum = 0.0f;
            r.p_n = 0;
        }
    }
}

/* ---- the radio task's turn, radio.c ---- */
static uint32_t T(uint32_t ms)
{
    return ms * TICKS_PER_MS;
}

static int scaled(int m)                /* radio_smeter_scaled(), S0 at 0xC8, S9 at 0x135 */
{
    return m < 309 ? (m - 200) * 8191 / 109 : 8191 + (m - 309) * 8192 / 311;
}

static void squelch(void)
{
    struct tone_cfg c = { setup.tone ? TONE_TSQL : TONE_OFF, TONE_CTCSS_DEFAULT, TONE_DCS_DEFAULT, 0 };
    int open = 1;

    if (r.hz != r.sq_hz || r.mode != r.sq_mode) {
        fm_sql_reset(&r.sq);
        r.sq_hz = r.hz;
        r.sq_mode = r.mode;
    }
    if (r.mode == RADIO_FM)
        open = fm_sql_step(&r.sq, setup.sql, r.quiet, r.now - r.sq_at);
    else if (r.mode == RADIO_AM)
        open = am_sql_step(&r.sq, setup.sql, r.carrier, r.now - r.sq_at);
    r.sq_at = r.now;
    if (setup.sql >= 127 && r.mode < RADIO_DV)
        open = open && r.smeter >= 0 && scaled(r.smeter) > ((setup.sql - 127) * 16383 >> 7) + (r.open ? 0 : 364);
    if (r.mode == RADIO_FM)
        open = tone_gate(&r.gate, &c, r.now - r.tone_at < 250 ? r.tone_reading : 0, r.now) && open;
    else
        tone_gate_reset(&r.gate);
    r.open = open;
}

static void file_word(uint32_t w)
{
    if (w >> 24 == 0x2C) {
        r.tone_reading = (int)(w & 0x7FFF);
        r.tone_at = r.now;
        return;
    }
    r.smeter = (int)(w >> 16 & 0x3FF);
    r.quiet = w & 0x4000 ? (int)(w & 0xFF) : -1;
    r.carrier = (w & 0x6000) == 0x2000 ? am_sql_quiet((int)(w & 0xFF)) : -1;
    r.meter_new = 1;
}

static uint32_t dsp_word_now(void)
{
    int w;

    if (tsq_poll(&w))
        return (uint32_t)w;
    return 0x1C000000u | (uint32_t)r.field << 16 | (r.rx == &rx_nfm ? 0x4000u | (uint32_t)nfm_quiet() : 0) |
           (r.rx == &rx_am && !setup.no_carrier ? 0x2000u | (uint32_t)am_carrier() : 0);
}

static void radio_turn(void)
{
    struct rx_look_at a;

    r.turns++;
    r.late += r.turn_at && r.now - r.turn_at > 85;
    r.turn_at = r.now;
    if (r.asked) {
        r.asked = 0;
        if (r.want_hz != r.hz || r.want_mode != r.mode) {
            if (band_of(r.want_hz) != r.band)
                r.deaf_to = r.now + RELAY_MS;
            r.band = band_of(r.want_hz);
            if (r.want_mode != r.mode)
                machine(r.want_mode);
            r.mode = r.want_mode;
            r.hz = r.sub_hz = r.want_hz;
            r.open = 1;
        }
    }
    if (!setup.words)
        return;
    a = (struct rx_look_at){ T(r.now), r.hz, r.mode, r.band, r.sub_sent == r.sub_hz, T(r.sub_sent_at) };
    rx_look_turn(&r.at, &a);
    if (r.waiting) {
        r.waiting = 0;
        file_word(r.word);
    } else {
        r.poll_at = r.now;
        r.word = dsp_word_now();
        if ((int)(rnd() % 100) < setup.late_pct)
            r.waiting = 1;
        else
            file_word(r.word);
    }
    squelch();
    if (r.meter_new) {
        r.meter_new = 0;
        r.look = (struct radio_look){ r.look.n + 1, r.hz, r.mode, rx_look_there(&r.at, T(r.poll_at)), r.at.sent_ms,
                                      r.at.jump, 1, r.mode == RADIO_AM ? r.carrier : r.quiet, r.smeter };
    }
}

/* ---- the gui task ---- */
static int (*scan_turn)(uint32_t *hz, int *mode);

static void scope_tick(void)            /* radio_ui.c radio_ui_update() */
{
    int hopping = scan_turn && sc.state != SCNR_RECEIVING;

    if (!setup.redraw || (!setup.every && !scan_draw_due(&r.draw, hopping, r.now, SCAN_DRAW_MS)) || r.hz == r.drawn_hz)
        return;
    r.drawn_hz = r.hz;
    r.drawn++;
    r.gui_busy += setup.redraw;
}

static void lo_send(void)
{
    if (r.sub_hz == r.sub_sent)
        return;
    r.sub_sent = r.sub_hz;
    r.sub_sent_at = r.now;
    r.rf_next = r.sub_hz;
    r.rf_at = r.now + (uint32_t)setup.lo_lag;
    r.gui_busy += LO_SEND_MS;
}

static void look_over(void)             /* the channel is left */
{
    if (r.on_it >= 0) {
        struct tx *t = &setup.tx[r.on_it];

        if (r.now < t->to) {
            t->looks++;
            t->missed++;
        }
    }
    r.on_it = -1;
}

static void scan_step(void)
{
    uint32_t hz = 0;
    int mode = -1;

    if (!scan_turn(&hz, &mode))
        return;
    look_over();
    r.want_hz = hz;
    r.want_mode = mode;
    r.asked = 1;
    r.tunes++;
    for (int i = 0; i < setup.n_tx; i++)
        if (setup.tx[i].hz == hz && r.now >= setup.tx[i].from && r.now < setup.tx[i].to)
            r.on_it = i;
}

/* said to be heard */
static void heard(void)
{
    struct tx *t = tx_at(r.hz, r.now);

    r.heard++;
    for (int i = 0; !t && i < setup.n_tx; i++)  /* it ended just now */
        if (setup.tx[i].hz == r.hz && r.now >= setup.tx[i].to && r.now - setup.tx[i].to < 200)
            t = &setup.tx[i];
    if (!t || (setup.tone && t->tone != setup.tone)) {
        r.false_heard++;
        return;
    }
    t->heard++;
    if (r.on_it >= 0)
        setup.tx[r.on_it].looks++;
    r.on_it = -1;
}

static void feed(struct scan_look *l)   /* scan_ui.c scan_ui_look() */
{
    struct scan_sql q = { setup.sql, setup.tone != 0, 0, 0 };
    int t = (setup.sql - 127) * 16383 >> 7;

    if (setup.old)
        return;
    q.s_over = setup.sql >= 127 && scaled(r.look.smeter) > t;
    q.s_near = setup.sql >= 127 && scaled(r.look.smeter + SCAN_S_NEAR) > t;
    scan_look_feed(l, r.now, &r.look, &q);
}

static void gui_ms(void)
{
    if (r.gui_busy) {
        r.gui_busy--;
        return;
    }
    switch (r.gui_phase) {
    case 0:                             /* the loop's end: main.c */
        if ((int)(r.now - (uint32_t)r.tick_at) >= 100) {
            r.tick_at += 100;
            lo_send();
            scan_step();
            scope_tick();
        }
        r.gui_phase = 2;
        if (setup.old == 2) {
            scan_step();
            lo_send();
        }
        if (!setup.old) {
            scan_step();
            r.gui_wait = 15;
            r.gui_phase = 1;
        }
        break;
    case 1:                             /* the radio task given a moment to take the tune */
        if (r.gui_wait-- && r.want_hz && r.hz != r.want_hz) {
            r.gui_sleep = 1;
            break;
        }
        lo_send();
        r.gui_phase = 2;
        break;
    case 2:
        r.gui_sleep = 5;
        r.gui_phase = 3;
        break;
    default:
        r.gui_busy += setup.render + (int)(rnd() % (unsigned)(setup.render / 2 + 1));
        r.gui_phase = 0;
        break;
    }
}

static void run_ms(uint32_t ms)
{
    while (ms--) {
        r.now++;
        if (r.rf_at && r.now >= r.rf_at) {
            r.rf_hz = r.rf_next;
            r.rf_at = 0;
        }
        dsp_ms();
        if (r.gui_sleep)
            r.gui_sleep--;
        if (!r.gui_sleep)
            gui_ms();
        /* the radio task: five waits of 2 ms, its turn; only while the gui task sleeps */
        if (r.dsp_due)
            r.dsp_due--;
        if (r.gui_sleep && !r.dsp_due) {
            r.dsp_due = 2;
            if (++r.dsp_steps == 5) {
                r.dsp_steps = 0;
                radio_turn();
            }
        }
    }
}

/* ---- the scans ---- */
static int turn_scanner(uint32_t *hz, int *mode)
{
    int ev;

    feed(&sc.look);
    ev = scanner_poll(&sc, r.now, r.hz, r.open, hz, mode);
    if (ev & SCNR_EV_HEARD)
        heard();
    return ev & SCNR_EV_TUNE;
}

static int turn_scan(uint32_t *hz, int *mode)
{
    static int was;
    int now_held, t;

    feed(&vs.look);
    t = scan_poll(&vs, r.now, r.hz, r.open, hz, mode);
    now_held = vs.state == SCAN_HOLDING;
    if (now_held && !was)
        heard();
    was = now_held;
    return t;
}

static void fresh(void)
{
    memset(&r, 0, sizeof r);
    r.now = 1000;
    r.tick_at = 1000;
    r.hz = r.sub_hz = r.sub_sent = r.rf_hz = 146000000;
    r.mode = RADIO_FM;
    r.band = band_of(r.hz);
    r.quiet = r.carrier = r.smeter = -1;
    r.sq_mode = -1;
    r.on_it = -1;
    r.tone_at = 0;
    tone_gate_reset(&r.gate);
    machine(RADIO_FM);
    tsq_word(setup.tone ? (int)(0x5C000000u | TSQ_RX_CTCSS | (unsigned)setup.tone) : 0x5C000000);
    scan_look_count = (struct scan_look_count){ 0 };
}

static void defaults(void)
{
    memset(&setup, 0, sizeof setup);
    setup.render = 8;
    setup.lo_lag = LO_LAG_MS;
    setup.late_pct = 5;
    setup.words = 1;
    setup.sql = FM_SQL;
    scanner_list_clear(&list);
}

static void add_tx(uint32_t hz, double cn, uint32_t from, uint32_t to, int tone)
{
    setup.tx[setup.n_tx++] = (struct tx){ hz, cn, from, to, tone, 0, 0, 0 };
}

struct result {
    double rate;                        /* channels a second */
    int looks, missed;                  /* at a signal there all the time */
    int sent, lost;                     /* transmissions; never heard */
    int heard, wrong;
    int early, full;
};

/* the scan of list (or @prog) for @ms */
static struct result go(int old, uint32_t ms, const struct scan_cfg *prog)
{
    struct result x = { 0 };

    setup.old = old;
    seed = 12345;
    for (int i = 0; i < setup.n_tx; i++)
        setup.tx[i].heard = setup.tx[i].looks = setup.tx[i].missed = 0;
    fresh();
    if (prog) {
        scan_turn = turn_scan;
        scan_start(&vs, prog, prog->lo, r.now);
    } else {
        scan_turn = turn_scanner;
        scanner_init(&sc, &list, &list.cfg);
        scanner_start(&sc, r.now);
    }
    run_ms(ms);
    x.rate = r.tunes * 1000.0 / ms;
    for (int i = 0; i < setup.n_tx; i++) {
        x.looks += setup.tx[i].looks;
        x.missed += setup.tx[i].missed;
        x.sent++;
        x.lost += !setup.tx[i].heard;
    }
    x.heard = r.heard;
    x.wrong = r.false_heard;
    x.early = (int)scan_look_count.early;
    x.full = (int)scan_look_count.full;
    return x;
}

static void both(const char *what, uint32_t ms, const struct scan_cfg *prog, struct result *b, struct result *n)
{
    double tick = go(1, ms, prog).rate;

    *b = go(2, ms, prog);
    *n = go(0, ms, prog);
    printf("%s: before %.1f to %.1f channels a second, now %.1f", what, tick, b->rate, n->rate);
    if (b->looks + n->looks)
        printf("; looks at a signal missed %d of %d, now %d of %d", b->missed, b->looks, n->missed, n->looks);
    if (b->sent)
        printf("; of %d transmissions never heard %d, now %d", b->sent, b->lost, n->lost);
    printf("; heard wrongly %d, now %d\n", b->wrong, n->wrong);
}

/* ---- the cases ---- */
static void band_2m(void)               /* 144-146/12.5 */
{
    scanner_band_add(&list, 144000000u, 37500u, 161, RADIO_FM, "BAND");
}

/* the scope drawn for a channel takes the radio's 100 ms: in each tick, and
 * as now */
static void test_draw(void)
{
    struct scan_draw d = { 0, 0 };
    struct result every, now;
    int late, turns;

    /* not hopping: always. Hopping: the first time, then not before its time */
    for (uint32_t t = 0; t < 1000; t += 100)
        CHECK(scan_draw_due(&d, 0, t, SCAN_DRAW_MS));
    CHECK(!scan_draw_due(&d, 1, 1000, SCAN_DRAW_MS));
    CHECK(!scan_draw_due(&d, 1, 900 + SCAN_DRAW_MS - 1, SCAN_DRAW_MS));
    CHECK(scan_draw_due(&d, 1, 900 + SCAN_DRAW_MS, SCAN_DRAW_MS));
    CHECK(!scan_draw_due(&d, 1, 900 + SCAN_DRAW_MS + 100, SCAN_DRAW_MS));
    CHECK(scan_draw_due(&d, 0, 900 + SCAN_DRAW_MS + 101, SCAN_DRAW_MS));       /* a signal: at once */
    d = (struct scan_draw){ 0, 0 };
    CHECK(scan_draw_due(&d, 1, 20, SCAN_DRAW_MS));
    d.at = 0xFFFFFF00u;                 /* the clock over its end */
    CHECK(!scan_draw_due(&d, 1, 0xFFFFFF80u, SCAN_DRAW_MS));
    CHECK(scan_draw_due(&d, 1, 0xFFFFFF00u + SCAN_DRAW_MS, SCAN_DRAW_MS));

    defaults();
    band_2m();
    setup.redraw = 90;
    setup.every = 1;
    every = go(0, 20000, 0);
    late = r.late;
    turns = r.turns;
    setup.every = 0;
    now = go(0, 20000, 0);
    printf("the scope 90 ms a channel: in each tick %.1f channels a second, %d turns of the radio task a second, "
           "%.1f late; now %.1f, %d, %.1f\n", every.rate, turns / 20, late / 20.0, now.rate, r.turns / 20, r.late / 20.0);
    CHECK(now.rate > 1.15 * every.rate);
    CHECK(r.turns > 13 * turns / 10);
    CHECK(r.late * 2 < late);
    CHECK_EQ(now.heard, 0);
    CHECK(r.drawn >= 20000 / (SCAN_DRAW_MS + 200));
}

static void test_empty(void)
{
    struct result b, n;
    static const int render[] = { 2, 8, 20, 50 };

    for (unsigned i = 0; i < 4; i++) {
        char t[64];

        defaults();
        band_2m();
        setup.render = render[i];
        format(t, sizeof t, "144-146/12.5 empty, the screen %d ms a loop", render[i]);
        both(t, 20000, 0, &b, &n);
        CHECK(n.rate > (render[i] <= 8 ? 2.5 : render[i] <= 20 ? 1.8 : 1.0) * b.rate);
        CHECK_EQ(n.heard, 0);
        CHECK_EQ(b.heard, 0);
        if (render[i] <= 20)
            CHECK(n.early > 95 * (n.early + n.full) / 100);
        CHECK_EQ(b.early, 0);
    }
}

/* signals there all the time, strong to the weakest this squelch opens on,
 * among empty channels; each heard is left at once */
static void steady(const char *what, int render, int lag, int late)
{
    static const double cn[] = { 40, 25, 15, 10, 8, 7 };
    struct result b, n;

    defaults();
    setup.render = render;
    setup.lo_lag = lag;
    setup.late_pct = late;
    list.cfg.resume_ms = 0;
    list.cfg.busy_ms = 50;              /* left at once: the look is what is tested */
    list.cfg.skip_ms = 1;
    for (int i = 0; i < 18; i++) {
        scanner_ch_add(&list, 144000000u + 12500u * (unsigned)i, RADIO_FM, "X", "G");
        if (i % 3 == 1)
            add_tx(144000000u + 12500u * (unsigned)i, cn[i / 3], 0, 0xFFFFFFFFu, 0);
    }
    both(what, 60000, 0, &b, &n);
    CHECK(n.looks > 50);
    CHECK_EQ(n.missed, 0);
    CHECK_EQ(n.wrong, 0);
}

/* transmissions that come and go at any moment, in the middle of a look too */
static void test_bursts(void)
{
    struct result b, n;

    defaults();
    band_2m();
    seed = 777;
    for (int i = 0; i < 60; i++) {
        uint32_t t = 2000 + 3000 * (uint32_t)i + rnd() % 2000;

        add_tx(144000000u + 12500u * (rnd() % 161), 8.0 + rnd() % 20, t, t + 1000 + rnd() % 8000, 0);
    }
    both("60 transmissions of 1 to 9 s in 161 channels", 190000, 0, &b, &n);
    CHECK(n.lost < b.lost);
    CHECK_EQ(n.missed, 0);
    CHECK_EQ(n.wrong, 0);

    /* one that starts at any moment of a look: left or heard, never in
     * between */
    defaults();
    list.cfg.resume_ms = 0;
    for (int i = 0; i < 4; i++)
        scanner_ch_add(&list, 144000000u + 12500u * (unsigned)i, RADIO_FM, "X", "G");
    for (int i = 0; i < 60; i++)
        add_tx(144012500u, 12.0, 1500 + 1037 * (uint32_t)i, 1500 + 1037 * (uint32_t)i + 600, 0);
    both("60 of 600 ms, 4 channels", 64000, 0, &b, &n);
    CHECK(n.lost <= b.lost);
    CHECK_EQ(n.missed, 0);
}

static void test_tsql(void)
{
    struct result b, n;

    defaults();
    setup.tone = tone_ctcss_dhz[TONE_CTCSS_DEFAULT];
    list.cfg.resume_ms = 0;
    list.cfg.busy_ms = 50;
    list.cfg.skip_ms = 1;
    for (int i = 0; i < 18; i++)
        scanner_ch_add(&list, 144000000u + 12500u * (unsigned)i, RADIO_FM, "X", "G");
    add_tx(144025000u, 20, 0, 0xFFFFFFFFu, setup.tone);
    add_tx(144125000u, 10, 0, 0xFFFFFFFFu, setup.tone);
    add_tx(144075000u, 20, 0, 0xFFFFFFFFu, 1318);       /* another tone: never stopped on */
    b = go(2, 60000, 0);
    printf("TSQL, 2 with the tone, 1 with another, 15 empty: before %.1f channels a second, the tone's missed %d of %d",
           b.rate, setup.tx[0].missed + setup.tx[1].missed, setup.tx[0].looks + setup.tx[1].looks);
    n = go(0, 60000, 0);
    printf("; now %.1f, %d of %d; heard wrongly %d, now %d\n", n.rate, setup.tx[0].missed + setup.tx[1].missed,
           setup.tx[0].looks + setup.tx[1].looks, b.wrong, n.wrong);
    CHECK(setup.tx[0].looks + setup.tx[1].looks > 20);
    CHECK_EQ(setup.tx[0].missed + setup.tx[1].missed, 0);
    CHECK_EQ(setup.tx[2].heard, 0);
    CHECK_EQ(n.wrong, 0);
    CHECK(n.rate > 1.3 * b.rate);
}

/* FM and AM, HF to UHF: the front end's relays and the mode at each step */
static void test_mixed(void)
{
    static const struct { uint32_t hz; int mode; double cn; } ch[] = {
        { 29600000u, RADIO_FM, 0 }, { 121500000u, RADIO_AM, 20 }, { 146520000u, RADIO_FM, 20 },
        { 446000000u, RADIO_FM, 0 }, { 118300000u, RADIO_AM, 0 }, { 162550000u, RADIO_FM, 12 },
        { 433500000u, RADIO_FM, 15 }, { 124000000u, RADIO_AM, 0 },
    };
    struct result b, n;

    defaults();
    setup.sql = AM_SQL;
    list.cfg.resume_ms = 0;
    list.cfg.busy_ms = 50;
    list.cfg.skip_ms = 1;
    for (unsigned i = 0; i < sizeof ch / sizeof ch[0]; i++) {
        scanner_ch_add(&list, ch[i].hz, ch[i].mode, "X", "G");
        if (ch[i].cn > 0)
            add_tx(ch[i].hz, ch[i].cn, 0, 0xFFFFFFFFu, 0);
    }
    both("mixed bands, FM and AM, SQL 59 %", 60000, 0, &b, &n);
    CHECK_EQ(n.missed, 0);
    CHECK_EQ(n.wrong, 0);
    CHECK(n.rate > b.rate);

    defaults();
    setup.sql = AM_SQL;
    scanner_band_add(&list, 118000000u, 75000u, 200, RADIO_AM, "AIR");
    both("airband, 200 empty channels in AM, SQL 59 %", 20000, 0, &b, &n);
    CHECK(n.rate > 1.8 * b.rate);
    CHECK_EQ(n.heard, 0);
}

/* airband in AM at SQL 25 % (#288): before, open on everything; now as FM */
static void test_am_low(void)
{
    static const double cn[] = { 40, 25, 15, 10, 8, 6 };        /* over the noise in 15 kHz: 2.2 dB more in 9 */
    struct result b, n;
    int step;

    defaults();
    scanner_band_add(&list, 118000000u, 75000u, 200, RADIO_AM, "AIR");
    setup.no_carrier = 1;
    b = go(0, 20000, 0);
    CHECK_EQ(r.tunes, 1);               /* the first channel, for ever */
    setup.no_carrier = 0;
    n = go(0, 20000, 0);
    printf("airband, 200 empty channels in AM, SQL 25 %%: before %.1f channels a second, now %.1f; heard wrongly %d, "
           "now %d\n", b.rate, n.rate, b.wrong, n.wrong);
    CHECK_EQ(n.heard, 0);
    CHECK(n.rate > 6.0);
    CHECK(n.early > 95 * (n.early + n.full) / 100);

    for (int late = 0; late < 2; late++) {
        defaults();
        setup.late_pct = late ? 50 : 5;
        setup.lo_lag = late ? 20 : LO_LAG_MS;
        list.cfg.resume_ms = 0;
        list.cfg.busy_ms = 50;
        list.cfg.skip_ms = 1;
        for (int i = 0; i < 18; i++) {
            scanner_ch_add(&list, 118000000u + 25000u * (unsigned)i, RADIO_AM, "X", "G");
            if (i % 3 == 1)
                add_tx(118000000u + 25000u * (unsigned)i, cn[i / 3], 0, 0xFFFFFFFFu, 0);
        }
        n = go(0, 60000, 0);
        printf("  signals of 42 to 8 dB over the noise in 9 kHz%s: %.1f channels a second, looks that missed one %d of "
               "%d, heard wrongly %d\n", late ? ", the LO 20 ms late, half the words late" : "", n.rate, n.missed, n.looks,
               n.wrong);
        CHECK(n.looks > 50);
        CHECK_EQ(n.missed, 0);
        CHECK_EQ(n.wrong, 0);
    }

    /* SCAN's own, over the band; each signal ends in its turn */
    for (step = 0; step < 2; step++) {
        struct scan_cfg prog = { SCAN_PROG, 118000000, 119000000, 25000, 1, RADIO_AM, 1, 0, 0 };

        defaults();
        for (int i = 0; step && i < 8; i++)
            add_tx(118100000u + 100000u * (unsigned)i, 8.0 + 2 * i, 0, 3000 + 7000 * (uint32_t)i, 0);
        n = go(0, step ? 70000 : 20000, &prog);
        printf("  SCAN, 118-119/25 %s: %.1f channels a second, never heard %d of %d, heard wrongly %d\n",
               step ? "with 8 signals" : "empty", n.rate, n.lost, n.sent, n.wrong);
        CHECK_EQ(n.missed, 0);
        CHECK_EQ(n.wrong, 0);
        CHECK(step ? n.lost == 0 : n.rate > 6.0 && n.heard == 0);
    }

    /* from 50 % up with such a DSP program: by the S-meter alone, as before */
    defaults();
    setup.sql = AM_SQL;
    setup.no_carrier = 1;
    scanner_band_add(&list, 118000000u, 75000u, 200, RADIO_AM, "AIR");
    n = go(0, 20000, 0);
    printf("  SQL 59 %%, no carrier reading: %.1f channels a second\n", n.rate);
    CHECK_EQ(n.heard, 0);
    CHECK(n.rate > 5.0);
}

/* where the readings cannot say, the times alone, as before */
static void test_fallback(void)
{
    struct result n;

    defaults();                         /* no status words: the squelch stays as the tune left it */
    band_2m();
    setup.words = 0;
    n = go(0, 20000, 0);
    CHECK_EQ(n.early, 0);
    CHECK(n.heard >= 1);                /* open: the first channel, as before */
    defaults();                         /* SQL 0: open on everything */
    band_2m();
    setup.sql = 0;
    n = go(0, 20000, 0);
    CHECK_EQ(n.early, 0);
    CHECK_EQ(r.tunes, 1);
    CHECK_EQ(n.heard, 1);
    defaults();                         /* a longer dwell asked in the list: given in full */
    band_2m();
    list.cfg.dwell_ms = 400;
    n = go(0, 20000, 0);
    CHECK_EQ(n.early, 0);
    CHECK(n.rate < 1000.0 / (SCNR_SETTLE_MS + 400));
    CHECK_EQ(n.heard, 0);
}

/* the words stop in the middle of a scan: no reading from before is taken
 * for one of the channel now */
static void test_words_stop(void)
{
    defaults();
    band_2m();
    go(0, 5000, 0);
    CHECK(r.tunes > 20);
    setup.words = 0;
    r.tunes = 0;
    run_ms(5000);
    CHECK(r.tunes <= 2);                /* then held by the squelch a tune leaves open, as before */
}

/* off a strong signal (SKIP) to an empty neighbour: the squelch is still
 * closing there, and nothing is heard on it */
static void test_after_strong(void)
{
    int wrong[2];

    for (int old = 0; old < 2; old++) {
        defaults();
        for (int i = 0; i < 6; i++)
            scanner_ch_add(&list, 144000000u + 12500u * (unsigned)i, RADIO_FM, "X", "G");
        add_tx(144012500u, 45, 0, 0xFFFFFFFFu, 0);
        go(2 * old, 1, 0);
        for (int k = 0; k < 20; k++) {
            for (int t = 0; t < 5000 && !(sc.state == SCNR_RECEIVING && sc.cur == 1); t++)
                run_ms(1);
            run_ms(300);
            scanner_skip(&sc, r.now, 1);
            run_ms(600);
        }
        wrong[old] = r.false_heard;
    }
    printf("off a strong signal 20 times: the next channel heard wrongly before %d, now %d\n", wrong[1], wrong[0]);
    CHECK_EQ(wrong[0], 0);
}

/* priority, hold: as test_scanner has them, here at the new speed */
static void test_priority(void)
{
    defaults();
    for (int i = 0; i < 6; i++)
        scanner_ch_add(&list, 144000000u + 12500u * (unsigned)i, RADIO_FM, "X", "G");
    list.ch[5].flags |= SCNR_PRI;
    add_tx(144012500u, 20, 0, 0xFFFFFFFFu, 0);
    add_tx(144062500u, 20, 9000, 0xFFFFFFFFu, 0);
    go(0, 6000, 0);
    CHECK_EQ(r.heard, 1);               /* received all the time, the looks at the priority channel too */
    CHECK(r.tunes > 4);
    while (r.now < 9000 + SCNR_PRI_MS + 1000 && !(sc.cur == 5 && sc.state == SCNR_RECEIVING))
        run_ms(1);
    CHECK(r.now >= 9000 && sc.cur == 5 && sc.state == SCNR_RECEIVING);  /* it took over */
    defaults();                         /* held on an empty channel: stays, and hears what comes */
    for (int i = 0; i < 3; i++)
        scanner_ch_add(&list, 144000000u + 12500u * (unsigned)i, RADIO_FM, "X", "G");
    go(0, 1000, 0);
    scanner_hold(&sc, 1);
    run_ms(300);
    r.tunes = 0;
    run_ms(3000);
    CHECK_EQ(r.tunes, 0);
    add_tx(r.hz, 12, r.now, 0xFFFFFFFFu, 0);
    run_ms(200);
    CHECK_EQ(sc.state, SCNR_RECEIVING);
}

/* SCAN's own (scan.c) */
static void test_scan_c(void)
{
    struct scan_cfg prog = { SCAN_PROG, 144000000, 145000000, 12500, 1, RADIO_FM, 1, 0, 0 };
    struct result b, n;

    defaults();
    both("SCAN, 144-145/12.5 empty", 20000, &prog, &b, &n);
    CHECK(n.rate > 2.5 * b.rate);
    CHECK_EQ(n.heard, 0);
    defaults();
    for (int i = 0; i < 12; i++)
        add_tx(144100000u + 62500u * (unsigned)i, 7.0 + i, 0, 3000 + 7000 * (uint32_t)i, 0);
    both("SCAN, 12 signals, each ending in its turn", 100000, &prog, &b, &n);
    CHECK_EQ(n.missed, 0);
    CHECK(n.lost <= b.lost);
    CHECK_EQ(n.wrong, 0);
}

/* rx_look.c: the dates */
static void test_dates(void)
{
    struct rx_look l = { 0 };
    uint32_t t = 0xFFFFFFFFu - T(30);   /* ticks() goes round in the middle */
    struct rx_look_at a = { t, 145000000u, RADIO_FM, 26, 1, t - T(500) };

    rx_look_turn(&l, &a);
    CHECK(l.jump);                      /* the first: not known what was before */
    a.now += T(10);
    a.hz += 12500;
    a.sent = 0;
    rx_look_turn(&l, &a);
    CHECK(!l.jump);
    CHECK_EQ(l.sent_ms, -1);
    CHECK_EQ(rx_look_there(&l, a.now), -1);     /* radio.hz says so, the LO is not there */
    a.now += T(30);
    a.sent = 1;
    a.sent_at = a.now - T(8);
    rx_look_turn(&l, &a);
    CHECK_EQ(l.sent_ms, 22);
    CHECK_EQ(rx_look_there(&l, a.now), 8);
    CHECK_EQ(rx_look_there(&l, a.now - T(20)), -1);     /* asked before it was there */
    a.now += T(10);
    a.mode = RADIO_AM;
    rx_look_turn(&l, &a);               /* the same place, another mode: from now */
    CHECK(l.jump);
    CHECK_EQ(rx_look_there(&l, a.now + T(5)), 5);
    a.now += T(RX_LOOK_GAP_MS + 50);    /* no turns: it transmitted, or was held up */
    rx_look_turn(&l, &a);
    CHECK_EQ(rx_look_there(&l, a.now), 0);
    for (uint32_t ms = 0; ms < 1500000; ms += 50) {     /* 25 minutes on it: never new again */
        int old = rx_look_there(&l, a.now);

        a.now += T(50);
        rx_look_turn(&l, &a);
        if (rx_look_there(&l, a.now) < old) {
            CHECK(0);
            break;
        }
    }
    CHECK_EQ(rx_look_there(&l, a.now), RX_LOOK_LONG_MS);
}

/* SQL so low that it is open whatever comes in (#286): the pages say so */
static void test_sql_open(void)
{
    CHECK(scan_look_sql_open(RADIO_FM, 0, 2));
    CHECK(!scan_look_sql_open(RADIO_FM, 1, 2));
    CHECK(!scan_look_sql_open(RADIO_FM, 64, 2));
    CHECK(scan_look_sql_open(RADIO_FM, 64, -1));        /* no noise reading: the S-meter's half only */
    CHECK(!scan_look_sql_open(RADIO_FM, 127, -1));
    CHECK(scan_look_sql_open(RADIO_AM, 126, -1));
    CHECK(!scan_look_sql_open(RADIO_AM, 127, -1));
    CHECK(!scan_look_sql_open(RADIO_AM, 64, 1));        /* the carrier reading (#288): as FM */
    CHECK(!scan_look_sql_open(RADIO_AM, 127, 1));
    CHECK(scan_look_sql_open(RADIO_AM, 0, 1));
    CHECK(scan_look_sql_open(RADIO_USB, 0, -1));
    CHECK(!scan_look_sql_open(RADIO_DV, 0, -1));        /* digital voice: silent without a call */
}

int main(void)
{
    test_sql_open();
    noise_make();
    tsq_start();
    test_dates();
    test_empty();
    test_draw();
    steady("signals of 40 to 7 dB", 8, LO_LAG_MS, 5);
    steady("  a slow screen", 40, LO_LAG_MS, 5);
    steady("  the LO 20 ms late, half the words late", 8, 20, 50);
    test_bursts();
    test_tsql();
    test_mixed();
    test_am_low();
    test_fallback();
    test_words_stop();
    test_after_strong();
    test_priority();
    test_scan_c();
    return check_done("test_scan_fast");
}
