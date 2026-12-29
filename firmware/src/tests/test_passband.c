/* passband.c: SSB RX HPF / LPF on the 20 word and their steps; PBT; the shape word */
#include "host.h"
#include "../drivers/passband.c"

#define USB_FIL1 0x20828078u            /* radio.c: 0 .. 3000 Hz */
#define USB_FIL2 0x2082986Cu            /* 300 .. 2700 */
#define LSB_FIL3 0x20C2B060u            /* 600 .. 2400, LSB's flag bits */

static void edges(uint32_t w, int lo, int hi)
{
    int l = -1, h = -1;

    CHECK(passband_edges(w, &l, &h));
    CHECK_EQ(l, lo);
    CHECK_EQ(h, hi);
}

static void words(void)
{
    int l, h;

    edges(USB_FIL1, 0, 3000);
    edges(USB_FIL2, 300, 2700);
    edges(LSB_FIL3, 600, 2400);
    edges(0x200118B4u, -4500, 4500);    /* AM FIL1 */
    edges(0x2103C20Au, 601 - 250, 601 + 250);   /* CW FIL2: 601 Hz, 500 wide */
    CHECK(!passband_edges(0x22000013u, &l, &h));

    /* both OFF: as it was */
    CHECK_EQ(passband_word(USB_FIL2, 0, 0), USB_FIL2);
    CHECK_EQ(passband_word(USB_FIL1, 0, 0), USB_FIL1);
    /* other words untouched */
    CHECK_EQ(passband_word(0x2103C20Au, 500, 1000), 0x2103C20Au);
    CHECK_EQ(passband_word(0x22000013u, 500, 1000), 0x22000013u);
    /* narrower than the filter: taken */
    edges(passband_word(USB_FIL1, 300, 2400), 300, 2400);
    edges(passband_word(USB_FIL1, 100, 0), 100, 3000);
    edges(passband_word(USB_FIL1, 0, 1800), 0, 1800);
    edges(passband_word(USB_FIL1, 2000, 0), 2000, 3000);
    /* wider than the filter: its own edges */
    edges(passband_word(USB_FIL2, 100, 0), 300, 2700);
    edges(passband_word(LSB_FIL3, 200, 2400), 600, 2400);
    /* the flag bits (LSB's 0xC0) kept */
    CHECK_EQ(passband_word(LSB_FIL3, 1000, 2000) & 0xFFFC0000u, LSB_FIL3 & 0xFFFC0000u);
    edges(passband_word(LSB_FIL3, 1000, 2000), 1000, 2000);
    /* LPF under the filter's low edge: still PASSBAND_MIN_W wide */
    edges(passband_word(LSB_FIL3, 0, 500), 600, 700);
    for (int hp = 0; hp <= PASSBAND_HPF_MAX; hp += 100)
        for (int lp = 0; lp <= PASSBAND_LPF_MAX; lp += 100) {
            if (lp && lp < PASSBAND_LPF_MIN)
                continue;
            CHECK(passband_edges(passband_word(USB_FIL2, hp, lp), &l, &h));
            CHECK(h - l >= PASSBAND_MIN_W);
            CHECK(l >= 300 && h <= 2700 + PASSBAND_MIN_W);
        }
}

static void steps(void)
{
    /* HPF: OFF, 100 .. 2000 */
    CHECK_EQ(passband_hpf_step(0, 0, 1), 100);
    CHECK_EQ(passband_hpf_step(100, 0, -1), 0);
    CHECK_EQ(passband_hpf_step(0, 0, -1), 0);
    CHECK_EQ(passband_hpf_step(2000, 0, 1), 2000);
    CHECK_EQ(passband_hpf_step(1900, 0, 1), 2000);
    CHECK_EQ(passband_hpf_step(150, 0, 1), 100);    /* not valid: from OFF */
    /* under the LPF */
    CHECK_EQ(passband_hpf_step(700, 800, 1), 700);
    CHECK_EQ(passband_hpf_step(600, 800, 1), 700);
    /* LPF: 500 .. 2400, OFF above */
    CHECK_EQ(passband_lpf_step(0, 0, -1), 2400);
    CHECK_EQ(passband_lpf_step(2400, 0, 1), 0);
    CHECK_EQ(passband_lpf_step(0, 0, 1), 0);
    CHECK_EQ(passband_lpf_step(500, 0, -1), 500);
    CHECK_EQ(passband_lpf_step(600, 0, -1), 500);
    CHECK_EQ(passband_lpf_step(123, 0, -1), 2400);  /* not valid: from OFF */
    /* over the HPF */
    CHECK_EQ(passband_lpf_step(1000, 900, -1), 1000);
    CHECK_EQ(passband_lpf_step(1100, 900, -1), 1000);
    CHECK_EQ(passband_lpf_step(1000, 2000, -1), 2100);
    /* the settings' bytes */
    CHECK_EQ(passband_hpf_hz(0), 0);
    CHECK_EQ(passband_hpf_hz(3), 300);
    CHECK_EQ(passband_hpf_hz(20), 2000);
    CHECK_EQ(passband_hpf_hz(21), 0);
    CHECK_EQ(passband_lpf_hz(0), 0);
    CHECK_EQ(passband_lpf_hz(4), 0);
    CHECK_EQ(passband_lpf_hz(5), 500);
    CHECK_EQ(passband_lpf_hz(24), 2400);
    CHECK_EQ(passband_lpf_hz(25), 0);
    CHECK_EQ(passband_lpf_hz(255), 0);
}

/* the edges as radio frequencies, Hz from the display (the scope's lane) */
static void rf(uint32_t w, int lower, int bfo, int lo, int hi)
{
    int a, b, l = -1, h = -1;

    CHECK(passband_edges(w, &a, &b));
    passband_rf(a, b, lower, bfo, &l, &h);
    CHECK_EQ(l, lo);
    CHECK_EQ(h, hi);
}

static void radio_side(void)
{
    rf(USB_FIL2, 0, 0, 300, 2700);                      /* USB: above */
    rf(0x20C2986Cu, 1, 0, -2700, -300);                 /* LSB FIL2: below */
    rf(0x200118B4u, 0, 0, -4500, 4500);                 /* AM: either side */
    rf(0x2103C20Au, 0, 600, 1 - 250, 1 + 250);          /* CW FIL2: on the display */
    rf(0x2042983Cu, 0, 600, -300, 900);                 /* CW FIL1: 300 .. 1500 Hz audio */
    /* RTTY FIL1, 1000 .. 3400 Hz, mark 2125 on the display: the lane
     * from 1275 below it to 1125 above, the space (170 below) inside */
    rf(0x2042D088u, 1, 2125, -1275, 1125);
}

/* PBT: the passband moved, its width kept */
static void shift(void)
{
    int l, h, k, s;

    CHECK_EQ(passband_shift_word(USB_FIL2, 0), USB_FIL2);
    edges(passband_shift_word(USB_FIL2, 100), 400, 2800);
    edges(passband_shift_word(USB_FIL2, -250), 50, 2450);
    edges(passband_shift_word(LSB_FIL3, 1200), 1800, 3600);
    CHECK_EQ(passband_shift_word(LSB_FIL3, 50) & 0xFFFC0000u, LSB_FIL3 & 0xFFFC0000u);  /* flags kept */
    /* the low edge not under 0 Hz: cut short there */
    edges(passband_shift_word(USB_FIL2, -1200), 0, 2400);
    edges(passband_shift_word(USB_FIL1, -50), 0, 3000);
    /* nor the high one over 6375 Hz */
    edges(passband_shift_word(0x2042D088u, 1200), 1000 + 1200, 3400 + 1200);  /* RTTY FIL1 */
    edges(passband_shift_word(0x2082F8FFu, 100), 1500, 6375);  /* at the top already */
    /* CW's narrow filters: the centre moves, in its 0.625 Hz units */
    edges(passband_shift_word(0x2103C20Au, 100), 701 - 250, 701 + 250);
    edges(passband_shift_word(0x2103C205u, -300), 301 - 125, 301 + 125);
    edges(passband_shift_word(0x2103C20Au, -1200), 0, 500);    /* stopped at 0 Hz */
    edges(passband_shift_word(0x210DD20Au, 1200), 2559 - 250, 2559 + 250); /* at the 12 bits' top */
    /* FM's (no centre) and other words: as they are */
    CHECK_EQ(passband_shift_word(0x21000027u, 500), 0x21000027u);
    CHECK_EQ(passband_shift_word(0x22000013u, 500), 0x22000013u);
    /* any shift, any stock filter: the width kept unless cut short at an end */
    {
        static const uint32_t fil[] = { USB_FIL1, USB_FIL2, LSB_FIL3, 0x2042983Cu, 0x2103C20Au,
                                        0x2103C205u, 0x2042D088u, 0x210DD20Au };
        for (k = 0; k < (int)(sizeof fil / sizeof fil[0]); k++)
            for (s = -PASSBAND_SHIFT_MAX; s <= PASSBAND_SHIFT_MAX; s += PASSBAND_SHIFT_STEP) {
                int a, b;

                CHECK(passband_edges(fil[k], &a, &b));
                CHECK(passband_edges(passband_shift_word(fil[k], s), &l, &h));
                CHECK(h - l == b - a);
                CHECK(l >= 0 || l == a);
                CHECK(s < 0 ? l <= a : l >= a);
                CHECK(l - a == s || l == 0 || h == 6375 ||
                      ((passband_shift_word(fil[k], s) >> 8) & 0xFFF) == 0xFFF);
            }
    }
    /* the dial's steps */
    CHECK_EQ(passband_shift_step(0, 1), 50);
    CHECK_EQ(passband_shift_step(0, -1), -50);
    CHECK_EQ(passband_shift_step(1150, 3), 1200);
    CHECK_EQ(passband_shift_step(-1200, -1), -1200);
    CHECK_EQ(passband_shift_step(-1200, 2), -1100);
    CHECK_EQ(passband_shift_step(75, 1), 50);           /* not valid: from 0 */
    CHECK_EQ(passband_shift_step(5000, -1), -50);
    CHECK(passband_shift_ok(0) && passband_shift_ok(1200) && passband_shift_ok(-1200));
    CHECK(!passband_shift_ok(1250) && !passband_shift_ok(-1250) && !passband_shift_ok(75));
    /* the shape word: SOFT, else SHARP */
    CHECK_EQ(passband_shape_word(PASSBAND_SOFT), 0x70000001u);
    CHECK_EQ(passband_shape_word(PASSBAND_SHARP), 0x70000000u);
    CHECK_EQ(passband_shape_word(7), 0x70000000u);
}

/* TBW: the 22 word's low byte; the edges as the SHARC reads them */
static void tbw(void)
{
    int lo, hi;

    /* stock's three bytes [VM] */
    CHECK_EQ(passband_tbw_word(0x22000013u, PASSBAND_TBW_WIDE), 0x22000013u);
    CHECK_EQ(passband_tbw_word(0x22000013u, PASSBAND_TBW_MID), 0x22000019u);
    CHECK_EQ(passband_tbw_word(0x22010113u, PASSBAND_TBW_NAR), 0x2201011Cu);
    CHECK_EQ(passband_tbw_word(0x22010113u, 7), 0x22010119u);      /* not valid: MID */
    CHECK_EQ(passband_tbw_word(0x22010113u, -1), 0x22010119u);
    passband_tbw_edges(0x22000013u, &lo, &hi);
    CHECK_EQ(lo, 100);
    CHECK_EQ(hi, 2900);
    passband_tbw_edges(0x22000019u, &lo, &hi);
    CHECK_EQ(lo, 300);
    CHECK_EQ(hi, 2700);
    passband_tbw_edges(0x2200001Cu, &lo, &hi);
    CHECK_EQ(lo, 500);
    CHECK_EQ(hi, 2500);
    /* wide SSB (#165) */
    CHECK_EQ(passband_tbw_word(0x22010113u, PASSBAND_TBW_4K), 0x22010120u);
    CHECK_EQ(passband_tbw_word(0x22010113u, PASSBAND_TBW_5K), 0x22010121u);
    CHECK_EQ(passband_tbw_word(0x22010113u, PASSBAND_TBW_5K + 1), 0x22010119u);
    for (int t = -1; t < 7; t++)
        CHECK_EQ(passband_tbw_wide_hz(t), t == PASSBAND_TBW_4K ? 4000 : t == PASSBAND_TBW_5K ? 5000 : 0);
    passband_tbw_edges(0x22000020u, &lo, &hi);
    CHECK_EQ(lo, 100);
    CHECK_EQ(hi, 4000);
    passband_tbw_edges(0x22000021u, &lo, &hi);
    CHECK_EQ(lo, 100);
    CHECK_EQ(hi, 5000);
    passband_tbw_edges(0x22000022u, &lo, &hi);  /* no such one: MID */
    CHECK_EQ(hi, 2700);
    passband_tbw_edges(0x22000000u, &lo, &hi);  /* no bit 4: MID */
    CHECK_EQ(lo, 300);
    CHECK_EQ(hi, 2700);
}

int main(void)
{
    words();
    radio_side();
    steps();
    tbw();
    shift();
    return check_done("test_passband");
}
