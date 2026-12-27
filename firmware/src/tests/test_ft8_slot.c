/* ft8_slot.c: UTC from the GPS, joining a slot, the decodes kept */
#include "host.h"
#include "../app/ft8_slot.c"

/* Fix 2026-12-23: on a busy band the one-round / all-rounds choice must
 * settle, not flip every slot. Costs as measured on the radio (20 m):
 * all rounds 21.5 s, one round 2.0 s. @full and @fast give the cost; the
 * number of all-rounds decodes in @slots slots is returned. */
static int full_decodes(uint32_t full, uint32_t fast, int slots)
{
    struct ft8_pace p;
    int n = 0;

    ft8_pace_reset(&p);
    for (int i = 0; i < slots; i++) {
        int f = ft8_pace_fast(&p, FT8_SLOT_MS);

        n += !f;
        ft8_pace_took(&p, f, f ? fast : full);
    }
    return n;
}

static void pace(void)
{
    struct ft8_pace p;

    CHECK_EQ(full_decodes(21500, 2000, 16), 1);     /* busy: one try, then one round */
    CHECK_EQ(full_decodes(12200, 1300, 16), 1);     /* over two thirds: the same */
    CHECK_EQ(full_decodes(7000, 900, 16), 16);      /* a quiet band: all rounds always */
    CHECK_EQ(full_decodes(4000, 500, 8), 8);
    /* FT4's 7.5 s cycle: two thirds is 5 s */
    ft8_pace_reset(&p);
    ft8_pace_took(&p, 0, 5200);
    CHECK_EQ(ft8_pace_fast(&p, FT4_SLOT_MS), 1);
    ft8_pace_took(&p, 0, 4900);
    CHECK_EQ(ft8_pace_fast(&p, FT4_SLOT_MS), 0);
    /* the band quietens: one round 2.0 s, then 0.9 s, so all rounds are
     * expected at 21.5 x 0.9 / 2.0 = 9.7 s: tried again */
    ft8_pace_reset(&p);
    CHECK_EQ(ft8_pace_fast(&p, FT8_SLOT_MS), 0);
    ft8_pace_took(&p, 0, 21500);
    CHECK_EQ(ft8_pace_fast(&p, FT8_SLOT_MS), 1);
    ft8_pace_took(&p, 1, 2000);
    CHECK_EQ(ft8_pace_fast(&p, FT8_SLOT_MS), 1);
    ft8_pace_took(&p, 1, 1500);
    CHECK_EQ(ft8_pace_fast(&p, FT8_SLOT_MS), 1);     /* 16.1 s expected */
    ft8_pace_took(&p, 1, 900);
    CHECK_EQ(ft8_pace_fast(&p, FT8_SLOT_MS), 0);
    /* and busier again: a slow all-rounds decode goes back to one round */
    ft8_pace_took(&p, 0, 18000);
    CHECK_EQ(ft8_pace_fast(&p, FT8_SLOT_MS), 1);
    /* a contact's forced one-round decodes before any all-rounds one */
    ft8_pace_reset(&p);
    ft8_pace_took(&p, 1, 2000);
    CHECK_EQ(ft8_pace_fast(&p, FT8_SLOT_MS), 0);
}

/* An hour of CQ, every other slot ours, @lost_ms of receive audio gone in
 * each transmission: how late into our slot the decode of the one before is
 * ready, at worst (ft8_rx.c's loop: 13.2 s heard, 1.9 s decoding, a look
 * every 20 ms). @by_clock 0: our slot's end counted in samples, as before. */
static int worst_late(int slot_ms, int heard_ms, int decode_ms, int lost_ms, int by_clock)
{
    uint32_t start = 86400000u - (uint32_t)slot_ms * 40u;       /* over midnight */
    int64_t t = 0, slot_at = 0;         /* ms since then; our count's idea of where the slot starts */
    int worst = 0;

    for (int i = 0; i < 3600000 / slot_ms / 2; i++) {
        uint32_t mine = (start + (uint32_t)(2 * i) * (uint32_t)slot_ms) % 86400000u;
        int late;

        /* ours, from slot_at: its end */
        if (by_clock) {
            int32_t over;

            while ((over = ft8_slot_over((int32_t)((start + (uint64_t)t) % 86400000u), mine, slot_ms)) < 0)
                t += 20;
            slot_at = t - over;
        } else {
            slot_at += slot_ms + lost_ms;
            t = slot_at;
        }
        /* theirs: heard and decoded, then ours again */
        t = slot_at + heard_ms + decode_ms;
        slot_at += slot_ms;
        late = (int)(t - (int64_t)(2 * i + 2) * slot_ms);
        if (late > worst)
            worst = late;
    }
    return worst;
}

static void our_slots(void)
{
    /* over by the clock */
    CHECK_EQ(ft8_slot_over(15000, 0, FT8_SLOT_MS), 0);
    CHECK_EQ(ft8_slot_over(14999, 0, FT8_SLOT_MS), -1);
    CHECK_EQ(ft8_slot_over(0, 0, FT8_SLOT_MS), -1);
    CHECK_EQ(ft8_slot_over(15340, 0, FT8_SLOT_MS), 340);
    CHECK_EQ(ft8_slot_over(7500, 0, FT4_SLOT_MS), 0);
    CHECK_EQ(ft8_slot_over(60020, 0, JT65_SLOT_MS), 20);
    CHECK_EQ(ft8_slot_over(86399999, 86385000u, FT8_SLOT_MS), -1);
    CHECK_EQ(ft8_slot_over(0, 86385000u, FT8_SLOT_MS), 0);      /* midnight */
    CHECK_EQ(ft8_slot_over(20, 86385000u, FT8_SLOT_MS), 20);
    CHECK_EQ(ft8_slot_over(29900, 30000, FT8_SLOT_MS), -1);     /* the clock put back a little */
    CHECK_EQ(ft8_slot_over(-1, 0, FT8_SLOT_MS), -1);
    CHECK_EQ(ft8_slot_over(100, 0, 0), -1);
    /* no audio lost: either way in time. 150 ms a transmission, as on the
       radio: by samples past the 2 s to key in, by the clock never */
    CHECK(worst_late(FT8_SLOT_MS, 13200, 1880, 0, 0) <= 100);
    CHECK(worst_late(FT8_SLOT_MS, 13200, 1880, 150, 0) > 2000);
    CHECK(worst_late(FT8_SLOT_MS, 13200, 1880, 150, 1) <= 100);
    CHECK(worst_late(FT4_SLOT_MS, 5800, 900, 150, 1) <= 100);
    CHECK(worst_late(JT65_SLOT_MS, 52000, 5000, 150, 1) <= 100);
}

int main(void)
{
    pace();
    our_slots();
    struct ft8_lines l = { 0 };
    struct ft8_line x = { .text = "CQ NF3R FN20", .snr_db = -7, .hz = 541 }, y;

    /* the RMC's time plus how long ago it came */
    CHECK_EQ(ft8_utc_ms(20, 19, 0, 5000, 5250), ((20 * 60 + 19) * 60) * 1000 + 250);
    CHECK_EQ(ft8_utc_ms(0, 0, 0, 100, 100), 0);
    CHECK_EQ(ft8_utc_ms(23, 59, 59, 0, 1500), 500);              /* past midnight */
    CHECK_EQ(ft8_utc_ms(12, 0, 0, 0, 3001), -1);                 /* too old */
    CHECK_EQ(ft8_utc_ms(12, 0, 0, 0xFFFFFF00u, 0x100), 12 * 3600000 + 0x200);   /* ticks wrapped */
    CHECK_EQ(ft8_utc_ms(24, 0, 0, 0, 0), -1);
    CHECK_EQ(ft8_utc_ms(-1, 0, 0, 0, 0), -1);

    /* a slot is joined in its first second, else waited for */
    CHECK_EQ(ft8_slot_late(-1), -1);
    CHECK_EQ(ft8_slot_late(0), 0);
    CHECK_EQ(ft8_slot_late(15000 * 7 + 40), 40);
    CHECK_EQ(ft8_slot_late(15000 * 7 + 1000), 1000);
    CHECK_EQ(ft8_slot_late(15000 * 7 + 1001), -1);
    CHECK_EQ(ft8_slot_late(15000 * 7 + 14999), -1);
    CHECK_EQ(ft8_slot_late(86400000 - 1), -1);

    /* FT4's 7.5 s cycles: joined in the first second of each, including
     * the ones on a half second; FT8's own slots are FT4 cycles too */
    CHECK_EQ(ft8_slot_late_in(7500, FT4_SLOT_MS), 0);
    CHECK_EQ(ft8_slot_late_in(7500 + 400, FT4_SLOT_MS), 400);
    CHECK_EQ(ft8_slot_late_in(15000 * 7 + 7500 + 1000, FT4_SLOT_MS), 1000);
    CHECK_EQ(ft8_slot_late_in(15000 * 7 + 7500 + 1001, FT4_SLOT_MS), -1);
    CHECK_EQ(ft8_slot_late_in(7499, FT4_SLOT_MS), -1);
    CHECK_EQ(ft8_slot_late_in(7500 + 400, FT8_SLOT_MS), -1);   /* not an FT8 slot */

    /* each of the page's modes its period; JT65's the UTC minute, joined
     * in its first second only (an FT8 slot inside it is not one) */
    CHECK_EQ(ft8_mode_slot_ms(FT8_M_FT8), FT8_SLOT_MS);
    CHECK_EQ(ft8_mode_slot_ms(FT8_M_FT4), FT4_SLOT_MS);
    CHECK_EQ(ft8_mode_slot_ms(FT8_M_JT65), 60000);
    CHECK_EQ(ft8_mode_slot_ms(FT8_MODES), FT8_SLOT_MS);
    CHECK_EQ(ft8_mode_slot_ms(-1), FT8_SLOT_MS);
    CHECK_EQ(ft8_slot_late_in(60000 * 7 + 900, JT65_SLOT_MS), 900);
    CHECK_EQ(ft8_slot_late_in(60000 * 7 + 15000, JT65_SLOT_MS), -1);
    CHECK_EQ(ft8_slot_next(86340000, JT65_SLOT_MS), 0u);       /* 23:59 to 00:00 */
    CHECK_EQ(JT65_SLOT_OF(86399u), 1439u);
    CHECK_EQ(JT65_SLOT_OF(120u), 2u);
    CHECK_EQ(ft8_slot_late_in(-1, FT4_SLOT_MS), -1);
    CHECK_EQ(ft8_slot_late_in(0, 0), -1);                       /* no such slot */
    for (int32_t t = 0; t < 120000; t += 250)                   /* the same as FT8's at 15 s */
        CHECK_EQ(ft8_slot_late_in(t, FT8_SLOT_MS), ft8_slot_late(t));
    {
        int starts = 0;

        for (int32_t t = 0; t < 60000; t += 100)                /* eight cycles a minute */
            starts += ft8_slot_late_in(t, FT4_SLOT_MS) == 0;
        CHECK_EQ(starts, 8);
    }
    /* the next slot's start, across midnight */
    CHECK_EQ(ft8_slot_next(0, FT4_SLOT_MS), 7500u);
    CHECK_EQ(ft8_slot_next(7500, FT4_SLOT_MS), 15000u);
    CHECK_EQ(ft8_slot_next(86400000 - 7500, FT4_SLOT_MS), 0u);
    CHECK_EQ(ft8_slot_next(86400000 - 15000, FT8_SLOT_MS), 0u);
    CHECK_EQ(86400000 % FT4_SLOT_MS, 0);

    /* its first sample, back from the newest */
    CHECK_EQ(ft8_slot_first(100000, 250, 16000), 96000u);
    CHECK_EQ(ft8_slot_first(100000, 0, 16000), 100000u);
    CHECK_EQ(ft8_slot_first(1000, 250, 16000), (uint32_t)(1000 - 4000));    /* the count wraps: the ring index still right */

    /* the decodes: in order, the oldest gone after FT8_LINES */
    CHECK_EQ(ft8_lines_get(&l, 0, &y), -1);
    for (int i = 0; i < FT8_LINES + 5; i++) {
        x.slot_s = (uint32_t)i;
        x.dial_hz = 7074000u + (uint32_t)i;
        x.mode = (uint8_t)(i & 1 ? FT8_M_FT4 : FT8_M_FT8);
        ft8_lines_put(&l, &x);
    }
    CHECK_EQ(l.seq, (uint32_t)FT8_LINES + 5);
    CHECK_EQ(ft8_lines_get(&l, 4, &y), -1);
    CHECK_EQ(ft8_lines_get(&l, 5, &y), 0);
    CHECK_EQ(y.slot_s, 5u);
    CHECK_EQ(ft8_lines_get(&l, FT8_LINES + 4, &y), 0);
    CHECK_EQ(y.slot_s, (uint32_t)FT8_LINES + 4);
    CHECK(host_same(y.text, "CQ NF3R FN20"));
    CHECK_EQ(y.dial_hz, 7074000u + FT8_LINES + 4);      /* the dial and the mode kept with it */
    CHECK_EQ(y.mode, (FT8_LINES + 4) & 1 ? FT8_M_FT4 : FT8_M_FT8);
    CHECK_EQ(ft8_lines_get(&l, FT8_LINES + 5, &y), -1);

    /* who sent it */
    {
        char c[12];

        CHECK_EQ(ft8_sender("CQ NF3R FN20", c, sizeof c), 0);
        CHECK(host_same(c, "NF3R"));
        CHECK_EQ(ft8_sender("CQ DX K1ABC FN42", c, sizeof c), 0);
        CHECK(host_same(c, "K1ABC"));
        CHECK_EQ(ft8_sender("CQ POTA W1XYZ FN31", c, sizeof c), 0);
        CHECK(host_same(c, "W1XYZ"));
        CHECK_EQ(ft8_sender("XV9T W4PKU FM18", c, sizeof c), 0);
        CHECK(host_same(c, "W4PKU"));
        CHECK_EQ(ft8_sender("KE2GVJ VE9TG RR73", c, sizeof c), 0);
        CHECK(host_same(c, "VE9TG"));
        CHECK_EQ(ft8_sender("ND3Z N2XSG -02", c, sizeof c), 0);
        CHECK(host_same(c, "N2XSG"));
        CHECK_EQ(ft8_sender("K1ABC VE3/W1XYZ R-10", c, sizeof c), 0);
        CHECK(host_same(c, "VE3/W1XYZ"));
        CHECK_EQ(ft8_sender("K1ABC <...> RR73", c, sizeof c), -1);  /* hashed */
        CHECK_EQ(ft8_sender("TNX BOB 73 GL", c, sizeof c), -1);      /* free text */
        CHECK_EQ(ft8_sender("", c, sizeof c), -1);
        CHECK_EQ(ft8_sender("CQ", c, sizeof c), -1);
        CHECK_EQ(ft8_sender("K1ABC W1XYZ RR73", c, 4), -1);         /* no room */
        /* the slots' turns */
        CHECK_EQ(FT8_PARITY(0u), 0u);
        CHECK_EQ(FT8_PARITY(15u), 1u);
        CHECK_EQ(FT8_PARITY(20 * 3600u + 40 * 60u + 30u), 0u);
        CHECK_EQ(FT8_PARITY(20 * 3600u + 40 * 60u + 45u), 1u);
    }

    return check_done("test_ft8_slot");
}
