/* hs_air.c: the hotspot's network -> RF path, with a pretend radio and
 * tx_guard. It must never ask while the bench lock is shut, Transmit is
 * OFF, the radio is off the hotspot's frequency or mode, or the channel is
 * not ours (half duplex); it asks only as TXG_SRC_HOTSPOT and for no more
 * than its TOT (under 120 s); it lets go at Transmit OFF, the lock, the
 * frames stopping and the call's end; frames go to the feed in order.
 * Call signs and IDs are placeholders (N0CALL the caller, W1BAW the
 * hotspot). */
#include "host.h"
#include "../app/hs_core.c"
#include "../app/hs_air.c"
#include "tx_ask.h"

/* the pretend radio and tx_guard */
static int asks, ask_s, ask_src, keyed = -1, tx_on = 1;

static uint32_t ask_hz;
static int ask_mode, ask_full;          /* @ask_full 1: another's request is waiting there */

static int ask(int s, int src, uint32_t hz, int mode)
{
    if (ask_full)
        return 0;
    asks++;
    ask_s = s;
    ask_src = src;
    ask_hz = hz;
    ask_mode = mode;
    return 1;
}

static int keyed_src(void)
{
    return keyed;
}

static int tx_enabled(void)
{
    return tx_on;
}

static const struct hs_air_ops ops = { ask, keyed_src, tx_enabled };

static struct hs_cfg cfg_of(int net, int rf_tx, int unlocked)
{
    struct hs_cfg c = { 0 };

    c.on = 1;
    c.net = (uint8_t)net;
    c.rf_modes = HSM_ALL;
    c.relay = 1;
    c.rf_tx = (uint8_t)rf_tx;
    c.rf_tx_mode = HSM_DMR;
    c.tx_unlocked = (uint8_t)unlocked;
    return c;
}

static const struct hs_air_me me = { "W1BAW", 1, 438500000u, 120 };

static struct hs_air_radio radio_in(int mode)
{
    struct hs_air_radio r = { 0 };

    r.mode = mode;
    r.hz = 438500000u;
    r.radio_mode = 40 + mode;           /* (the radio's own number for it) */
    r.chan = CHAN_L_FREE;
    return r;
}

static struct hs_air_call caller(void)
{
    struct hs_air_call c = { "N0CALL", "", 3100001, 3100, 0 };

    return c;
}

static void reset(void)
{
    asks = ask_s = ask_src = 0;
    keyed = -1;
    tx_on = 1;
}

/* the transcoder's hook: a frame in, the one before it out, one kept back */
static int xc_calls, xc_flushed, xc_cut_in, xc_have;
static struct hs_air ax;
static uint8_t xc_mem[16];
static void *xc_take(int from, int to) { (void)from; (void)to; return xc_mem; }
static void xc_give(void *p) { CHECK(p == xc_mem); }
static int xc(struct hs_air *a, const uint8_t *in, int n, uint8_t *out)
{
    static uint8_t kept[18];
    int have = xc_have;

    (void)n;
    xc_calls++;
    if (xc_cut_in)                      /* the hotspot task runs in the middle of the voc task's take */
        hs_air_cut(a);
    if (!in) {
        xc_flushed++;
        if (!have)
            return 0;
        xc_have = 0;
        memcpy(out, kept, 9);
        return 9;
    }
    if (have)
        memcpy(out, kept, 9);
    memcpy(kept, in, 9);
    xc_have = 1;
    return have ? 9 : 0;
}

/* a call found to be encrypted while it is on the air: from that moment not
 * one frame of it is given to the transmitter, from the ring, from the
 * transcoder, nor one that comes later; and it lets go at once */
static void t_cut(void)
{
    struct hs_floor fl;
    struct hs_air_radio rd = radio_in(HSM_DMR);
    struct hs_air_call k = caller();
    uint8_t f[18], g[18];

    for (int how = 0; how < 6; how++) {
        int conv = how % 2, late = how / 2;     /* late: 0 keyed, 1 asked only, 2 in the middle of a take */
        struct hs_cfg c = cfg_of(conv ? HSN_YSF : HSN_DMR, 1, 1);

        if (conv)
            c.net = HSN_M17;            /* Codec 2: converted to DMR's */
        c.xcode = 1;
        hs_floor_init(&fl, 3000);
        memset(&ax, 0, sizeof ax);
        ax.xc = xc;
        ax.xc_take = xc_take;
        ax.xc_give = xc_give;
        reset();
        xc_calls = xc_flushed = xc_cut_in = xc_have = 0;
        CHECK_EQ(hs_air_begin(&ax, &c, &rd, &me, &fl, &k, &ops, 1000), HSA_OK);
        CHECK_EQ(ax.xc_on, conv);
        for (int i = 0; i < 12; i++) {
            memset(f, 100 + i, sizeof f);
            hs_air_frame(&ax, f, &fl, 1000);
        }
        if (late != 1) {
            keyed = TXG_SRC_HOTSPOT;
            hs_air_poll(&ax, &c, &rd, &me, &fl, &ops, 1005);
            CHECK_EQ(ax.state, HSA_ON);
            CHECK_EQ(hs_air_take(&ax, HSC_AMBE2, g), !conv);
            CHECK_EQ(hs_air_take(&ax, HSC_AMBE2, g), 1);
            CHECK_EQ(g[0], conv ? 100 : 101);
        }
        if (late == 2 && conv) {
            xc_cut_in = 1;              /* that very frame does not go out either */
            CHECK_EQ(hs_air_take(&ax, HSC_AMBE2, g), 0);
            xc_cut_in = 0;
        } else {
            hs_air_cut(&ax);
        }
        hs_air_end(&ax);
        for (int i = 0; i < 40; i++) {
            CHECK_EQ(hs_air_take(&ax, HSC_AMBE2, g), 0);
            hs_air_frame(&ax, f, &fl, 1010);
        }
        CHECK_EQ(xc_flushed, 0);
        hs_air_poll(&ax, &c, &rd, &me, &fl, &ops, 1015);
        CHECK_EQ(asks, 2);
        CHECK_EQ(ask_s, 0);
        CHECK_EQ(ax.state, late == 1 ? HSA_IDLE : HSA_ENDING);
        CHECK_EQ(hs_air_take(&ax, HSC_AMBE2, g), 0);
        keyed = -1;
        hs_air_poll(&ax, &c, &rd, &me, &fl, &ops, 1020);
        CHECK_EQ(ax.state, HSA_IDLE);
        CHECK_EQ(ax.why, HSA_STOPPED);
        if (late != 1)
            xc_have = conv;             /* (this pretend one is not set up afresh a call) */
        /* the next call has nothing of that one, and plays */
        reset();
        CHECK_EQ(hs_air_begin(&ax, &c, &rd, &me, &fl, &k, &ops, 9000), HSA_OK);
        memset(f, 7, sizeof f);
        hs_air_frame(&ax, f, &fl, 9000);
        hs_air_frame(&ax, f, &fl, 9000);
        CHECK_EQ(hs_air_take(&ax, HSC_AMBE2, g), !conv || late != 1);
        CHECK_EQ(xc_flushed, 0);
        if (!conv)
            CHECK_EQ(g[0], 7);
        hs_air_poll(&ax, &c, &rd, &me, &fl, &ops, 9000 + HS_AIR_REFUSED_MS);
        CHECK_EQ(ax.state, HSA_IDLE);
    }
}

/* the place that was checked goes with the ask, and radio.c keys there or
 * not at all (tx_ask.h, its tx_poll) */
static int guard_why;                    /* radio.c's reason for the last ask */
static int refused(void) { return guard_why; }
static const char *guard_text(int why) { return why == TXG_OUT_OF_BAND ? "outside the amateur band" : "other"; }

/* no call or ID of ours for the mode: said before the channel, the
 * transcoder or the radio is asked, by its name; and radio.c's own reason
 * for one it did not key */
static void t_why(void)
{
    static const struct { int mode, net; const char *said; } m[] = {
        { HSM_P25, HSN_P25, "no P25 ID (SET > DV My Station)" },
        { HSM_NXDN, HSN_DMR, "no NXDN ID (SET > DV My Station)" },
        { HSM_DMR, HSN_DMR, "no DMR ID (SET > DV My Station)" },
        { HSM_YSF, HSN_YSF, "no MY CALL (SET > DV My Station)" },
        { HSM_M17, HSN_M17, "no MY CALL (SET > DV My Station)" },
        { HSM_DSTAR, HSN_DEXTRA, "no MY CALL (SET > DV My Station)" },
    };
    static const struct hs_air_ops with = { ask, keyed_src, tx_enabled, refused };
    struct hs_floor fl;
    struct hs_air_call k = caller();
    struct hs_air_me who = me;
    struct hs_air_radio rd;
    struct hs_cfg c;

    CHECK_EQ(hs_air_lacks("W1BAW", 1, 1, 1), 0);
    CHECK_EQ(hs_air_lacks("", 0, 0, 0), HSM_ALL);
    CHECK_EQ(hs_air_lacks("", 1, 1, 1), HSM_BIT(HSM_DSTAR) | HSM_BIT(HSM_YSF) | HSM_BIT(HSM_M17));
    CHECK_EQ(hs_air_lacks("W1BAW", 0, 1, 1), HSM_BIT(HSM_DMR));
    CHECK_EQ(hs_air_lacks("W1BAW", 1, 0, 1), HSM_BIT(HSM_NXDN));
    CHECK_EQ(hs_air_lacks("W1BAW", 1, 1, 0), HSM_BIT(HSM_P25));
    for (unsigned i = 0; i < sizeof m / sizeof m[0]; i++) {
        c = cfg_of(m[i].net, 1, 1);
        c.rf_tx_mode = (uint8_t)m[i].mode;
        rd = radio_in(m[i].mode);
        hs_floor_init(&fl, 3000);
        hs_air_init(&ax);
        reset();
        who.lacks = (uint8_t)HSM_BIT(m[i].mode);
        CHECK_EQ(hs_air_begin(&ax, &c, &rd, &who, &fl, &k, &with, 1000), HSA_NO_ID);
        CHECK_STR(hs_air_said(&ax, guard_text(ax.sub)), m[i].said);
        CHECK_EQ(asks, 0);
        CHECK_EQ(ax.state, HSA_IDLE);
        CHECK_EQ(hs_floor_owner(&fl, 1000), HS_SIDE_NONE);
        rd = radio_in(-1);              /* also where the radio is not in the mode yet: not brought there for it */
        CHECK_EQ(hs_air_begin(&ax, &c, &rd, &who, &fl, &k, &with, 1000), HSA_NO_ID);
        who.lacks = (uint8_t)(HSM_ALL & ~HSM_BIT(m[i].mode));   /* another mode's missing: nothing to it */
        rd = radio_in(m[i].mode);
        CHECK_EQ(hs_air_begin(&ax, &c, &rd, &who, &fl, &k, &with, 1000), HSA_OK);
    }
    /* transcoded: its memory is not taken either */
    c = cfg_of(HSN_M17, 1, 1);
    c.xcode = 1;
    rd = radio_in(HSM_DMR);
    hs_floor_init(&fl, 3000);
    memset(&ax, 0, sizeof ax);
    ax.xc = xc;
    ax.xc_take = xc_take;
    ax.xc_give = xc_give;
    who.lacks = HSM_BIT(HSM_DMR);
    CHECK_EQ(hs_air_begin(&ax, &c, &rd, &who, &fl, &k, &with, 1000), HSA_NO_ID);
    CHECK(ax.xc_mem == 0);
    /* radio.c's reason, when it did not key; none known: as before */
    c = cfg_of(HSN_DMR, 1, 1);
    for (int i = 0; i < 2; i++) {
        guard_why = i ? TXG_OUT_OF_BAND : TXG_OK;
        hs_floor_init(&fl, 3000);
        reset();
        CHECK_EQ(hs_air_begin(&ax, &c, &rd, &me, &fl, &k, &with, 5000), HSA_OK);
        hs_air_poll(&ax, &c, &rd, &me, &fl, &with, 5000 + HS_AIR_REFUSED_MS);
        CHECK_EQ(ax.why, HSA_REFUSED);
        CHECK_STR(hs_air_said(&ax, guard_text(ax.sub)), i ? "outside the amateur band" : "refused by the transmit guard");
    }
    /* the route's reason, and the others in their own words */
    c = cfg_of(HSN_DMR, 1, 0);
    CHECK_EQ(hs_air_begin(&ax, &c, &rd, &me, &fl, &k, &with, 9000), HSA_ROUTE);
    CHECK_STR(hs_air_said(&ax, guard_text(ax.sub)), hs_why_text(HSW_TX_LOCKED));
    c = cfg_of(HSN_DMR, 1, 1);
    tx_on = 0;
    CHECK_EQ(hs_air_begin(&ax, &c, &rd, &me, &fl, &k, &with, 9000), HSA_TX_OFF);
    CHECK_STR(hs_air_said(&ax, guard_text(ax.sub)), "Transmit is OFF");
    reset();
    hs_air_init(&ax);
}

/* somebody on the channel, or nothing known of it (#308): refused before
 * anything is asked or taken, and said; what stood before it says its own */
static void t_channel(void)
{
    static const int not_free[] = { CHAN_L_UNKNOWN, CHAN_L_BUSY };
    struct hs_floor fl;
    struct hs_air_call k = caller();
    struct hs_air_radio rd = radio_in(HSM_DMR);
    struct hs_cfg c = cfg_of(HSN_M17, 1, 1);

    c.xcode = 1;
    for (int i = 0; i < 2; i++) {
        hs_floor_init(&fl, 3000);
        memset(&ax, 0, sizeof ax);
        ax.xc = xc;
        ax.xc_take = xc_take;
        ax.xc_give = xc_give;
        reset();
        rd.chan = not_free[i];
        CHECK_EQ(hs_air_begin(&ax, &c, &rd, &me, &fl, &k, &ops, 1000), HSA_CHANNEL);
        CHECK_STR(hs_air_said(&ax, ""), "the channel is not clear");
        CHECK_EQ(asks, 0);
        CHECK(ax.xc_mem == 0);
        CHECK_EQ(hs_air_busy(&ax), 0);
        CHECK_EQ(hs_floor_owner(&fl, 1000), HS_SIDE_NONE);
        rd.rf_busy = 1;                 /* the handheld itself: its own word */
        CHECK_EQ(hs_air_begin(&ax, &c, &rd, &me, &fl, &k, &ops, 1000), HSA_RF_BUSY);
        rd.rf_busy = 0;
        rd.chan = CHAN_L_FREE;
        CHECK_EQ(hs_air_begin(&ax, &c, &rd, &me, &fl, &k, &ops, 1100), HSA_OK);
        CHECK_EQ(asks, 1);
        /* a call over while it waited: said, but never of one on its way */
        hs_air_not_clear(&ax);
        CHECK(ax.why != HSA_CHANNEL);
        hs_air_cut(&ax);
    }
    /* a radio nobody asked: not free by default */
    memset(&rd, 0, sizeof rd);
    CHECK(rd.chan != CHAN_L_FREE);
    reset();
    hs_air_init(&ax);
}

static void t_place(void)
{
    struct hs_floor fl;
    struct hs_cfg c = cfg_of(HSN_DMR, 1, 1);
    struct hs_air_radio rd = radio_in(HSM_DMR);
    struct hs_air_call k = caller();

    hs_floor_init(&fl, 3000);
    hs_air_init(&ax);
    reset();
    CHECK_EQ(hs_air_begin(&ax, &c, &rd, &me, &fl, &k, &ops, 1000), HSA_OK);
    CHECK_EQ(ask_hz, 438500000u);
    CHECK_EQ(ask_mode, 40 + HSM_DMR);
    hs_air_poll(&ax, &c, &rd, &me, &fl, &ops, 1000 + HS_AIR_REFUSED_MS);
    CHECK_EQ(ax.why, HSA_REFUSED);
    /* another's request waits there: ours is not put over it */
    reset();
    ask_full = 1;
    CHECK_EQ(hs_air_begin(&ax, &c, &rd, &me, &fl, &k, &ops, 9000), HSA_BUSY);
    ask_full = 0;
    CHECK_EQ(hs_air_busy(&ax), 0);
    CHECK_EQ(ax.why, HSA_BUSY);
    CHECK_EQ(asks, 0);

    /* a start: only there, in that mode, with nothing on */
    CHECK_EQ(tx_ask_hotspot(60, 438500000u, 7, 438500000u, 7, 0, 0, 0), 60);
    CHECK_EQ(tx_ask_hotspot(60, 438500000u, 7, 145670000u, 7, 0, 0, 0), -1);
    CHECK_EQ(tx_ask_hotspot(60, 438500000u, 7, 438500000u, 8, 0, 0, 0), -1);
    CHECK_EQ(tx_ask_hotspot(60, 438500000u, 7, 438500001u, 7, 0, 0, 0), -1);
    CHECK_EQ(tx_ask_hotspot(60, 0, 7, 0, 7, 0, 0, 0), -1);              /* asked with no place */
    CHECK_EQ(tx_ask_hotspot(60, 438500000u, 7, 438500000u, 7, 1, 0, 0), -1);
    /* a stop: its own transmission only, and not once it is ending (it
       would cut the mode's terminator) */
    CHECK_EQ(tx_ask_hotspot(0, 0, 0, 438500000u, 7, 1, 1, 0), 0);
    CHECK_EQ(tx_ask_hotspot(0, 0, 0, 438500000u, 7, 1, 0, 0), -1);
    CHECK_EQ(tx_ask_hotspot(0, 0, 0, 438500000u, 7, 0, 0, 0), -1);
    CHECK_EQ(tx_ask_hotspot(0, 0, 0, 438500000u, 7, 1, 1, 1), -1);
    CHECK_EQ(tx_ask_hotspot(-1, 0, 0, 438500000u, 7, 1, 1, 0), -1);
    /* what is put there: its stop only while it is the one keyed. Else a
       stop waiting there would hide another's stop written after it (a bare
       0, which has no name): only its own waiting ask is taken back */
    CHECK_EQ(tx_ask_put(60, 0), 60);
    CHECK_EQ(tx_ask_put(0, 1), 0);
    CHECK_EQ(tx_ask_put(0, 0), -1);
    /* over nobody's waiting request: a start or a stop of another */
    CHECK_EQ(tx_ask_may_put(-1, TXG_SRC_AUTO, TXG_SRC_HOTSPOT), 1);
    CHECK_EQ(tx_ask_may_put(60, TXG_SRC_HOTSPOT, TXG_SRC_HOTSPOT), 1);
    CHECK_EQ(tx_ask_may_put(0, TXG_SRC_HOTSPOT, TXG_SRC_HOTSPOT), 1);
    for (int src = 0; src < TXG_SRC_N; src++)
        if (src != TXG_SRC_HOTSPOT)
            for (int want = 0; want < 2; want++)
                CHECK_EQ(tx_ask_may_put(want, src, TXG_SRC_HOTSPOT), 0);
}

/* the stop is said again at every poll until the transmitter is off: one
 * lost (another's request put over it) does not leave it keyed to its time
 * limit; and never once another has it */
static void t_stop_again(void)
{
    struct hs_floor fl;
    struct hs_cfg c = cfg_of(HSN_DMR, 1, 1);
    struct hs_air_radio rd = radio_in(HSM_DMR);
    struct hs_air_call k = caller();

    for (int other = 0; other < 2; other++) {
        hs_floor_init(&fl, 3000);
        hs_air_init(&ax);
        reset();
        CHECK_EQ(hs_air_begin(&ax, &c, &rd, &me, &fl, &k, &ops, 1000), HSA_OK);
        keyed = TXG_SRC_HOTSPOT;
        hs_air_poll(&ax, &c, &rd, &me, &fl, &ops, 1005);
        CHECK_EQ(asks, 1);
        hs_air_end(&ax);
        ask_full = 1;                   /* the first ones lost */
        for (int t = 0; t < 10; t++)
            hs_air_poll(&ax, &c, &rd, &me, &fl, &ops, 1010 + 5 * (uint32_t)t);
        CHECK_EQ(ax.state, HSA_ENDING);
        ask_full = 0;
        for (int t = 0; t < 10; t++) {
            hs_air_poll(&ax, &c, &rd, &me, &fl, &ops, 1100 + 5 * (uint32_t)t);
            CHECK_EQ(asks, 2 + t);
            CHECK_EQ(ask_s, 0);
            CHECK_EQ(ask_src, TXG_SRC_HOTSPOT);
        }
        keyed = other ? TXG_SRC_MIC : -1;       /* off; or the operator has it by now */
        for (int t = 0; t < 10; t++)
            hs_air_poll(&ax, &c, &rd, &me, &fl, &ops, 1200 + 5 * (uint32_t)t);
        CHECK_EQ(asks, 11);
        CHECK_EQ(ax.state, HSA_IDLE);
        CHECK_EQ(ax.why, HSA_SENT);
    }
}

/* given up as refused in the same moment radio.c keyed it, and that stop
 * lost: still let go */
static void t_late_key(void)
{
    struct hs_floor fl;
    struct hs_cfg c = cfg_of(HSN_DMR, 1, 1);
    struct hs_air_radio rd = radio_in(HSM_DMR);
    struct hs_air_call k = caller();

    hs_floor_init(&fl, 3000);
    hs_air_init(&ax);
    reset();
    CHECK_EQ(hs_air_begin(&ax, &c, &rd, &me, &fl, &k, &ops, 1000), HSA_OK);
    ask_full = 1;
    hs_air_poll(&ax, &c, &rd, &me, &fl, &ops, 1000 + HS_AIR_REFUSED_MS);
    CHECK_EQ(ax.state, HSA_IDLE);
    ask_full = 0;
    keyed = TXG_SRC_HOTSPOT;
    hs_air_poll(&ax, &c, &rd, &me, &fl, &ops, 1005 + HS_AIR_REFUSED_MS);
    CHECK_EQ(asks, 2);
    CHECK_EQ(ask_s, 0);
    keyed = TXG_SRC_MIC;                /* anyone else's is not touched */
    hs_air_poll(&ax, &c, &rd, &me, &fl, &ops, 1010 + HS_AIR_REFUSED_MS);
    CHECK_EQ(asks, 2);
    keyed = -1;
}

int main(void)
{
    static struct hs_air a;
    struct hs_floor fl;
    struct hs_cfg c;
    struct hs_air_radio rd = radio_in(HSM_DMR);
    struct hs_air_call k = caller();
    uint8_t f[9], g[9];

    hs_floor_init(&fl, 3000);
    hs_air_init(&a);
    CHECK_EQ(hs_air_busy(&a), 0);

    /* the bench lock: shut, never asked, whatever else is right */
    CHECK_EQ(GEN_TX_BENCH_HOTSPOT, 0);
    CHECK_EQ(hotspot_tx_unlocked(), 0);
    c = cfg_of(HSN_DMR, 1, hotspot_tx_unlocked());
    reset();
    CHECK_EQ(hs_air_begin(&a, &c, &rd, &me, &fl, &k, &ops, 1000), HSA_ROUTE);
    CHECK_EQ(a.route_why, HSW_TX_LOCKED);
    CHECK_EQ(asks, 0);
    CHECK_EQ(hs_air_busy(&a), 0);
    /* unlocking: only with the USB console's word */
    CHECK_EQ(hotspot_tx_unlock(1, 0), -1);
    CHECK_EQ(hotspot_tx_unlocked(), 0);
    CHECK_EQ(hotspot_tx_unlock(1, 2), -1);
    CHECK_EQ(hotspot_tx_unlocked(), 0);
    CHECK_EQ(hotspot_tx_unlock(1, 1), 0);
    CHECK_EQ(hotspot_tx_unlocked(), 1);
    CHECK_EQ(hotspot_tx_unlock(0, 0), 0);   /* lock: from anywhere */
    CHECK_EQ(hotspot_tx_unlocked(), 0);

    /* RF TX off: never asked */
    c = cfg_of(HSN_DMR, 0, 1);
    reset();
    CHECK_EQ(hs_air_begin(&a, &c, &rd, &me, &fl, &k, &ops, 1000), HSA_ROUTE);
    CHECK_EQ(a.route_why, HSW_RF_TX_OFF);
    CHECK_EQ(asks, 0);

    /* unlocked, RF TX on: each refusal before asking */
    c = cfg_of(HSN_DMR, 1, 1);
    reset();
    tx_on = 0;
    CHECK_EQ(hs_air_begin(&a, &c, &rd, &me, &fl, &k, &ops, 1000), HSA_TX_OFF);
    CHECK_EQ(asks, 0);
    tx_on = 1;
    {
        struct hs_air_me m0 = me;

        m0.rx_hz = 0;
        CHECK_EQ(hs_air_begin(&a, &c, &rd, &m0, &fl, &k, &ops, 1000), HSA_NO_FREQ);
    }
    rd.hz = 145500000u;
    CHECK_EQ(hs_air_begin(&a, &c, &rd, &me, &fl, &k, &ops, 1000), HSA_OFF_FREQ);
    rd = radio_in(HSM_DSTAR);
    CHECK_EQ(hs_air_begin(&a, &c, &rd, &me, &fl, &k, &ops, 1000), HSA_RADIO_MODE);
    rd = radio_in(-1);                  /* FM: not a DV mode */
    CHECK_EQ(hs_air_begin(&a, &c, &rd, &me, &fl, &k, &ops, 1000), HSA_RADIO_MODE);
    rd = radio_in(HSM_DMR);
    rd.rf_busy = 1;                     /* half duplex: never key while receiving RF */
    CHECK_EQ(hs_air_begin(&a, &c, &rd, &me, &fl, &k, &ops, 1000), HSA_RF_BUSY);
    rd = radio_in(HSM_DMR);
    rd.nt_talking = 1;
    CHECK_EQ(hs_air_begin(&a, &c, &rd, &me, &fl, &k, &ops, 1000), HSA_TERMINAL);
    rd = radio_in(HSM_DMR);
    rd.other_tx = 1;
    CHECK_EQ(hs_air_begin(&a, &c, &rd, &me, &fl, &k, &ops, 1000), HSA_BUSY);
    rd = radio_in(HSM_DMR);
    /* the RF side's hang time holds the channel */
    CHECK(hs_floor_take(&fl, HS_SIDE_RF, 1000));
    hs_floor_end(&fl, HS_SIDE_RF, 1000);
    CHECK_EQ(hs_air_begin(&a, &c, &rd, &me, &fl, &k, &ops, 2000), HSA_FLOOR);
    CHECK_EQ(asks, 0);
    CHECK_EQ(a.refused, 11);         /* each refusal counted */
    for (int w = 0; w < HSA_WHY_N; w++)
        CHECK(hs_air_why_text(w)[0] != '?');
    CHECK_STR(hs_air_why_text(HSA_WHY_N), "?");

    /* asked: as TXG_SRC_HOTSPOT, for its TOT, never more than 115 s */
    reset();
    CHECK_EQ(hs_air_begin(&a, &c, &rd, &me, &fl, &k, &ops, 5000), HSA_OK);
    CHECK_EQ(asks, 1);
    CHECK_EQ(ask_src, TXG_SRC_HOTSPOT);
    CHECK_EQ(ask_s, HS_AIR_ASK_MAX_S);
    CHECK(ask_s < 120);
    CHECK_EQ(a.state, HSA_ASKED);
    CHECK_EQ(hs_air_busy(&a), 1);
    CHECK_EQ(a.feed.src_id, 3100001u);
    CHECK_EQ(a.feed.dst_id, 3100u);
    CHECK_EQ(a.feed.priv, 0);
    CHECK_EQ(a.feed.cc, 1);
    CHECK_STR(a.feed.my, "N0CALL");
    CHECK_STR(a.feed.rpt1, "W1BAW  B");
    CHECK_STR(a.feed.rpt2, "W1BAW  G");
    CHECK_EQ(a.codec, HSC_AMBE2);
    /* the floor is the network's: the RF side waits (half duplex) */
    CHECK_EQ(hs_floor_take(&fl, HS_SIDE_RF, 5000), 0);
    /* a second call while one is on: refused, nothing more asked */
    CHECK_EQ(hs_air_begin(&a, &c, &rd, &me, &fl, &k, &ops, 5000), HSA_BUSY);
    CHECK_EQ(asks, 1);
    /* frames in order, and only to the right codec */
    for (int i = 0; i < 5; i++) {
        memset(f, i + 1, sizeof f);
        hs_air_frame(&a, f, &fl, 5000 + 20 * (uint32_t)i);
    }
    CHECK_EQ(hs_air_take(&a, HSC_DSTAR, g), 0);
    hs_air_poll(&a, &c, &rd, &me, &fl, &ops, 5100);
    CHECK_EQ(a.state, HSA_ASKED);       /* not keyed yet */
    keyed = TXG_SRC_HOTSPOT;
    hs_air_poll(&a, &c, &rd, &me, &fl, &ops, 5120);
    CHECK_EQ(a.state, HSA_ON);
    CHECK_EQ(a.keyed, 1);
    for (int i = 0; i < 5; i++) {
        CHECK_EQ(hs_air_take(&a, HSC_AMBE2, g), 1);
        CHECK_EQ(g[0], i + 1);
    }
    CHECK_EQ(hs_air_take(&a, HSC_AMBE2, g), 0);  /* none: the mode sends silence */
    CHECK_EQ(a.underruns, 1);
    /* the end: once the frames are out, let go (ask 0) */
    memset(f, 9, sizeof f);
    hs_air_frame(&a, f, &fl, 5140);
    hs_air_end(&a);
    hs_air_poll(&a, &c, &rd, &me, &fl, &ops, 5150);
    CHECK_EQ(a.state, HSA_ON);          /* a frame still to send */
    CHECK_EQ(hs_air_take(&a, HSC_AMBE2, g), 1);
    hs_air_poll(&a, &c, &rd, &me, &fl, &ops, 5160);
    CHECK_EQ(a.state, HSA_ENDING);
    CHECK_EQ(ask_s, 0);
    CHECK_EQ(asks, 2);
    hs_air_poll(&a, &c, &rd, &me, &fl, &ops, 5180);
    CHECK_EQ(a.state, HSA_ENDING);      /* radio.c sends the terminator */
    keyed = -1;
    hs_air_poll(&a, &c, &rd, &me, &fl, &ops, 5200);
    CHECK_EQ(a.state, HSA_IDLE);
    CHECK_EQ(a.why, HSA_SENT);
    CHECK_EQ(hs_air_take(&a, HSC_AMBE2, g), 0);
    /* the network's hang time: the RF side waits, then has it */
    CHECK_EQ(hs_floor_take(&fl, HS_SIDE_RF, 5300), 0);
    CHECK_EQ(hs_floor_take(&fl, HS_SIDE_RF, 8300), 1);
    hs_floor_end(&fl, HS_SIDE_RF, 8300);

    /* Transmit OFF mid-call: let go at once */
    reset();
    CHECK_EQ(hs_air_begin(&a, &c, &rd, &me, &fl, &k, &ops, 20000), HSA_OK);
    keyed = TXG_SRC_HOTSPOT;
    hs_air_frame(&a, f, &fl, 20000);
    hs_air_poll(&a, &c, &rd, &me, &fl, &ops, 20010);
    CHECK_EQ(a.state, HSA_ON);
    tx_on = 0;
    hs_air_poll(&a, &c, &rd, &me, &fl, &ops, 20020);
    CHECK_EQ(a.state, HSA_ENDING);
    CHECK_EQ(asks, 2);
    CHECK_EQ(ask_s, 0);
    CHECK_EQ(a.why, HSA_STOPPED);
    keyed = -1;
    hs_air_poll(&a, &c, &rd, &me, &fl, &ops, 20030);
    CHECK_EQ(a.state, HSA_IDLE);
    CHECK_EQ(a.why, HSA_STOPPED);

    /* the lock shut mid-call (console "hotspot lock"): let go */
    reset();
    CHECK_EQ(hs_air_begin(&a, &c, &rd, &me, &fl, &k, &ops, 40000), HSA_OK);
    keyed = TXG_SRC_HOTSPOT;
    hs_air_frame(&a, f, &fl, 40000);
    hs_air_poll(&a, &c, &rd, &me, &fl, &ops, 40010);
    {
        struct hs_cfg shut = cfg_of(HSN_DMR, 1, 0);

        hs_air_poll(&a, &shut, &rd, &me, &fl, &ops, 40020);
    }
    CHECK_EQ(a.state, HSA_ENDING);
    CHECK_EQ(ask_s, 0);
    keyed = -1;
    hs_air_poll(&a, &c, &rd, &me, &fl, &ops, 40030);
    CHECK_EQ(a.state, HSA_IDLE);

    /* the radio moved off the frequency mid-call: let go */
    reset();
    CHECK_EQ(hs_air_begin(&a, &c, &rd, &me, &fl, &k, &ops, 60000), HSA_OK);
    keyed = TXG_SRC_HOTSPOT;
    hs_air_frame(&a, f, &fl, 60000);
    hs_air_poll(&a, &c, &rd, &me, &fl, &ops, 60010);
    {
        struct hs_air_radio moved = radio_in(HSM_DMR);

        moved.hz = 145500000u;
        hs_air_poll(&a, &c, &moved, &me, &fl, &ops, 60020);
    }
    CHECK_EQ(a.state, HSA_ENDING);
    CHECK_EQ(ask_s, 0);
    keyed = -1;
    hs_air_poll(&a, &c, &rd, &me, &fl, &ops, 60030);

    /* the network's frames stop with no end: let go after 1.5 s */
    reset();
    CHECK_EQ(hs_air_begin(&a, &c, &rd, &me, &fl, &k, &ops, 80000), HSA_OK);
    keyed = TXG_SRC_HOTSPOT;
    hs_air_frame(&a, f, &fl, 80000);
    hs_air_poll(&a, &c, &rd, &me, &fl, &ops, 80010);
    hs_air_poll(&a, &c, &rd, &me, &fl, &ops, 80000 + HS_FLOOR_LOST_MS - 1);
    CHECK_EQ(a.state, HSA_ON);
    hs_air_poll(&a, &c, &rd, &me, &fl, &ops, 80000 + HS_FLOOR_LOST_MS);
    CHECK_EQ(a.state, HSA_ENDING);
    CHECK_EQ(ask_s, 0);
    keyed = -1;
    hs_air_poll(&a, &c, &rd, &me, &fl, &ops, 82000);

    /* radio.c cut it (SWR, TOT, the limit): over, nothing asked again */
    reset();
    CHECK_EQ(hs_air_begin(&a, &c, &rd, &me, &fl, &k, &ops, 100000), HSA_OK);
    keyed = TXG_SRC_HOTSPOT;
    hs_air_poll(&a, &c, &rd, &me, &fl, &ops, 100010);
    keyed = -1;
    hs_air_frame(&a, f, &fl, 100020);
    hs_air_poll(&a, &c, &rd, &me, &fl, &ops, 100020);
    CHECK_EQ(a.state, HSA_IDLE);
    CHECK_EQ(a.why, HSA_CUT);
    CHECK_EQ(asks, 1);

    /* refused by tx_guard: never keyed in 1 s, the ask withdrawn */
    reset();
    CHECK_EQ(hs_air_begin(&a, &c, &rd, &me, &fl, &k, &ops, 120000), HSA_OK);
    for (uint32_t t = 120000; t < 120000 + HS_AIR_REFUSED_MS; t += 100) {
        hs_air_frame(&a, f, &fl, t);
        hs_air_poll(&a, &c, &rd, &me, &fl, &ops, t);
    }
    CHECK_EQ(a.state, HSA_ASKED);
    hs_air_poll(&a, &c, &rd, &me, &fl, &ops, 120000 + HS_AIR_REFUSED_MS);
    CHECK_EQ(a.state, HSA_IDLE);
    CHECK_EQ(a.why, HSA_REFUSED);
    CHECK_EQ(asks, 2);
    CHECK_EQ(ask_s, 0);
    /* a transmission keyed by another source is not ours */
    reset();
    CHECK_EQ(hs_air_begin(&a, &c, &rd, &me, &fl, &k, &ops, 140000), HSA_OK);
    keyed = TXG_SRC_MIC;
    hs_air_poll(&a, &c, &rd, &me, &fl, &ops, 140010);
    CHECK_EQ(a.state, HSA_ASKED);
    CHECK_EQ(hs_air_take(&a, HSC_AMBE2, g), 0);
    hs_air_poll(&a, &c, &rd, &me, &fl, &ops, 141000);
    CHECK_EQ(a.state, HSA_IDLE);

    /* a TOT of 1 min asks 60 s */
    reset();
    {
        struct hs_air_me m1 = me;

        m1.tot_s = 60;
        CHECK_EQ(hs_air_begin(&a, &c, &rd, &m1, &fl, &k, &ops, 160000), HSA_OK);
        CHECK_EQ(ask_s, 60);
        hs_air_poll(&a, &c, &rd, &m1, &fl, &ops, 162000);
    }
    CHECK_EQ(a.state, HSA_IDLE);

    /* the ring: full drops, never overwrites */
    reset();
    CHECK_EQ(hs_air_begin(&a, &c, &rd, &me, &fl, &k, &ops, 180000), HSA_OK);
    for (int i = 0; i < HS_AIR_RING + 3; i++) {
        memset(f, i, sizeof f);
        hs_air_frame(&a, f, &fl, 180000);
    }
    CHECK_EQ(a.dropped, 3);
    keyed = TXG_SRC_HOTSPOT;
    hs_air_poll(&a, &c, &rd, &me, &fl, &ops, 180000);
    for (int i = 0; i < HS_AIR_RING; i++) {
        CHECK_EQ(hs_air_take(&a, HSC_AMBE2, g), 1);
        CHECK_EQ(g[0], i);
    }
    hs_air_poll(&a, &c, &rd, &me, &fl, &ops, 182000);
    keyed = -1;
    hs_air_poll(&a, &c, &rd, &me, &fl, &ops, 182010);

    /* D-STAR: from DExtra, MY the caller, RPT1 / RPT2 ours; the feed's codec */
    c = cfg_of(HSN_DEXTRA, 1, 1);
    c.rf_tx_mode = HSM_DSTAR;
    rd = radio_in(HSM_DSTAR);
    reset();
    {
        struct hs_air_call d = { "N0CALL", "ID51", 0, 0, 0 };

        CHECK_EQ(hs_air_begin(&a, &c, &rd, &me, &fl, &d, &ops, 200000), HSA_OK);
    }
    CHECK_EQ(a.codec, HSC_DSTAR);
    CHECK_STR(a.feed.my, "N0CALL");
    CHECK_STR(a.feed.my2, "ID51");
    CHECK_STR(a.feed.rpt1, "W1BAW  B");
    CHECK_EQ(a.feed.src_id, 0u);
    hs_air_end(&a);
    keyed = TXG_SRC_HOTSPOT;
    hs_air_poll(&a, &c, &rd, &me, &fl, &ops, 200010);
    CHECK_EQ(a.state, HSA_ENDING);
    keyed = -1;
    hs_air_poll(&a, &c, &rd, &me, &fl, &ops, 200020);
    /* a private DMR call: priv, and a bad ID is not sent */
    c = cfg_of(HSN_DMR, 1, 1);
    rd = radio_in(HSM_DMR);
    reset();
    {
        struct hs_air_call p = { "", "", 99999999u, 3100002, 1 };

        CHECK_EQ(hs_air_begin(&a, &c, &rd, &me, &fl, &p, &ops, 220000), HSA_OK);
    }
    CHECK_EQ(a.feed.priv, 1);
    CHECK_EQ(a.feed.src_id, 0u);
    CHECK_EQ(a.feed.dst_id, 3100002u);
    hs_air_poll(&a, &c, &rd, &me, &fl, &ops, 222000);
    CHECK_EQ(a.state, HSA_IDLE);
    hs_air_init(&a);
    CHECK_EQ(a.feed.take, (void *)0);
    /* #109 A6: its D-STAR header is its own (RPT1/RPT2 above), so the
       operator's DR route is not asked of it, and only of it */
    for (int src = 0; src < TXG_SRC_N; src++)
        CHECK_EQ(hs_air_own_header(src), src == TXG_SRC_HOTSPOT);
    CHECK_EQ(hs_air_own_header(-1), 0);
    CHECK_EQ(hs_air_own_header(TXG_SRC_N), 0);
    t_cut();
    t_why();
    t_place();
    t_channel();
    t_stop_again();
    t_late_key();
    return check_done("test_hs_air");
}
