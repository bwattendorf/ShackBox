/* chan_listen: is anybody on the frequency, for a call the radio starts by
 * itself (drivers/chan_listen.c, chan_tone.c; #308). The S-meter's readings
 * made as src/dsp/status.c makes them (the power over 10 ms in the receive
 * filter, 5.184 units a dB) from made-up noise, voices, CW, carriers, DMR
 * and static; the sound at 12 kHz as the modems get it. Simulated: no
 * radio was heard for it.
 *
 * - never free before it has listened, without readings, with old ones,
 *   after our own transmission, a retune, another filter;
 * - noise is free, a noisy band too, static crashes too; SQL is not asked;
 * - a voice, CW, a carrier that comes, DMR, a fading voice: busy, and busy
 *   until it has been quiet for the time asked;
 * - a carrier, CW or a voice that was there before we came: by its shape;
 * - what it can not tell is written down as such;
 * - the wait: long before the first call, short before a repeat, long
 *   again once somebody was heard, 30 s in all, CALL ANYWAY, the dial;
 * - the count going round. */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "host.h"
#include "../drivers/chan_listen.h"
#include "../drivers/chan_tone.h"

#define PI 3.14159265358979

static uint32_t rnd_x = 2463534242u;

static double uni(void)
{
    rnd_x ^= rnd_x << 13, rnd_x ^= rnd_x >> 17, rnd_x ^= rnd_x << 5;
    return (rnd_x >> 8) / 16777216.0;
}

static double gauss(void)
{
    return sqrt(-2 * log(uni() + 1e-12)) * cos(2 * PI * uni());
}

/* ------------------------------------------------------------ the radio */

enum { OFF, VOICE, FADING, CW, CARRIER, DMR, STATIC };

static struct {
    uint32_t ms, hz, set, n, there_at;
    int mode, tx, dead, settle, unsettled;
    double floor_db, sig_db;            /* the noise in the filter over the field's 0; the signal over the noise */
    int sig;
    uint32_t sig_ms;                    /* the signal's own clock */
    int loud, quiet, call;
} r;
static struct chan_listen l;

/* is the signal's power there in these 10 ms: 0..1 */
static double power_now(void)
{
    uint32_t t = r.sig_ms;

    switch (r.sig) {
    case VOICE:                         /* syllables of 180 ms, 90 between, a breath of 1.4 s every 4 */
        return t % 4000 > 2600 ? 0 : t % 270 < 180 ? 1 : 0.02;
    case FADING:                        /* the same, gone for a second in every three */
        return t % 3000 > 2000 ? 0.01 : t % 270 < 180 ? 1 : 0.02;
    case CW: {                          /* 20 words a minute: "CQ" and a word's space, 60 ms a dit */
        static const char k[] = "11101011101000111011101011100000000000";

        return k[t / 60 % (sizeof k - 1)] == '1';
    }
    case CARRIER:
        return 1;
    case DMR:                           /* one slot of two */
        return t % 60 < 30;
    case STATIC:                        /* 50 ms, three a second, not regular */
        return t % 1000 < 50 || (t % 1000 >= 370 && t % 1000 < 420) || (t % 1000 >= 610 && t % 1000 < 660);
    }
    return 0;
}

/* 10 ms */
static void step(void)
{
    struct chan_read c = { .ms = r.ms += 10, .on = !r.tx, .hz = r.hz, .mode = r.mode, .set = r.set,
                           .settle_ms = r.settle, .call = r.call, .quiet = r.quiet, .loud = r.loud };
    double p = 0, a = power_now() * pow(10, r.sig_db / 10);

    r.sig_ms += 10;
    if (r.tx)
        r.there_at = r.ms;              /* rx_look.h: anew when it receives again */
    if (!r.dead) {
        for (int i = 0; i < 24; i++) {  /* 10 ms of 2.4 kHz: 24 complex samples */
            double x = gauss() + sqrt(2 * a), y = gauss();

            p += (x * x + y * y) / 2;
        }
        r.n++;
        c.level = (int)((r.floor_db + 10 * log10(p / 24)) * 5.184);
        c.level = c.level < 0 ? 0 : c.level > 0x3FF ? 0x3FF : c.level;
    }
    c.n = r.n;
    c.there_ms = r.unsettled ? -1 : (int)(r.ms - r.there_at);
    chan_listen_step(&l, &c);
}

static void run(int ms)
{
    for (int i = 0; i < ms; i += 10)
        step();
}

static int state(int want)
{
    return chan_listen_state(&l, r.ms, (uint32_t)want);
}

static void fresh(void)
{
    chan_listen_init(&l);
    memset(&r, 0, sizeof r);
    r.hz = 14105000;
    r.mode = 1;
    r.set = 7;
    r.settle = CHAN_SETTLE_SSB;
    r.floor_db = 30;
}

/* what share of @ms (after they settled) was not free */
static int not_free(int ms, int want, int is)
{
    int n = 0;

    for (int i = 0; i < ms; i += 10) {
        step();
        n += is < 0 ? state(want) != CHAN_L_FREE : state(want) == is;
    }
    return n * 1000 / ms;               /* percent */
}

static void knows_nothing(void)
{
    fresh();
    CHECK_EQ(state(2500), CHAN_L_UNKNOWN);
    /* listened for the time asked, and the receiver settled before it */
    run(CHAN_SETTLE_SSB + 2400);
    CHECK_EQ(state(2500), CHAN_L_UNKNOWN);
    run(200);
    CHECK_EQ(state(2500), CHAN_L_FREE);
    /* the readings stop: not known, soon */
    r.dead = 1;
    run(CHAN_DEAD_MS + 50);
    CHECK_EQ(state(2500), CHAN_L_UNKNOWN);
    CHECK_EQ(state(10), CHAN_L_UNKNOWN);
    r.dead = 0;
    run(1000);
    CHECK_EQ(state(2500), CHAN_L_UNKNOWN);      /* the gap is not listened to */
    run(2200);
    CHECK_EQ(state(2500), CHAN_L_FREE);
    /* the receiver not there (the LO still on its way): no reading counts */
    r.unsettled = 1;
    run(3000);
    CHECK_EQ(state(1000), CHAN_L_UNKNOWN);
    r.unsettled = 0;
    run(3100);
    CHECK_EQ(state(2500), CHAN_L_FREE);
    /* our own transmission: what was heard before says nothing after */
    r.tx = 1;
    step();
    CHECK_EQ(state(10), CHAN_L_UNKNOWN);
    run(2000);
    r.tx = 0;
    run(CHAN_SETTLE_SSB - 20);
    CHECK_EQ(state(10), CHAN_L_UNKNOWN);
    run(1100);
    CHECK_EQ(state(CHAN_AGAIN_MS), CHAN_L_FREE);        /* a repeat's look: 1.5 s after */
    CHECK_EQ(state(CHAN_FIRST_MS), CHAN_L_UNKNOWN);
    /* another frequency, another mode, another filter or attenuator */
    for (int k = 0; k < 3; k++) {
        run(3000);
        CHECK_EQ(state(2500), CHAN_L_FREE);
        if (k == 0)
            r.hz += 3000;
        else if (k == 1)
            r.mode = 0;
        else
            r.set++;
        r.there_at = k == 2 ? r.there_at : r.ms;
        step();
        CHECK_EQ(state(10), CHAN_L_UNKNOWN);
        run(CHAN_SETTLE_SSB - 50);
        CHECK_EQ(state(10), CHAN_L_UNKNOWN);
    }
}

static void noise(void)
{
    fresh();
    for (int f = 0; f <= 90; f += 15) { /* from under the meter's least to a band full of it */
        r.floor_db = f;
        r.hz += 400000;
        r.there_at = r.ms;
        run(3200);
        CHECK_EQ(not_free(300000, 2500, -1), 0);
    }
    /* the noise comes up slowly, 10 dB in 2 minutes (the sun going down) */
    for (int i = 0; i < 120; i++) {
        r.floor_db += 10.0 / 120;
        CHECK_EQ(not_free(1000, 2500, -1), 0);
    }
    /* crashes of static: 25 dB over it, 50 ms long, three a second */
    r.sig = STATIC;
    r.sig_db = 25;
    CHECK_EQ(not_free(120000, 2500, -1), 0);
}

/* somebody comes while we listen: busy within @within ms, and to the end */
static void comes(int sig, double db, int within, int want)
{
    int t = 0;

    fresh();
    run(10000);
    CHECK_EQ(state(want), CHAN_L_FREE);
    r.sig = sig;
    r.sig_db = db;
    r.sig_ms = 0;
    for (; t < 5000 && state(want) != CHAN_L_BUSY; t += 10)
        step();
    if (t > within)
        printf("chan_listen: signal %d at %.0f dB seen after %d ms\n", sig, db, t);
    CHECK(t <= within);
    if (not_free(30000, want, CHAN_L_BUSY) != 100)
        printf("chan_listen: signal %d at %.0f dB not busy all along\n", sig, db);
    CHECK_EQ(not_free(30000, want, CHAN_L_FREE), 0);
    /* gone: busy until it has been quiet as long as asked */
    for (int i = 0; i < 1000 && l.busy_at != r.ms; i++)
        step();                         /* (not in a breath of his) */
    r.sig = OFF;
    run(want - 200);
    CHECK(state(want) != CHAN_L_FREE);
    run(600 + CHAN_SETTLE_SSB);
    CHECK_EQ(state(want), CHAN_L_FREE);
}

static void somebody(void)
{
    comes(VOICE, 20, 300, 2500);
    comes(VOICE, 10, 400, 2500);
    comes(FADING, 15, 400, 2500);
    comes(CW, 20, 400, 2500);
    comes(CW, 9, 600, 2500);
    comes(CARRIER, 9, 400, 2500);
    comes(CARRIER, 40, 200, 2500);
    comes(DMR, 15, 700, 2500);
}

/* FM and digital voice: 300 ms of quiet asked (the hotspot) */
static void fm(void)
{
    fresh();
    r.settle = CHAN_SETTLE_FM;
    r.floor_db = 5;
    run(600);
    CHECK_EQ(state(300), CHAN_L_FREE);
    /* a carrier the noise squelch hears, hardly any level: FM OUT */
    r.quiet = 1;
    run(200);
    CHECK_EQ(state(300), CHAN_L_BUSY);
    r.quiet = 0;
    run(400);
    CHECK_EQ(state(300), CHAN_L_FREE);
    /* a digital call being received, and one more level than noise has */
    r.call = 1;
    run(200);
    CHECK_EQ(state(300), CHAN_L_BUSY);
    r.call = 0;
    run(400);
    r.loud = 1;
    run(200);
    CHECK_EQ(state(300), CHAN_L_BUSY);
    /* ... there since before we came: still */
    r.hz += 25000;
    r.there_at = r.ms;
    run(1000);
    CHECK_EQ(state(300), CHAN_L_BUSY);
    r.loud = 0;
    run(400);
    CHECK_EQ(state(300), CHAN_L_FREE);
    /* an FM station in D-STAR's receiver: level alone, for minutes */
    r.sig = CARRIER;
    r.sig_db = 20;
    run(200);
    CHECK_EQ(not_free(180000, 300, CHAN_L_BUSY), 100);
    /* our relay ends: clear again half a second later */
    r.sig = OFF;
    run(2000);
    r.tx = 1;
    run(3000);
    r.tx = 0;
    run(480);
    CHECK_EQ(state(300), CHAN_L_UNKNOWN);
    run(80);
    CHECK_EQ(state(300), CHAN_L_FREE);
}

/* there before we came, steady and as wide as the filter: level alone can
 * not say. With the noise next door known it listens longer, over the end
 * of a data burst */
static void before_us(void)
{
    fresh();
    run(5000);
    r.hz += 20000;                      /* onto somebody's 4.5 s data frame, 20 dB over the noise */
    r.there_at = r.ms;
    r.sig = CARRIER;
    r.sig_db = 20;
    CHECK_EQ(not_free(4500, 2500, CHAN_L_FREE), 0);
    r.sig = OFF;                        /* its turn to listen; then the next frame */
    run(1200);
    CHECK(state(2500) != CHAN_L_FREE);
    r.sig = CARRIER;
    CHECK_EQ(not_free(4500, 2500, CHAN_L_FREE), 0);
    r.sig = OFF;
    run(CHAN_FIRST_MS + 100);
    CHECK_EQ(state(2500), CHAN_L_FREE);
    /* ... the noise simply is higher there: free, later */
    r.hz += 20000;
    r.there_at = r.ms;
    r.floor_db += 15;
    run(5000);
    CHECK_EQ(state(2500), CHAN_L_UNKNOWN);
    run(1700);
    CHECK_EQ(state(2500), CHAN_L_FREE);
    /* nothing known of next door: this is what it can not tell */
    fresh();
    r.sig = CARRIER;
    r.sig_db = 20;
    run(3200);
    CHECK_EQ(state(2500), CHAN_L_FREE);
}

static void wraps(void)
{
    fresh();
    r.ms = r.there_at = 0xFFFFFFFFu - 2000;
    run(6000);
    CHECK_EQ(state(2500), CHAN_L_FREE);
    fresh();
    r.ms = r.there_at = 0xFFFFFFFFu - 5000;
    run(4000);
    r.sig = VOICE;
    r.sig_db = 20;
    run(600);
    CHECK_EQ(not_free(20000, 2500, CHAN_L_BUSY), 100);
}

/* ------------------------------------------------------------ the shape */

static struct chan_tone tn;

/* @s seconds of noise (@nrms) and a signal; how many half seconds of them
 * were somebody, in percent; -1 none judged */
static int shape(int s, double nrms, int sig, double amp, double hz, int lo, int hi, int bw)
{
    int16_t x[120];
    int seen = 0, all = 0;
    double ph = 0, t = 0, y1 = 0, y2 = 0;

    chan_tone_reset(&tn);
    for (int i = 0; i < s * 100; i++) {
        int v;

        for (int k = 0; k < 120; k++) {
            double a = 0, y = nrms * gauss();

            t += 1.0 / 12000;
            ph += 2 * PI * hz / 12000;
            if (sig == CARRIER)
                a = sin(ph);
            else if (sig == CW)         /* dits of 60 ms */
                a = fmod(t, 0.12) < 0.06 ? sin(ph) : 0;
            else if (sig == VOICE) {    /* harmonics of a pitch that wanders, syllables */
                double f0 = 130 + 25 * sin(2 * PI * 0.7 * t);

                y1 += 2 * PI * f0 / 12000;
                for (int h = 3; h < 20; h++)
                    a += sin(h * y1) / (1 + fabs(h - 6) * 0.5);
                a *= fmod(t, 0.27) < 0.18 ? 1 : 0.1;
            } else if (sig == DMR) {    /* here: data 500 Hz wide, filtered noise, as VARA 500 sounds */
                double w = 2 * PI * 1500 / 12000, q = 0.97;
                double z = gauss() * 0.06 + 2 * q * cos(w) * y1 - q * q * y2;

                y2 = y1;
                y1 = z;
                a = z * 1.8;
            }
            y += amp * a;
            x[k] = (int16_t)(y > 32767 ? 32767 : y < -32768 ? -32768 : y);
        }
        v = chan_tone_put(&tn, x, 120, lo, hi, 1500, bw);
        if (v >= 0) {
            all++;
            seen += v;
        }
    }
    return all ? seen * 100 / all : -1;
}

static void shapes(void)
{
    /* noise of any level, any bandwidth of ours: nobody */
    for (int bw = 200; bw <= 2000; bw += bw < 1000 ? 300 : 500) {
        CHECK_EQ(shape(300, 3000, OFF, 0, 0, 300, 2700, bw), 0);
        CHECK_EQ(shape(60, 20, OFF, 0, 0, 300, 2700, bw), 0);
    }
    CHECK_EQ(shape(60, 3000, OFF, 0, 0, 1250, 1750, 500), 0);    /* a 500 Hz filter */
    /* no sound: nothing said */
    CHECK_EQ(shape(5, 0, OFF, 0, 0, 300, 2700, 500), -1);
    CHECK_EQ(shape(5, 3000, OFF, 0, 0, 1450, 1550, 500), -1);   /* a filter with nothing to compare */
    /* noise of 1000 in 6 kHz is 632 in 2.4 kHz; a carrier of amplitude a has a / 1.414 */
    CHECK_EQ(shape(20, 1000, CARRIER, 300, 1500, 300, 2700, 500), 100);         /* -9.5 dB */
    CHECK(shape(20, 1000, CARRIER, 252, 1500, 300, 2700, 500) >= 80);           /* -11 dB: nearly always */
    CHECK_EQ(shape(20, 1000, CARRIER, 3000, 1320, 300, 2700, 500), 100);
    CHECK_EQ(shape(20, 1000, CARRIER, 20000, 2400, 300, 2700, 2000), 100);
    CHECK_EQ(shape(20, 1000, CARRIER, 300, 1611.7, 300, 2700, 500), 100);       /* between two steps */
    CHECK_EQ(shape(20, 1000, CW, 500, 1400, 300, 2700, 500), 100);              /* -8 dB in the mark */
    /* a voice has little of itself in our 500 Hz: a weak one is not seen so
       (its level, which comes and goes, is what tells it: somebody()) */
    printf("chan_tone: a voice 3 and 12 dB over the noise, in our 500 Hz: seen in %d and %d %% of the half seconds\n",
           shape(60, 1000, VOICE, 800, 0, 300, 2700, 500), shape(60, 1000, VOICE, 2200, 0, 300, 2700, 500));
    CHECK_EQ(shape(30, 1000, VOICE, 2000, 0, 300, 2700, 2000), 100);
    CHECK_EQ(shape(30, 1000, DMR, 3000, 0, 300, 2700, 500), 100);               /* narrow data, wide filter */
    /* somebody beside us, out of our own band: not ours to wait for */
    CHECK_EQ(shape(20, 1000, CARRIER, 3000, 2200, 300, 2700, 500), 0);
}

/* a carrier that was there before we came: the shape says it to the
 * listener, which alone would have said free (before_us) */
static void both(void)
{
    fresh();
    r.sig = CARRIER;
    r.sig_db = 20;
    for (int i = 0; i < 1000; i++) {
        step();
        if (i % 53 == 52)
            chan_listen_shape(&l, r.ms, 1);
    }
    CHECK_EQ(state(2500), CHAN_L_BUSY);
    /* but not from sound of before it settled */
    r.hz += 1000000;
    r.there_at = r.ms;
    r.sig = OFF;
    run(100);
    chan_listen_shape(&l, r.ms, 1);
    CHECK_EQ(state(2500), CHAN_L_UNKNOWN);
}

/* ------------------------------------------------------------ the wait */

static struct chan_wait w;

static int wait_until(int is, int most)
{
    int t = 0;

    for (; t < most && chan_wait_step(&w, &l, r.ms) != is; t += 10)
        step();
    return t;
}

static void waits(void)
{
    uint32_t first;
    int t;

    /* the page open a while on a quiet frequency: no wait at all */
    fresh();
    run(5000);
    chan_wait_begin(&w);
    CHECK_EQ(chan_wait_step(&w, &l, r.ms), CHAN_W_GO);
    /* just opened: the settling and 2.5 s */
    fresh();
    chan_wait_begin(&w);
    t = wait_until(CHAN_W_GO, 20000);
    CHECK(t >= 2500 && t <= 3200);
    /* ten calls of 1.7 s, 2.3 s between them as the library has it: the
       look before each fits in, none of it counts as held */
    first = w.held;
    for (int k = 0; k < 9; k++) {
        r.tx = 1;
        run(1700);
        r.tx = 0;
        chan_wait_sent(&w, r.ms);
        t = wait_until(CHAN_W_GO, 20000);
        CHECK(t <= 1700);
    }
    CHECK_EQ(w.held, first);
    /* somebody begins between two calls: held, and the long look after */
    r.tx = 1;
    run(1700);
    r.tx = 0;
    chan_wait_sent(&w, r.ms);
    r.sig = VOICE;
    r.sig_db = 20;
    run(1500);
    CHECK_EQ(chan_wait_step(&w, &l, r.ms), CHAN_W_BUSY);
    CHECK_EQ(wait_until(CHAN_W_GO, 10000), 10000);
    r.sig = OFF;
    t = wait_until(CHAN_W_GO, 20000);
    CHECK(t >= 1000 && t <= 2600);      /* (the voice may have been in a breath) */
    /* it goes on: 30 s in all, those before counted, then never */
    chan_wait_sent(&w, r.ms);
    r.sig = VOICE;
    t = wait_until(CHAN_W_GIVE_UP, 60000);
    CHECK(t > 15000 && t < 30000);
    r.sig = OFF;
    run(10000);
    CHECK_EQ(chan_wait_step(&w, &l, r.ms), CHAN_W_GIVE_UP);     /* for good */
    /* the next call listens anew */
    chan_wait_begin(&w);
    CHECK_EQ(chan_wait_step(&w, &l, r.ms), CHAN_W_GO);

    /* CALL ANYWAY: offered once somebody is there and it is held, goes at
       once, for this call and its repeats, and not for the next */
    r.sig = VOICE;
    run(3000);
    chan_wait_begin(&w);
    CHECK_EQ(chan_wait_step(&w, &l, r.ms), CHAN_W_BUSY);
    CHECK(!chan_wait_offer(&w));        /* not under the finger that pressed CONNECT */
    wait_until(CHAN_W_GO, CHAN_ANYWAY_MS + 50);
    CHECK(chan_wait_offer(&w));
    chan_wait_anyway(&w);
    CHECK(!chan_wait_offer(&w));
    CHECK_EQ(chan_wait_step(&w, &l, r.ms), CHAN_W_GO);
    chan_wait_sent(&w, r.ms);
    run(2000);
    CHECK_EQ(chan_wait_step(&w, &l, r.ms), CHAN_W_GO);
    chan_wait_begin(&w);
    CHECK_EQ(chan_wait_step(&w, &l, r.ms), CHAN_W_BUSY);
    /* no reading ever: offered too, later; given up at 30 s */
    fresh();
    r.dead = 1;
    chan_wait_begin(&w);
    wait_until(CHAN_W_GO, CHAN_ANYWAY_LATE_MS - 50);
    CHECK(!chan_wait_offer(&w));
    wait_until(CHAN_W_GO, 200);
    CHECK(chan_wait_offer(&w));
    t = wait_until(CHAN_W_GIVE_UP, 60000);
    CHECK(t > 25000 && t < 30000);
    /* the operator turns to another frequency meanwhile: 30 s again, and
       the long look there even in the middle of the repeats */
    fresh();
    r.sig = CARRIER;
    r.sig_db = 30;
    r.loud = 1;
    run(3000);
    chan_wait_begin(&w);
    chan_wait_sent(&w, r.ms - 3000);
    wait_until(CHAN_W_GIVE_UP, 20000);
    r.hz += 1000000;
    r.there_at = r.ms;
    r.sig = OFF;
    r.loud = 0;
    t = wait_until(CHAN_W_GO, 20000);
    CHECK(t >= 2900 && t <= 3300);
}

/* radio.channel_busy after our own transmission */
static void own(void)
{
    struct chan_own o = { 0 };

    CHECK_EQ(chan_own_step(&o, 0, 0, -1), 0);           /* as before, where nothing was sent */
    CHECK_EQ(chan_own_step(&o, 1, 0, -1), 1);
    CHECK_EQ(chan_own_step(&o, 1, 1, 500), 1);          /* a word of the transmission's */
    CHECK_EQ(chan_own_step(&o, 0, 0, 0), 1);            /* the reading before it, looked at again: the bug */
    CHECK_EQ(chan_own_step(&o, 0, 0, 400), 1);
    CHECK_EQ(chan_own_step(&o, 0, 1, -1), 1);           /* a word that waited in the DSP */
    CHECK_EQ(chan_own_step(&o, 0, 1, CHAN_OWN_MS - 1), 1);
    CHECK_EQ(chan_own_step(&o, 0, 1, CHAN_OWN_MS), 0);
    CHECK_EQ(chan_own_step(&o, 0, 0, 900), 0);
}

int main(void)
{
    knows_nothing();
    noise();
    somebody();
    fm();
    before_us();
    wraps();
    shapes();
    both();
    waits();
    own();
    return check_done("chan_listen");
}
