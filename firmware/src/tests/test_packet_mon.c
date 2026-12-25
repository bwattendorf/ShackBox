/* packet_mon.c: the TNC2 end parser, the MON ring (newest first, the oldest
 * dropped for room, the call filter), and the LINKS session tracker (connect
 * frames make a link, UA brings it up, DISC/DM close it, UI is not a link),
 * their order by when last heard, and aging. Calls are made up (K1ABC,
 * N0XYZ, W1ABC). */
#include "host.h"
#include "../apps/packet/packet_mon.c"

static struct pkt_mon m;

static void test_ends(void)
{
    char s[PKT_CALL], d[PKT_CALL];

    CHECK_EQ(pkt_tnc2_ends("K1ABC-7>N0XYZ,WIDE1-1:hello", s, d, PKT_CALL), 1);
    CHECK_STR(s, "K1ABC-7");
    CHECK_STR(d, "N0XYZ");
    CHECK_EQ(pkt_tnc2_ends("W1ABC>APRS:data", s, d, PKT_CALL), 1);
    CHECK_STR(s, "W1ABC");
    CHECK_STR(d, "APRS");
    /* no '>' : refused, both empty */
    CHECK_EQ(pkt_tnc2_ends("nonsense", s, d, PKT_CALL), 0);
    CHECK_STR(s, "");
    CHECK_EQ(pkt_tnc2_ends(0, s, d, PKT_CALL), 0);
}

static void test_mon_ring_and_filter(void)
{
    char t[40];

    pkt_mon_clear(&m);
    CHECK_EQ(pkt_mon_count(&m), 0);
    CHECK(pkt_mon_get(&m, 0) == 0);

    pkt_mon_add(&m, PKT_K_AX25, PKT_FT_UI, 0, "W1ABC>APRS:one", 1000);
    pkt_mon_add(&m, PKT_K_FX25, PKT_FT_UI, 5, "K1ABC>CQ:two", 1100);
    CHECK_EQ(pkt_mon_count(&m), 2);
    /* newest first */
    CHECK_STR(pkt_mon_get(&m, 0)->text, "K1ABC>CQ:two");
    CHECK_EQ(pkt_mon_get(&m, 0)->kind, PKT_K_FX25);
    CHECK_EQ(pkt_mon_get(&m, 0)->corrected, 5);
    CHECK_STR(pkt_mon_get(&m, 1)->text, "W1ABC>APRS:one");

    /* filter (case ignored), matches src or dst in the text */
    pkt_mon_set_filter(&m, "k1abc");
    CHECK_EQ(pkt_mon_count(&m), 1);
    CHECK_STR(pkt_mon_get(&m, 0)->text, "K1ABC>CQ:two");
    pkt_mon_set_filter(&m, "");
    CHECK_EQ(pkt_mon_count(&m), 2);

    /* overflow: the oldest is dropped, the newest kept, count capped */
    pkt_mon_clear(&m);
    for (int i = 0; i < PKT_LINES + 10; i++) {
        format(t, sizeof t, "W1ABC>T%d:x", i);
        pkt_mon_add(&m, PKT_K_AX25, PKT_FT_UI, 0, t, 2000u + (uint32_t)i);
    }
    CHECK_EQ(pkt_mon_count(&m), PKT_LINES);
    format(t, sizeof t, "W1ABC>T%d:x", PKT_LINES + 9);
    CHECK_STR(pkt_mon_get(&m, 0)->text, t);                 /* newest */
    format(t, sizeof t, "W1ABC>T%d:x", 10);
    CHECK_STR(pkt_mon_get(&m, PKT_LINES - 1)->text, t);     /* oldest kept */
    CHECK_EQ(m.total, (uint32_t)(PKT_LINES + 10));
}

static void test_sessions(void)
{
    const struct pkt_sess *s;

    pkt_mon_clear(&m);
    /* a UI (unconnected) frame makes no link */
    pkt_mon_add(&m, PKT_K_AX25, PKT_FT_UI, 0, "W1ABC>APRS:beacon", 100);
    CHECK_EQ(pkt_mon_sess_count(&m), 0);

    /* K1ABC connects to N0XYZ */
    pkt_mon_add(&m, PKT_K_AX25, PKT_FT_SABM, 0, "K1ABC>N0XYZ:", 200);
    CHECK_EQ(pkt_mon_sess_count(&m), 1);
    s = pkt_mon_sess_get(&m, 0);
    CHECK_STR(s->a, "K1ABC");
    CHECK_STR(s->b, "N0XYZ");
    CHECK_EQ(s->state, PKT_S_LINKING);

    /* N0XYZ answers UA (reversed ends, same pair) -> up */
    pkt_mon_add(&m, PKT_K_AX25, PKT_FT_UA, 0, "N0XYZ>K1ABC:", 300);
    CHECK_EQ(pkt_mon_sess_count(&m), 1);
    CHECK_EQ(pkt_mon_sess_get(&m, 0)->state, PKT_S_UP);
    CHECK_EQ(pkt_mon_sess_get(&m, 0)->frames, 2);

    /* I and RR keep it up */
    pkt_mon_add(&m, PKT_K_AX25, PKT_FT_I, 0, "K1ABC>N0XYZ:payload", 400);
    pkt_mon_add(&m, PKT_K_AX25, PKT_FT_RR, 0, "N0XYZ>K1ABC:", 500);
    CHECK_EQ(pkt_mon_sess_get(&m, 0)->state, PKT_S_UP);

    /* a second link, heard later, sorts first */
    pkt_mon_add(&m, PKT_K_AX25, PKT_FT_SABM, 0, "W1ABC>K1ABC:", 600);
    CHECK_EQ(pkt_mon_sess_count(&m), 2);
    CHECK_STR(pkt_mon_sess_get(&m, 0)->a, "W1ABC");         /* most recent first */
    CHECK_STR(pkt_mon_sess_get(&m, 1)->a, "K1ABC");

    /* DISC then UA closes the first link */
    pkt_mon_add(&m, PKT_K_AX25, PKT_FT_DISC, 0, "K1ABC>N0XYZ:", 700);
    s = 0;
    for (int i = 0; i < pkt_mon_sess_count(&m); i++) {
        const struct pkt_sess *q = pkt_mon_sess_get(&m, i);
        if (!strcmp(q->a, "K1ABC") && !strcmp(q->b, "N0XYZ"))
            s = q;
    }
    CHECK(s && s->state == PKT_S_CLOSING);
    pkt_mon_add(&m, PKT_K_AX25, PKT_FT_UA, 0, "N0XYZ>K1ABC:", 800);
    for (int i = 0; i < pkt_mon_sess_count(&m); i++) {
        const struct pkt_sess *q = pkt_mon_sess_get(&m, i);
        if (!strcmp(q->a, "K1ABC") && !strcmp(q->b, "N0XYZ"))
            CHECK_EQ(q->state, PKT_S_DOWN);
    }

    /* aging: both links were last heard at 600 (W1ABC) and 800 (K1ABC), so
     * at 600 + the timeout both are still kept; past 800 + the timeout both
     * are gone */
    pkt_mon_age(&m, 600 + PKT_SESS_IDLE_MS);
    CHECK_EQ(pkt_mon_sess_count(&m), 2);
    pkt_mon_age(&m, 800 + PKT_SESS_IDLE_MS + 1);
    CHECK_EQ(pkt_mon_sess_count(&m), 0);
}

static void test_sess_overflow(void)
{
    char t[40];

    pkt_mon_clear(&m);
    /* more pairs than slots: the least-recently-heard slot is reused */
    for (int i = 0; i < PKT_SESS + 3; i++) {
        format(t, sizeof t, "W1AB%d>N0XYZ:", i);
        pkt_mon_add(&m, PKT_K_AX25, PKT_FT_SABM, 0, t, 1000u + (uint32_t)i);
    }
    CHECK_EQ(pkt_mon_sess_count(&m), PKT_SESS);
    /* the newest pair is kept */
    format(t, sizeof t, "W1AB%d", PKT_SESS + 2);
    CHECK_STR(pkt_mon_sess_get(&m, 0)->a, t);
}

int main(void)
{
    test_ends();
    test_mon_ring_and_filter();
    test_sessions();
    test_sess_overflow();
    return check_done("packet_mon");
}
