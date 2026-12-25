/* Is a code plug channel free, as far as the receiver can tell
 * (drivers/chan_busy.c, the channel's transmit rule): never "free" before
 * it has listened, with the squelch open, without the DSP's readings (none,
 * or none any more), or for a signal it cannot name;
 * the color code; the bursts' gaps; and a fuzz against the plain rule. */
#include "host.h"
#include "../drivers/chan_busy.h"
#include "../drivers/radio.h"
#include "../drivers/tx_guard.h"

static struct chan_busy b;
static struct chan_in in;
static int air, cc, mute;               /* @mute: the DSP's readings do not come */

static void go(uint32_t ms)             /* polled each 10 ms */
{
    for (uint32_t t = 0; t < ms; t += 10) {
        in.ms += 10;
        in.reads += !mute;
        chan_busy_step(&b, &in, &air, &cc);
    }
}

static void at(int mode, int sql)
{
    in = (struct chan_in){ .on = 1, .hz = 146940000, .mode = mode, .sql = sql, .cc = -1, .own = 7, .decodes = 1, .ms = in.ms, .reads = in.reads };
    in.hz += 5000 * (in.ms & 1023);     /* another frequency: from the start */
    go(10);
}

static void fm(void)
{
    at(RADIO_FM, 20);
    CHECK_EQ(air, TXG_AIR_UNKNOWN);             /* just got there */
    go(CHAN_LISTEN_MS - 10);
    CHECK_EQ(air, TXG_AIR_UNKNOWN);
    go(10);
    CHECK_EQ(air, TXG_AIR_FREE);
    CHECK_EQ(cc, TXG_AIR_UNKNOWN);              /* no color code in FM */
    in.fm_open = 1;
    go(10);
    CHECK_EQ(air, TXG_AIR_BUSY);
    in.fm_open = 0;
    go(10);
    CHECK_EQ(air, TXG_AIR_FREE);                /* closed: at once */
    in.sql = 0;                                 /* SQL open: the radio cannot tell */
    go(1000);
    CHECK_EQ(air, TXG_AIR_UNKNOWN);
    in.fm_open = 1;
    go(10);
    CHECK_EQ(air, TXG_AIR_BUSY);                /* open: not said to be free */
    in.fm_open = 0;
    in.sql = 1;
    go(10);
    CHECK_EQ(air, TXG_AIR_FREE);
    /* transmitting, and after it: listened to again */
    in.on = 0;
    go(10);
    CHECK_EQ(air, TXG_AIR_UNKNOWN);
    in.on = 1;
    go(CHAN_LISTEN_MS);
    CHECK_EQ(air, TXG_AIR_UNKNOWN);
    go(10);
    CHECK_EQ(air, TXG_AIR_FREE);
    in.hz += 12500;                             /* tuned */
    go(10);
    CHECK_EQ(air, TXG_AIR_UNKNOWN);
    go(CHAN_LISTEN_MS);
    CHECK_EQ(air, TXG_AIR_FREE);
    in.mode = RADIO_AM;                         /* another mode: SQL below its middle is open there */
    go(1000);
    CHECK_EQ(air, TXG_AIR_UNKNOWN);
}

static void s_meter(void)
{
    static const int modes[] = { RADIO_USB, RADIO_AM, RADIO_DMR, RADIO_DV, RADIO_YSF };

    for (unsigned i = 0; i < sizeof modes / sizeof modes[0]; i++) {
        at(modes[i], CHAN_SQL_MID - 1);
        go(1000);
        CHECK_EQ(air, TXG_AIR_UNKNOWN);
        in.sql = CHAN_SQL_MID;
        go(10);
        CHECK_EQ(air, TXG_AIR_FREE);
        in.s = -1;                              /* no reading */
        go(10);
        CHECK_EQ(air, TXG_AIR_UNKNOWN);
        in.s = 1;
        go(10);
        CHECK_EQ(air, TXG_AIR_BUSY);
        in.s = 0;
        go(10);
        CHECK_EQ(air, RADIO_MODE_DV(modes[i]) ? TXG_AIR_BUSY : TXG_AIR_FREE);   /* a burst's gap */
        go(CHAN_DV_HOLD_MS - 20);
        CHECK_EQ(air, RADIO_MODE_DV(modes[i]) ? TXG_AIR_BUSY : TXG_AIR_FREE);
        go(10);
        CHECK_EQ(air, TXG_AIR_FREE);
        in.fm_open = 1;                         /* FM's noise squelch: nothing here */
        go(10);
        CHECK_EQ(air, TXG_AIR_FREE);
        in.fm_open = 0;
        in.sql = 0;                             /* a call decoded: busy whatever SQL is */
        in.call = 1;
        go(10);
        CHECK_EQ(air, RADIO_MODE_DV(modes[i]) ? TXG_AIR_BUSY : TXG_AIR_UNKNOWN);
        in.call = 0;
        go(CHAN_DV_HOLD_MS);
        CHECK_EQ(air, TXG_AIR_UNKNOWN);
    }
}

static void color_code(void)
{
    at(RADIO_DMR, 0);                           /* the squelch open: by decoding alone */
    go(CHAN_CC_LISTEN_MS - 10);
    CHECK_EQ(cc, TXG_AIR_UNKNOWN);
    go(10);
    CHECK_EQ(cc, TXG_AIR_FREE);
    CHECK_EQ(air, TXG_AIR_UNKNOWN);
    in.bursts++;                                /* the channel's */
    in.cc = 7;
    go(10);
    CHECK_EQ(cc, TXG_AIR_BUSY);
    go(CHAN_CC_HOLD_MS - 20);
    CHECK_EQ(cc, TXG_AIR_BUSY);
    go(20);
    CHECK_EQ(cc, TXG_AIR_FREE);
    in.bursts++;                                /* another's */
    in.cc = 3;
    go(10);
    CHECK_EQ(cc, TXG_AIR_FREE);
    /* both: the channel's counts */
    in.bursts++;
    in.cc = 7;
    go(10);
    in.bursts++;
    in.cc = 3;
    go(10);
    CHECK_EQ(cc, TXG_AIR_BUSY);
    /* a signal over SQL: free only if another's color code is decoded */
    at(RADIO_DMR, 200);
    go(1000);
    CHECK_EQ(cc, TXG_AIR_FREE);
    in.s = 1;
    go(10);
    CHECK_EQ(cc, TXG_AIR_UNKNOWN);
    in.bursts++;
    in.cc = 3;
    go(10);
    CHECK_EQ(cc, TXG_AIR_FREE);
    CHECK_EQ(air, TXG_AIR_BUSY);
    go(CHAN_CC_HOLD_MS);
    CHECK_EQ(cc, TXG_AIR_UNKNOWN);              /* the signal still there, no code any more */
    /* bursts from before the channel was tuned: not of it */
    in.hz += 25000;
    in.s = 0;
    in.cc = 7;
    in.bursts += 5;
    go(10);
    CHECK_EQ(cc, TXG_AIR_UNKNOWN);
    go(CHAN_CC_LISTEN_MS);
    CHECK_EQ(cc, TXG_AIR_FREE);
    /* a program that decodes no DMR, and any other mode: not known */
    in.decodes = 0;
    go(1000);
    CHECK_EQ(cc, TXG_AIR_UNKNOWN);
    at(RADIO_YSF, 200);
    go(1000);
    CHECK_EQ(cc, TXG_AIR_UNKNOWN);
    /* the count and the clock run round */
    at(RADIO_DMR, 0);
    in.bursts = 0xFFFFFFFFu;
    in.ms = 0xFFFFFF00u;
    in.hz += 25000;
    go(CHAN_CC_LISTEN_MS + 10);
    CHECK_EQ(cc, TXG_AIR_FREE);
    in.bursts++;
    in.cc = 7;
    go(10);
    CHECK_EQ(cc, TXG_AIR_BUSY);
}

/* no reading of the DSP's: never "free", whatever the squelch was left at */
static void readings(void)
{
    static const int modes[] = { RADIO_FM, RADIO_USB, RADIO_DMR };

    for (unsigned i = 0; i < sizeof modes / sizeof modes[0]; i++) {
        int dmr = modes[i] == RADIO_DMR;

        mute = 1;                               /* none ever since the radio is there */
        at(modes[i], 200);
        in.s = -1;
        go(3000);
        CHECK_EQ(air, TXG_AIR_UNKNOWN);
        CHECK_EQ(cc, TXG_AIR_UNKNOWN);
        in.s = 0;                               /* one from before */
        go(3000);
        CHECK_EQ(air, TXG_AIR_UNKNOWN);
        CHECK_EQ(cc, TXG_AIR_UNKNOWN);
        mute = 0;
        go(10);
        CHECK_EQ(air, TXG_AIR_FREE);
        CHECK_EQ(cc, dmr ? TXG_AIR_FREE : TXG_AIR_UNKNOWN);
        mute = 1;                               /* they stop ("fm status off"): soon not known */
        go(CHAN_STALE_MS - 10);
        CHECK_EQ(air, TXG_AIR_FREE);
        go(10);
        CHECK_EQ(air, TXG_AIR_UNKNOWN);
        CHECK_EQ(cc, TXG_AIR_UNKNOWN);
        in.call = 1;                            /* a DV call decoded all the same */
        go(10);
        CHECK_EQ(air, dmr ? TXG_AIR_BUSY : TXG_AIR_UNKNOWN);
        in.call = 0;
        mute = 0;
        go(CHAN_DV_HOLD_MS);
        CHECK_EQ(air, TXG_AIR_FREE);
        in.s = -1;                              /* the words come, without an S-meter */
        go(10);
        CHECK_EQ(air, TXG_AIR_UNKNOWN);
        CHECK_EQ(cc, TXG_AIR_UNKNOWN);
    }
    at(RADIO_FM, 200);                          /* the last one from where it was tuned before: not of here */
    in.s = 0;
    go(1000);
    CHECK_EQ(air, TXG_AIR_FREE);
    mute = 1;
    in.hz += 25000;
    for (int k = 0; k < 40; k++) {
        go(10);
        CHECK_EQ(air, TXG_AIR_UNKNOWN);
    }
    mute = 0;
    at(RADIO_FM, 60);                           /* FM below the squelch's middle: its noise squelch is a reading too */
    in.s = -1;
    go(1000);
    CHECK_EQ(air, TXG_AIR_UNKNOWN);
}

/* the color code a key-up sends, not another: changed, it is listened for
 * from the start; not known, never free */
static void own_code(void)
{
    at(RADIO_DMR, 0);
    in.own = 3;
    go(CHAN_CC_LISTEN_MS + 10);
    CHECK_EQ(cc, TXG_AIR_FREE);
    in.bursts++;
    in.cc = 7;
    go(10);
    CHECK_EQ(cc, TXG_AIR_FREE);                 /* another's */
    in.own = 7;                                 /* now it is ours: heard before it was */
    go(10);
    CHECK_EQ(cc, TXG_AIR_UNKNOWN);
    go(CHAN_CC_LISTEN_MS - 10);
    CHECK_EQ(cc, TXG_AIR_UNKNOWN);
    in.bursts++;
    go(10);
    CHECK_EQ(cc, TXG_AIR_BUSY);
    in.own = 3;                                 /* and not any more */
    go(CHAN_CC_LISTEN_MS + 10);
    CHECK_EQ(cc, TXG_AIR_FREE);
    for (int k = -2; k < 260; k++) {
        in.own = k;
        go(CHAN_CC_LISTEN_MS + 10);
        CHECK_EQ(cc, k >= 0 && k <= CHAN_CC_MAX ? TXG_AIR_FREE : TXG_AIR_UNKNOWN);
    }
}

static uint32_t rnd(uint32_t n)
{
    static uint32_t x = 88172645u;

    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return x % n;
}

/* any order: "free" only after CHAN_LISTEN_MS of no change, with the
 * squelch able to tell and nothing seen; "busy" never with nothing seen */
static void any_order(void)
{
    static const int modes[] = { RADIO_FM, RADIO_USB, RADIO_DMR, RADIO_DV };
    uint32_t still = 0, own_ago = 1u << 30, seen_ago = 1u << 30, read_ago = 0;
    int bad = 0, frees = 0, ccs = 0;

    at(RADIO_FM, 100);
    for (int i = 0; i < 400000; i++) {
        int moved = 0, dv, fm_, known, sig;

        switch (rnd(160)) {
        case 0: in.hz += 12500; moved = 1; break;
        case 1: { int m = modes[rnd(4)]; moved = m != in.mode; in.mode = m; break; }
        case 2: in.on = !in.on; moved = 1; break;
        case 3: in.sql = (int)rnd(256); break;
        case 4: case 5: in.s = (int)rnd(3) - 1; break;
        case 6: in.fm_open = (int)rnd(2); break;
        case 7: in.call = rnd(4) == 0; break;
        case 8: case 9: in.bursts++; in.cc = rnd(2) ? 7 : 3; break;
        case 10: mute = rnd(3) == 0; break;
        }
        {
            static uint32_t bursts;
            int new_burst = in.bursts != bursts;

            bursts = in.bursts;
            go(10);
            still = moved || !in.on ? 0 : still + 10;
            dv = RADIO_MODE_DV(in.mode);
            fm_ = in.mode == RADIO_FM;
            known = (fm_ ? in.sql > 0 : in.sql >= CHAN_SQL_MID) && in.s >= 0;
            read_ago = mute ? read_ago + 10 : 0;
            sig = fm_ ? in.fm_open : (known && in.s > 0) || (dv && in.call);
            seen_ago = sig ? 0 : seen_ago + 10;
            own_ago = new_burst && in.cc == 7 ? 0 : own_ago + 10;
        }
        if (air == TXG_AIR_FREE) {
            frees++;
            if (!known || read_ago >= CHAN_STALE_MS || sig || still < CHAN_LISTEN_MS || (dv && seen_ago < CHAN_DV_HOLD_MS && seen_ago < still))
                bad |= 1;
        }
        if (air == TXG_AIR_BUSY && seen_ago > CHAN_DV_HOLD_MS)
            bad |= 2;
        if (cc == TXG_AIR_FREE) {
            ccs++;
            if (in.mode != RADIO_DMR || in.s < 0 || read_ago >= CHAN_STALE_MS || still < CHAN_CC_LISTEN_MS || (own_ago < CHAN_CC_HOLD_MS && own_ago < still))
                bad |= 4;
        }
        if (cc == TXG_AIR_BUSY && (in.mode != RADIO_DMR || own_ago > CHAN_CC_HOLD_MS))
            bad |= 8;
    }
    CHECK_EQ(bad, 0);
    CHECK(frees > 5000 && ccs > 2000);
}

int main(void)
{
    fm();
    s_meter();
    color_code();
    readings();
    own_code();
    any_order();
    return check_done("chan_busy");
}
