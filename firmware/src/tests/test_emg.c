/* emg.c: MENU > FIELD > EMERGENCY's logic. The quick presses of
 * SET > Function > Emergency Key (OFF unless set; holds never count; too
 * slow, too few or too spread out: nothing), the confirm screen (CANCEL
 * unless CONFIRM after its first second; closed by itself after 10 s),
 * what entering dims and leaving puts back (the backlight, the screen
 * saver, the frequency and mode), the net list file (good, garbage, too
 * big), the battery's table and estimate, and a log entry's time (GPS,
 * held, none). Every net and call here is made up (N0CALL).
 *
 * Linked with shackbox-modes' own emergency functions when there is a PC
 * build of it with them (src/Makefile TEST_SRC_emg, -DEMG_REAL_LIB), else
 * with the simulator's stand-in (sim/fake_emg.c): the checks are the
 * documented rules, true of both. Nothing here transmits; the transmit
 * audit (tools/test_tx_paths.py) checks the page's files name no transmit
 * entry point. */
#include <stdlib.h>
#include "host.h"
#include "keys.h"
#include "../app/emg.c"
#include "../app/emg_card.h"

#define W emg_work()                     /* the library's list and log: lent (emg.h) */

int printf(const char *fmt, ...);   /* the C library is kept apart (src/Makefile) */

/* 1: @s holds @w */
static int has(const char *s, const char *w)
{
    for (; *s; s++) {
        int i = 0;

        while (w[i] && s[i] == w[i])
            i++;
        if (!w[i])
            return 1;
    }
    return 0;
}

/* ------------------------------------------------------------ the setting */

static void test_setting(void)
{
    CHECK_EQ(emg_key_of(EMG_KEY_OFF), KEY_NONE);
    CHECK_EQ(emg_key_of(EMG_KEY_CALL5), KEY_CALL);
    CHECK_EQ(emg_key_of(EMG_KEY_CALL4), KEY_CALL);
    CHECK_EQ(emg_presses_of(EMG_KEY_OFF), 0);
    CHECK_EQ(emg_presses_of(EMG_KEY_CALL5), 5);
    CHECK_EQ(emg_presses_of(EMG_KEY_CALL4), 4);
    /* a damaged byte: OFF, never a trigger */
    for (int c = 3; c < 256; c++) {
        CHECK_EQ(emg_key_of((uint8_t)c), KEY_NONE);
        CHECK_EQ(emg_presses_of((uint8_t)c), 0);
    }
    CHECK_EQ(emg_key_next(EMG_KEY_OFF), EMG_KEY_CALL5);
    CHECK_EQ(emg_key_next(EMG_KEY_CALL5), EMG_KEY_CALL4);
    CHECK_EQ(emg_key_next(EMG_KEY_CALL4), EMG_KEY_OFF);
    CHECK_EQ(emg_key_next(0xFF), EMG_KEY_OFF);
}

/* ------------------------------------------------------------ the quick presses */

static struct emg_trig trig;
static uint32_t clk = 100000;

/* a press of @key, @hold ms down, then @gap ms before what follows; the
 * answer to its release (its going down: into *@down_r) */
static int press(uint8_t code, int key, uint32_t hold, uint32_t gap, int *down_r)
{
    int r;

    r = emg_trig_key(&trig, code, key, 1, clk);
    if (down_r)
        *down_r = r;
    clk += hold;
    r = emg_trig_key(&trig, code, key, 0, clk);
    clk += gap;
    return r;
}

/* @n presses; how many answered 1 */
static int presses(uint8_t code, int n, uint32_t hold, uint32_t gap)
{
    int got = 0;

    for (int i = 0; i < n; i++)
        got += press(code, KEY_CALL, hold, gap, 0) == 1;
    return got;
}

static void quiet(void)
{
    clk += 10000;                       /* long enough for any run to be gone */
}

static void test_trigger(void)
{
    int d, ok = 1;

    memset(&trig, 0, sizeof trig);
    /* OFF (the default): CALL is not taken at all, however it is pressed */
    for (int i = 0; i < 12; i++)
        ok &= press(EMG_KEY_OFF, KEY_CALL, 80, 150, &d) == -1 && d == -1;
    CHECK(ok);
    quiet();
    /* CALL x5: five quick presses open the screen on the fifth release;
     * each press is taken (no "not yet" note), the four before answer 0 */
    for (int i = 0; i < 4; i++) {
        CHECK_EQ(press(EMG_KEY_CALL5, KEY_CALL, 80, 200, &d), 0);
        CHECK_EQ(d, 0);
    }
    CHECK_EQ(press(EMG_KEY_CALL5, KEY_CALL, 80, 200, &d), 1);
    CHECK_EQ(d, 0);
    CHECK_EQ(sbx_emg_state(), 0);       /* the library back to waiting: the screen is ours */
    quiet();
    /* the other keys are never taken */
    ok = 1;
    for (int k = KEY_NONE + 1; k < KEY_COUNT; k++)
        if (k != KEY_CALL)
            ok &= press(EMG_KEY_CALL5, k, 80, 200, &d) == -1 && d == -1;
    CHECK(ok);
    quiet();
    /* four are not five */
    CHECK_EQ(presses(EMG_KEY_CALL5, 4, 80, 200), 0);
    quiet();
    /* ... but CALL x4 wants four */
    CHECK_EQ(presses(EMG_KEY_CALL4, 4, 80, 200), 1);
    quiet();
    /* too slow: 1 s between presses never makes a run */
    CHECK_EQ(presses(EMG_KEY_CALL5, 12, 80, 1000), 0);
    quiet();
    /* a hold (half a second) is never counted, and starts the run over:
     * two taps, a hold, four taps: nothing; a fifth: the screen */
    CHECK_EQ(presses(EMG_KEY_CALL5, 2, 80, 200), 0);
    CHECK_EQ(press(EMG_KEY_CALL5, KEY_CALL, 500, 200, 0), 0);
    CHECK_EQ(presses(EMG_KEY_CALL5, 4, 80, 200), 0);
    CHECK_EQ(presses(EMG_KEY_CALL5, 1, 80, 200), 1);
    quiet();
    /* four taps and then held (as holding POWER would be): nothing */
    CHECK_EQ(presses(EMG_KEY_CALL5, 4, 80, 200), 0);
    CHECK_EQ(press(EMG_KEY_CALL5, KEY_CALL, 3000, 200, 0), 0);
    quiet();
    /* spread over more than 3 s (first press to last): nothing. Each
     * gap 700 ms, each press 100 ms: the fifth starts 3.2 s after the
     * first */
    CHECK_EQ(presses(EMG_KEY_CALL5, 5, 100, 700), 0);
    quiet();
    /* a contact's bounce (edges 5 ms apart) is not a press */
    {
        int got = 0;

        for (int i = 0; i < 4; i++) {
            emg_trig_key(&trig, EMG_KEY_CALL5, KEY_CALL, 1, clk);
            emg_trig_key(&trig, EMG_KEY_CALL5, KEY_CALL, 0, clk + 5);      /* bounce */
            emg_trig_key(&trig, EMG_KEY_CALL5, KEY_CALL, 1, clk + 10);     /* bounce */
            got += emg_trig_key(&trig, EMG_KEY_CALL5, KEY_CALL, 0, clk + 90) == 1;
            clk += 300;
        }
        CHECK_EQ(got, 0);               /* four presses, however bouncy */
        CHECK_EQ(presses(EMG_KEY_CALL5, 1, 80, 200), 1);
    }
    quiet();
    /* the console's and the web page's presses: down and up at once,
     * taken as 20 ms presses; and a key's whole bounce read in one pass
     * of the GUI task (four edges at one time) as a single press */
    {
        int got = 0;

        for (int i = 0; i < 5; i++) {
            CHECK_EQ(emg_trig_key(&trig, EMG_KEY_CALL5, KEY_CALL, 1, clk), 0);
            got += emg_trig_key(&trig, EMG_KEY_CALL5, KEY_CALL, 0, clk) == 1;
            clk += 250;
        }
        CHECK_EQ(got, 1);
        quiet();
        got = 0;
        for (int i = 0; i < 4; i++) {
            for (int b = 0; b < 2; b++) {
                got += emg_trig_key(&trig, EMG_KEY_CALL5, KEY_CALL, 1, clk) == 1;
                got += emg_trig_key(&trig, EMG_KEY_CALL5, KEY_CALL, 0, clk) == 1;
            }
            clk += 250;
        }
        CHECK_EQ(got, 0);               /* four presses, not eight */
        CHECK_EQ(presses(EMG_KEY_CALL5, 1, 80, 200), 1);
    }
    quiet();
    /* the setting changed between runs: the new count holds */
    CHECK_EQ(presses(EMG_KEY_CALL4, 4, 80, 200), 1);
    quiet();
    CHECK_EQ(presses(EMG_KEY_CALL5, 4, 80, 200), 0);
    quiet();
    /* turned OFF and on again: as new */
    CHECK_EQ(press(EMG_KEY_OFF, KEY_CALL, 80, 200, 0), -1);
    CHECK_EQ(trig.ready, 0);
    CHECK_EQ(presses(EMG_KEY_CALL5, 5, 80, 200), 1);
    quiet();
    /* the tick count wrapping round in the middle of a run (the clock
     * moved there with the key OFF: a real one never jumps back) */
    clk = 0xFFFFFFFFu - 600;
    CHECK_EQ(press(EMG_KEY_OFF, KEY_CALL, 1, 1, 0), -1);
    clk = 0xFFFFFFFFu - 600;
    CHECK_EQ(presses(EMG_KEY_CALL5, 5, 80, 200), 1);
    clk = 200000;
}

/* ------------------------------------------------------------ the confirm screen */

static void test_confirm(void)
{
    struct emg_confirm c;

    memset(&c, 0, sizeof c);
    CHECK_EQ(emg_confirm_yes(&c, 5000), -1);            /* none open */
    CHECK_EQ(emg_confirm_tick(&c, 5000), 0);
    emg_confirm_open(&c, 1000);
    CHECK_EQ(emg_confirm_secs(&c, 1000), 10);
    CHECK_EQ(emg_confirm_secs(&c, 1001), 10);
    CHECK_EQ(emg_confirm_secs(&c, 10001), 1);
    /* the end of a pocket-press burst: a CONFIRM in the first second is
     * ignored, and the screen stays */
    CHECK_EQ(emg_confirm_yes(&c, 1000), -2);
    CHECK_EQ(emg_confirm_yes(&c, 1999), -2);
    CHECK_EQ(c.open, 1);
    CHECK_EQ(emg_confirm_tick(&c, 10999), 0);
    CHECK_EQ(emg_confirm_yes(&c, 2000), 0);             /* armed: go */
    CHECK_EQ(c.open, 0);
    CHECK_EQ(emg_confirm_yes(&c, 2100), -1);            /* once */
    /* nobody answers: closed by itself, a late CONFIRM refused */
    emg_confirm_open(&c, 50000);
    CHECK_EQ(emg_confirm_tick(&c, 59999), 0);
    CHECK_EQ(emg_confirm_tick(&c, 60000), 1);
    CHECK_EQ(c.open, 0);
    CHECK_EQ(emg_confirm_tick(&c, 60001), 0);
    CHECK_EQ(emg_confirm_yes(&c, 60001), -1);
    CHECK_EQ(emg_confirm_secs(&c, 60001), 0);
    /* a CONFIRM that comes after the time, before any tick: timed out */
    emg_confirm_open(&c, 70000);
    CHECK_EQ(emg_confirm_yes(&c, 80000), -3);
    CHECK_EQ(c.open, 0);
    /* CANCEL */
    emg_confirm_open(&c, 90000);
    emg_confirm_cancel(&c);
    CHECK_EQ(emg_confirm_yes(&c, 92000), -1);
    /* across the tick count's wrap */
    emg_confirm_open(&c, 0xFFFFFF00u);
    CHECK_EQ(emg_confirm_yes(&c, 0xFFFFFF00u + 500), -2);
    CHECK_EQ(emg_confirm_yes(&c, 2000), 0);
}

/* ------------------------------------------------------------ entering and leaving */

static void test_enter_leave(void)
{
    struct emg_saved s;
    struct emg_look now, set, back;
    uint32_t hz = 0;
    int mode = -1;
    static const struct { int light, saver, want_light, want_saver; } cases[] = {
        { DISPLAY_AUTO, 0, EMG_DIM_PCT, EMG_SAVER_MIN },
        { 100, 60, EMG_DIM_PCT, EMG_SAVER_MIN },
        { 50, 30, EMG_DIM_PCT, EMG_SAVER_MIN },
        { EMG_DIM_PCT, EMG_SAVER_MIN, EMG_DIM_PCT, EMG_SAVER_MIN },
        { 5, 15, 5, 15 },               /* already dimmer: kept */
        { 0, 0, 0, EMG_SAVER_MIN },
    };

    for (int i = 0; i < (int)(sizeof cases / sizeof cases[0]); i++) {
        memset(&s, 0, sizeof s);
        now.backlight = cases[i].light;
        now.saver_min = cases[i].saver;
        emg_enter(&s, &now, &set);
        CHECK_EQ(set.backlight, cases[i].want_light);
        CHECK_EQ(set.saver_min, cases[i].want_saver);
        CHECK(set.backlight != DISPLAY_AUTO);
        /* leaving puts back exactly what was there; not the radio (never tuned) */
        back.backlight = back.saver_min = 77;
        CHECK_EQ(emg_leave(&s, &back, &hz, &mode), EMG_BACK_LOOK);
        CHECK_EQ(back.backlight, cases[i].light);
        CHECK_EQ(back.saver_min, cases[i].saver);
        CHECK_EQ(hz, 0);
        CHECK_EQ(mode, -1);
        CHECK_EQ(emg_leave(&s, &back, &hz, &mode), 0);  /* once */
    }
    /* tuned twice: the frequency and mode from before the first */
    memset(&s, 0, sizeof s);
    now.backlight = 60;
    now.saver_min = 0;
    emg_enter(&s, &now, &set);
    emg_tuning(&s, 7074000, RADIO_USB);
    emg_tuning(&s, 146940000, RADIO_FM);
    CHECK_EQ(emg_leave(&s, &back, &hz, &mode), EMG_BACK_LOOK | EMG_BACK_RADIO);
    CHECK_EQ(hz, 7074000);
    CHECK_EQ(mode, RADIO_USB);
    CHECK_EQ(back.backlight, 60);
    CHECK_EQ(back.saver_min, 0);
    CHECK_EQ(emg_leave(&s, &back, &hz, &mode), 0);
    /* never entered (CANCEL, or the time ran out): nothing to put back */
    memset(&s, 0, sizeof s);
    CHECK_EQ(emg_leave(&s, &back, &hz, &mode), 0);
    /* entered again: the old tune forgotten */
    emg_enter(&s, &now, &set);
    CHECK_EQ(emg_leave(&s, &back, &hz, &mode), EMG_BACK_LOOK);
}

/* ------------------------------------------------------------ the net list */

static const char good[] =
    "\xEF\xBB\xBF# made-up nets for the test\r\n"
    "\r\n"
    "Name,Freq_Hz,Mode,Tone,Offset_Hz,Schedule\r\n"
    "TEST VHF,146940000,FM,100.0,-600000,Sun 2000 local\r\n"
    "TEST SIMPLEX, 146550000 ,FM,,,\r\n"
    "# a comment between\n"
    "TEST HF,3940000,LSB,,,Daily 1800 local\n"
    "TEST DV,145670000,DV,,-600000,\n";

static int load_str(const char *s, struct sbx_emg_error *err)
{
    return emg_nets_load((const uint8_t *)s, (uint32_t)strlen(s), err);
}

static void test_nets(void)
{
    static uint8_t big[EMG_NETS_MAX + 64];
    struct sbx_emg_error err;
    struct sbx_emg_net n;
    char t[128];
    uint32_t seed = 12345;
    int ok = 1;

    CHECK_EQ(load_str(good, &err), 4);
    CHECK_EQ(sbx_emg_nets_count_in(W), 4);
    CHECK_EQ(sbx_emg_net_get_in(W, 0, &n), 0);
    CHECK_STR(n.name, "TEST VHF");
    CHECK_EQ(n.freq_hz, 146940000);
    CHECK_EQ(n.offset_hz, -600000);
    CHECK_EQ(n.tone_dhz, 1000);
    CHECK_STR(sbx_emg_mode_name(n.mode), "FM");
    CHECK_STR(n.schedule, "Sun 2000 local");
    CHECK_EQ(emg_radio_mode(n.mode), RADIO_FM);
    emg_net_row(t, sizeof t, &n);
    CHECK_STR(t, "TEST VHF  146.940000 FM T100.0 -0.600");
    CHECK_EQ(sbx_emg_net_get_in(W, 1, &n), 0);
    CHECK_STR(n.name, "TEST SIMPLEX");                  /* spaces round a field trimmed */
    CHECK_EQ(n.freq_hz, 146550000);
    emg_net_row(t, sizeof t, &n);
    CHECK_STR(t, "TEST SIMPLEX  146.550000 FM");
    CHECK_EQ(sbx_emg_net_get_in(W, 2, &n), 0);
    CHECK_EQ(emg_radio_mode(n.mode), RADIO_LSB);
    CHECK_EQ(sbx_emg_net_get_in(W, 3, &n), 0);
    CHECK_EQ(emg_radio_mode(n.mode), RADIO_DV);
    CHECK_EQ(sbx_emg_net_get_in(W, 4, &n), -1);

    /* the modes, as the radio's; none past the library's list */
    CHECK_EQ(emg_radio_mode(2), RADIO_AM);
    CHECK_EQ(emg_radio_mode(3), RADIO_USB);
    CHECK_EQ(emg_radio_mode(5), RADIO_CW);
    CHECK_EQ(emg_radio_mode(6), RADIO_RTTY);
    CHECK_EQ(emg_radio_mode(8), RADIO_DMR);
    CHECK_EQ(emg_radio_mode(12), RADIO_M17);
    CHECK_EQ(emg_radio_mode(13), RADIO_FM);
    CHECK_EQ(emg_radio_mode(14), -1);
    CHECK_EQ(emg_radio_mode(255), -1);

    /* a bad line: nothing loaded, the line and field said */
    CHECK_EQ(load_str("name,freq_hz,mode,tone,offset_hz,schedule\nA,146940000,FM,,,\nB,12x,FM,,,\n", &err), -1);
    CHECK_EQ(sbx_emg_nets_count_in(W), 0);
    CHECK_EQ(err.line, 3);
    CHECK_EQ(err.field, 2);
    CHECK_EQ(err.kind, SBX_EMG_NET_E_BAD_FREQUENCY);
    emg_net_error_text(t, sizeof t, &err);
    CHECK_STR(t, "EMNETS.CSV line 3, field 2: bad frequency (whole Hz)");
    /* no header, or a wrong one */
    CHECK_EQ(load_str("A,146940000,FM,,,\n", &err), -1);
    CHECK(err.line >= 1);
    CHECK_EQ(load_str("", &err), -1);
    CHECK_EQ(load_str("# only a comment\n", &err), -1);
    /* a tone with SSB, a quote, too many fields: refused */
    CHECK_EQ(load_str("name,freq_hz,mode,tone,offset_hz,schedule\nA,3940000,LSB,100.0,,\n", &err), -1);
    CHECK_EQ(load_str("name,freq_hz,mode,tone,offset_hz,schedule\n\"A\",146940000,FM,,,\n", &err), -1);
    CHECK_EQ(load_str("name,freq_hz,mode,tone,offset_hz,schedule\nA,146940000,FM,,,,\n", &err), -1);
    /* a good list after a bad one: loaded */
    CHECK_EQ(load_str(good, &err), 4);

    /* too big: not given to the library at all, the list emptied */
    memset(big, '#', sizeof big);
    CHECK_EQ(emg_nets_load(big, EMG_NETS_MAX + 1, &err), -1);
    CHECK_EQ(err.kind, EMG_E_TOO_BIG);
    CHECK_EQ(err.line, 0);
    CHECK_EQ(sbx_emg_nets_count_in(W), 0);
    emg_net_error_text(t, sizeof t, &err);
    CHECK_STR(t, "EMNETS.CSV: too big (8 KB at most)");
    CHECK_EQ(emg_nets_load(big, EMG_NETS_MAX + 1, 0), -1);     /* no err: fine */
    /* the card's own troubles, as lines */
    memset(&err, 0, sizeof err);
    err.kind = EMG_E_NO_FILE;
    emg_net_error_text(t, sizeof t, &err);
    CHECK_STR(t, "EMNETS.CSV: not on the card");
    err.kind = 250;
    emg_net_error_text(t, sizeof t, &err);
    CHECK_STR(t, "EMNETS.CSV: not read");
    err.kind = 0;
    emg_net_error_text(t, sizeof t, &err);
    CHECK_STR(t, "EMNETS.CSV: not read");
    err.line = 7;
    err.kind = SBX_EMG_NET_E_LINE_TOO_LONG;
    emg_net_error_text(t, sizeof t, &err);
    CHECK_STR(t, "EMNETS.CSV line 7: line too long (160 at most)");

    /* garbage: random bytes, random printable lines, a good file cut
     * anywhere. Never more than 32 nets, every net readable and in range,
     * and no crash (the sanitizers' builds of the library check the rest) */
    for (int round = 0; round < 3000; round++) {
        uint32_t len;
        int r;

        seed = seed * 1103515245u + 12345u;
        len = seed >> 20;               /* up to 4095 bytes */
        for (uint32_t i = 0; i < len; i++) {
            seed = seed * 1103515245u + 12345u;
            big[i] = round % 3 == 0 ? (uint8_t)(seed >> 24)
                     : round % 3 == 1 ? (uint8_t)",,,\n\r#0123456789.-+ ABCFMLSUBnamefreq_hz"[(seed >> 24) % 38]
                     : (uint8_t)good[(i + (seed >> 28)) % (sizeof good - 1)];
        }
        if (round % 3 == 2)             /* the good file, cut */
            memcpy(big, good, len < sizeof good - 1 ? len : sizeof good - 1);
        memset(&err, 0xAA, sizeof err);
        r = emg_nets_load(big, len, &err);
        ok &= r >= -1 && r <= 32 && (r < 0 || r == sbx_emg_nets_count_in(W));
        if (r < 0) {
            ok &= sbx_emg_nets_count_in(W) == 0;
            emg_net_error_text(t, sizeof t, &err);
            ok &= strlen(t) > 0 && strlen(t) < sizeof t;
        }
        for (int i = 0; i < (r > 0 ? r : 0); i++) {
            ok &= sbx_emg_net_get_in(W, (uint32_t)i, &n) == 0;
            ok &= n.freq_hz >= 100000 && n.freq_hz <= 1300000000 && n.name[17] == 0 && n.schedule[33] == 0;
            emg_net_row(t, sizeof t, &n);
        }
    }
    CHECK(ok);
    /* a file of 33 nets: too many */
    {
        static char many[33 * 40 + 64];
        int at = format(many, sizeof many, "name,freq_hz,mode,tone,offset_hz,schedule\n");

        for (int i = 0; i < 33; i++)
            at += format(many + at, (int)sizeof many - at, "NET%d,%d,FM,,,\n", i, 146000000 + i * 15000);
        CHECK_EQ(load_str(many, &err), -1);
        CHECK_EQ(err.kind, SBX_EMG_NET_E_TOO_MANY_NETS);
        CHECK_EQ(sbx_emg_nets_count_in(W), 0);
    }
}

/* ------------------------------------------------------------ the battery */

static int curve_str(struct emg_curve *c, const char *s)
{
    return emg_curve_parse(c, s, (uint32_t)strlen(s));
}

static void test_battery(void)
{
    static char junk[EMG_BATT_MAX];
    struct emg_curve c;
    uint32_t seed = 99, minutes = 0;
    char t[96];
    int ok = 1, r;

    CHECK_EQ(curve_str(&c, "mv,percent\n6600,0\n7000,20\n7400,80\n8200,100\n"), 4);
    CHECK_EQ(emg_curve_level(&c, 6000), 0);             /* below the table: its end */
    CHECK_EQ(emg_curve_level(&c, 6600), 0);
    CHECK_EQ(emg_curve_level(&c, 6800), 100);           /* halfway to 20 % */
    CHECK_EQ(emg_curve_level(&c, 7000), 200);
    CHECK_EQ(emg_curve_level(&c, 7200), 500);
    CHECK_EQ(emg_curve_level(&c, 8200), 1000);
    CHECK_EQ(emg_curve_level(&c, 9000), 1000);
    /* comments, a byte-order mark, CR LF, spaces */
    CHECK_EQ(curve_str(&c, "\xEF\xBB\xBF# measured\r\n\r\n 6800 , 5 \r\n7600,90\r\n"), 2);
    CHECK_EQ(emg_curve_level(&c, 7200), 475);
    /* refused, with the line: falling volts, falling percent, over 100 %,
     * not numbers, one point only, nothing */
    CHECK_EQ(curve_str(&c, "7000,10\n6900,20\n"), -2);
    CHECK_EQ(c.n, 0);
    CHECK_EQ(emg_curve_level(&c, 7000), -1);            /* no table */
    CHECK_EQ(curve_str(&c, "7000,30\n7100,20\n"), -2);
    CHECK_EQ(curve_str(&c, "# x\n7000,101\n"), -2);
    CHECK_EQ(curve_str(&c, "7000;10\n"), -1);
    CHECK_EQ(curve_str(&c, "7000,10,5\n"), -1);
    CHECK_EQ(curve_str(&c, "7000,\n"), -1);
    CHECK_EQ(curve_str(&c, "7000,10\n"), -2);
    CHECK_EQ(curve_str(&c, ""), -1);
    CHECK_EQ(curve_str(&c, "1234567,10\n8000,20\n"), -1);
    {
        char many[400];
        int at = 0;

        for (int i = 0; i <= EMG_CURVE_MAX; i++)
            at += format(many + at, (int)sizeof many - at, "%d,%d\n", 6000 + i * 100, i * 5);
        CHECK_EQ(curve_str(&c, many), -(EMG_CURVE_MAX + 1));
    }
    /* garbage: never a crash, a table only when it holds */
    for (int round = 0; round < 2000; round++) {
        uint32_t n;

        seed = seed * 1103515245u + 12345u;
        n = (seed >> 16) % sizeof junk;
        for (uint32_t i = 0; i < n; i++) {
            seed = seed * 1103515245u + 12345u;
            junk[i] = round & 1 ? (char)(seed >> 24) : "0123456789,\n#"[(seed >> 24) % 13];
        }
        r = emg_curve_parse(&c, junk, n);
        ok &= (r < 0 && c.n == 0) || (r >= 2 && r <= EMG_CURVE_MAX && r == c.n);
        for (int i = 1; i < c.n; i++)
            ok &= c.mv[i] > c.mv[i - 1] && c.pm[i] >= c.pm[i - 1] && c.pm[i] <= 1000;
        ok &= c.n == 0 || (emg_curve_level(&c, 7000) >= 0 && emg_curve_level(&c, 7000) <= 1000);
    }
    CHECK(ok);

    /* the lines */
    emg_batt_text(t, sizeof t, 0, 3, 100);
    CHECK_STR(t, "Time left: no EMBATT.CSV on the card");
    emg_batt_text(t, sizeof t, 1, 0, 0);
    CHECK_STR(t, "Time left: measuring (15 min)");
    emg_batt_text(t, sizeof t, 1, 1, 0);
    CHECK_STR(t, "Charging");
    emg_batt_text(t, sizeof t, 1, 2, 125);
    CHECK_STR(t, "At least 2 h 05 min left");
    emg_batt_text(t, sizeof t, 1, 3, 320);
    CHECK_STR(t, "About 5 h 20 min left");

    /* the library's estimate from a sample a minute: unknown until 6
     * samples over 15 minutes, then about the time left at that rate;
     * a rise of 3 % or more (a charger) starts it over */
    sbx_emg_batt_reset();
    CHECK_EQ(sbx_emg_batt_estimate(&minutes), 0);
    for (int m = 0; m <= 10; m++)
        sbx_emg_batt_sample(1000 + (uint32_t)m * 60, (uint16_t)(800 - m * 4));
    CHECK_EQ(sbx_emg_batt_estimate(&minutes), 0);       /* 10 minutes: not yet */
    /* an hour of it: the library keeps one sample in 225 s of its 2 h
     * window and fits a line, so its answer settles by then (at 30
     * minutes the library's own said 184 for 170: within its 20 %, but
     * not near enough to check the rate's arithmetic by) */
    for (int m = 11; m <= 60; m++)
        sbx_emg_batt_sample(1000 + (uint32_t)m * 60, (uint16_t)(800 - m * 4));
    r = sbx_emg_batt_estimate(&minutes);
    CHECK_EQ(r, 3);                     /* 0.4 % a minute, 56 % left: about 140 min */
    CHECK(minutes >= 130 && minutes <= 150);
    CHECK_EQ(sbx_emg_batt_estimate(0), 3);              /* minutes may be NULL */
    sbx_emg_batt_sample(1000 + 61 * 60, 900);           /* +34 %: a charger */
    r = sbx_emg_batt_estimate(&minutes);
    CHECK(r == 0 || r == 1);
    sbx_emg_batt_reset();
    CHECK_EQ(sbx_emg_batt_estimate(&minutes), 0);
}

/* ------------------------------------------------------------ the time */

static void test_stamp(void)
{
    struct gps_state g;
    uint32_t d = 0, t = 0;

    memset(&g, 0, sizeof g);
    CHECK_EQ(emg_stamp(&g, 1000, &d, &t), -1);          /* never had the time */
    g.on = 1;
    g.time_ok = 1;
    g.year = 2026;
    g.month = 12;
    g.day = 17;
    g.hh = 15;
    g.mm = 53;
    g.ss = 0;
    g.rmc_ms = 50000;
    CHECK_EQ(emg_stamp(&g, 50400, &d, &t), 0);          /* current: the GPS's */
    CHECK_EQ(d, 20261217);
    CHECK_EQ(t, 155300);
    CHECK_EQ(emg_stamp(&g, 52100, &d, &t), 0);          /* 2.1 s after its RMC: 2 s on */
    CHECK_EQ(t, 155302);
    /* the GPS gone quiet (out of sight, switched off): its last time,
     * carried on by the tick count */
    CHECK_EQ(emg_stamp(&g, 50000 + 65000, &d, &t), 1);
    CHECK_EQ(t, 155405);
    g.on = 0;
    CHECK_EQ(emg_stamp(&g, 51000, &d, &t), 1);
    /* past midnight, the month's and the year's end */
    g.day = 31;
    g.hh = 23;
    g.mm = 59;
    g.ss = 30;
    CHECK_EQ(emg_stamp(&g, 50000 + 45000, &d, &t), 1);
    CHECK_EQ(d, 20270101);
    CHECK_EQ(t, 15);
    g.year = 2028;
    g.month = 2;
    g.day = 28;
    CHECK_EQ(emg_stamp(&g, 50000 + 45000, &d, &t), 1);
    CHECK_EQ(d, 20280229);                              /* a leap year */
    g.year = 2027;
    CHECK_EQ(emg_stamp(&g, 50000 + 45000, &d, &t), 1);
    CHECK_EQ(d, 20270301);
    /* two days on */
    g.month = 6;
    g.day = 30;
    g.hh = 12;
    g.mm = g.ss = 0;
    CHECK_EQ(emg_stamp(&g, 50000 + 2 * 86400000u, &d, &t), 1);
    CHECK_EQ(d, 20270702);
    CHECK_EQ(t, 120000);
    /* nonsense from the receiver: no time */
    g.month = 13;
    CHECK_EQ(emg_stamp(&g, 51000, &d, &t), -1);
    g.month = 2;
    g.day = 30;
    CHECK_EQ(emg_stamp(&g, 51000, &d, &t), -1);
    g.day = 1;
    g.hh = 24;
    CHECK_EQ(emg_stamp(&g, 51000, &d, &t), -1);
    g.hh = 1;
    g.year = 2019;
    CHECK_EQ(emg_stamp(&g, 51000, &d, &t), -1);
    g.year = 2027;
    g.time_ok = 0;
    CHECK_EQ(emg_stamp(&g, 51000, &d, &t), -1);
}

/* ------------------------------------------------------------ the log */

static void test_log(void)
{
    struct sbx_emg_entry e;
    char t[256];
    int r, ok = 1;

    sbx_emg_log_set_call_in(W, "N0CALL");
    sbx_emg_log_clear_in(W);
    memset(&e, 0, sizeof e);
    e.date = 20261217;
    e.time = 155300;
    e.freq_hz = 146940000;
    e.kind = 0;
    e.station = "N0CALL";
    e.net = "TEST VHF";
    e.text = "Shelter 2";
    CHECK_EQ(sbx_emg_log_add_in(W, &e), 1);
    r = sbx_emg_log_text_in(W, 0, t, sizeof t);
    CHECK(r > 0 && r < (int)sizeof t && has(t, "N0CALL") && has(t, "TEST VHF") && has(t, "Shelter 2"));
    r = sbx_emg_log_adif_in(W, 0, t, sizeof t);
    CHECK(r > 0 && has(t, "<CALL:6>N0CALL") && has(t, "<EOR>"));
    r = sbx_emg_log_adif_header(t, sizeof t);
    CHECK(r > 0 && has(t, "<EOH>"));
    CHECK(r < EMG_ADIF_HEAD);                 /* fits emg_card.h's room for it */
    /* not a call sign: refused */
    e.station = "SHELTER";
    CHECK_EQ(sbx_emg_log_add_in(W, &e), -3);
    e.station = "N0CALL";
    /* full at 64: refused, never overwritten */
    for (int i = 1; i < 64; i++)
        ok &= sbx_emg_log_add_in(W, &e) == i + 1;
    CHECK(ok);
    CHECK_EQ(sbx_emg_log_add_in(W, &e), -4);
    CHECK_EQ(sbx_emg_log_count_in(W), 64);
    sbx_emg_log_clear_in(W);
    CHECK_EQ(sbx_emg_log_add_in(W, &e), 1);
    sbx_emg_log_clear_in(W);
}

/* the library's list and log in an area lent by the page (emg.h): none
 * attached, every call refuses and the glue's load says -1; attached, the
 * list is there; detached, the area is refused again (marked unused) */
static void test_lent(void)
{
    static const char good[] = "name,freq_hz,mode,tone,offset_hz,schedule\nLOCAL,146520000,FM,,,\n";
    uint32_t size = emg_work_size();
    struct sbx_emg_entry e;
    struct sbx_emg_net n;
    void *a = malloc(size), *small = malloc(size);

    CHECK(a != 0 && small != 0);
    CHECK_EQ(size, sbx_emg_work_size());
    CHECK(size > 0);
    CHECK(emg_work() == 0);
    CHECK_EQ(emg_work_attach(0), -1);                   /* NULL: not attached */
    CHECK(emg_work() == 0);
    CHECK_EQ(sbx_emg_work_init(small, size - 1), -2);   /* too small: refused */
    CHECK_EQ(sbx_emg_nets_count_in(small), SBX_EMG_BAD_WORK);
    CHECK_EQ(emg_nets_load((const uint8_t *)good, sizeof good - 1, 0), -1);     /* none: -1 */
    CHECK_EQ(sbx_emg_nets_count_in(W), SBX_EMG_BAD_WORK);
    CHECK_EQ(sbx_emg_net_get_in(W, 0, &n), SBX_EMG_BAD_WORK);
    memset(&e, 0, sizeof e);
    e.station = "K1ABC";
    CHECK_EQ(sbx_emg_log_add_in(W, &e), SBX_EMG_BAD_WORK);
    CHECK_EQ(emg_work_attach(a), 0);
    CHECK(emg_work() == a);
    CHECK_EQ(sbx_emg_nets_count_in(W), 0);              /* made empty */
    CHECK_EQ(sbx_emg_log_count_in(W), 0);
    CHECK_EQ(emg_nets_load((const uint8_t *)good, sizeof good - 1, 0), 1);
    CHECK_EQ(sbx_emg_nets_count_in(W), 1);
    CHECK_EQ(sbx_emg_net_get_in(W, 0, &n), 0);
    CHECK_EQ(n.freq_hz, 146520000u);
    CHECK(emg_work_detach() == a);
    CHECK(emg_work() == 0);
    CHECK(emg_work_detach() == 0);                      /* twice: nothing */
    CHECK_EQ(sbx_emg_nets_count_in(a), SBX_EMG_BAD_WORK);       /* done: refused */
    free(a);
    free(small);
}

int main(void)
{
#ifdef EMG_REAL_LIB
    printf("test_emg: on shackbox-modes' own emergency functions\n");
#else
    printf("test_emg: on the simulator's stand-in (sim/fake_emg.c): no PC build of shackbox-modes with them\n");
#endif
    test_lent();
    if (emg_work_attach(malloc(emg_work_size())))       /* the rest on an attached area */
        CHECK(!"attached");
    test_setting();
    test_trigger();
    test_confirm();
    test_enter_leave();
    test_nets();
    test_battery();
    test_stamp();
    test_log();
    return check_done("emg");
}
