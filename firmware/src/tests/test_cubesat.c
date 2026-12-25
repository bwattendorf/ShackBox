/* cubesat_data.c: CUBESAT.BIN's bookkeeping with no screen or radio.
 *  - the settings file (centre, scramble, loop bandwidth, save) parsed and
 *    written, out-of-range values clamped;
 *  - the satellite list from a SATS.TXT (the SAT app's format), each with a
 *    downlink; the USB dial that places a downlink at the audio centre;
 *  - the frame ring (newest first, the oldest dropped) and the card record.
 * NORAD numbers and the call N0CALL below are made up for the test.
 * Receive only: there is no transmit code to test. */
#include <string.h>
#include "host.h"
#include "../apps/cubesat/cubesat_data.c"

/* ------------------------------------------------------------- settings */

static void test_cfg(void)
{
    struct cube_cfg c;
    char buf[256];
    int n, got;

    cube_cfg_defaults(&c);
    CHECK_EQ(c.centre_hz, CUBE_CENTRE_DEF);
    CHECK_EQ(c.scrambled, 1);
    CHECK_EQ(c.loop_bw, CUBE_LOOP_DEF);
    CHECK_EQ(c.save, 1);

    /* each key read, comments and blanks ignored, ranges clamped */
    {
        const char *f = "# a comment\n"
                        "centre = 1800\n"
                        "\n"
                        "scramble=0\n"
                        "loopbw=80\n"
                        "save = 0\n";
        n = cube_cfg_parse(f, (int)strlen(f), &c);
        CHECK_EQ(n, 4);
        CHECK_EQ(c.centre_hz, 1800);
        CHECK_EQ(c.scrambled, 0);
        CHECK_EQ(c.loop_bw, 80);
        CHECK_EQ(c.save, 0);
    }
    {
        const char *f = "centre=100\nloopbw=5000\n";          /* far out of range */
        cube_cfg_parse(f, (int)strlen(f), &c);
        CHECK_EQ(c.centre_hz, CUBE_CENTRE_LO);
        CHECK_EQ(c.loop_bw, CUBE_LOOP_HI);
    }
    {
        const char *f = "center=2500\n";                      /* the US spelling too */
        cube_cfg_parse(f, (int)strlen(f), &c);
        CHECK_EQ(c.centre_hz, 2500);
    }
    /* a nonsense line changes nothing and is not counted */
    {
        struct cube_cfg a = c;

        got = cube_cfg_parse("hello world\nnot=akey\n", 21, &c);
        CHECK_EQ(got, 0);
        CHECK_EQ(memcmp(&a, &c, sizeof a), 0);
    }
    /* format then parse back is the same */
    {
        struct cube_cfg d;

        c.centre_hz = 1500;
        c.scrambled = 1;
        c.loop_bw = 40;
        c.save = 1;
        n = cube_cfg_format(buf, (int)sizeof buf, &c);
        CHECK(n > 0 && n < (int)sizeof buf);
        cube_cfg_defaults(&d);
        d.centre_hz = 2000;             /* so a successful parse is visible */
        cube_cfg_parse(buf, n, &d);
        CHECK_EQ(d.centre_hz, 1500);
        CHECK_EQ(d.scrambled, 1);
        CHECK_EQ(d.loop_bw, 40);
        CHECK_EQ(d.save, 1);
    }
    /* a buffer too small gives 0, never an overrun */
    CHECK_EQ(cube_cfg_format(buf, 4, &c), 0);
}

/* ------------------------------------------------------- the satellites */

static void test_sat_line(void)
{
    uint32_t cat, hz;
    int mode;
    char name[CUBE_NAME];

    /* "NORAD downlink-MHz mode name" */
    CHECK_EQ(cube_sat_line("25544 145.800 FM ISS", 20, &cat, &hz, &mode, name), 1);
    CHECK_EQ(cat, 25544u);
    CHECK_EQ(hz, 145800000u);
    CHECK_EQ(mode, CUBE_MODE_FM);
    CHECK_STR(name, "ISS");

    CHECK_EQ(cube_sat_line("44909 435.640000 USB RS-44", 26, &cat, &hz, &mode, name), 1);
    CHECK_EQ(hz, 435640000u);
    CHECK_EQ(mode, CUBE_MODE_USB);
    CHECK_STR(name, "RS-44");

    /* no name: the field is left empty (the page shows the NORAD number) */
    CHECK_EQ(cube_sat_line("07530 29.450 CW", 15, &cat, &hz, &mode, name), 1);
    CHECK_EQ(hz, 29450000u);
    CHECK_EQ(mode, CUBE_MODE_CW);
    CHECK_STR(name, "");

    /* a long name is cut to CUBE_NAME - 1 */
    CHECK_EQ(cube_sat_line("12345 145.9 USB ABCDEFGHIJKLMNOPQRST", 36, &cat, &hz, &mode, name), 1);
    CHECK(strlen(name) == CUBE_NAME - 1);

    /* blanks and comments are 0 */
    CHECK_EQ(cube_sat_line("", 0, &cat, &hz, &mode, name), 0);
    CHECK_EQ(cube_sat_line("   ", 3, &cat, &hz, &mode, name), 0);
    CHECK_EQ(cube_sat_line("# header", 8, &cat, &hz, &mode, name), 0);

    /* not understood is -1 */
    CHECK_EQ(cube_sat_line("25544", 5, &cat, &hz, &mode, name), -1);           /* no downlink */
    CHECK_EQ(cube_sat_line("25544 145.800", 13, &cat, &hz, &mode, name), -1);  /* no mode */
    CHECK_EQ(cube_sat_line("25544 145.800 XX ISS", 20, &cat, &hz, &mode, name), -1); /* bad mode */
    CHECK_EQ(cube_sat_line("ABCDE 145.8 FM X", 16, &cat, &hz, &mode, name), -1);     /* NORAD not a number */
    CHECK_EQ(cube_sat_line("1234567 145.8 FM X", 18, &cat, &hz, &mode, name), -1);   /* too many digits */
    CHECK_EQ(cube_sat_line("25544 1.2.3 FM X", 16, &cat, &hz, &mode, name), -1);     /* two dots */
    CHECK_EQ(cube_sat_line("25544 0 FM X", 12, &cat, &hz, &mode, name), -1);         /* zero downlink */
}

static void test_sats_parse(void)
{
    struct cube_sat_list s;
    const char *f =
        "# NORAD  downlink  mode  name\n"
        "25544    145.800   FM    ISS\n"
        "44909    435.640   USB   RS-44\n"
        "nonsense line here\n"
        "07530    29.450    CW\n";

    cube_sats_parse(f, (int)strlen(f), &s);
    CHECK_EQ(s.n, 3);
    CHECK_EQ(s.lines, 3);
    CHECK_EQ(s.bad, 1);
    CHECK_EQ(s.more, 0);
    CHECK_STR(s.e[0].name, "ISS");
    CHECK_EQ(s.e[0].down_hz, 145800000u);
    CHECK_EQ(s.e[1].mode, CUBE_MODE_USB);
    CHECK_STR(s.e[2].name, "");
    CHECK_EQ(s.e[2].catalog, 7530u);

    /* more than the cap are counted, not kept */
    {
        static char big[2000];
        int at = 0;

        for (int i = 0; i < CUBE_SAT_MAX + 5; i++) {
            const char *line = "40000 145.800 FM SAT\n";
            for (const char *p = line; *p; p++)
                big[at++] = *p;
        }
        cube_sats_parse(big, at, &s);
        CHECK_EQ(s.n, CUBE_SAT_MAX);
        CHECK_EQ(s.more, 1);
    }

    /* empty file: nothing, no crash */
    cube_sats_parse("", 0, &s);
    CHECK_EQ(s.n, 0);
}

static void test_tune(void)
{
    /* in USB the audio frequency is RF minus the dial, so to put 145.800
     * MHz at 1500 Hz the dial is 145.800 MHz - 1500 Hz */
    CHECK_EQ(cube_tune_dial(145800000u, 1500), 145800000u - 1500u);
    CHECK_EQ(cube_tune_dial(435640000u, 2000), 435640000u - 2000u);
    /* the centre is clamped before use */
    CHECK_EQ(cube_tune_dial(145800000u, 100), 145800000u - CUBE_CENTRE_LO);
    /* a downlink at or below the centre cannot be placed there */
    CHECK_EQ(cube_tune_dial(1000u, 1500), 0u);
}

/* ------------------------------------------------------------- frames */

static void test_frames(void)
{
    struct cube_frames s;
    const struct cube_frame *f;
    char text[32];

    cube_frames_clear(&s);
    CHECK_EQ(s.n, 0);
    CHECK(cube_frames_at(&s, 0) == 0);

    cube_frames_add(&s, "ISS>CQ:hi", 2212, "ISS");
    cube_frames_add(&s, "RS44>CQ:telem", -405, "RS-44");
    CHECK_EQ(s.n, 2);
    f = cube_frames_at(&s, 0);          /* the newest */
    CHECK(f != 0);
    CHECK_STR(f->text, "RS44>CQ:telem");
    CHECK_EQ(f->offset_dhz, -405);
    CHECK_STR(f->sat, "RS-44");
    CHECK_EQ(f->seq, 2u);
    f = cube_frames_at(&s, 1);
    CHECK_STR(f->text, "ISS>CQ:hi");
    CHECK(cube_frames_at(&s, 2) == 0);

    /* the ring keeps the last CUBE_FR_MAX, newest first */
    for (int i = 0; i < CUBE_FR_MAX + 10; i++) {
        text[0] = 'F';
        text[1] = (char)('0' + i % 10);
        text[2] = 0;
        cube_frames_add(&s, text, 0, "");
    }
    CHECK_EQ(s.n, CUBE_FR_MAX);
    CHECK_EQ(s.total, (uint32_t)(2 + CUBE_FR_MAX + 10));
    /* the newest is the last added (i = CUBE_FR_MAX + 9) */
    f = cube_frames_at(&s, 0);
    CHECK_EQ(f->text[1], (char)('0' + (CUBE_FR_MAX + 9) % 10));

    /* a very long line is cut, never an overrun */
    {
        static char longline[300];

        memset(longline, 'x', sizeof longline - 1);
        longline[sizeof longline - 1] = 0;
        cube_frames_add(&s, longline, 0, "");
        f = cube_frames_at(&s, 0);
        CHECK(strlen(f->text) == CUBE_TNC2_MAX - 1);
    }
}

/* ------------------------------------------------------------- the card */

static void test_record(void)
{
    struct cube_frame f;
    char rec[256];
    int n;

    memset(&f, 0, sizeof f);
    strcpy(f.text, "ISS>CQ:telemetry");
    strcpy(f.sat, "ISS");
    f.seq = 7;
    f.offset_dhz = 2212;                /* +221.2 Hz */
    n = cube_record(rec, (int)sizeof rec, &f);
    CHECK(n > 0);
    rec[n] = 0;
    CHECK_STR(rec, "7\tISS\t+221.2Hz\tISS>CQ:telemetry\n");

    f.offset_dhz = -55;                 /* -5.5 Hz */
    f.sat[0] = 0;
    n = cube_record(rec, (int)sizeof rec, &f);
    rec[n] = 0;
    CHECK_STR(rec, "7\t-\t-5.5Hz\tISS>CQ:telemetry\n");

    /* a buffer too small gives 0, never an overrun */
    CHECK_EQ(cube_record(rec, 5, &f), 0);

    /* rotation */
    CHECK_EQ(cube_rotate_due(CUBE_FILE_MAX - 10, 5), 0);
    CHECK_EQ(cube_rotate_due(CUBE_FILE_MAX - 10, 20), 1);
}

int main(void)
{
    test_cfg();
    test_sat_line();
    test_sats_parse();
    test_tune();
    test_frames();
    test_record();
    return check_done("cubesat");
}
