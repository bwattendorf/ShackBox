/* pkt_link: the packet link and the BBS on the air, on the PC (app/
 * pkt_link.c with gen_tx.c, pkt_auto.c, pkt_csma.c, bbs_cmd.c and the
 * mailbox), against a second station made here from the specs (AX.25 2.0
 * frames, HDLC, Bell 202 AFSK as FM deviation): its frames go into the
 * library's own receiver, ours come out of the library's own modulator and
 * are taken apart here (tones, NRZI, bit stuffing, the FCS), so every
 * control field is checked, not only the text.
 *
 *   - the locks: Transmit OFF first, the bench switch, a touch; AUTO OFF
 *     at every start, OFF again when Transmit goes OFF;
 *   - AUTO at 145.010 FM: a caller connects, gets the welcome, lists,
 *     sends a message (kept in the mailbox), reads one, says B: 73 and
 *     DISC; every frame from the BBS's call (the ID), TXG_SRC_BBS, FM;
 *   - never keyed while the channel is busy (the squelch open, a frame
 *     just heard);
 *   - refused, nothing sent at all (not even DM): AUTO OFF, 144.390
 *     (APRS keep-out), 28.150 (below 6 m), Transmit OFF;
 *   - the connections an hour;
 *   - the operator's own connection: SABM from the BBS's call; AUTO OFF.
 * With no host build of shackbox-modes the test says so and checks only
 * the locks. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include "host.h"
#include "lib.h"
#include "FreeRTOS.h"
#include "radio.h"
#include "settings.h"
#include "tx_guard.h"
#include "modes.h"
#include "shackbox_aprs.h"
#include "shackbox_ax25.h"

struct radio_state radio;
struct radio_tx_state radio_tx;
volatile int radio_want_tx = -1, radio_tx_hold, radio_tx_end, radio_tx_digital;
volatile int radio_hold, radio_held, radio_want_dsp_flash;
int dsp_from_sd = 1;
static int is_local = 1;
int remote_local(void) { return is_local; }
static char said[2048];
void say(const char *fmt, ...)
{
    va_list ap;
    int n = (int)strlen(said);

    va_start(ap, fmt);
    vformat(said + n, (int)sizeof said - n, fmt, ap);
    va_end(ap);
}
int same_text(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if ((*a | 0x20) != (*b | 0x20))
            return 0;
    return *a == *b;
}
static int asks, asked_s, asked_src = -1;

void radio_tx_ask(int seconds, int src)
{
    asks++;
    asked_s = seconds;
    asked_src = src;
    radio_want_tx = seconds;
}
int radio_tx_audio_source(int src) { (void)src; return -1; }
int radio_tx_audio_feed(const int16_t *s, int n) { (void)s; (void)n; return -1; }
int play_ahead_ms(void) { return 0; }
static struct settings set;
void settings_get(struct settings *s) { *s = set; }

#include "bbs_msg.h"
#include "bbs_mon.h"

/* bbs.c's, as the page opened */
static struct bbs_box box;
static int listening = 1;
static int st_count(void *ctx) { return box.n; }
static int st_load(void *ctx, int i, sbx_bbs_msg *out)
{
    if (i < 0 || i >= box.n)
        return -1;
    *out = box.msg[i];
    return 0;
}
static int st_add(void *ctx, sbx_bbs_msg *m) { return bbs_box_add(&box, m) < 0 ? -1 : 0; }
static int st_remove(void *ctx, int i) { return bbs_box_remove(&box, i); }
static int st_set_read(void *ctx, int i) { return bbs_box_set_read(&box, i); }
static const sbx_bbs_store_ops store = { 0, st_count, st_load, st_add, st_remove, st_set_read };
const sbx_bbs_store_ops *bbs_store(void) { return &store; }
int bbs_listening(void) { return listening; }
int gps_utc_minutes(void) { return -1; }
/* the card's jobs: no files; the memory */
static int job, mem_out;
int bbs_job_ask(int op, const char *name, void *buf, uint32_t n) { (void)op, (void)name, (void)buf, (void)n; job = 1; return 0; }
int bbs_job_done(void) { int j = job; job = 0; return j ? 0 : -10000; }
void *bbs_mem(uint32_t n) { mem_out++; return malloc(n); }
void bbs_mem_free(void *p) { mem_out -= p != 0; free(p); }
int bbs_heard_line(int i, char *out, int size) { (void)i, (void)out, (void)size; return -1; }
void bbs_listen(int on) { listening = on; }
int bbs_ssid(const struct settings *s) { return BBS_SSID_DEFAULT; }

#ifdef PKT_FAKE_LIB
/* no host build of the library: stand-ins that never have a frame */
void sbx_aprs_tx_start(void) {}
int sbx_aprs_tx_sample(int16_t mic, int16_t out[3]) { out[0] = out[1] = out[2] = 0; return 0; }
void sbx_aprs_set_deviation(int hz) { (void)hz; }
void sbx_aprs_set_txdelay(int flags) { (void)flags; }
int sbx_aprs_tx_pending(void) { return 0; }
int sbx_ax25_set_call(const char *call) { return call && call[0] ? 0 : -1; }
int sbx_ax25_set_params(int w, int p, int n2, int t1, int t3) { return 0; }
int sbx_ax25_set_extended(int on) { return 0; }
void sbx_ax25_listen(int on) { (void)on; }
int sbx_ax25_connect(const char *peer, const char *path) { return -1; }
void sbx_ax25_disconnect(void) {}
int sbx_ax25_send(const uint8_t *d, int n) { return 0; }
int sbx_ax25_read(uint8_t *o, int max) { return 0; }
int sbx_ax25_state(void) { return 0; }
int sbx_ax25_idle(void) { return 1; }
int sbx_ax25_peer(char *o, int max) { return 0; }
int sbx_ax25_poll_event(void) { return 0; }
void sbx_ax25_tick(int dt) { (void)dt; }
int sbx_ax25_has_tx(void) { return 0; }
#endif
#include "tx_at_dial.h"
#include "../app/gen_tx.c"
#include "../app/pkt_csma.c"
#include "../app/pkt_cfg.c"
#include "../app/pkt_auto.c"
#include "../app/zmach.c"
#include "../app/bbs_game.c"
#include "../app/bbs_cmd.c"
#include "../app/pkt_link.c"

#define MHZ(x) ((uint32_t)((x) * 1000000.0 + 0.5))

static int has(const char *s, const char *n)
{
    for (; *s; s++) {
        int k = 0;

        while (n[k] && s[k] == n[k])
            k++;
        if (!n[k])
            return 1;
    }
    return 0;
}

#ifndef PKT_FAKE_LIB
static void radio_takes(int keys)
{
    if (radio_want_tx > 0 && keys)
        radio_tx.on = 1;
    if (radio_want_tx == 0)
        radio_tx.on = 0;
    radio_want_tx = -1;
}
#endif

static void reset_world(void)
{
    radio_want_tx = -1;
    radio_tx_hold = radio_tx_end = radio_tx_digital = 0;
    radio_hold = radio_held = radio_want_dsp_flash = 0;
    memset(&radio_tx, 0, sizeof radio_tx);
    radio.rx = 1;
    radio.hz = MHZ(145.010);
    radio.mode = RADIO_FM;
    radio.squelch_open = radio.channel_busy = 0;
    dsp_from_sd = 1;
    memset(&set, 0, sizeof set);
    memcpy(set.ft8_call, "N0CALL", 7);
    tx_guard_init();
    tx_guard_set_enabled(1);
    tx_guard_operator();
    tx_guard_clock(0);
}

/* ------------------------------------------------------------ the locks */

static void locks(void)
{
    struct pkt_snap s;

    reset_world();
    pkt_link_snap(&s);
    CHECK_EQ(s.auto_on, 0);             /* OFF at every start */
    CHECK_EQ(s.locked, 1);
    CHECK_EQ(GEN_TX_BENCH_BBS, 0);
    tx_guard_set_enabled(0);
    CHECK_EQ(pkt_link_auto(1), TXG_TX_OFF);         /* Transmit OFF first, though locked */
    CHECK_EQ(pkt_link_connect("K1ABC"), TXG_TX_OFF);
    tx_guard_set_enabled(1);
    CHECK_EQ(pkt_link_auto(1), TXG_LOCKED);         /* the bench switch */
    CHECK_EQ(pkt_link_connect("K1ABC"), TXG_LOCKED);
    CHECK_EQ(gen_tx_unlock(GEN_TX_BBS, 1, 1), 0);
    tx_guard_clock(GEN_TX_PRESS_MS + 1);
    CHECK_EQ(pkt_link_auto(1), TXG_NO_OPERATOR);    /* no touch just now */
    CHECK_EQ(pkt_link_connect("K1ABC-7"), TXG_NO_OPERATOR);
    tx_guard_operator();
    CHECK_EQ(pkt_link_connect("K1/ABC"), TXG_LOCKED);   /* not a call */
    CHECK_EQ(pkt_link_connect("K1ABC-16"), TXG_LOCKED);
    CHECK_EQ(asks, 0);
    CHECK_EQ(gen_tx_armed(GEN_TX_BBS), 0);
    CHECK(has(gen_tx_kind_name(GEN_TX_BBS), "bbs"));
    CHECK_EQ(gen_tx_kind_of("bbs"), GEN_TX_BBS);
    gen_tx_unlock(GEN_TX_BBS, 0, 1);
}

#ifndef PKT_FAKE_LIB
/* ------------------------------------------------------------ the far station */

#define RATE 24000
#define SPB  20                         /* samples a bit at 1200 Bd */

static uint16_t fcs_of(const uint8_t *b, int n)
{
    uint16_t crc = 0xFFFF;

    for (int i = 0; i < n; i++) {
        crc ^= b[i];
        for (int k = 0; k < 8; k++)
            crc = crc & 1 ? (uint16_t)((crc >> 1) ^ 0x8408) : (uint16_t)(crc >> 1);
    }
    return (uint16_t)~crc;
}

static int addr(uint8_t *o, const char *call, int ssid, int c, int last)
{
    int k = 0;

    for (; k < 6; k++)
        o[k] = (uint8_t)((call[k] && k < (int)strlen(call) ? call[k] : ' ') << 1);
    o[6] = (uint8_t)(0x60 | ssid << 1 | (c ? 0x80 : 0) | (last ? 1 : 0));
    return 7;
}

/* a frame from K1ABC-7 to N0CALL-1 (or @to), control @ctl, info @info */
static int build(uint8_t *o, const char *to, int to_ssid, int cmd, uint8_t ctl, const char *info)
{
    int n = 0;

    n += addr(o + n, to, to_ssid, cmd, 0);
    n += addr(o + n, "K1ABC", 7, !cmd, 1);
    o[n++] = ctl;
    if (info) {
        o[n++] = 0xF0;
        memcpy(o + n, info, strlen(info));
        n += (int)strlen(info);
    }
    return n;
}

static int16_t air[RATE * 8];
static long n_air;
static double ph;
static int tone_mark = 1;

static void bit_out(int b)              /* NRZI: a 0 changes the tone */
{
    if (!b)
        tone_mark = !tone_mark;
    for (int k = 0; k < SPB; k++) {
        ph += 2 * M_PI * (tone_mark ? 1200 : 2200) / RATE;
        air[n_air++] = (int16_t)(3000 * 5 * sin(ph));   /* the discriminator: 5 units a Hz */
    }
}

static void byte_out(int v, int stuff, int *ones)
{
    for (int k = 0; k < 8; k++) {
        int b = v >> k & 1;

        bit_out(b);
        if (!stuff)
            continue;
        *ones = b ? *ones + 1 : 0;
        if (*ones == 5) {
            bit_out(0);
            *ones = 0;
        }
    }
}

static char heard[64][400];
static int n_heard;

static void on_frame(const char *tnc2, int len)
{
    if (n_heard < 64 && len < 400) {
        memcpy(heard[n_heard], tnc2, (size_t)len);
        heard[n_heard][len] = 0;
        n_heard++;
    }
    pkt_link_frame(tnc2, len);
}

/* the far station sends @f (@n bytes) to us: the receiver takes it */
static void peer_send(const uint8_t *f, int n)
{
    uint16_t fcs = fcs_of(f, n);
    int ones = 0;

    n_air = 0;
    for (int k = 0; k < 2400; k++)
        air[n_air++] = 0;
    for (int k = 0; k < 30; k++)
        byte_out(0x7E, 0, &ones);
    for (int i = 0; i < n; i++)
        byte_out(f[i], 1, &ones);
    byte_out(fcs & 0xFF, 1, &ones);
    byte_out(fcs >> 8, 1, &ones);
    for (int k = 0; k < 4; k++)
        byte_out(0x7E, 0, &ones);
    for (int k = 0; k < 2400; k++)
        air[n_air++] = 0;
    for (long i = 0; i < n_air; i += 240)
        sbx_aprs_rx_samples(air + i, (int)(n_air - i < 240 ? n_air - i : 240));
}

/* ------------------------------------------------------------ our frames */

struct got {
    uint8_t b[400];
    int n;
};
static struct got got[16];
static int n_got;
static int16_t tx[RATE * 8];
static long starts[16];
static int n_starts;

/* a frame's samples from @at, bit-aligned: the tones, NRZI undone; the
 * bits between flags unstuffed into bytes, the FCS checked */
static uint8_t raw[RATE * 8 / SPB];

static void take_apart(long at, long end)
{
    int prev = 1, nr = 0, last_flag = -1;

    for (long i = at; i + SPB <= end; i += SPB) {
        double c1 = 0, s1 = 0, c2 = 0, s2 = 0;
        int mark;

        for (int k = 0; k < SPB; k++) {
            double x = tx[i + k];

            c1 += x * cos(2 * M_PI * 1200 * k / RATE);
            s1 += x * sin(2 * M_PI * 1200 * k / RATE);
            c2 += x * cos(2 * M_PI * 2200 * k / RATE);
            s2 += x * sin(2 * M_PI * 2200 * k / RATE);
        }
        if (c1 * c1 + s1 * s1 + c2 * c2 + s2 * s2 < 1.0)
            break;                      /* the carrier alone: the frame is over */
        mark = c1 * c1 + s1 * s1 > c2 * c2 + s2 * s2;
        raw[nr++] = (uint8_t)(mark == prev);    /* no change: 1 */
        prev = mark;
    }
    for (int i = 7; i < nr; i++) {
        static const uint8_t flag[8] = { 0, 1, 1, 1, 1, 1, 1, 0 };
        struct got g;
        int ones = 0, nb = 0;
        uint8_t cur = 0;

        if (memcmp(raw + i - 7, flag, 8))
            continue;
        if (last_flag >= 0 && i - 7 - last_flag > 8 * 17 && n_got < 16) {
            g.n = 0;
            for (int k = last_flag + 1; k <= i - 8; k++) {
                if (ones == 5) {        /* the 0 stuffed after five 1s */
                    ones = 0;
                    continue;
                }
                ones = raw[k] ? ones + 1 : 0;
                cur = (uint8_t)(cur >> 1 | raw[k] << 7);
                if (++nb == 8) {
                    if (g.n < (int)sizeof g.b)
                        g.b[g.n++] = cur;
                    nb = 0;
                }
            }
            if (!nb && g.n >= 17 && fcs_of(g.b, g.n - 2) == (uint16_t)(g.b[g.n - 2] | g.b[g.n - 1] << 8)) {
                g.n -= 2;
                got[n_got++] = g;
            }
        }
        last_flag = i;
    }
}

static int keyups;

/* polls for up to @ms; if we key, the whole transmission run (the voc
 * task's samples, the aprs task's handover) and taken apart: frames got */
static int run(int ms)
{
    long n = 0;
    const struct dv_mode *d;

    n_got = 0;
    for (int t = 0; t < ms; t += 20) {
        host_rtos_ticks += 20;
        pkt_link_fast();
        if (t % 100 == 0)
            pkt_link_poll();
        gen_tx_poll();
        if (radio_want_tx > 0)
            break;
    }
    if (radio_want_tx <= 0)
        return 0;
    keyups++;
    CHECK_EQ(asked_src, TXG_SRC_BBS);
    CHECK_EQ(asked_s, PKT_ASK_S);
    CHECK_EQ(radio.mode, RADIO_FM);
    CHECK(!radio.channel_busy);         /* never keyed while busy */
    radio_takes(1);
    gen_tx_poll();
    CHECK_EQ(gen_tx_state(), GEN_TX_ON);
    d = gen_tx_voc_mode();
    CHECK(d != 0);
    if (!d)
        return 0;
    d->tx_start();
    radio_tx_hold = 1;                  /* the voc task has it */
    gen_tx_poll();
    n_starts = 0;
    for (long calls = 0; n + LINK_TX_PER <= (long)(sizeof tx / sizeof tx[0]); calls++) {
        int16_t out[LINK_TX_PER];
        int was = ch.wait, r;

        if (calls % 160 == 0) {         /* 20 ms: the aprs task's loop */
            host_rtos_ticks += 20;
            pkt_link_fast();
        }
        r = d->tx_sample(0, out);
        if (was && !ch.wait && n_starts < 16)
            starts[n_starts++] = n;     /* a frame begins here */
        for (int k = 0; k < LINK_TX_PER; k++)
            tx[n + k] = out[k];
        n += LINK_TX_PER;
        if (!r)
            break;
    }
    CHECK(n / (double)RATE < PKT_ASK_S);
    if (getenv("PKT_DEBUG"))
        printf("run: %ld samples, %d frame starts, heard %d\n", n, n_starts, n_heard);
    for (int s = 0; s < n_starts; s++) {
        int before = n_got;

        /* the bit clock: the frame's first sample, or a little after it */
        for (int off = 0; off < SPB && n_got == before; off++)
            take_apart(starts[s] + off, s + 1 < n_starts ? starts[s + 1] : n);
        CHECK(n_got > before);          /* each start a good frame */
    }
    radio_tx_hold = 0;
    gen_tx_poll();
    radio_takes(0);
    gen_tx_poll();
    host_rtos_ticks += 20;
    pkt_link_poll();
    for (int i = 0; i < n_got; i++) {    /* every frame ours: N0CALL-1 (the ID) */
        struct got *g = &got[i];

        CHECK(g->n >= 15);
        CHECK(!memcmp(g->b + 7, "\x9c\x60\x86\x82\x98\x98", 6));   /* "N0CALL" << 1 */
        CHECK_EQ(g->b[13] >> 1 & 15, 1);                              /* SSID 1 */
    }
    return n_got;
}

static int is_i(const struct got *g) { return !(g->b[14] & 1); }
static int ctl(const struct got *g) { return g->b[14]; }
static const char *info_of(const struct got *g, char *t)
{
    int k = 0;

    for (int i = 16; i < g->n && k < 399; i++)
        t[k++] = (char)g->b[i];
    t[k] = 0;
    return t;
}

/* the far station's side of a connection */
static struct {
    int vr, vs;
    char text[4096];
    int n;
} far;

/* take our frames: I frames in order into far.text; 1 if any came */
static int far_hear(void)
{
    char t[400];
    int any = 0;

    for (int i = 0; i < n_got; i++) {
        if (is_i(&got[i]) && (ctl(&got[i]) >> 1 & 7) == far.vr) {
            far.vr = (far.vr + 1) & 7;
            info_of(&got[i], t);
            if (far.n + (int)strlen(t) < (int)sizeof far.text - 1) {
                memcpy(far.text + far.n, t, strlen(t));
                far.n += (int)strlen(t);
                far.text[far.n] = 0;
            }
            any = 1;
        }
    }
    return any;
}

static void far_rr(void)
{
    uint8_t f[32];

    peer_send(f, build(f, "N0CALL", 1, 0, (uint8_t)(far.vr << 5 | 0x01), 0));
}

/* the far station types @s: an I frame; then hears all our answers */
static void far_type(const char *s)
{
    uint8_t f[300];

    far.n = 0;
    far.text[0] = 0;
    peer_send(f, build(f, "N0CALL", 1, 1, (uint8_t)(far.vr << 5 | far.vs << 1), s));
    far.vs = (far.vs + 1) & 7;
    for (int k = 0; k < 12; k++) {      /* our answers, acked as they come */
        if (!run(3000))
            break;
        if (far_hear())
            far_rr();
    }
}

static void fresh_box(void)
{
    bbs_box_init(&box);
    box.ready = 1;
}

static void far_connect(void)
{
    uint8_t f[32];

    memset(&far, 0, sizeof far);
    peer_send(f, build(f, "N0CALL", 1, 1, 0x3F, 0));    /* SABM, P */
}

/* ------------------------------------------------------------ AUTO */

static void auto_session(void)
{
    struct pkt_snap s;
    uint8_t f[32];
    int n;

    reset_world();
    fresh_box();
    CHECK_EQ(gen_tx_unlock(GEN_TX_BBS, 1, 1), 0);
    tx_guard_operator();
    CHECK_EQ(pkt_link_auto(1), TXG_OK);
    run(300);                           /* AUTO taken, the call set */
    pkt_link_snap(&s);
    CHECK_EQ(s.auto_on, 1);
    CHECK_EQ(s.why, PKT_AUTO_YES);
    CHECK(host_same(s.call, "N0CALL-1"));
    CHECK_EQ(tx_guard_bbs_auto_on(), 1);            /* AUTO ON: the watchdog's exception */
    /* a caller: UA, then the welcome */
    asks = 0;
    far_connect();
    n = run(3000);
    CHECK(n >= 1);
    CHECK(n >= 1 && ctl(&got[0]) == 0x73);          /* UA, F */
    printf("connect answered: %d frames in the first transmission\n", n);
    far_hear();
    for (int k = 0; k < 6 && !has(far.text, "N0CALL-1>"); k++) {
        far_rr();
        if (!run(3000))
            break;
        far_hear();
    }
    CHECK(has(far.text, "ShackBox BBS N0CALL-1"));
    CHECK(has(far.text, "Hello K1ABC"));
    pkt_link_snap(&s);
    CHECK_EQ(s.kind, PKT_AUTO);
    CHECK_EQ(s.state, 2);
    CHECK(host_same(s.peer, "K1ABC-7"));
    CHECK_EQ(s.conns, 1);
    far_rr();
    run(1000);
    /* list, send, read */
    far_type("L\r");
    CHECK(has(far.text, "No messages"));
    far_type("S N0CALL\r");
    CHECK(has(far.text, "Subject:"));
    far_type("Bench test\r");
    far_type("Hello from the far TNC\r");
    far_type("/EX\r");
    CHECK(has(far.text, "Message 1 saved"));
    CHECK_EQ(box.n, 1);
    CHECK(host_same(box.msg[0].from, "K1ABC"));
    CHECK(host_same(box.msg[0].to, "N0CALL"));
    CHECK(host_same(box.msg[0].body, "Hello from the far TNC\r"));
    CHECK_EQ(box.dirty[0], 1);          /* to the card */
    far_type("R 1\r");
    CHECK(has(far.text, "Subject: Bench test"));
    /* bye: 73, then DISC from us */
    far_type("B\r");
    CHECK(has(far.text, "73 de N0CALL-1"));
    {
        int disc = 0;

        for (int k = 0; k < 6 && !disc; k++) {
            for (int i = 0; i < n_got; i++)
                disc |= ctl(&got[i]) == 0x53;
            if (!disc && !run(8000))
                break;
            for (int i = 0; i < n_got; i++)
                disc |= ctl(&got[i]) == 0x53;
        }
        CHECK(disc);
    }
    peer_send(f, build(f, "N0CALL", 1, 0, 0x73, 0));    /* UA */
    run(200);
    pkt_link_snap(&s);
    CHECK_EQ(s.kind, PKT_NONE);
    CHECK_EQ(s.state, 0);
    CHECK(s.term[s.n_term - 1][0] && has(s.term[s.n_term - 1], "disconnected"));
    printf("AUTO session: %d transmissions, %u ms keyed (AUTO's count)\n", keyups, (unsigned)s.air_ms);
    CHECK(s.air_ms > 0 && s.air_ms < PKT_AUTO_AIR_S * 1000u);
    /* resting: a new caller is not answered at all for PKT_AUTO_REST_S */
    far_connect();
    CHECK_EQ(run(5000), 0);
    host_rtos_ticks += PKT_AUTO_REST_S * 1000;
    run(300);
    far_connect();
    CHECK(run(3000) >= 1);              /* answered again */
    sbx_ax25_disconnect();              /* (the test's: the link dropped) */
    for (int k = 0; k < 40 && sbx_ax25_state(); k++)
        run(1000);
}

/* a full mailbox listed to a caller: every line of it and the prompt, in
 * order, over the air (#150: cut after 600 characters) */
static void full_list(void)
{
    sbx_bbs_msg m;
    const char *at;
    char line[80];

    reset_world();
    fresh_box();
    for (int i = 0; i < BBS_MSGS; i++) {
        memset(&m, 0, sizeof m);
        format(m.from, sizeof m.from, "N%dCALL", i % 10);
        format(m.to, sizeof m.to, "ALL");
        memset(m.subject, 'a' + i, sizeof m.subject - 1);
        format(m.body, sizeof m.body, "x\r");
        CHECK(bbs_box_add(&box, &m) >= 0);
    }
    CHECK_EQ(gen_tx_unlock(GEN_TX_BBS, 1, 1), 0);
    tx_guard_operator();
    CHECK_EQ(pkt_link_auto(1), TXG_OK);
    run(300);
    host_rtos_ticks += PKT_AUTO_REST_S * 1000;       /* the rest after the last caller */
    run(300);
    far_connect();
    run(3000);
    far_hear();
    for (int k = 0; k < 6 && !has(far.text, "N0CALL-1>"); k++) {
        far_rr();
        if (!run(3000))
            break;
        far_hear();
    }
    CHECK(has(far.text, "N0CALL-1>"));
    far_rr();
    run(1000);
    far_type("L 24\r");
    printf("a full list: %d characters over the air\n", far.n);
    at = far.text;
    for (int i = 0; i < BBS_MSGS; i++) {
        memset(&m, 0, sizeof m);
        memset(m.subject, 'a' + i, sizeof m.subject - 1);
        format(line, sizeof line, "N%dCALL > ALL %s\r", i % 10, m.subject);
        while (*at && strncmp(at, line, strlen(line)))
            at++;
        CHECK(*at != 0);
    }
    CHECK(has(at, "N0CALL-1>"));
    CHECK(far.n > 600);
    sbx_ax25_disconnect();              /* (the test's: the link dropped) */
    for (int k = 0; k < 40 && sbx_ax25_state(); k++)
        run(1000);
}

/* never keyed while the channel is busy */
static void busy_channel(void)
{
    reset_world();
    fresh_box();
    host_rtos_ticks += 3600 * 1000;     /* a new hour */
    tx_guard_operator();
    CHECK_EQ(pkt_link_auto(1), TXG_OK);
    run(300);
    radio.squelch_open = radio.channel_busy = 1;             /* somebody on the channel */
    far_connect();
    for (int k = 0; k < 10; k++)
        CHECK_EQ(run(1000), 0);
    radio.squelch_open = radio.channel_busy = 0;
    CHECK(run(3000) >= 1);              /* clear: answered */
    sbx_ax25_disconnect();
    for (int k = 0; k < 40 && sbx_ax25_state(); k++)
        run(1000);
}

/* SQL 0: the squelch open on plain noise, nobody there (#238): the
 * operator's connection is sent. Somebody there: it waits, says so, and
 * its tries are not used up meanwhile */
static void open_squelch(void)
{
    struct pkt_snap s;
    int told = 0;

    reset_world();
    fresh_box();
    host_rtos_ticks += 3600 * 1000;
    tx_guard_operator();
    CHECK_EQ(pkt_link_auto(0), TXG_OK);
    run(300);
    radio.squelch_open = 1;             /* open on noise */
    radio.channel_busy = 0;
    CHECK_EQ(pkt_link_connect("K1ABC-7"), TXG_OK);
    CHECK(run(4000) >= 1);
    pkt_link_bye();
    for (int k = 0; k < 60 && sbx_ax25_state(); k++)
        run(1000);
    pkt_link_snap(&s);
    CHECK_EQ(s.kind, PKT_NONE);

    host_rtos_ticks += 3600 * 1000;
    tx_guard_clock(3600 * 1000);
    tx_guard_operator();
    radio.channel_busy = 1;
    CHECK_EQ(pkt_link_connect("K1ABC-7"), TXG_OK);
    for (int k = 0; k < 50; k++)
        CHECK_EQ(run(1000), 0);
    CHECK_EQ(sbx_ax25_state(), 1);      /* still trying: nothing sent, nothing used up */
    pkt_link_snap(&s);
    for (int i = 0; i < s.n_term; i++)
        told += has(s.term[i], "waiting for a clear channel");
    CHECK_EQ(told, 1);
    radio.channel_busy = 0;
    CHECK(run(4000) >= 1);              /* clear: sent */
    /* a channel never clear: it ends by itself */
    radio.channel_busy = 1;
    for (int k = 0; k < 200 && sbx_ax25_state(); k++)
        run(1000);
    CHECK_EQ(sbx_ax25_state(), 0);
    radio.squelch_open = radio.channel_busy = 0;
    run(1000);
}

/* refused: nothing at all is sent (no UA, no DM) */
static void refusals(void)
{
    struct pkt_snap s;

    reset_world();
    host_rtos_ticks += 3600 * 1000;
    tx_guard_operator();
    CHECK_EQ(pkt_link_auto(0), TXG_OK); /* AUTO OFF */
    run(600);
    far_connect();
    CHECK_EQ(run(5000), 0);
    pkt_link_snap(&s);
    CHECK(host_same(s.call, PKT_DEAF_CALL));        /* the link answers nobody */
    tx_guard_operator();
    CHECK_EQ(pkt_link_auto(1), TXG_OK);
    radio.hz = MHZ(144.390);            /* APRS: a keep-out */
    run(600);
    pkt_link_snap(&s);
    CHECK_EQ(s.why, PKT_AUTO_BAND + TXG_AUTO_KEEPOUT);
    CHECK(host_same(s.call, PKT_DEAF_CALL));
    far_connect();
    CHECK_EQ(run(5000), 0);
    radio.hz = MHZ(28.150);             /* below 6 m */
    run(600);
    pkt_link_snap(&s);
    CHECK_EQ(s.why, PKT_AUTO_BAND + TXG_AUTO_BELOW_6M);
    far_connect();
    CHECK_EQ(run(5000), 0);
    radio.hz = MHZ(50.620);             /* 6 m: answered */
    run(600);
    far_connect();
    CHECK(run(3000) >= 1);
    /* Transmit OFF: AUTO OFF, the session let go, nothing more sent */
    tx_guard_set_enabled(0);
    run(300);
    pkt_link_snap(&s);
    CHECK_EQ(s.auto_on, 0);
    far_rr();
    for (int k = 0; k < 30; k++)
        CHECK_EQ(run(1000), 0);
    CHECK_EQ(sbx_ax25_state(), 0);      /* timed out, never sent */
    tx_guard_set_enabled(1);
    tx_guard_operator();
    run(300);
    pkt_link_snap(&s);
    CHECK_EQ(s.auto_on, 0);             /* stays OFF: a touch on AUTO again */
}

/* the connections an hour */
static void per_hour(void)
{
    int answered = 0;

    reset_world();
    host_rtos_ticks += 3600 * 1000;
    tx_guard_operator();
    CHECK_EQ(pkt_link_auto(1), TXG_OK);
    run(300);
    for (int k = 0; k < PKT_AUTO_PER_HOUR + 1; k++) {
        tx_guard_operator();            /* the watchdog fed (not ours to test here) */
        far_connect();
        if (run(3000) >= 1)
            answered++;
        sbx_ax25_disconnect();
        for (int j = 0; j < 40 && sbx_ax25_state(); j++)
            run(1000);
        host_rtos_ticks += (PKT_AUTO_REST_S + 1) * 1000;
        run(300);
    }
    CHECK_EQ(answered, PKT_AUTO_PER_HOUR);
}

/* the operator's own connection: attended, AUTO OFF, at 144.390 too */
static void by_hand(void)
{
    struct pkt_snap s;
    int n;

    reset_world();
    host_rtos_ticks += 3600 * 1000;
    pkt_link_auto(0);
    run(300);
    radio.hz = MHZ(144.990);
    tx_guard_operator();
    CHECK_EQ(pkt_link_connect("W1AW-4"), TXG_OK);
    n = run(3000);
    CHECK(n >= 1 && ctl(&got[0]) == 0x3F);          /* SABM, P */
    CHECK(n >= 1 && !memcmp(got[0].b, "\xae\x62\x82\xae\x40\x40", 6));     /* to W1AW */
    pkt_link_snap(&s);
    CHECK_EQ(s.kind, PKT_HAND);
    CHECK_EQ(s.auto_on, 0);
    CHECK_EQ(tx_guard_bbs_auto_on(), 0);            /* the operator's own: no exception */
    pkt_link_bye();
    for (int k = 0; k < 40 && sbx_ax25_state(); k++)
        run(1000);
    pkt_link_snap(&s);
    CHECK_EQ(s.kind, PKT_NONE);
    CHECK_EQ(gen_tx_armed(GEN_TX_BBS), 0);          /* disarmed once over */
    /* Transmit OFF: no connect */
    tx_guard_set_enabled(0);
    CHECK_EQ(pkt_link_connect("W1AW-4"), TXG_TX_OFF);
}
#endif

/* the BBS on the TERM view, Transmit OFF: its mail and a game, and not a
 * frame; AUTO's link deaf meanwhile */
static int term_has(const char *s)
{
    static struct pkt_snap t;

    pkt_link_snap(&t);
    for (int i = 0; i < t.n_term; i++)
        if (has(t.term[i], s))
            return 1;
    return 0;
}

static void typed(const char *s)
{
    CHECK_EQ(pkt_link_send(s), 0);
    for (int k = 0; k < 6; k++)
        pkt_link_poll();
}

static void local(void)
{
    static struct pkt_snap s;
    int asked;

    reset_world();
    tx_guard_set_enabled(0);
    pkt_link_poll();
    asked = asks;
    CHECK_EQ(pkt_link_send("L"), -1);                   /* nobody there */
    CHECK_EQ(pkt_link_local(), 0);
    pkt_link_poll();
    pkt_link_snap(&s);
    CHECK_EQ(s.kind, PKT_LOCAL);
    CHECK_EQ(s.state, 2);
    CHECK_STR(s.call, PKT_DEAF_CALL);
    CHECK_EQ(pkt_link_local(), -1);
    CHECK(pkt_link_connect("W1AW") != TXG_OK);
    CHECK(term_has("ShackBox BBS"));
    typed("G");
    CHECK(term_has("LANDER"));
    typed("G LANDER");
    CHECK(term_has("Height 100"));
    typed("/Q");
    for (int k = 0; k < s.n_term; k++)
        CHECK(strlen(s.term[k]) <= PKT_TERM_W);
    typed("B");
    pkt_link_snap(&s);
    CHECK_EQ(s.kind, PKT_NONE);
    CHECK_EQ(pkt_link_local(), 0);
    pkt_link_poll();
    pkt_link_bye();
    pkt_link_poll();
    pkt_link_snap(&s);
    CHECK_EQ(s.kind, PKT_NONE);
    CHECK_EQ(pkt_link_local(), 0);
    pkt_link_poll();
    typed("G GUESS");
    run(599000);
    pkt_link_snap(&s);
    CHECK_EQ(s.kind, PKT_LOCAL);
    run(3000);                                          /* forgotten: callers are heard again */
    pkt_link_snap(&s);
    CHECK_EQ(s.kind, PKT_NONE);
    CHECK_EQ(asks, asked);                              /* never keyed */
    CHECK_EQ(mem_out, 0);
}

/* the limits set by the gui or the console: refused out of range; in
 * force at the next poll (shown); kept for the card (dirty once); the
 * card's file taken at start unless a change waits */
static void settings(void)
{
    struct pkt_cfg c, d;
    struct pkt_snap s;

    reset_world();
    pkt_link_poll();
    pkt_link_snap(&s);
    CHECK_EQ(s.conns_max, PKT_AUTO_PER_HOUR);
    CHECK_EQ(s.air_max_s, PKT_AUTO_AIR_S);
    CHECK_EQ(pkt_link_cfg_dirty(&d), 0);
    CHECK_EQ(pkt_link_cfg_set(PKT_CFG_CONNS, 11), -1);
    CHECK_EQ(pkt_link_cfg_set(PKT_CFG_AIR_S, 9), -1);
    CHECK_EQ(pkt_link_cfg_set(PKT_CFG_WINDOW, 0), -1);
    CHECK_EQ(pkt_link_cfg_dirty(&d), 0);                /* nothing changed: nothing to write */
    CHECK_EQ(pkt_link_cfg_set(PKT_CFG_CONNS, 2), 0);
    CHECK_EQ(pkt_link_cfg_set(PKT_CFG_AIR_S, 120), 0);
    pkt_link_poll();
    pkt_link_snap(&s);
    CHECK_EQ(s.conns_max, 2);
    CHECK_EQ(s.air_max_s, 120);
    CHECK_EQ(P.au.cfg.v[PKT_CFG_CONNS], 2);
    /* the card's file read after that change: the change wins */
    pkt_cfg_defaults(&c);
    pkt_link_cfg_loaded(&c);
    pkt_link_poll();
    CHECK_EQ(P.au.cfg.v[PKT_CFG_CONNS], 2);
    CHECK_EQ(pkt_link_cfg_dirty(&d), 1);
    CHECK_EQ(d.v[PKT_CFG_CONNS], 2);
    CHECK_EQ(d.v[PKT_CFG_AIR_S], 120);
    CHECK_EQ(pkt_link_cfg_dirty(&d), 0);                /* written once */
    /* a file read with nothing waiting: in force */
    pkt_cfg_set(&c, PKT_CFG_CONNS, 7);
    pkt_link_cfg_loaded(&c);
    pkt_link_poll();
    CHECK_EQ(P.au.cfg.v[PKT_CFG_CONNS], 7);
    pkt_link_cfg_get(&d);
    CHECK_EQ(d.v[PKT_CFG_CONNS], 7);
    CHECK_EQ(pkt_link_cfg_dirty(&d), 0);
    c.v[PKT_CFG_PACLEN] = 999;                          /* a bad one: ignored */
    pkt_link_cfg_loaded(&c);
    pkt_link_poll();
    CHECK_EQ(P.au.cfg.v[PKT_CFG_PACLEN], PKT_PACLEN);
    /* the console: shown with the ranges; set; refused out of range or
       not from USB, nothing changed */
    {
        char a0[] = "set", a1[] = "keyed", a2[] = "90", b2[] = "301", c1[] = "nope", d2[] = "9x";
        char *ok[] = { a0, a1, a2 }, *high[] = { a0, a1, b2 }, *bad[] = { a0, c1, a2 }, *junk[] = { a0, a1, d2 };

        said[0] = 0;
        CHECK_EQ(pkt_link_cmd(0, 0), CMD_OK);
        if (getenv("PKT_DEBUG"))
            printf("%s", said);
        CHECK(has(said, "AUTO OFF") && has(said, "keyed") && has(said, "(10..300, default 60)"));
        CHECK(has(said, "window") && has(said, "(1..7, default 2)") && has(said, "conns") && has(said, "(1..10, default 4)"));
        said[0] = 0;
        CHECK_EQ(pkt_link_cmd(3, ok), CMD_OK);
        pkt_link_poll();
        CHECK_EQ(P.au.cfg.v[PKT_CFG_AIR_S], 90);
        said[0] = 0;
        CHECK_EQ(pkt_link_cmd(3, high), CMD_OK);
        CHECK(has(said, "refused, outside 10..300"));
        pkt_link_poll();
        CHECK_EQ(P.au.cfg.v[PKT_CFG_AIR_S], 90);
        CHECK_EQ(pkt_link_cmd(3, bad), CMD_USAGE);
        CHECK_EQ(pkt_link_cmd(3, junk), CMD_USAGE);
        CHECK_EQ(pkt_link_cmd(2, ok), CMD_USAGE);
        is_local = 0;
        said[0] = 0;
        a2[0] = '7';                    /* "70" */
        CHECK_EQ(pkt_link_cmd(3, ok), CMD_OK);
        CHECK(has(said, "USB console only"));
        pkt_link_poll();
        CHECK_EQ(P.au.cfg.v[PKT_CFG_AIR_S], 90);
        is_local = 1;
        pkt_link_cfg_dirty(&d);
    }
    /* the watchdog's exception follows AUTO, off at every start; Transmit
       OFF ends both, and they stay off until a touch turns AUTO ON */
    CHECK_EQ(tx_guard_bbs_auto_on(), 0);
    CHECK_EQ(gen_tx_unlock(GEN_TX_BBS, 1, 1), 0);
    tx_guard_operator();
    CHECK_EQ(pkt_link_auto(1), TXG_OK);
    pkt_link_poll();
    CHECK_EQ(tx_guard_bbs_auto_on(), 1);
    tx_guard_set_enabled(0);
    pkt_link_poll();
    CHECK_EQ(tx_guard_bbs_auto_on(), 0);
    pkt_link_snap(&s);
    CHECK_EQ(s.auto_on, 0);
    tx_guard_set_enabled(1);
    pkt_link_poll();
    CHECK_EQ(tx_guard_bbs_auto_on(), 0);
    CHECK_EQ(pkt_link_auto(0), TXG_OK);
    pkt_link_poll();
    gen_tx_unlock(GEN_TX_BBS, 0, 1);
    /* back to the defaults for what follows */
    pkt_cfg_defaults(&c);
    pkt_link_cfg_loaded(&c);
    pkt_link_poll();
}

int main(void)
{
#ifdef PKT_FAKE_LIB
    printf("the link: no host build of shackbox-modes, the locks only\n");
    locks();
#else
    printf("the link: shackbox-modes' own (its host build)\n");
    sbx_aprs_on_frame(on_frame);
    sbx_aprs_rx_start();
    locks();
    auto_session();
    full_list();
    busy_channel();
    open_squelch();
    refusals();
    per_hour();
    by_hand();
#endif
    settings();
    local();
    return check_done("test_pkt_link");
}
