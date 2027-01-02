/* wspr_hop.c: which band when, a hop only after a slot's signals and once a
 * slot, held while transmitting, midnight, no time, tuned away, what is
 * given back, the saved bytes, and the counts */
#include "host.h"
#include "../app/wspr_slot.c"
#include "../app/wspr_hop.c"

#define AT(slot, ms) ((slot) * WSPR_SLOT_MS + (ms))

static struct wspr_hop h;
static uint32_t hz;
static int mode;

static void fresh(uint16_t ticked)
{
    memset(&h, 0, sizeof h);
    h.ticked = ticked;
    wspr_hop_start(&h);
}

static int poll(int32_t utc)
{
    return wspr_hop_poll(&h, utc, (uint32_t)utc, 0, 7074000, 1, &hz);
}

static void test_saved(void)
{
    CHECK_EQ(wspr_hop_from_saved(0), WSPR_HOP_DEF);
    CHECK_EQ(wspr_hop_to_saved(WSPR_HOP_DEF), 0);
    for (unsigned t = 1; t <= WSPR_HOP_ALL; t++)
        CHECK_EQ(wspr_hop_from_saved(wspr_hop_to_saved((uint16_t)t)), t);
    CHECK_EQ(wspr_hop_from_saved(WSPR_HOP_DEF), WSPR_HOP_DEF);  /* nothing ticked: the default */
    CHECK_EQ(wspr_hop_from_saved(0xFFFF), WSPR_HOP_DEF);        /* damaged */
}

static void test_ticks(void)
{
    fresh(1u << 6);
    CHECK_EQ(wspr_hop_tick(&h, 6), -1);                         /* the last one */
    CHECK_EQ(wspr_hop_tick(&h, 4), 0);
    CHECK_EQ(wspr_hop_tick(&h, 6), 0);
    CHECK_EQ(h.ticked, 1u << 4);
    CHECK_EQ(wspr_hop_tick(&h, -1), -1);
    CHECK_EQ(wspr_hop_tick(&h, WSPR_HOP_BANDS), -1);
}

/* the ten HF bands: 160 m at 00, 20, 40, then two minutes a band */
static void test_order(void)
{
    static const char *const want[10] = { "160m", "80m", "60m", "40m", "30m", "20m", "17m", "15m", "12m", "10m" };

    fresh(WSPR_HOP_DEF);
    for (int s = 0; s < WSPR_DAY_SLOTS; s++)
        CHECK_STR(wspr_hop_name(wspr_hop_pick(&h, s)), want[s % 10]);
    fresh((1u << 4) | (1u << 12));
    CHECK_STR(wspr_hop_name(wspr_hop_pick(&h, 0)), "40m");
    CHECK_STR(wspr_hop_name(wspr_hop_pick(&h, 1)), "2m");
    h.ticked = 0;
    CHECK_EQ(wspr_hop_pick(&h, 0), -1);
}

static void test_window(void)
{
    int secs = 0;

    fresh(WSPR_HOP_DEF);
    for (int ms = 0; ms < WSPR_HOP_MS; ms += 500)               /* signals on the air: never */
        CHECK_EQ(poll(AT(4, ms)), 0);
    CHECK_EQ(wspr_hop_next(&h, AT(4, 60000), &secs), 6);
    CHECK_EQ(secs, 60);
    CHECK_EQ(poll(AT(4, WSPR_HOP_MS)), 1);
    CHECK_EQ(hz, 14095600);
    CHECK_EQ(h.band, 6);
    CHECK_EQ(poll(AT(4, WSPR_HOP_MS + 100)), 0);                /* once a slot */
    CHECK_EQ(poll(AT(4, WSPR_SLOT_MS - 1)), 0);
    CHECK_EQ(poll(AT(5, 100)), 0);
    CHECK_EQ(poll(AT(5, WSPR_HOP_MS + 4000)), 1);               /* late in the window: still */
    CHECK_EQ(hz, 18104600);
    CHECK_EQ(poll(-1), 0);                                      /* no time */
    CHECK_EQ(wspr_hop_next(&h, -1, &secs), -1);
    CHECK_EQ(poll(AT(WSPR_DAY_SLOTS - 1, WSPR_HOP_MS)), 1);     /* midnight */
    CHECK_EQ(hz, 1836600);
    fresh(1u << 6);                                             /* one band: tuned once */
    CHECK_EQ(poll(AT(0, WSPR_HOP_MS)), 1);
    CHECK_EQ(poll(AT(1, WSPR_HOP_MS)), 0);
    h.on = 0;
    CHECK_EQ(poll(AT(2, WSPR_HOP_MS)), 0);
}

static void test_hold(void)
{
    fresh(WSPR_HOP_DEF);
    CHECK_EQ(wspr_hop_poll(&h, AT(0, WSPR_HOP_MS), 0, 1, 7074000, 1, &hz), 0);
    CHECK_EQ(h.want_hz, 0);
    CHECK_EQ(poll(AT(0, WSPR_HOP_MS + 2000)), 1);               /* let go in time */
    CHECK_EQ(wspr_hop_poll(&h, AT(1, WSPR_HOP_MS), 0, 1, 7074000, 1, &hz), 0);
    CHECK_EQ(poll(AT(2, 50000)), 0);                            /* missed: stays, not hopped mid slot */
    CHECK_EQ(h.want_hz, 3568600);
}

static void test_stop(void)
{
    uint32_t t = AT(0, WSPR_HOP_MS);

    fresh(WSPR_HOP_DEF);
    CHECK_EQ(wspr_hop_stop(&h, 0, &hz, &mode), 0);              /* never hopped: left alone */
    fresh(WSPR_HOP_DEF);
    CHECK_EQ(wspr_hop_moved(&h, 1, 1, t), 0);                   /* before the first hop: may tune */
    CHECK_EQ(poll((int32_t)t), 1);
    CHECK_EQ(wspr_hop_moved(&h, 7074000, 1, t + 1000), 0);      /* the hop still on its way */
    CHECK_EQ(wspr_hop_moved(&h, hz, 1, t + 5000), 0);
    CHECK_EQ(wspr_hop_moved(&h, hz + 10, 1, t + 5000), 1);
    CHECK_EQ(wspr_hop_moved(&h, hz, 0, t + 5000), 1);
    CHECK_EQ(poll(AT(1, WSPR_HOP_MS)), 1);
    CHECK_EQ(wspr_hop_stop(&h, 0, &hz, &mode), 1);              /* where it was before the first hop */
    CHECK_EQ(hz, 7074000);
    CHECK_EQ(mode, 1);
    CHECK_EQ(h.on, 0);
    CHECK_EQ(wspr_hop_stop(&h, 0, &hz, &mode), 0);              /* once */
    fresh(WSPR_HOP_DEF);
    CHECK_EQ(poll((int32_t)t), 1);
    CHECK_EQ(wspr_hop_stop(&h, 1, &hz, &mode), 0);              /* tuned away: theirs now */
}

static void test_heard(void)
{
    struct wspr_spot x = { .dial_hz = 14095600, .km = 5400 };

    fresh(WSPR_HOP_DEF);
    wspr_hop_heard(&h, &x);
    x.km = 300;
    wspr_hop_heard(&h, &x);
    x.dial_hz = 7038600;
    x.km = -1;                                                  /* our place not known */
    wspr_hop_heard(&h, &x);
    x.dial_hz = 7074000;                                        /* not a WSPR dial */
    wspr_hop_heard(&h, &x);
    CHECK_EQ(h.b[6].spots, 2);
    CHECK_EQ(h.b[6].far_km, 5400);
    CHECK_EQ(h.b[4].spots, 1);
    CHECK_EQ(h.b[4].far_km, 0);
    for (int i = 0; i < WSPR_HOP_BANDS; i++)
        CHECK_EQ(wspr_hop_band_of(wspr_hop_hz(i)), i);
    /* 60 m's second dial, the one in Canada's transmit plan: the same band */
    CHECK(wspr_hop_band_of(5287200) >= 0);
    CHECK_EQ(wspr_hop_band_of(WSPR_60M_HZ), wspr_hop_band_of(5287200));
    CHECK_EQ(wspr_hop_band_of(WSPR_60M_HZ + 1), -1);
    wspr_hop_start(&h);
    CHECK_EQ(h.b[6].spots, 0);
}

int main(void)
{
    test_saved();
    test_ticks();
    test_order();
    test_window();
    test_hold();
    test_stop();
    test_heard();
    return check_done("test_wspr_hop");
}
