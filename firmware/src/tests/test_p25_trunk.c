/* p25_trunk.c: the P25 trunk-follow config reader (TRUNK.CSV: control
 * channels, a talkgroup allow/deny list, NAC and timers; bad lines
 * skipped and counted; a cellular or out-of-range control channel
 * refused), and the follower driver's radio_can_tune gate (grant -> tune
 * -> return, a refused frequency skipped and counted, hunting the control
 * list). The follower itself (grant -> voice -> control from a synthetic
 * TSBK stream, encrypted skipped, control lost) is tested through its own
 * encoder in crates/p25trunk/tests/e2e.rs; here a scriptable stand-in for
 * sbx_p25t_* drives the driver so its gate and counting are tested
 * deterministically, with a fake radio_can_tune. Receive only: the driver
 * never keys; it only records where it would tune. */
#include "host.h"
#include "lib.h"

/* ---- a scriptable stand-in for the follower (shackbox_p25t.h) ---- */
#include "shackbox_p25t.h"

/* what setup() installed, for the mapping check */
static int fake_init, fake_cc_n, fake_tg_n, fake_unlisted, fake_times_set;
static uint32_t fake_cc[8];
static struct { uint32_t tg; int prio, lock; } fake_tg[64];
static uint32_t fake_nac;
static uint32_t fake_hang, fake_voice, fake_cclost, fake_dwell;
static int fake_rx_n;
static uint32_t fake_rx[8][2];
static int fake_started, fake_stopped, fake_rx_frames_in;
static int fake_algid, fake_kid;

/* a queue of tune requests poll() will hand out, one per sbx_p25t_poll */
static struct sbx_p25t_tune q[16];
static int q_head, q_len;
static void q_push(uint32_t hz, uint8_t kind, uint16_t tg)
{
    int i = (q_head + q_len) % 16;
    q[i].freq_hz = hz;
    q[i].kind = kind;
    q[i].tg = tg;
    q[i].src = 0;
    q[i].pad = 0;
    if (q_len < 16)
        q_len++;
}

void sbx_p25t_init(void)
{
    fake_init++;
    fake_cc_n = fake_tg_n = fake_unlisted = fake_times_set = 0;
    fake_nac = 0;
    fake_rx_n = 0;
    q_head = q_len = 0;
}
int sbx_p25t_cc_add(uint32_t hz)
{
    if (fake_cc_n < 8)
        fake_cc[fake_cc_n++] = hz;
    return 1;
}
void sbx_p25t_cc_clear(void) { fake_cc_n = 0; }
int sbx_p25t_tg_add(uint32_t tg, int priority, int lockout)
{
    if (fake_tg_n < 64) {
        fake_tg[fake_tg_n].tg = tg;
        fake_tg[fake_tg_n].prio = priority;
        fake_tg[fake_tg_n].lock = lockout;
        fake_tg_n++;
    }
    return 1;
}
void sbx_p25t_tg_clear(void) { fake_tg_n = 0; }
void sbx_p25t_follow_unlisted(int on) { fake_unlisted = on; }
void sbx_p25t_set_nac(uint32_t nac) { fake_nac = nac; }
void sbx_p25t_set_times(uint32_t h, uint32_t v, uint32_t c, uint32_t d)
{
    fake_times_set = 1;
    fake_hang = h;
    fake_voice = v;
    fake_cclost = c;
    fake_dwell = d;
}
void sbx_p25t_set_polarity(int p) { (void)p; }
int sbx_p25t_block_add(uint32_t a, uint32_t b) { (void)a; (void)b; return 1; }
int sbx_p25t_rx_range_add(uint32_t lo, uint32_t hi)
{
    if (fake_rx_n < 8) {
        fake_rx[fake_rx_n][0] = lo;
        fake_rx[fake_rx_n][1] = hi;
        fake_rx_n++;
    }
    return 1;
}
void sbx_p25t_rx_range_clear(void) { fake_rx_n = 0; }
void sbx_p25t_start(uint32_t now) { (void)now; fake_started++; }
void sbx_p25t_stop(void) { fake_stopped++; }
int sbx_p25t_rx(const int16_t *disc, int n, uint32_t now)
{
    (void)disc; (void)now;
    fake_rx_frames_in += n;
    return n;
}
void sbx_p25t_voice_algid(int algid, int kid, uint32_t now)
{
    (void)now;
    fake_algid = algid;
    fake_kid = kid;
}
int sbx_p25t_poll(uint32_t now, struct sbx_p25t_tune *out)
{
    (void)now;
    if (q_len == 0)
        return 0;
    *out = q[q_head];
    q_head = (q_head + 1) % 16;
    q_len--;
    return 1;
}
int sbx_p25t_event(struct sbx_p25t_event *out) { (void)out; return 0; }
void sbx_p25t_status(struct sbx_p25t_status *out) { memset(out, 0, sizeof *out); }
int sbx_p25t_iden(int i, uint32_t *b, uint32_t *s) { (void)i; (void)b; (void)s; return 0; }

/* RADIO_P25 and RADIO_DMR are receive mode numbers (drivers/radio.h); the
 * engine no longer names a mode of its own (it is given one by setup), so
 * the test includes radio.h itself */
#include "radio.h"
#include "../app/p25_trunk.c"

/* ---- a fake radio ---- */
static int ct_refuse_cell = 1;          /* refuse the cellular bands */
static int can_tune(uint32_t hz)
{
    if (ct_refuse_cell &&
        ((hz >= 824000000u && hz <= 849000000u) || (hz >= 869000000u && hz <= 894000000u)))
        return 0;
    if (hz < 30000u || hz > 470000000u) /* a rough receiver range */
        return 0;
    return 1;
}

static int tune_n;
static uint32_t tune_hz;
static int tune_mode;
static void tune_rec(uint32_t hz, int mode)
{
    tune_n++;
    tune_hz = hz;
    tune_mode = mode;
}

/* ---- the reader ---- */

static void feed(struct p25t_rd *rd, const char *s)
{
    p25t_rd_feed(rd, s, (int)strlen(s));
}

static void test_reader_good(void)
{
    struct p25t_conf c;
    struct p25t_rd rd;

    p25t_rd_init(&rd, &c, can_tune);
    feed(&rd, "# a P25 trunk file\r\n");
    feed(&rd, "CC,453.012500\n");
    feed(&rd, "CC,460050000\n");               /* Hz, no dot: 460.05 MHz */
    feed(&rd, "TG,1001\n");
    feed(&rd, "TG,1002,5\n");
    feed(&rd, "TG,1003,DENY\n");
    feed(&rd, "TG,1004,PRI,9\n");
    feed(&rd, "NAC,293\n");
    feed(&rd, "UNLISTED,ON\n");
    feed(&rd, "SET,HANG_MS,2500\n");
    feed(&rd, "SET,VOICE_MS,1200\n");
    p25t_rd_end(&rd);

    CHECK_EQ(c.bad, 0);
    CHECK_EQ(c.n_cc, 2);
    CHECK_EQ(c.cc[0], 453012500u);
    CHECK_EQ(c.cc[1], 460050000u);
    CHECK_EQ(c.n_tg, 4);
    CHECK_EQ(c.tg[0].tg, 1001);
    CHECK_EQ(c.tg[0].priority, 0);
    CHECK_EQ(c.tg[0].deny, 0);
    CHECK_EQ(c.tg[1].tg, 1002);
    CHECK_EQ(c.tg[1].priority, 5);
    CHECK_EQ(c.tg[2].tg, 1003);
    CHECK_EQ(c.tg[2].deny, 1);
    CHECK_EQ(c.tg[3].tg, 1004);
    CHECK_EQ(c.tg[3].priority, 9);
    CHECK_EQ(c.nac, 0x293);
    CHECK_EQ(c.unlisted, 1);
    CHECK_EQ(c.hang_ms, 2500);
    CHECK_EQ(c.voice_ms, 1200);
}

static void test_reader_nac_hex(void)
{
    struct p25t_conf c;
    struct p25t_rd rd;

    p25t_rd_init(&rd, &c, can_tune);
    feed(&rd, "NAC,0x4AF\n");
    p25t_rd_end(&rd);
    CHECK_EQ(c.bad, 0);
    CHECK_EQ(c.nac, 0x4AF);
}

/* a NAME line (the card app reads it for a talk group's name) is accepted,
 * not counted as a bad/unknown line, and adds no talk group of its own */
static void test_reader_name_ok(void)
{
    struct p25t_conf c;
    struct p25t_rd rd;

    p25t_rd_init(&rd, &c, can_tune);
    feed(&rd, "TG,1001\n");
    feed(&rd, "NAME,1001,Fire Dispatch\n");
    feed(&rd, "NAME,1002,EMS, North\n");    /* a name with a comma is still OK */
    p25t_rd_end(&rd);
    CHECK_EQ(c.bad, 0);
    CHECK_EQ(c.n_tg, 1);                     /* only the TG line adds a group */
}

static void test_reader_dedupe(void)
{
    struct p25t_conf c;
    struct p25t_rd rd;

    p25t_rd_init(&rd, &c, can_tune);
    feed(&rd, "TG,1001,3\n");
    feed(&rd, "TG,1001,DENY\n");               /* the later line wins */
    p25t_rd_end(&rd);
    CHECK_EQ(c.bad, 0);
    CHECK_EQ(c.n_tg, 1);
    CHECK_EQ(c.tg[0].deny, 1);
}

static void test_reader_bad(void)
{
    struct p25t_conf c;
    struct p25t_rd rd;

    p25t_rd_init(&rd, &c, can_tune);
    feed(&rd, "HELLO,1\n");                     /* keyword */
    feed(&rd, "CC,not_a_freq\n");               /* frequency */
    feed(&rd, "CC,835.000000\n");               /* cellular band */
    feed(&rd, "CC,700.000000\n");               /* out of the receiver's range */
    feed(&rd, "TG,0\n");                        /* talkgroup out of range */
    feed(&rd, "NAC,ZZZ\n");                     /* NAC */
    feed(&rd, "SET,HANG_MS,99\n");              /* below the minimum */
    feed(&rd, "SET,NOPE,1\n");                  /* unknown setting */
    p25t_rd_end(&rd);

    CHECK_EQ(c.bad, 8);
    CHECK_EQ(c.n_cc, 0);
    CHECK_EQ(c.n_tg, 0);
    CHECK_EQ(c.n_first, P25T_FIRST);
    CHECK_EQ(c.first[0].why, P25T_W_KEY);
    CHECK_EQ(c.first[1].why, P25T_W_FREQ);
    CHECK_EQ(c.first[2].why, P25T_W_CELL);
    /* the 4th (out of range) is past n_first; check its reason by a fresh run */
    {
        struct p25t_conf c2;
        struct p25t_rd rd2;

        p25t_rd_init(&rd2, &c2, can_tune);
        feed(&rd2, "CC,700.000000\n");
        p25t_rd_end(&rd2);
        CHECK_EQ(c2.bad, 1);
        CHECK_EQ(c2.first[0].why, P25T_W_RANGE);
    }
}

static void test_reader_long_line(void)
{
    struct p25t_conf c;
    struct p25t_rd rd;
    char big[P25T_LINE + 40];
    int i;

    for (i = 0; i < (int)sizeof big - 1; i++)
        big[i] = 'x';
    big[sizeof big - 1] = 0;

    p25t_rd_init(&rd, &c, can_tune);
    feed(&rd, big);
    feed(&rd, "\n");
    feed(&rd, "TG,5\n");                        /* a good line after the long one */
    p25t_rd_end(&rd);
    CHECK_EQ(c.bad, 1);
    CHECK_EQ(c.first[0].why, P25T_W_LONG);
    CHECK_EQ(c.n_tg, 1);
}

static void test_reader_full(void)
{
    struct p25t_conf c;
    struct p25t_rd rd;
    char line[24];
    int i;

    p25t_rd_init(&rd, &c, can_tune);
    for (i = 0; i < P25T_MAX_CC + 2; i++) {
        format(line, sizeof line, "CC,%d.000000\n", 150 + i);
        feed(&rd, line);
    }
    p25t_rd_end(&rd);
    CHECK_EQ(c.n_cc, P25T_MAX_CC);
    CHECK_EQ(c.bad, 2);                         /* the two past the list */
    CHECK_EQ(c.first[0].why, P25T_W_FULL);
}

/* ---- the driver: setup mapping ---- */

static void test_setup_mapping(void)
{
    struct p25t_conf c;
    struct p25t_rd rd;
    struct p25_trunk t;

    p25t_rd_init(&rd, &c, can_tune);
    feed(&rd, "CC,453.012500\n");
    feed(&rd, "CC,460.050000\n");
    feed(&rd, "TG,1001,4\n");
    feed(&rd, "TG,1002,DENY\n");
    feed(&rd, "NAC,293\n");
    feed(&rd, "UNLISTED,ON\n");
    feed(&rd, "SET,HANG_MS,3000\n");
    p25t_rd_end(&rd);
    CHECK_EQ(c.bad, 0);

    p25_trunk_setup(&t, &c, can_tune, tune_rec, RADIO_P25);
    CHECK_EQ(fake_init, 1);
    CHECK_EQ(fake_cc_n, 2);
    CHECK_EQ(fake_cc[0], 453012500u);
    CHECK_EQ(fake_cc[1], 460050000u);
    CHECK_EQ(fake_tg_n, 2);
    CHECK_EQ(fake_tg[0].tg, 1001);
    CHECK_EQ(fake_tg[0].prio, 4);
    CHECK_EQ(fake_tg[0].lock, 0);
    CHECK_EQ(fake_tg[1].tg, 1002);
    CHECK_EQ(fake_tg[1].lock, 1);
    CHECK_EQ(fake_nac, 0x293);
    CHECK_EQ(fake_unlisted, 1);
    CHECK_EQ(fake_times_set, 1);
    CHECK_EQ(fake_hang, 3000);

    /* the radio's receive ranges go in after setup (sbx_p25t_init cleared
     * them); the driver gives them to the follower so an out-of-range
     * grant is refused there too */
    p25_trunk_rx_range_clear();
    CHECK_EQ(p25_trunk_rx_range(30000u, 200000000u), 1);
    CHECK_EQ(p25_trunk_rx_range(400000000u, 470000000u), 1);
    CHECK_EQ(fake_rx_n, 2);
    CHECK_EQ(fake_rx[1][0], 400000000u);
}

/* ---- the driver: the tune gate ---- */

static void test_grant_tune_return(void)
{
    struct p25t_conf c;
    struct p25_trunk t;

    p25t_conf_clear(&c);
    c.cc[0] = 453012500u;
    c.n_cc = 1;
    c.tg[0].tg = 1001;
    c.n_tg = 1;
    p25_trunk_setup(&t, &c, can_tune, tune_rec, RADIO_P25);
    p25_trunk_start(&t, 0);
    CHECK_EQ(fake_started, 1);

    tune_n = 0;
    /* a stream would give: park on the control channel, then a wanted
     * grant -> tune the voice channel, then (call end) -> back to control */
    q_push(453012500u, SBX_P25T_TUNE_CONTROL, 0);
    q_push(460500000u, SBX_P25T_TUNE_VOICE, 1001);
    q_push(453012500u, SBX_P25T_TUNE_CONTROL, 0);

    CHECK_EQ(p25_trunk_poll(&t, 10), 1);        /* control */
    CHECK_EQ(tune_mode, RADIO_P25);
    CHECK_EQ(tune_hz, 453012500u);
    CHECK_EQ(p25_trunk_poll(&t, 20), 1);        /* voice */
    CHECK_EQ(tune_hz, 460500000u);
    CHECK_EQ(p25_trunk_poll(&t, 30), 1);        /* return */
    CHECK_EQ(tune_hz, 453012500u);

    CHECK_EQ(tune_n, 3);
    CHECK_EQ(t.tuned, 3);
    CHECK_EQ(t.control_tunes, 2);
    CHECK_EQ(t.voice_tunes, 1);
    CHECK_EQ(t.refused, 0);
    CHECK_EQ(t.last_tune_kind, SBX_P25T_TUNE_CONTROL);

    /* nothing queued: poll does nothing */
    CHECK_EQ(p25_trunk_poll(&t, 40), 0);
}

static void test_refused_frequency_skipped(void)
{
    struct p25t_conf c;
    struct p25_trunk t;

    p25t_conf_clear(&c);
    c.cc[0] = 453012500u;
    c.n_cc = 1;
    p25_trunk_setup(&t, &c, can_tune, tune_rec, RADIO_P25);
    p25_trunk_start(&t, 0);

    tune_n = 0;
    /* a voice grant the follower allowed but the radio cannot reach
     * (a cellular frequency) and one it can */
    q_push(860000000u, SBX_P25T_TUNE_VOICE, 1001);  /* cellular: refused */
    q_push(453012500u, SBX_P25T_TUNE_CONTROL, 0);    /* ok */

    CHECK_EQ(p25_trunk_poll(&t, 10), 0);        /* refused, not tuned */
    CHECK_EQ(t.refused, 1);
    CHECK_EQ(t.tuned, 0);
    CHECK_EQ(tune_n, 0);
    CHECK_EQ(p25_trunk_poll(&t, 20), 1);        /* the next one tunes */
    CHECK_EQ(t.tuned, 1);
    CHECK_EQ(tune_n, 1);
}

static void test_control_hunt(void)
{
    struct p25t_conf c;
    struct p25_trunk t;

    p25t_conf_clear(&c);
    c.cc[0] = 453012500u;
    c.cc[1] = 460050000u;
    c.n_cc = 2;
    p25_trunk_setup(&t, &c, can_tune, tune_rec, RADIO_P25);
    p25_trunk_start(&t, 0);

    tune_n = 0;
    /* control lost -> hunt the next control channel in the list */
    q_push(453012500u, SBX_P25T_TUNE_CONTROL, 0);
    q_push(460050000u, SBX_P25T_TUNE_CONTROL, 0);
    CHECK_EQ(p25_trunk_poll(&t, 10), 1);
    CHECK_EQ(p25_trunk_poll(&t, 1600), 1);
    CHECK_EQ(t.control_tunes, 2);
    CHECK_EQ(t.last_tune_hz, 460050000u);
}

static void test_stop_blocks_tunes(void)
{
    struct p25t_conf c;
    struct p25_trunk t;

    p25t_conf_clear(&c);
    c.cc[0] = 453012500u;
    c.n_cc = 1;
    p25_trunk_setup(&t, &c, can_tune, tune_rec, RADIO_P25);
    p25_trunk_start(&t, 0);
    p25_trunk_stop(&t);
    CHECK_EQ(fake_stopped, 1);

    tune_n = 0;
    q_push(453012500u, SBX_P25T_TUNE_CONTROL, 0);
    CHECK_EQ(p25_trunk_poll(&t, 10), 0);        /* stopped: no poll */
    CHECK_EQ(tune_n, 0);
    /* feeding while stopped decodes nothing */
    {
        int16_t d[4] = { 0, 0, 0, 0 };

        CHECK_EQ(p25_trunk_feed(&t, d, 4, 10), 0);
    }
}

static void test_feed_passthrough(void)
{
    struct p25t_conf c;
    struct p25_trunk t;
    int16_t d[8] = { 0 };

    p25t_conf_clear(&c);
    p25_trunk_setup(&t, &c, can_tune, tune_rec, RADIO_P25);
    p25_trunk_start(&t, 0);
    fake_rx_frames_in = 0;
    CHECK_EQ(p25_trunk_feed(&t, d, 8, 10), 8);
    CHECK_EQ(fake_rx_frames_in, 8);
    p25_trunk_voice_algid(&t, 0x84, 5, 10);     /* encrypted algid -> follower leaves */
    CHECK_EQ(fake_algid, 0x84);
    CHECK_EQ(fake_kid, 5);
}

/* the engine tunes in the mode setup was given, not one of its own, so the
 * scanner can use RADIO_P25 and the portable card app the kit's 12.5 kHz
 * discriminator path. Fails if the engine hardcodes a mode. */
static void test_tune_mode_passed_through(void)
{
    struct p25t_conf c;
    struct p25_trunk t;

    p25t_conf_clear(&c);
    c.cc[0] = 453012500u;
    c.n_cc = 1;
    p25_trunk_setup(&t, &c, can_tune, tune_rec, RADIO_DMR);  /* the 12.5 kHz disc path */
    p25_trunk_start(&t, 0);
    tune_n = 0;
    q_push(453012500u, SBX_P25T_TUNE_CONTROL, 0);
    CHECK_EQ(p25_trunk_poll(&t, 10), 1);
    CHECK_EQ(tune_mode, RADIO_DMR);
    CHECK(tune_mode != RADIO_P25);
}

int main(void)
{
    test_reader_good();
    test_reader_nac_hex();
    test_reader_name_ok();
    test_reader_dedupe();
    test_reader_bad();
    test_reader_long_line();
    test_reader_full();
    test_setup_mapping();
    test_grant_tune_return();
    test_refused_frequency_skipped();
    test_control_hunt();
    test_stop_blocks_tunes();
    test_feed_passthrough();
    test_tune_mode_passed_through();
    return check_done("p25_trunk");
}
