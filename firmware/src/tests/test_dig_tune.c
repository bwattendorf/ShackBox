/* dig_tune.c: bins and Hz, a touch snapped, AUTO's pitch, RTTY's tones */
#include "host.h"
#include "../app/dig_tune.c"

#define BINS 192

static int16_t db[BINS];

static void flat(int level)
{
    for (int k = 0; k < BINS; k++)
        db[k] = (int16_t)(level + (k * 7 % 5) * 10);   /* a little rough: 0..4 dB */
}

int main(void)
{
    struct dig_auto a = { 0, 0 };
    int got = -1, rows;

    /* bins of 15.625 Hz */
    CHECK_EQ(DIG_BIN_HZ(48), 750);
    CHECK_EQ(DIG_HZ_BIN(700), 45);
    CHECK_EQ(DIG_HZ_BIN(2125), 136);
    CHECK_EQ(DIG_BIN_HZ(DIG_HZ_BIN(600)), 593);

    /* the floor and the peak */
    flat(300);
    CHECK(dig_floor10(db, 0, BINS) >= 300 && dig_floor10(db, 0, BINS) <= 340);
    CHECK_EQ(dig_floor10(db, 5, 5), 0);
    db[40] = 600;
    CHECK_EQ(dig_peak(db, 0, BINS), 40);
    CHECK_EQ(dig_peak(db, 41, BINS) != 40, 1);

    /* a touch near a signal lands on it; far, or on noise, where it was */
    CHECK_EQ(dig_snap(db, BINS, 37, 4, 320, 60), 40);
    CHECK_EQ(dig_snap(db, BINS, 43, 4, 320, 60), 40);
    CHECK_EQ(dig_snap(db, BINS, 30, 4, 320, 60), 30);
    db[40] = 340;
    CHECK_EQ(dig_snap(db, BINS, 38, 4, 320, 60), 38);
    CHECK_EQ(dig_snap(db, BINS, 1, 4, 320, 60), 1);         /* at the edges */
    CHECK_EQ(dig_snap(db, BINS, BINS - 1, 4, 320, 60), BINS - 1);

    /* the waterfall's rows: new sound, or none (the count of samples
     * stands, or every sample is the same); said after DIG_QUIET_ROWS */
    {
        struct dig_quiet q = { 0, 0 };
        int16_t x[64];
        uint32_t heard = 0xFFFFFF00u;   /* the count wraps: only "another" counts */

        for (int i = 0; i < 64; i++)
            x[i] = (int16_t)((i * 37 % 11 - 5) * 100);
        for (int i = 0; i < 3; i++) {
            CHECK_EQ(dig_quiet_row(&q, x, 64, heard += 100), 1);
            CHECK_EQ(dig_quiet_long(&q), 0);
        }
        for (int i = 1; i <= DIG_QUIET_ROWS + 3; i++) {     /* nothing more came in */
            CHECK_EQ(dig_quiet_row(&q, x, 64, heard), 0);
            CHECK_EQ(dig_quiet_long(&q), i >= DIG_QUIET_ROWS);
        }
        CHECK_EQ(dig_quiet_row(&q, x, 64, heard += 100), 1);        /* again: at once */
        CHECK_EQ(dig_quiet_long(&q), 0);
        CHECK_EQ(dig_quiet_row(&q, x, 64, heard += 100), 1);
        for (int i = 0; i < 64; i++)
            x[i] = 0;
        for (int i = 1; i <= DIG_QUIET_ROWS; i++) {         /* coming in, all 0 */
            CHECK_EQ(dig_quiet_row(&q, x, 64, heard += 100), 0);
            CHECK_EQ(dig_quiet_long(&q), i >= DIG_QUIET_ROWS);
        }
        x[63] = 1;                                          /* one count in the newest: sound */
        CHECK_EQ(dig_quiet_row(&q, x, 64, heard += 100), 1);
        CHECK_EQ(dig_quiet_long(&q), 0);
        for (int i = 0; i < 64; i++)
            x[i] = 700;                                     /* all one value, not 0 */
        CHECK_EQ(dig_quiet_row(&q, x, 64, heard += 100), 0);
        CHECK_EQ(dig_quiet_row(&q, x, 64, heard + 0x200u), 0);      /* (past the wrap) */
        /* a gap shorter than DIG_QUIET_ROWS is not said */
        x[5] = -700;
        CHECK_EQ(dig_quiet_row(&q, x, 64, heard += 0x300u), 1);
        for (int i = 1; i < DIG_QUIET_ROWS; i++) {
            CHECK_EQ(dig_quiet_row(&q, x, 64, heard), 0);
            CHECK_EQ(dig_quiet_long(&q), 0);
        }
        CHECK_EQ(dig_quiet_row(&q, x, 64, heard += 100), 1);
        CHECK_EQ(dig_quiet_long(&q), 0);
    }

    /* AUTO: a tone at 750 Hz, the pitch at 600: moved after DIG_AUTO_ROWS rows */
    flat(300);
    db[48] = 600;
    for (rows = 1; rows <= 10 && got < 0; rows++)
        got = dig_auto_row(&a, db, BINS, 320, DIG_HZ_BIN(600));
    CHECK_EQ(got, 48);
    CHECK_EQ(rows - 1, DIG_AUTO_ROWS);
    /* there now: stays */
    CHECK_EQ(dig_auto_row(&a, db, BINS, 320, 48), -1);
    /* close (2 bins): not worth a restart */
    CHECK_EQ(dig_auto_row(&a, db, BINS, 320, 46), -1);
    /* key up rows (nothing over the floor) change nothing */
    flat(300);
    CHECK_EQ(dig_auto_row(&a, db, BINS, 320, 40), -1);
    db[48] = 600;
    CHECK_EQ(dig_auto_row(&a, db, BINS, 320, 40), 48);
    /* a tone that wanders by a bin still counts; one that jumps starts again */
    a.count = 0;
    got = -1;
    for (rows = 0; rows < DIG_AUTO_ROWS; rows++) {
        flat(300);
        db[rows & 1 ? 70 : 71] = 600;
        got = dig_auto_row(&a, db, BINS, 320, 40);
    }
    CHECK(got == 70 || got == 71);
    flat(300);
    db[30] = 600;
    CHECK_EQ(dig_auto_row(&a, db, BINS, 320, 40), -1);
    CHECK_EQ(a.count, 1);
    /* outside the pitch range: not looked at */
    a.count = 0;
    flat(300);
    db[100] = 900;
    db[5] = 900;
    for (rows = 0; rows < 10; rows++)
        CHECK_EQ(dig_auto_row(&a, db, BINS, 320, 40), -1);
    CHECK_EQ(dig_auto_row(&a, db, 10, 320, 40), -1);       /* too few bins */

    /* CW's range */
    CHECK_EQ(dig_cw_pitch(50), DIG_CW_MIN);
    CHECK_EQ(dig_cw_pitch(650), 650);
    CHECK_EQ(dig_cw_pitch(5000), DIG_CW_MAX);

    /* RTTY's tones in the passband */
    CHECK_EQ(dig_space_hz(2125, 170, 0), 2295);
    CHECK_EQ(dig_space_hz(2295, 170, 1), 2125);
    CHECK_EQ(dig_rtty_mark(2125, 170, 0), 2125);
    CHECK_EQ(dig_rtty_mark(2900, 170, 0), 2830);
    CHECK_EQ(dig_rtty_mark(2295, 850, 0), 2150);
    CHECK_EQ(dig_rtty_mark(100, 170, 0), 300);
    CHECK_EQ(dig_rtty_mark(400, 170, 1), 470);
    CHECK_EQ(dig_rtty_mark(3500, 425, 1), 3000);
    CHECK_EQ(dig_rtty_mark(3500, 850, 1), 2950);    /* the decoder's limit */
    CHECK_EQ(dig_shift_hz[3], 850);
    CHECK_STR(dig_baud_name[0], "45.45");
    return check_done("test_dig_tune");
}
