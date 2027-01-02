/* ft8_view.c: the FT8 page's slot bar, rows and waterfall marks */
#include "host.h"
#include "../app/ft8_slot.c"
#include "../app/ft8_view.c"
#include "../ui/lanes.c"

static void test_bar(void)
{
    struct ft8_bar b;

    /* no time: nothing to show */
    ft8_bar(-1, FT8_RX_NO_TIME, 0, 72, &b);
    CHECK_EQ(b.parity, -1);
    CHECK_EQ(b.fill, 0);
    CHECK_EQ(b.left_s, 0);
    CHECK_EQ(b.colour, FT8_BAR_WAIT);

    /* 12:00:00.000: an even slot's start, all 15 s to go */
    ft8_bar(12 * 3600000, FT8_RX_LISTENING, 0, 72, &b);
    CHECK_EQ(b.parity, 0);
    CHECK_EQ(b.fill, 0);
    CHECK_EQ(b.left_s, 15);
    CHECK_EQ(b.colour, FT8_BAR_RX);

    /* :07.5 of it: half the bar, 8 s left (rounded up) */
    ft8_bar(12 * 3600000 + 7500, FT8_RX_LISTENING, 0, 72, &b);
    CHECK_EQ(b.fill, 36);
    CHECK_EQ(b.left_s, 8);

    /* :14.999: all but the last pixel, 1 s left */
    ft8_bar(12 * 3600000 + 14999, FT8_RX_LISTENING, 0, 72, &b);
    CHECK_EQ(b.fill, 71);
    CHECK_EQ(b.left_s, 1);

    /* :15 and :45 odd, :30 even */
    ft8_bar(12 * 3600000 + 15000, FT8_RX_DECODING, 0, 72, &b);
    CHECK_EQ(b.parity, 1);
    CHECK_EQ(b.colour, FT8_BAR_DECODE);
    CHECK_EQ(b.left_s, 15);
    ft8_bar(12 * 3600000 + 30000, FT8_RX_WAITING, 0, 72, &b);
    CHECK_EQ(b.parity, 0);
    CHECK_EQ(b.colour, FT8_BAR_WAIT);
    ft8_bar(12 * 3600000 + 45000 + 3000, FT8_RX_LISTENING, 0, 72, &b);
    CHECK_EQ(b.parity, 1);
    CHECK_EQ(b.left_s, 12);

    /* the day's last slot (23:59:45, slot 5759) is odd; on the air: TX */
    ft8_bar(86400000 - 1, FT8_RX_LISTENING, 1, 72, &b);
    CHECK_EQ(b.parity, 1);
    CHECK_EQ(b.colour, FT8_BAR_TX);
    CHECK_EQ(b.left_s, 1);
}

/* FT4's 7.5 s cycles: the bar fills and turns over twice as often */
static void test_bar_ft4(void)
{
    struct ft8_bar b;

    /* 12:00:00.000: an even cycle's start, 7.5 s to go (8, rounded up) */
    ft8_bar_ms(12 * 3600000, FT4_SLOT_MS, FT8_RX_LISTENING, 0, 72, &b);
    CHECK_EQ(b.parity, 0);
    CHECK_EQ(b.fill, 0);
    CHECK_EQ(b.left_s, 8);

    /* :03.75: half the bar, 4 s left */
    ft8_bar_ms(12 * 3600000 + 3750, FT4_SLOT_MS, FT8_RX_LISTENING, 0, 72, &b);
    CHECK_EQ(b.fill, 36);
    CHECK_EQ(b.left_s, 4);

    /* :07.499: all but the last pixel, 1 s left */
    ft8_bar_ms(12 * 3600000 + 7499, FT4_SLOT_MS, FT8_RX_LISTENING, 0, 72, &b);
    CHECK_EQ(b.fill, 71);
    CHECK_EQ(b.left_s, 1);

    /* :07.5 odd (FT8's would still be even), :15 even again */
    ft8_bar_ms(12 * 3600000 + 7500, FT4_SLOT_MS, FT8_RX_DECODING, 0, 72, &b);
    CHECK_EQ(b.parity, 1);
    CHECK_EQ(b.fill, 0);
    CHECK_EQ(b.colour, FT8_BAR_DECODE);
    ft8_bar(12 * 3600000 + 7500, FT8_RX_LISTENING, 0, 72, &b);
    CHECK_EQ(b.parity, 0);
    ft8_bar_ms(12 * 3600000 + 15000, FT4_SLOT_MS, FT8_RX_LISTENING, 0, 72, &b);
    CHECK_EQ(b.parity, 0);

    /* the day's last cycle (23:59:52.5, cycle 11519) is odd */
    ft8_bar_ms(86400000 - 1, FT4_SLOT_MS, FT8_RX_LISTENING, 0, 72, &b);
    CHECK_EQ(b.parity, 1);
    CHECK_EQ(b.left_s, 1);
}

/* TUNE's dial frequencies: one a band, FT8's and FT4's apart */
static void test_dials(void)
{
    int n8, n4;
    const uint32_t *t8 = ft8_dials(0, &n8), *t4 = ft8_dials(1, &n4);

    CHECK_EQ(n8, 11);
    CHECK_EQ(n4, 10);                   /* no 160 m */
    CHECK_EQ(t8[2], 7074000u);
    CHECK_EQ(t4[1], 7047500u);
    CHECK(ft8_is_dial(14074000, 0));
    CHECK(ft8_is_dial(14080000, 1));
    CHECK(!ft8_is_dial(14080000, 0));   /* FT4's is not FT8's */
    CHECK(ft8_is_dial(FT8_60M_HZ, FT8_M_FT8));  /* 60 m's: a dial, but not SCOUT's table's */
    CHECK(!ft8_is_dial(FT8_60M_HZ, FT8_M_FT4) && !ft8_is_dial(FT8_60M_HZ, FT8_M_JT65));
    for (int i = 0; i < n8; i++)
        CHECK(t8[i] != FT8_60M_HZ);
    CHECK(!ft8_is_dial(14074000, 1));
    CHECK(!ft8_is_dial(14074001, 0));
    CHECK(!ft8_is_dial(0, 0));
}

/* JT65's dials: its own table (HF and 6 m), none of them FT8's or FT4's */
static void test_dials_jt65(void)
{
    int n, n8, n4;
    const uint32_t *t = ft8_dials(FT8_M_JT65, &n), *t8 = ft8_dials(FT8_M_FT8, &n8), *t4 = ft8_dials(FT8_M_FT4, &n4);

    CHECK_EQ(n, 10);
    CHECK(ft8_is_dial(14076000, FT8_M_JT65));
    CHECK(ft8_is_dial(7076000, FT8_M_JT65));
    CHECK(!ft8_is_dial(14074000, FT8_M_JT65));
    CHECK(!ft8_is_dial(14076000, FT8_M_FT8));
    for (int i = 0; i < n; i++) {
        CHECK(t[i] >= 1800000u && t[i] <= 54000000u);
        CHECK(i == 0 || t[i] > t[i - 1]);       /* one a band, low to high */
        for (int k = 0; k < n8; k++)
            CHECK(t[i] != t8[k]);
        for (int k = 0; k < n4; k++)
            CHECK(t[i] != t4[k]);
    }
}

static void test_rows(void)
{
    char g[5];

    /* to us, from us, a hashed call we know: red */
    CHECK_EQ(ft8_kind("N0CALL W1AW FN31", "N0CALL"), FT8_ME);
    CHECK_EQ(ft8_kind("W1AW N0CALL R-07", "N0CALL"), FT8_ME);
    CHECK_EQ(ft8_kind("<N0CALL> W1AW RR73", "N0CALL"), FT8_ME);
    CHECK_EQ(ft8_kind("CQ N0CALL FN31", "N0CALL"), FT8_ME);     /* our own, heard */
    /* not quite us: another call, a longer one, a part */
    CHECK_EQ(ft8_kind("N0CALLX W1AW FN31", "N0CALL"), FT8_PLAIN);
    CHECK_EQ(ft8_kind("N0CAL W1AW FN31", "N0CALL"), FT8_PLAIN);
    CHECK_EQ(ft8_kind("<...> W1AW RR73", "N0CALL"), FT8_PLAIN);
    CHECK_EQ(ft8_kind("<> W1AW RR73", "N0CALL"), FT8_PLAIN);
    /* CQ, any kind */
    CHECK_EQ(ft8_kind("CQ W1AW FN31", "N0CALL"), FT8_CQ);
    CHECK_EQ(ft8_kind("CQ DX W1AW FN31", "N0CALL"), FT8_CQ);
    CHECK_EQ(ft8_kind("CQ W1AW FN31", ""), FT8_CQ);
    CHECK_EQ(ft8_kind("CQDX W1AW", ""), FT8_PLAIN);
    /* no call of ours set: nothing is to us */
    CHECK_EQ(ft8_kind("N0CALL W1AW FN31", ""), FT8_PLAIN);
    CHECK_EQ(ft8_kind("", "N0CALL"), FT8_PLAIN);

    /* the locator at the end */
    CHECK_EQ(ft8_msg_grid("CQ W1AW FN31", g), 0);
    CHECK(host_same(g, "FN31"));
    CHECK_EQ(ft8_msg_grid("CQ POTA W1AW FN31", g), 0);
    CHECK(host_same(g, "FN31"));
    CHECK_EQ(ft8_msg_grid("N0CALL W1AW EM12", g), 0);
    CHECK(host_same(g, "EM12"));
    CHECK_EQ(ft8_msg_grid("N0CALL W1AW R AR09", g), 0);
    CHECK(host_same(g, "AR09"));
    /* none: reports, RR73, 73, a grid alone, not a locator */
    CHECK_EQ(ft8_msg_grid("N0CALL W1AW -07", g), -1);
    CHECK_EQ(ft8_msg_grid("N0CALL W1AW R-07", g), -1);
    CHECK_EQ(ft8_msg_grid("N0CALL W1AW RR73", g), -1);
    CHECK_EQ(ft8_msg_grid("N0CALL W1AW RRR", g), -1);
    CHECK_EQ(ft8_msg_grid("N0CALL W1AW 73", g), -1);
    CHECK_EQ(ft8_msg_grid("W1AW FN31", g), -1);
    CHECK_EQ(ft8_msg_grid("CQ W1AW SN31", g), -1);
    CHECK_EQ(ft8_msg_grid("CQ W1AW FN31AB", g), -1);
    CHECK_EQ(ft8_msg_grid("CQ W1AW fn31", g), -1);
    CHECK_EQ(ft8_msg_grid("", g), -1);
}

static void test_marks(void)
{
    int x, w;

    /* the page's waterfall: 384 pixels for 3 kHz, 0.128 a Hz */
    CHECK_EQ(ft8_hz_x(0, 384), 0);
    CHECK_EQ(ft8_hz_x(1500, 384), 192);
    CHECK_EQ(ft8_hz_x(3000, 384), 383);
    CHECK_EQ(ft8_hz_x(-20, 384), 0);
    /* 1500..1550 Hz is pixels 192..198; the edges 2 outside */
    ft8_bracket(1500, 384, 2, &x, &w);
    CHECK_EQ(x, 190);
    CHECK_EQ(w, 10);
    /* at either end: kept on, the same width */
    ft8_bracket(0, 384, 2, &x, &w);
    CHECK_EQ(x, 0);
    CHECK_EQ(w, 10);
    ft8_bracket(2990, 384, 2, &x, &w);
    CHECK_EQ(x + w, 384);
    CHECK_EQ(w, 11);                    /* 2990..3040 Hz: past the end, moved in whole */
    ft8_bracket(1500, 30, 2, &x, &w);   /* narrow: a gap of 2 inside still */
    CHECK_EQ(w, 6);
    ft8_bracket(1500, 4, 2, &x, &w);    /* narrower than a bracket: all of it */
    CHECK_EQ(x, 0);
    CHECK_EQ(w, 4);
}

static void test_labels(void)
{
    int x[6], lane[6];

    /* apart: each centred in the first row */
    {
        int cx[3] = { 100, 200, 300 }, w[3] = { 40, 40, 40 }, rank[3] = { 0, 0, 0 };

        CHECK_EQ(ft8_labels(3, cx, w, rank, 384, 2, 2, x, lane), 3);
        CHECK_EQ(x[0], 80);
        CHECK_EQ(x[1], 180);
        CHECK_EQ(x[2], 280);
        CHECK_EQ(lane[0], 0);
        CHECK_EQ(lane[1], 0);
        CHECK_EQ(lane[2], 0);
    }
    /* three on top of each other: the strongest first row, the next
     * second, the third no room; none overlaps another in its row */
    {
        int cx[3] = { 100, 110, 120 }, w[3] = { 40, 40, 40 }, rank[3] = { -10, 5, 0 };

        CHECK_EQ(ft8_labels(3, cx, w, rank, 384, 2, 2, x, lane), 2);
        CHECK_EQ(lane[1], 0);
        CHECK_EQ(lane[2], 1);
        CHECK_EQ(lane[0], -1);
    }
    /* the gap: 2 pixels between is enough, 1 is not */
    {
        int cx[2] = { 20, 62 }, w[2] = { 40, 40 }, rank[2] = { 0, 0 };

        ft8_labels(2, cx, w, rank, 384, 2, 2, x, lane);
        CHECK_EQ(lane[1], 0);           /* 0..40, 42..82 */
        cx[1] = 61;
        ft8_labels(2, cx, w, rank, 384, 2, 2, x, lane);
        CHECK_EQ(lane[1], 1);
    }
    /* at the edges: moved in */
    {
        int cx[2] = { 3, 383 }, w[2] = { 40, 30 }, rank[2] = { 0, 0 };

        CHECK_EQ(ft8_labels(2, cx, w, rank, 384, 1, 2, x, lane), 2);
        CHECK_EQ(x[0], 0);
        CHECK_EQ(x[1], 354);
    }
    /* the same rank: the earlier first (the newest, or the one picked) */
    {
        int cx[2] = { 100, 100 }, w[2] = { 40, 40 }, rank[2] = { 3, 3 };

        CHECK_EQ(ft8_labels(2, cx, w, rank, 384, 1, 2, x, lane), 1);
        CHECK_EQ(lane[0], 0);
        CHECK_EQ(lane[1], -1);
    }
    /* none */
    CHECK_EQ(ft8_labels(0, x, x, x, 384, 2, 2, x, lane), 0);
    /* a busy band: no two in a row overlap, whatever the order */
    {
        int cx[6] = { 50, 70, 60, 300, 310, 55 }, w[6] = { 50, 40, 45, 60, 30, 35 };
        int rank[6] = { 1, 6, 3, 2, 5, 4 }, ok = 1;

        CHECK_EQ(ft8_labels(6, cx, w, rank, 384, 2, 2, x, lane), 4);
        for (int i = 0; i < 6; i++)
            for (int j = 0; j < 6; j++)
                if (i != j && lane[i] >= 0 && lane[i] == lane[j] && x[i] < x[j] + w[j] + 2 &&
                    x[j] < x[i] + w[i] + 2)
                    ok = 0;
        CHECK(ok);
        CHECK_EQ(lane[1], 0);           /* the highest rank where it wanted */
        CHECK_EQ(x[1], 50);
    }
}

/* who goes first where calls collide: picked > to us > CQ > the rest,
 * the newest of each first */
static void test_label_rank(void)
{
    int x[4], lane[4];

    CHECK(ft8_label_rank(1, FT8_PLAIN, 30) > ft8_label_rank(0, FT8_ME, 0));
    CHECK(ft8_label_rank(0, FT8_ME, 30) > ft8_label_rank(0, FT8_CQ, 0));
    CHECK(ft8_label_rank(0, FT8_CQ, 30) > ft8_label_rank(0, FT8_PLAIN, 0));
    CHECK(ft8_label_rank(0, FT8_CQ, 0) > ft8_label_rank(0, FT8_CQ, 1));     /* newest wins */
    CHECK(ft8_label_rank(0, FT8_PLAIN, 0) > ft8_label_rank(0, FT8_PLAIN, 5));
    CHECK_EQ(ft8_label_rank(0, FT8_PLAIN, 5000), ft8_label_rank(0, FT8_PLAIN, 999));    /* clamped */
    CHECK_EQ(ft8_label_rank(0, FT8_PLAIN, -3), ft8_label_rank(0, FT8_PLAIN, 0));
    CHECK(ft8_label_rank(0, FT8_CQ, 5000) > ft8_label_rank(0, FT8_PLAIN, 0));

    /* four calls on one spot, one row: the picked one shows, whatever its age */
    {
        int cx[4] = { 100, 102, 104, 106 }, w[4] = { 40, 40, 40, 40 }, rank[4];

        rank[0] = ft8_label_rank(0, FT8_PLAIN, 0);
        rank[1] = ft8_label_rank(0, FT8_CQ, 1);
        rank[2] = ft8_label_rank(0, FT8_ME, 2);
        rank[3] = ft8_label_rank(1, FT8_PLAIN, 3);
        CHECK_EQ(ft8_labels(4, cx, w, rank, 384, 1, 2, x, lane), 1);
        CHECK_EQ(lane[3], 0);
        /* two rows: then the one to us; the CQ and the plain one left out */
        CHECK_EQ(ft8_labels(4, cx, w, rank, 384, 2, 2, x, lane), 2);
        CHECK_EQ(lane[3], 0);
        CHECK_EQ(lane[2], 1);
        CHECK_EQ(lane[1], -1);
        CHECK_EQ(lane[0], -1);
        /* nothing picked, nobody to us: the CQ before the newer plain one */
        rank[3] = ft8_label_rank(0, FT8_PLAIN, 3);
        rank[2] = ft8_label_rank(0, FT8_PLAIN, 2);
        CHECK_EQ(ft8_labels(4, cx, w, rank, 384, 1, 2, x, lane), 1);
        CHECK_EQ(lane[1], 0);
        /* all plain: the newest */
        rank[1] = ft8_label_rank(0, FT8_PLAIN, 1);
        CHECK_EQ(ft8_labels(4, cx, w, rank, 384, 1, 2, x, lane), 1);
        CHECK_EQ(lane[0], 0);
    }
}

/* a touch on a call: the one under it, in its row */
static void test_label_at(void)
{
    /* two rows 13 tall: A at 100..139 row 0, B at 120..149 row 1, C not shown */
    int x[3] = { 100, 120, 10 }, w[3] = { 40, 30, 40 }, lane[3] = { 0, 1, -1 };

    CHECK_EQ(ft8_label_at(3, x, w, lane, 13, 0, 110, 5), 0);
    CHECK_EQ(ft8_label_at(3, x, w, lane, 13, 0, 110, 12), 0);
    CHECK_EQ(ft8_label_at(3, x, w, lane, 13, 0, 110, 13), -1);  /* row 1, left of B */
    CHECK_EQ(ft8_label_at(3, x, w, lane, 13, 0, 130, 13), 1);
    CHECK_EQ(ft8_label_at(3, x, w, lane, 13, 0, 130, 26), -1);  /* under both rows */
    CHECK_EQ(ft8_label_at(3, x, w, lane, 13, 0, 20, 5), -1);    /* C is hidden */
    CHECK_EQ(ft8_label_at(3, x, w, lane, 13, 0, 99, 5), -1);
    CHECK_EQ(ft8_label_at(3, x, w, lane, 13, 3, 97, 5), 0);     /* a finger's slop */
    CHECK_EQ(ft8_label_at(3, x, w, lane, 13, 3, 142, 5), 0);
    CHECK_EQ(ft8_label_at(3, x, w, lane, 13, 3, 143, 5), -1);
    /* two in one row, 3 apart, slop 3 each: the nearer middle */
    {
        int x2[2] = { 0, 43 }, w2[2] = { 40, 40 }, l2[2] = { 0, 0 };

        CHECK_EQ(ft8_label_at(2, x2, w2, l2, 13, 3, 41, 5), 0);
        CHECK_EQ(ft8_label_at(2, x2, w2, l2, 13, 3, 42, 5), 1);
    }
    CHECK_EQ(ft8_label_at(0, x, w, lane, 13, 3, 110, 5), -1);
}

/* recent: the slot itself and the next two (FT8 45 s, FT4 22.5 s) */
static void test_recent(void)
{
    int32_t t = 12 * 3600000;           /* 12:00:00 */

    CHECK(!ft8_recent(43200, 0, -1, 2));                /* no time */
    CHECK(ft8_recent(43200, 0, t + 16000, 2));          /* just decoded */
    CHECK(ft8_recent(43200, 0, t + 44999, 2));
    CHECK(!ft8_recent(43200, 0, t + 45000, 2));         /* two slots on: gone */
    CHECK(ft8_recent(43200, 0, t + 29999, 1));
    CHECK(!ft8_recent(43200, 0, t + 30000, 1));
    CHECK(ft8_recent(43200, 1, t + 22499, 2));          /* FT4 */
    CHECK(!ft8_recent(43200, 1, t + 22500, 2));
    CHECK(ft8_recent(86385, 0, 20000, 2));              /* 23:59:45, now 00:00:20 */
    CHECK(!ft8_recent(86385, 0, 30000, 2));
    CHECK(!ft8_recent(43215, 0, t, 2));                 /* a slot not begun: a day old */
    CHECK(!ft8_recent(90000, 0, t, 2));                 /* not a time of day */
    CHECK(ft8_recent(43200, FT8_M_JT65, t + 179999, 2));   /* JT65: its minutes */
    CHECK(!ft8_recent(43200, FT8_M_JT65, t + 180000, 2));
}

static struct ft8_line line(const char *text, int hz, uint32_t slot_s, uint32_t dial, int ft4)
{
    struct ft8_line l = { .snr_db = -10, .hz = (uint16_t)hz, .mode = (uint8_t)(ft4 ? FT8_M_FT4 : FT8_M_FT8), .slot_s = slot_s,
                          .dial_hz = dial };
    int i = 0;

    for (; text[i] && i < FT8_TEXT - 1; i++)
        l.text[i] = text[i];
    l.text[i] = 0;
    return l;
}

/* which decodes go on the band scope, where, and in what order */
static void test_marks_rf(void)
{
    int32_t t = 12 * 3600000 + 20000;   /* 12:00:20: the 12:00:00 slot just decoded */
    struct ft8_line l[8];
    struct ft8_mark m[8];

    l[0] = line("CQ K1ABC FN42", 1200, 43200, 14074000, 0);
    l[1] = line("N0CALL W1XYZ FN31", 500, 43200, 14074000, 0);
    l[2] = line("W9AAA K1ABC -07", 1800, 43200, 14074000, 0);      /* K1ABC again, older */
    l[3] = line("K2DEF W3GHI R-12", 2500, 43200, 14074000, 0);
    l[4] = line("CQ VE3JKL FN03", 700, 43200, 7074000, 0);         /* another dial */
    l[5] = line("CQ W5MNO EM12", 900, 43200, 0, 0);                /* the dial moved */
    l[6] = line("K1ABC <...> RR73", 300, 43200, 14074000, 0);      /* no sender */
    l[7] = line("CQ W7OLD DN31", 1000, 43170, 14074000, 0);        /* 12:00:20 - 50 s: old */

    CHECK_EQ(ft8_marks(l, 8, 1, 14074000, t, "N0CALL", m, 8), 3);
    CHECK(host_same(m[0].call, "K1ABC"));
    CHECK_EQ(m[0].hz, 14074000u + 1200 + 25);         /* RF: the dial + the middle */
    CHECK_EQ(m[0].kind, FT8_CQ);
    CHECK(host_same(m[1].call, "W1XYZ"));
    CHECK_EQ(m[1].kind, FT8_ME);
    CHECK(host_same(m[2].call, "W3GHI"));
    CHECK_EQ(m[2].hz, 14076525u);
    CHECK_EQ(m[2].kind, FT8_PLAIN);
    CHECK(m[1].rank > m[0].rank);       /* to us over CQ over the rest */
    CHECK(m[0].rank > m[2].rank);

    /* only in USB, on that very dial, which must be one of TUNE's */
    CHECK_EQ(ft8_marks(l, 8, 0, 14074000, t, "N0CALL", m, 8), 0);
    CHECK_EQ(ft8_marks(l, 8, 1, 14074500, t, "N0CALL", m, 8), 0);
    CHECK_EQ(ft8_marks(l, 8, 1, 0, t, "N0CALL", m, 8), 0);
    l[0].dial_hz = l[1].dial_hz = l[2].dial_hz = l[3].dial_hz = 14075000;
    CHECK_EQ(ft8_marks(l, 4, 1, 14075000, t, "N0CALL", m, 8), 0);  /* not a dial of TUNE's */
    /* FT4 on FT4's dial, not on FT8's */
    l[0] = line("CQ K1ABC FN42", 1200, 43200, 14080000, 1);
    CHECK_EQ(ft8_marks(l, 1, 1, 14080000, t, "", m, 8), 1);
    l[0].dial_hz = 14074000;
    CHECK_EQ(ft8_marks(l, 1, 1, 14074000, t, "", m, 8), 0);
    /* no time: none; at most @max */
    l[0] = line("CQ K1ABC FN42", 1200, 43200, 14074000, 0);
    l[1] = line("CQ K2ABC FN42", 1300, 43200, 14074000, 0);
    CHECK_EQ(ft8_marks(l, 2, 1, 14074000, -1, "", m, 8), 0);
    CHECK_EQ(ft8_marks(l, 2, 1, 14074000, t, "", m, 1), 1);
    CHECK(host_same(m[0].call, "K1ABC"));
    /* ageing: gone 45 s after its slot began */
    CHECK_EQ(ft8_marks(l, 2, 1, 14074000, 12 * 3600000 + 45000, "", m, 8), 0);
}

int main(void)
{
    test_recent();
    test_marks_rf();
    test_label_at();
    test_bar();
    test_bar_ft4();
    test_dials();
    test_dials_jt65();
    test_rows();
    test_marks();
    test_labels();
    test_label_rank();
    return check_done("test_ft8_view");
}
