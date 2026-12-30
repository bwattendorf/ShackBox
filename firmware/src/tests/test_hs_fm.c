/* hs_fm.c: when a plain FM handheld is heard for the network at all, where
 * its talk begins and ends, and what its sound loses on the way (the tone
 * under it, what is above the voice). Its way through the encoders to each
 * network: test_hs_xcode.c. */
#include <math.h>
#include "host.h"
#include "hs_relay.h"
#include "hs_fm.h"

static struct hs_fm h;
static uint32_t now;
static long at;
static double hz, level;
static int begins, ends, frames, bad;
static double sum, ref;
static int skip;

static int put(void *arg, int type, int a, uint32_t src, uint32_t dst, const uint8_t *d, int n)
{
    (void)arg; (void)src; (void)dst;
    if (type == HSE_BEGIN) {
        begins++;
        bad += a != HS_CALL_FM || begins != ends + 1;
    } else if (type == HSE_END) {
        ends++;
        bad += begins != ends;
    } else if (type == HSE_FRAME) {
        const int16_t *x = (const int16_t *)(const void *)d;

        frames++;
        bad += a != HSC_PCM || n != 320 || begins != ends + 1;
        for (int i = 0; i < 160 && frames > skip; i++) {
            sum += (double)x[i] * x[i];
            ref += level * level / 2;
        }
    } else {
        bad++;
    }
    return 1;
}

static void clear(void)
{
    begins = ends = frames = bad = 0;
    sum = ref = 0;
}

/* @ms of it, in the voc task's passes of @pass ms; @fed: the receiver gives sound */
static void run(int ms, int pass, int ok, int open, int fed)
{
    for (int t = 0; t < ms; t += pass) {
        now += (uint32_t)pass;
        for (int i = 0; i < 16 * pass && fed; i++, at++)
            hs_fm_sample(&h, (int16_t)lround(level * sin(2 * M_PI * hz * (double)at / 16000)));
        hs_fm_run(&h, ok, open, now, put, 0);
    }
}

static double db(double f, double lev)
{
    double r;

    hz = f;
    level = lev;
    hs_fm_init(&h);
    clear();
    skip = 25;
    run(500, 5, 1, 0, 1);
    run(3000, 5, 1, 1, 1);
    r = 10 * log10(sum / ref + 1e-12);  /* (while it is open: the end is silence) */
    run(400, 5, 1, 0, 1);
    skip = 0;
    CHECK_EQ(bad, 0);
    return r;
}

static void why(void)
{
    struct hs_fm_in g = { .on = 1, .link = 1, .set_hz = 446000000, .hz = 446000000, .tx_hz = 446000000, .fm = 1, .tone_sql = 1 }, x;

    CHECK_EQ(hs_fm_why(&g), HFM_OK);
    x = g; x.on = 0; CHECK_EQ(hs_fm_why(&x), HFM_OFF);
    x = g; x.link = 0; CHECK_EQ(hs_fm_why(&x), HFM_LINK_OFF);
    x = g; x.rf_auto = 1; CHECK_EQ(hs_fm_why(&x), HFM_AUTO);
    x = g; x.set_hz = 0; CHECK_EQ(hs_fm_why(&x), HFM_NO_FREQ);
    x = g; x.fm = 0; CHECK_EQ(hs_fm_why(&x), HFM_NOT_FM);
    x = g; x.hz = x.tx_hz = 446012500; CHECK_EQ(hs_fm_why(&x), HFM_OFF_FREQ);
    x = g; x.tx_hz = 441000000; CHECK_EQ(hs_fm_why(&x), HFM_DUPLEX);
    x = g; x.tx_hz = 0; CHECK_EQ(hs_fm_why(&x), HFM_DUPLEX);
    x = g; x.tone_sql = 0; CHECK_EQ(hs_fm_why(&x), HFM_NO_TONE);
    x = g; x.voip = 1; CHECK_EQ(hs_fm_why(&x), HFM_VOIP);
    x = g; x.keyed = 1; CHECK_EQ(hs_fm_why(&x), HFM_KEYED);
    for (int i = 0; i < HFM_N; i++)
        CHECK(hs_fm_why_text(i)[0] && hs_fm_why_text(i)[0] != '?');
    CHECK_STR(hs_fm_why_text(HFM_N), "?");
}

int main(void)
{
    double d;

    why();

    /* the voice whole; the tone under it and what is above it gone */
    d = db(1000, 8000); CHECK(d > -0.3 && d < 0.3);
    d = db(400, 8000);  CHECK(d > -1.2);
    d = db(2800, 8000); CHECK(d > -1.2);
    CHECK(db(67, 8000) < -45);
    CHECK(db(100, 8000) < -34);
    CHECK(db(254.1, 8000) < -5);
    CHECK(db(5000, 8000) < -30);
    CHECK(db(1000, 32000) < 0.5);       /* full level: no wrap */

    hz = 1000;
    level = 8000;
    /* a talk: its begin, its frames, its end HS_FM_HANG_MS after */
    hs_fm_init(&h);
    clear();
    run(1000, 5, 1, 0, 1);
    CHECK_EQ(begins, 0);
    run(2000, 5, 1, 1, 1);
    CHECK_EQ(begins, 1);
    CHECK_EQ(h.state, HFS_TALK);
    run(HS_FM_HANG_MS - 10, 5, 1, 0, 1);
    CHECK_EQ(ends, 0);
    run(20, 5, 1, 0, 1);
    CHECK_EQ(ends, 1);
    CHECK(frames >= (2000 + 150 - 60 + 280) / 20 - 1 && frames <= (2000 + 150 - 60 + 300) / 20 + 1);
    run(1000, 5, 1, 0, 1);
    CHECK_EQ(begins, 1);
    CHECK_EQ(bad, 0);
    /* a flutter shorter than that does not cut it */
    clear();
    run(1000, 5, 1, 1, 1);
    run(200, 5, 1, 0, 1);
    run(1000, 5, 1, 1, 1);
    CHECK_EQ(begins, 1);
    CHECK_EQ(ends, 0);
    run(400, 5, 1, 0, 1);
    CHECK_EQ(ends, 1);
    /* a click of the squelch is no talk */
    clear();
    for (int i = 0; i < 20; i++) {
        run(HS_FM_OPEN_MS - 10, 5, 1, 1, 1);
        run(50, 5, 1, 0, 1);
    }
    CHECK_EQ(begins, 0);
    /* closed: silence, no tail of it */
    clear();
    run(1000, 5, 1, 1, 1);
    run(40, 5, 1, 0, 1);
    sum = ref = 0;
    run(200, 5, 1, 0, 1);
    CHECK(sum < ref / 1e4);
    run(200, 5, 1, 0, 1);
    /* not allowed any more (the dial, a key-up, the tone squelch off): over at once */
    clear();
    run(1000, 5, 1, 1, 1);
    run(5, 5, 0, 1, 1);
    CHECK_EQ(ends, 1);
    CHECK_EQ(h.state, HFS_IDLE);
    run(1000, 5, 0, 1, 1);
    CHECK_EQ(begins, 1);
    CHECK_EQ(bad, 0);
    /* allowed again with the squelch open: nothing from before then */
    clear();
    hz = 1000;
    run(5, 5, 0, 1, 1);
    run(HS_FM_OPEN_MS + 10, 5, 1, 1, 1);
    CHECK_EQ(begins, 1);
    CHECK(h.wr - h.from <= (HS_FM_OPEN_MS + 10) * 16);
    CHECK((int32_t)(h.rd - h.from) >= 0);
    run(1000, 5, 1, 0, 1);
    /* a talk too long is stopped, and the next begins only after it let go */
    clear();
    run((int)HS_FM_TALK_MS + 1000, 10, 1, 1, 1);
    CHECK_EQ(begins, 1);
    CHECK_EQ(ends, 1);
    CHECK_EQ(h.state, HFS_LONG);
    CHECK_EQ(h.too_long, 1);
    run(60000, 10, 1, 1, 1);
    CHECK_EQ(begins, 1);
    run(200, 5, 1, 0, 1);               /* a flutter is not letting go */
    run(1000, 5, 1, 1, 1);
    CHECK_EQ(begins, 1);
    run(400, 5, 1, 0, 1);
    run(1000, 5, 1, 1, 1);
    CHECK_EQ(begins, 2);
    run(400, 5, 1, 0, 1);
    /* the receiver's sound stops: over, not held open */
    clear();
    run(1000, 5, 1, 1, 1);
    run((int)HS_FM_DRY_MS + 100, 5, 1, 1, 0);
    CHECK(ends >= 1);
    CHECK_EQ(bad, 0);
    run(1000, 5, 1, 0, 1);
    /* the task held up: the oldest sound goes, never a wrong frame */
    clear();
    run(1000, 5, 1, 1, 1);
    for (int i = 0; i < 10; i++)
        run(400, 400, 1, 1, 1);
    CHECK(h.lost > 0);
    CHECK_EQ(bad, 0);
    run(1000, 5, 1, 0, 1);
    CHECK_EQ(begins, ends);
    /* the clock and the index wrapping */
    hs_fm_init(&h);
    clear();
    now = 0xFFFFFFFFu - 2000;
    h.wr = h.from = h.rd = 0xFFFFFFFFu - 16000;
    run(500, 5, 1, 0, 1);
    run(3000, 5, 1, 1, 1);
    CHECK_EQ(begins, 1);
    CHECK_EQ(ends, 0);
    run(400, 5, 1, 0, 1);
    CHECK_EQ(ends, 1);
    CHECK(frames >= 160 && frames <= 172);
    CHECK_EQ(bad, 0);
    return check_done("test_hs_fm");
}
