/* apps/kit/kit_tune.c: the digital modes' usual frequencies, where a page
 * opens, and MAIN's steps. */
#include "host.h"
#include "kit_radio.h"
#include "kit_tune.h"

static const struct kit_tune *const all[] = { &kit_tune_psk, &kit_tune_rtty, &kit_tune_olivia, &kit_tune_hell, &kit_tune_sstv };

/* where the page opens; 0 as it was */
static uint32_t opens(const struct kit_tune *t, uint32_t hz, int mode, int *m)
{
    uint32_t to = 0;

    *m = -9;
    return kit_tune_open(t, hz, mode, &to, m) ? to : 0;
}

int main(void)
{
    static const uint32_t ft[] = { 1840, 3573, 3575, 7074, 7047, 10136, 10140, 14074, 14080, 18100, 18104, 21074, 21140,
                                   24915, 24919, 28074, 28180, 50313, 50318 };
    struct kit_spin s = { 0 };
    int32_t sum;
    int m;

    for (int i = 0; i < 5; i++)
        for (int k = 0; k < all[i]->n; k++) {
            const struct kit_spot *p = &all[i]->spots[k];

            CHECK(kit_tune_band(p->hz) != 0);
            CHECK(kit_tune_band(p->hz + p->up * 1000u) == kit_tune_band(p->hz));
            CHECK(all[i]->modes >> p->mode & 1);
            for (int f = 0; f < (int)(sizeof ft / sizeof ft[0]); f++)
                CHECK(p->hz != ft[f] * 1000);                   /* never FT8's or FT4's own */
            /* going there, the page then leaves it alone */
            CHECK_EQ(opens(all[i], p->hz, p->mode, &m), 0);
        }
    /* from elsewhere on the band: the band's first */
    CHECK_EQ(opens(&kit_tune_psk, 14250000, KIT_USB, &m), 14070000);
    CHECK_EQ(m, KIT_USB);
    CHECK_EQ(opens(&kit_tune_psk, 7200000, KIT_LSB, &m), 7070000);
    CHECK_EQ(m, KIT_USB);
    CHECK_EQ(opens(&kit_tune_sstv, 7074000, KIT_USB, &m), 7171000);
    CHECK_EQ(m, KIT_LSB);
    /* near it: the frequency kept, the mode only if the page can not use it */
    CHECK_EQ(opens(&kit_tune_psk, 14071200, KIT_USB, &m), 0);
    CHECK_EQ(opens(&kit_tune_psk, 14071200, KIT_CW, &m), 14071200);
    CHECK_EQ(m, KIT_USB);
    CHECK_EQ(opens(&kit_tune_psk, 7041000, KIT_USB, &m), 0);    /* Region 1's */
    /* another band, or none: never moved */
    CHECK_EQ(opens(&kit_tune_sstv, 10120000, KIT_USB, &m), 0);
    CHECK_EQ(opens(&kit_tune_psk, 145000000, KIT_FM, &m), 0);
    CHECK_EQ(opens(&kit_tune_psk, 9700000, KIT_AM, &m), 0);
    CHECK_EQ(opens(&kit_tune_knob, 14250000, KIT_USB, &m), 0);
    /* RTTY on RTTY: a contest's frequency kept */
    CHECK_EQ(opens(&kit_tune_rtty, 14112000, KIT_RTTY, &m), 0);
    CHECK_EQ(opens(&kit_tune_rtty, 14112000, KIT_USB, &m), 14083000);

    /* MAIN: slowly a step a step, faster longer, back to slow at once */
    sum = 0;
    for (int i = 0; i < 10; i++)
        sum += kit_tune_turn(&s, 1, 1000 + i * 100, 10);        /* 10 a second */
    CHECK_EQ(sum, 100);
    sum = 0;
    for (int i = 0; i < 50; i++)
        sum += kit_tune_turn(&s, 4, 3000 + i * 20, 10);         /* 200 a second */
    CHECK(sum > 20000 && sum <= 40000);
    CHECK_EQ(kit_tune_turn(&s, -1, 4000, 10), -10);             /* the other way: fine */
    CHECK_EQ(kit_tune_turn(&s, -1, 9000, 10), -10);
    CHECK_EQ(kit_tune_turn(&s, 0, 9001, 10), 0);
    CHECK_EQ(kit_tune_turn(&s, -1, 9000, 10), -10);             /* no time between: no fault */
    return check_done("test_kit_tune");
}
