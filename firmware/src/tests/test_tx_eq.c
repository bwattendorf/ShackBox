/* TX EQ's settings, profiles and words (drivers/tx_eq.c), built as after the
 * bench (TX_EQ_BENCHED 1, as it ships since 2026-12-30). */
#include <stdio.h>
#include <string.h>
#include "host.h"
#include "settings.h"

#define TX_EQ_BENCHED 1
#include "../drivers/tx_eq.c"

int main(void)
{
    /* CESSB: a lock of its own, not the equaliser's */
    CHECK_EQ(TX_CESSB_BENCHED, 1);              /* open since its bench, 2026-12-30 */
    CHECK_EQ(tx_cessb_bit(1), 0x200);
    CHECK_EQ(tx_cessb_bit(0), 0);

    struct settings s;
    struct tx_eq e, u;
    uint32_t w[TX_EQ_WORDS];

    /* an older file: off, flat, the DSP's own frequencies and Q */
    memset(&s, 0, sizeof s);
    tx_eq_get(&s, &e);
    CHECK(!e.on && e.prof == TX_EQ_USER && tx_eq_flat(&e));
    CHECK(e.b[0].hz == 80 && e.b[9].hz == 4700 && e.b[4].q == 28);
    CHECK_EQ(tx_eq_words(&e, w), 1);
    CHECK_EQ(w[0], 0x5E000000);
    /* damaged: off, within the DSP's ranges */
    memset(&s, 0xFF, sizeof s);
    tx_eq_get(&s, &e);
    CHECK(!e.on && e.prof == TX_EQ_USER && e.b[3].hz == 500 && e.b[3].q == 28);
    memset(&s, 0x7F, sizeof s);
    tx_eq_get(&s, &e);
    CHECK(!e.on && tx_eq_flat(&e) && e.b[3].hz == 500 && e.b[3].q == 0x7F);
    /* N6MUD's, and its words as dsp/txeq.h has them */
    memset(&s, 0, sizeof s);
    tx_eq_get(&s, &e);
    e.on = 1;
    tx_eq_profile(&e, &s, TX_EQ_N6MUD);
    CHECK_EQ(tx_eq_words(&e, w), TX_EQ_WORDS);
    CHECK_EQ(w[0], 0x5E000001);
    CHECK_EQ(w[1 + 3 * 3], 0x5E0103E6);         /* 160 Hz -13 dB Q 2 */
    CHECK_EQ(w[2 + 3 * 3], 0x5E2300A0);
    CHECK_EQ(w[3 + 3 * 3], 0x5E330028);
    CHECK_EQ(w[2 + 3 * 9], 0x5E291770);         /* 6000 Hz */
    tx_eq_put(&s, &e);
    CHECK(s.tx_eq_on == 1 && s.tx_eq_prof == TX_EQ_N6MUD && s.tx_eq_hz[1] == 0 && s.tx_eq_gain[1] == 0);
    /* a step from it: a copy in USER, which was flat; the profile unharmed */
    CHECK_EQ(tx_eq_step(&e, &s, 6, TX_EQ_F_GAIN, 1), 1);
    CHECK(e.prof == TX_EQ_USER && e.b[6].gain == 13 && e.b[3].gain == -26 && e.on);
    tx_eq_put(&s, &e);
    tx_eq_get(&s, &u);
    CHECK(!memcmp(&u, &e, sizeof u));
    /* USER holds something now: a step from N6MUD leaves both alone */
    tx_eq_profile(&e, &s, TX_EQ_N6MUD);
    CHECK_EQ(tx_eq_step(&e, &s, 6, TX_EQ_F_GAIN, 1), -1);
    CHECK(e.prof == TX_EQ_N6MUD && e.b[6].gain == 12);
    /* every value walks its whole range, both ways, and stops */
    for (int f = 0; f < 3; f++) {
        int n = 0, m = 0, lo, hi;

        memset(&s, 0, sizeof s);
        tx_eq_get(&s, &e);
        while (tx_eq_step(&e, &s, 0, f, 1) == 1)
            CHECK(++n < 400);
        hi = f == 0 ? e.b[0].gain : f == 1 ? e.b[0].hz : e.b[0].q;
        n = 0;
        while (tx_eq_step(&e, &s, 0, f, -1) == 1)
            CHECK(++n < 400);
        lo = f == 0 ? e.b[0].gain : f == 1 ? e.b[0].hz : e.b[0].q;
        while (tx_eq_step(&e, &s, 0, f, 1) == 1)
            m++;
        CHECK_EQ(m, n);                         /* the same stops up and down */
        CHECK_EQ(hi, f == 0 ? 36 : f == 1 ? 6000 : 200);
        CHECK_EQ(lo, f == 0 ? -36 : f == 1 ? 40 : 1);
    }
    CHECK_EQ(tx_eq_step(&e, &s, 10, 0, 1), 0);
    CHECK_EQ(tx_eq_step(&e, &s, -1, 0, 1), 0);
    CHECK_EQ(tx_eq_step(&e, &s, 0, 3, 1), 0);
    /* what the key-ups send */
    e.on = 1;
    tx_eq_use(&e);
    CHECK(tx_eq_n == TX_EQ_WORDS && tx_eq_word[0] == 0x5E000001);
    e.on = 0;
    tx_eq_use(&e);
    CHECK(tx_eq_n == 1 && tx_eq_word[0] == 0x5E000000);
    return check_done("test_tx_eq");
}
