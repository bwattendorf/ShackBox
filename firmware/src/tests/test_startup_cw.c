/* SET > Display > Start-up Morse (app/startup_cw.c) on MENU > DIGITAL >
 * MORSE's speaker line (app/morse_play.c), with shackbox-modes' own side
 * tone, its PC build, when that build has it (as test_morse), else the
 * simulator's stand-in (sim/fake_morse.c: the timing is then not checked,
 * and the test says so). The radio's side stood in for: the radio task's
 * 10 ms polls, the gui task's tenths, the DSP playing what it is sent.
 *
 * - the date rule: December 24 and 25 by the LOCAL date only (UTC + the
 *   offset), at the edges, across the UTC day, in other years, every
 *   quarter hour of Dec 20..29 at every offset against a plain day count;
 * - the text: the Morse set only, capitals; the default "HAPPY HOLIDAYS
 *   DE {MYCALL}" with SET > My Station's call put in, "HAPPY HOLIDAYS"
 *   with none; an edited text; the call never written into the settings;
 * - the decision: OFF, back from an app, no clock, not the date, AF 0,
 *   the headset alone, touched first;
 * - the greeting played: not before the radio is up and settled (the start
 *   not held: every poll returns at once), the marks and gaps of the text
 *   at 20 WPM at the CW pitch, then the receive audio back;
 * - stopped at once by a key/dial/touch, the PTT, the paddle, and a
 *   transmission, and not played again after;
 * - NEVER TRANSMITS: tx_guard (the real one) sees no request (no note, no
 *   source keyed), radio_tx_ask is never called, radio_tx.on is never set
 *   by it, and the library's transmit keyer stays idle throughout. */
#include <stdio.h>
#include <stdlib.h>
#include "rtos.h"
#include "host.h"
#include "dials.h"
#include "input.h"
#include "keys.h"
#include "../app/morse_play.c"
#include "../app/startup_cw.c"
#include "tx_guard.h"

/* ---- the radio's side, stood in for */
struct radio_state radio;
struct radio_tx_state radio_tx;
struct radio_keyer radio_key;
struct gps_state gps;
volatile int radio_want_tx = -1, radio_tx_hold, radio_tx_end, radio_tx_digital;
volatile int radio_hold, radio_held, radio_want_dsp_flash;
int dsp_from_sd;
static int dsp_replay, replay_on, ahead_ms, from_app, bt_alone, offset_q, asks;
static int16_t heard[48000 * 20];       /* the sound sent, 48 kHz */
static uint32_t heard_n;

int remote_local(void) { return 1; }
int same_text(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if ((*a | 0x20) != (*b | 0x20))
            return 0;
    return *a == *b;
}

void radio_tx_ask(int seconds, int src)  /* the transmit request: never ours */
{
    (void)seconds, (void)src;
    asks++;
}

void log_write(enum log_level level, const char *tag, const char *fmt, ...)
{
    (void)level, (void)tag, (void)fmt;
}

void radio_replay_audio(int on) { dsp_replay = on; }
int replay_playing(void) { return replay_on; }
void play_audio_start(void) {}
int play_ahead_ms(void) { return ahead_ms; }
int play_audio_put(const int16_t *s, int n)
{
    for (int i = 0; i < n && heard_n < sizeof heard / sizeof heard[0]; i++)
        heard[heard_n++] = s[i];
    ahead_ms += n / 48;
    return n;
}
int apps_back(struct handover *h) { (void)h; return from_app; }
int radio_af_is_bt(void) { return bt_alone; }
int tz_clock_offset_q(void) { return offset_q; }
static int tz_known = 1;
int tz_clock_known(void) { return tz_known; }
extern struct utc_now utc_stub;         /* the clock chip (tests/host/utc_stub.c): none but in test_chip */

static struct settings set_now;          /* rtos/settings.c, stood in for */
void settings_get(struct settings *s) { *s = set_now; }
void settings_set(const struct settings *s) { set_now = *s; }

#ifdef MORSE_REAL_LIB
int sbx_cw_ptt(void);                   /* the library's transmit keyer (shackbox_cw.h) */
int sbx_cw_busy(void);
#endif

/* ---- time: the radio task's 10 ms poll (the DSP playing 10 ms of what it
 * has), the gui task's tenth; the GPS's time kept current while @clock */
static uint32_t now = 1000;
static int clock_on, tx_seen;

static void no_transmit(void)
{
    char t[64];

    if (tx_guard_note(t, sizeof t))
        tx_seen = 1;                    /* tx_guard asked about a transmission */
    tx_seen |= tx_guard_keyed_src() != -1 || asks != 0 || radio_want_tx != -1;
#ifdef MORSE_REAL_LIB
    tx_seen |= sbx_cw_ptt() != 0 || sbx_cw_busy() != 0;
#endif
}

static void run_ms(int ms)
{
    for (int i = 0; i < ms; i += 10) {
        now += 10;
        if (clock_on)
            gps.rmc_ms = now;
        morse_play_poll();
        ahead_ms = ahead_ms > 10 ? ahead_ms - 10 : 0;
        if (now % 100 == 0)
            startup_cw_poll(now);       /* the gui task's tenth: returns at once */
        no_transmit();
    }
}

static void power_up(int y, int mo, int d, int hh, int mm)
{
    memset(&sc, 0, sizeof sc);
    memset(&radio, 0, sizeof radio);
    memset(&gps, 0, sizeof gps);
    morse_play_stop();
    run_ms(1000);                       /* the line quiet again */
    from_app = bt_alone = offset_q = 0;
    radio_tx.on = 0;
    radio_key.pitch = 650;
    gps.on = 1;
    gps.time_ok = clock_on = 1;
    gps.year = y, gps.month = mo, gps.day = d, gps.hh = hh, gps.mm = mm;
    heard_n = 0;
}

static void radio_up(void)
{
    radio.hz = 7030000;
    radio.volume = 100;
}

/* ------------------------------------------------------------ the date */

/* the reference: days since 2000-01-01 of a date (2000..2099), plainly */
static int day_no(int y, int mo, int d)
{
    static const int mdays[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    int n = 0;

    for (int k = 2000; k < y; k++)
        n += k % 4 ? 365 : 366;
    for (int k = 1; k < mo; k++)
        n += mdays[k - 1] + (k == 2 && y % 4 == 0);
    return n + d - 1;
}

static const struct input_event a_key = { .type = INPUT_KEY, .id = KEY_EXIT, .value = 1 };
static const struct input_event af_turn = { .type = INPUT_DIAL, .id = DIAL_AF, .value = 1 };
static const struct input_event multi_turn = { .type = INPUT_DIAL, .id = DIAL_MULTI, .value = 1 };

static void test_date(void)
{
    /* the edges, UTC itself */
    CHECK(!startup_cw_date_ok(2026, 12, 23, 23, 59, 0));
    CHECK(startup_cw_date_ok(2026, 12, 24, 0, 0, 0));
    CHECK(startup_cw_date_ok(2026, 12, 24, 12, 0, 0));
    CHECK(startup_cw_date_ok(2026, 12, 25, 23, 59, 0));
    CHECK(startup_cw_date_ok(2026, 12, 26, 0, 0, 0));       /* to New Year's Day (Bruce 2026-12-25) */
    CHECK(startup_cw_date_ok(2026, 12, 31, 23, 59, 0));
    CHECK(startup_cw_date_ok(2027, 1, 1, 23, 59, 0));
    CHECK(!startup_cw_date_ok(2027, 1, 2, 0, 0, 0));
    /* -05:00 (-20 quarter hours): the local date, not UTC's */
    CHECK(startup_cw_date_ok(2027, 1, 2, 3, 0, -20));       /* Jan 1 22:00 local */
    CHECK(startup_cw_date_ok(2027, 1, 1, 3, 0, -20));       /* Dec 31 22:00 local */
    CHECK(!startup_cw_date_ok(2026, 12, 24, 2, 0, -20));    /* Dec 23 21:00 local */
    CHECK(!startup_cw_date_ok(2026, 12, 24, 4, 59, -20));   /* Dec 23 23:59 */
    CHECK(startup_cw_date_ok(2026, 12, 24, 5, 0, -20));     /* Dec 24 00:00 */
    CHECK(startup_cw_date_ok(2027, 1, 2, 4, 59, -20));      /* Jan 1 23:59 */
    CHECK(!startup_cw_date_ok(2027, 1, 2, 5, 0, -20));      /* Jan 2 00:00 */
    /* +05:30 (22) and +14:00 (56): local Dec 24 starts on UTC's Dec 23 */
    CHECK(!startup_cw_date_ok(2026, 12, 23, 18, 29, 22));
    CHECK(startup_cw_date_ok(2026, 12, 23, 18, 30, 22));
    CHECK(startup_cw_date_ok(2027, 1, 1, 18, 29, 22));
    CHECK(!startup_cw_date_ok(2027, 1, 1, 18, 30, 22));
    CHECK(startup_cw_date_ok(2026, 12, 31, 18, 30, 22));    /* Jan 1 00:00 local */
    CHECK(startup_cw_date_ok(2026, 12, 23, 10, 0, 56));
    CHECK(!startup_cw_date_ok(2026, 12, 23, 9, 59, 56));
    /* other years, other months */
    for (int y = 2000; y <= 2099; y += 7) {
        CHECK(startup_cw_date_ok(y, 12, 24, 12, 0, 0));
        CHECK(startup_cw_date_ok(y, 12, 25, 12, 0, 0));
        CHECK(!startup_cw_date_ok(y, 12, 23, 12, 0, 0));
        CHECK(startup_cw_date_ok(y, 12, 26, 12, 0, 0));
        CHECK(startup_cw_date_ok(y, 1, 1, 12, 0, 0));
        CHECK(!startup_cw_date_ok(y, 1, 2, 12, 0, 0));
        CHECK(!startup_cw_date_ok(y, 2, 1, 12, 0, 0));
        CHECK(!startup_cw_date_ok(y, 12, 1, 12, 0, 0));
        CHECK(!startup_cw_date_ok(y, 11, 24, 12, 0, 0));
        CHECK(!startup_cw_date_ok(y, 1, 25, 12, 0, 0));
        CHECK(startup_cw_date_ok(y, 12, 31, 23, 0, 4));    /* New Year */
    }
    /* not a date: no */
    CHECK(!startup_cw_date_ok(1999, 12, 24, 12, 0, 0));
    CHECK(!startup_cw_date_ok(2026, 13, 24, 12, 0, 0));
    CHECK(!startup_cw_date_ok(2026, 12, 0, 12, 0, 0));
    CHECK(!startup_cw_date_ok(2026, 12, 24, 24, 0, 0));
    CHECK(!startup_cw_date_ok(2026, 12, 24, 12, 60, 0));
    CHECK(!startup_cw_date_ok(2026, 12, 24, 12, 0, 65));
    /* every quarter hour of UTC's Dec 20..Jan 5, every offset -14..+14 h,
     * 2026 and 2028 (a leap year), against a plain day count */
    for (int y = 2026; y <= 2028; y += 2)
        for (int d = 20; d <= 36; d++)     /* 32: January 1 */
            for (int m = 0; m < 1440; m += 15)
                for (int q = -56; q <= 56; q++) {
                    int ty = d > 31 ? y + 1 : y, tm = d > 31 ? 1 : 12, td = d > 31 ? d - 31 : d;
                    int abs_m = day_no(ty, tm, td) * 1440 + m + q * 15;
                    int ld = abs_m >= 0 ? abs_m / 1440 : -1;
                    int want = ld >= day_no(y, 12, 24) && ld <= day_no(y + 1, 1, 1);

                    if (startup_cw_date_ok(ty, tm, td, m / 60, m % 60, q) != want) {
                        CHECK_EQ(startup_cw_date_ok(ty, tm, td, m / 60, m % 60, q), want);
                        printf("  %d-12-%d %02d:%02d UTC, offset %d q\n", y, d, m / 60, m % 60, q);
                        return;
                    }
                }
}

/* ------------------------------------------------------------ the text */

static void set_call(struct settings *s, const char *ft8, const char *my)
{
    memset(s->ft8_call, 0, sizeof s->ft8_call);
    memset(s->my_call, 0, sizeof s->my_call);
    memcpy(s->ft8_call, ft8, strlen(ft8));
    memcpy(s->my_call, my, strlen(my));
}

static void test_text(void)
{
    struct settings s;
    char t[STARTUP_CW_PLAY_MAX + 1];

    CHECK_EQ(startup_cw_clean("merry christmas 73", t, sizeof t), 18);
    CHECK_STR(t, "MERRY CHRISTMAS 73");
    startup_cw_clean("  ho  ho#ho  ", t, sizeof t);
    CHECK_STR(t, "HO HOHO");                /* # is not Morse: left out; spaces single, trimmed */
    startup_cw_clean("cq de k1abc/p ?", t, sizeof t);
    CHECK_STR(t, "CQ DE K1ABC/P ?");
    startup_cw_clean("happy holidays de {mycall}", t, sizeof t);
    CHECK_STR(t, "HAPPY HOLIDAYS DE {MYCALL}"); /* the token kept, in capitals */
    startup_cw_clean("A{B}C {MYCAL", t, sizeof t);
    CHECK_STR(t, "ABC MYCAL");              /* braces not of the token: out */
    CHECK_EQ(startup_cw_clean("ABCDEFGHIJ", t, 5), 4);  /* @size - 1 at most */
    CHECK_STR(t, "ABCD");
    CHECK_EQ(startup_cw_clean("AB {MYCALL}", t, 8), 2); /* never half a token */
    CHECK_STR(t, "AB");
    CHECK_EQ(startup_cw_clean("###", t, sizeof t), 0);

    /* the default (all 0): the call put in; ft8_call first, as KEYER's */
    memset(&s, 0, sizeof s);
    set_call(&s, "K1ABC", "N0CALL");
    startup_cw_text(&s, t, sizeof t);
    CHECK_STR(t, "HAPPY HOLIDAYS DE K1ABC");
    set_call(&s, "", "n0call");
    startup_cw_text(&s, t, sizeof t);
    CHECK_STR(t, "HAPPY HOLIDAYS DE N0CALL");
    /* no call: no dangling DE */
    set_call(&s, "", "");
    startup_cw_text(&s, t, sizeof t);
    CHECK_STR(t, "HAPPY HOLIDAYS");
    startup_cw_stored(&s, t, sizeof t);
    CHECK_STR(t, "HAPPY HOLIDAYS DE {MYCALL}");    /* for the keyboard: the token */

    /* an edited text, kept with its token, the call put in only to play */
    set_call(&s, "K1ABC", "");
    startup_cw_store(&s, "merry xmas de {mycall} 73");
    CHECK_STR(s.startup_cw_text, "MERRY XMAS DE {MYCALL} 73");
    for (int i = 0; s.startup_cw_text[i]; i++)
        CHECK(memcmp(s.startup_cw_text + i, "K1ABC", 5));  /* the call not written in */
    startup_cw_text(&s, t, sizeof t);
    CHECK_STR(t, "MERRY XMAS DE K1ABC 73");
    set_call(&s, "", "");
    startup_cw_text(&s, t, sizeof t);
    CHECK_STR(t, "MERRY XMAS 73");          /* no call: the DE goes with the token */
    /* a text without the token: as typed */
    startup_cw_store(&s, "Ho ho ho");
    CHECK_STR(s.startup_cw_text, "HO HO HO");
    set_call(&s, "K1ABC", "");
    startup_cw_text(&s, t, sizeof t);
    CHECK_STR(t, "HO HO HO");
    /* the default typed back, or nothing left: kept as "" (the default) */
    startup_cw_store(&s, "happy holidays de {MYCALL}");
    CHECK_EQ(s.startup_cw_text[0], 0);
    startup_cw_store(&s, "##");
    CHECK_EQ(s.startup_cw_text[0], 0);
    /* 30 characters kept at most */
    startup_cw_store(&s, "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789");
    CHECK_EQ((int)strlen(s.startup_cw_text), 30);
    /* the token alone and no call: the fallback */
    startup_cw_store(&s, "{MYCALL}");
    set_call(&s, "", "");
    startup_cw_text(&s, t, sizeof t);
    CHECK_STR(t, "HAPPY HOLIDAYS");
    /* a call with braces in it never makes a token */
    set_call(&s, "K1{B}C", "");
    startup_cw_mycall(&s, t, sizeof t);
    CHECK_STR(t, "K1 B C");
}

/* ------------------------------------------------------------ the decision */

static void test_decide(void)
{
    struct startup_cw_in in = { 0 };

    in.af = 100;
    in.clock_ok = 1;
    in.year = 2026, in.month = 12, in.day = 24, in.hh = 15;
    CHECK_EQ(startup_cw_why_not(&in), SCW_PLAY);
    in.setting = STARTUP_CW_ON;
    CHECK_EQ(startup_cw_why_not(&in), SCW_PLAY);
    in.setting = STARTUP_CW_OFF;
    CHECK_EQ(startup_cw_why_not(&in), SCW_OFF);
    in.setting = 0;
    in.from_app = 1;
    CHECK_EQ(startup_cw_why_not(&in), SCW_APP);
    in.from_app = 0;
    in.touched = 1;
    CHECK_EQ(startup_cw_why_not(&in), SCW_TOUCHED);
    in.touched = 0;
    in.clock_ok = 0;
    CHECK_EQ(startup_cw_why_not(&in), SCW_NO_CLOCK);
    in.clock_ok = 1;
    in.day = 23;
    CHECK_EQ(startup_cw_why_not(&in), SCW_NOT_XMAS);
    in.day = 25;
    in.af = 0;
    CHECK_EQ(startup_cw_why_not(&in), SCW_MUTED);
    in.af = 1;
    in.headset_only = 1;
    CHECK_EQ(startup_cw_why_not(&in), SCW_HEADSET);
    for (int w = SCW_PLAY; w <= SCW_BUSY; w++)
        CHECK(startup_cw_why_text(w)[0] != '?');
}

/* ------------------------------------------------------------ playing */

#ifdef MORSE_REAL_LIB
/* the sound as 1 ms steps, on when its peak is over half the level */
static int steps(uint8_t *on, int max)
{
    int n = 0;

    for (uint32_t i = 0; i + 48 <= heard_n && n < max; i += 48) {
        int peak = 0;

        for (int k = 0; k < 48; k++)
            peak = abs(heard[i + k]) > peak ? abs(heard[i + k]) : peak;
        on[n++] = peak > STARTUP_CW_VOLUME * MORSE_PLAY_LEVEL / 2;
    }
    return n;
}

static const char *code(char c)
{
    static const char *const letters[26] = {
        ".-", "-...", "-.-.", "-..", ".", "..-.", "--.", "....", "..", ".---", "-.-", ".-..", "--",
        "-.", "---", ".--.", "--.-", ".-.", "...", "-", "..-", "...-", ".--", "-..-", "-.--", "--..",
    };
    static const char *const digits[10] = {
        "-----", ".----", "..---", "...--", "....-", ".....", "-....", "--...", "---..", "----.",
    };

    return c >= 'A' && c <= 'Z' ? letters[c - 'A'] : c >= '0' && c <= '9' ? digits[c - '0'] : "";
}

/* @text's marks and gaps in dots: marks 1 or 3, gaps 1, 3 or 7 */
static int expect(const char *text, int *run, int max)
{
    int n = 0;

    for (const char *p = text; *p && n < max; p++) {
        if (*p == ' ')
            continue;
        if (p != text)
            run[n++] = -(p[-1] == ' ' ? 7 : 3);
        for (const char *e = code(*p); *e && n < max; e++) {
            if (e != code(*p))
                run[n++] = -1;
            run[n++] = *e == '-' ? 3 : 1;
        }
    }
    return n;
}
#endif

static void test_play(void)
{
    static uint8_t on[20000];
    int run[400], n_run, n, first = -1, last = -1, k, bad = 0, unit = 1200 / STARTUP_CW_WPM;
    struct settings s;

    power_up(2026, 12, 24, 15, 0);
    settings_get(&s);
    set_call(&s, "K1ABC", "");
    s.startup_cw = 0;                   /* the default: ON */
    memset(s.startup_cw_text, 0, sizeof s.startup_cw_text);
    settings_set(&s);
    run_ms(3000);                       /* the radio not up: nothing */
    CHECK_EQ(startup_cw_state(), SCW_S_WAIT);
    CHECK_EQ(heard_n, 0);
    radio_up();
    run_ms(STARTUP_CW_SETTLE_MS - 200); /* settling: nothing yet */
    CHECK_EQ(startup_cw_state(), SCW_S_WAIT);
    CHECK_EQ(heard_n, 0);
    run_ms(400);
    CHECK_EQ(startup_cw_state(), SCW_S_PLAYING);
    CHECK(morse_play_greeting());
    CHECK(dsp_replay);                  /* the speaker line: the replay's, receive audio */
    CHECK_EQ(r.t.pitch, 650);           /* the CW pitch setting */
    CHECK_EQ(r.t.wpm, 20);
    run_ms(20000);                      /* "HAPPY HOLIDAYS DE K1ABC" at 20 WPM, and the line given back */
    CHECK_EQ(startup_cw_state(), SCW_S_DONE);
    CHECK_EQ(startup_cw_last_why(), SCW_PLAY);
    CHECK(!morse_play_greeting());
    CHECK(!dsp_replay);                 /* the receive audio back */
#ifdef MORSE_REAL_LIB
    /* the timing: each mark and gap, 1 ms steps, against the text */
    n = steps(on, sizeof on);
    n_run = expect("HAPPY HOLIDAYS DE K1ABC", run, 400);
    for (int i = 0; i < n; i++)
        if (on[i]) {
            if (first < 0)
                first = i;
            last = i;
        }
    CHECK(first >= 0);
    k = 0;
    for (int i = first; i <= last && k < n_run;) {
        int j = i, len, want;

        while (j <= last && on[j] == on[i])
            j++;
        len = j - i;
        want = abs(run[k]) * unit;
        if ((run[k] > 0) != on[i] || abs(len - want) > 3) {
            if (!bad++)
                printf("  run %d: %s %d ms, %d ms wanted\n", k, on[i] ? "mark" : "gap", len, want);
        }
        k++;
        i = j;
    }
    CHECK_EQ(bad, 0);
    CHECK_EQ(k, n_run);
    {
        int dots = 0;

        for (int i = 0; i < n_run; i++)
            dots += abs(run[i]);
        CHECK(abs((last - first + 1) - dots * unit) <= 4);
        printf("  \"HAPPY HOLIDAYS DE K1ABC\": %d marks and gaps, %d ms (%d dots at %d WPM), pitch 650 Hz\n",
               n_run, last - first + 1, dots, STARTUP_CW_WPM);
    }
#else
    (void)on, (void)run, (void)n_run, (void)n, (void)first, (void)last, (void)k, (void)bad, (void)unit;
    printf("test_startup_cw: shackbox-modes' PC build with the side tone not found: the timing not checked\n");
#endif
    run_ms(60000);                      /* once only */
    CHECK_EQ(startup_cw_state(), SCW_S_DONE);
}

/* playing for @ms, then @how stops it: the sound ends within a poll and the
 * edge; not again */
static void stop_by(int how)
{
    uint32_t at;

    power_up(2026, 12, 25, 20, 0);
    radio_up();
    run_ms(STARTUP_CW_SETTLE_MS + 1500);
    CHECK_EQ(startup_cw_state(), SCW_S_PLAYING);
    switch (how) {
    case 0: startup_cw_input(&a_key); break;                  /* a key, dial or touch (show_input) */
    case 1: morse_play_cut(); break;                    /* the PTT (main.c: radio_ptt_held) */
    case 2: CHECK_EQ(morse_play_paddle(1, 1), 1); break; /* the paddle: passed on, as ever */
    case 3: radio_tx.on = 1; break;                     /* transmitting (some other way) */
    }
    at = heard_n;
    run_ms(10);
    run_ms(100);
    CHECK(!morse_play_greeting());
    CHECK_EQ(startup_cw_state(), SCW_S_DONE);
    {   /* at most the 30 ms kept ahead and the 5 ms edge sound after */
        int loud = 0;

        for (uint32_t i = at + 48 * 40; i < heard_n; i++)
            loud |= abs(heard[i]) > 100;
        CHECK(!loud);
    }
    radio_tx.on = 0;
    at = heard_n;
    run_ms(20000);                      /* not again */
    CHECK_EQ(startup_cw_state(), SCW_S_DONE);
    for (uint32_t i = at; i < heard_n; i++)
        if (heard[i]) {
            CHECK(!"sound after it was stopped");
            break;
        }
    CHECK(!dsp_replay);
}

/* the clock chip's date (app/utc_clock.h), no GPS time yet */
static void test_chip(void)
{
    /* the rule: UTC with the zone known is as the GPS's */
    CHECK(startup_cw_chip_ok(timeset_unix_of(2026, 12, 24, 5, 0, 0), 0, 1, -20));
    CHECK(!startup_cw_chip_ok(timeset_unix_of(2026, 12, 24, 4, 59, 0), 0, 1, -20));
    CHECK(startup_cw_chip_ok(timeset_unix_of(2027, 1, 2, 4, 59, 0), 0, 1, -20));
    CHECK(!startup_cw_chip_ok(timeset_unix_of(2027, 1, 2, 5, 0, 0), 0, 1, -20));
    /* the chip UTC or local, not known which: inside by both */
    CHECK(startup_cw_chip_ok(timeset_unix_of(2026, 12, 24, 5, 0, 0), 1, 1, -20));
    CHECK(!startup_cw_chip_ok(timeset_unix_of(2026, 12, 24, 4, 59, 0), 1, 1, -20));    /* the 23rd, were it UTC */
    CHECK(!startup_cw_chip_ok(timeset_unix_of(2027, 1, 2, 4, 0, 0), 1, 1, -20));       /* the 2nd, were it local */
    CHECK(startup_cw_chip_ok(timeset_unix_of(2027, 1, 1, 23, 59, 59), 1, 1, -20));
    CHECK(!startup_cw_chip_ok(timeset_unix_of(2026, 12, 23, 23, 0, 0), 1, 1, 22));     /* the 23rd, were it local */
    CHECK(startup_cw_chip_ok(timeset_unix_of(2026, 12, 24, 0, 0, 0), 1, 1, 22));
    CHECK(!startup_cw_chip_ok(timeset_unix_of(2027, 1, 1, 18, 30, 0), 1, 1, 22));
    /* the zone not known (Auto, no fix yet): inside in all of them */
    for (int raw = 0; raw < 2; raw++) {
        CHECK(!startup_cw_chip_ok(timeset_unix_of(2026, 12, 24, 11, 59, 0), raw, 0, 0));
        CHECK(startup_cw_chip_ok(timeset_unix_of(2026, 12, 24, 12, 0, 0), raw, 0, 0));
        CHECK(startup_cw_chip_ok(timeset_unix_of(2026, 12, 31, 23, 0, 0), raw, 0, 0));
        CHECK(startup_cw_chip_ok(timeset_unix_of(2027, 1, 1, 9, 59, 0), raw, 0, 0));
        CHECK(!startup_cw_chip_ok(timeset_unix_of(2027, 1, 1, 10, 0, 0), raw, 0, 0));
        CHECK(!startup_cw_chip_ok(timeset_unix_of(2027, 7, 1, 12, 0, 0), raw, 0, 0));
    }

    /* played as soon as the radio is up and settled, the GPS silent */
    for (int k = 0; k < 4; k++) {
        power_up(2026, 12, 25, 12, 0);
        gps.time_ok = clock_on = 0;
        tz_known = k & 1;
        utc_stub.src = k & 2 ? UTC_CHIP_RAW : UTC_CHIP;
        utc_stub.unix_s = timeset_unix_of(2026, 12, 25, 12, 0, 0);
        radio_up();
        run_ms(STARTUP_CW_SETTLE_MS - 200);
        CHECK_EQ(startup_cw_state(), SCW_S_WAIT);
        run_ms(400);
        CHECK_EQ(startup_cw_state(), SCW_S_PLAYING);
        startup_cw_input(&a_key);
    }
    tz_known = 1;
    /* a date at the edge is not enough: the GPS is waited for, as ever */
    power_up(2026, 12, 24, 5, 0);
    gps.time_ok = clock_on = 0;
    offset_q = -20;
    utc_stub.src = UTC_CHIP_RAW;
    utc_stub.unix_s = timeset_unix_of(2026, 12, 24, 0, 0, 5);  /* the chip: local time */
    radio_up();
    run_ms(20000);
    CHECK_EQ(startup_cw_state(), SCW_S_WAIT);
    CHECK_EQ(heard_n, 0);
    gps.time_ok = clock_on = 1;
    run_ms(500);
    CHECK_EQ(startup_cw_state(), SCW_S_PLAYING);
    startup_cw_input(&a_key);
    /* the GPS says another date than the chip: the GPS's */
    power_up(2026, 6, 1, 12, 0);
    utc_stub.src = UTC_CHIP;
    utc_stub.unix_s = timeset_unix_of(2026, 12, 25, 12, 0, 0);
    radio_up();
    run_ms(STARTUP_CW_SETTLE_MS + 500);
    CHECK_EQ(startup_cw_last_why(), SCW_NOT_XMAS);
    CHECK_EQ(heard_n, 0);
    memset(&utc_stub, 0, sizeof utc_stub);
}

static void test_left_out(void)
{
    struct settings s;

    /* not the date */
    power_up(2026, 12, 23, 12, 0);
    radio_up();
    run_ms(30000);
    CHECK_EQ(startup_cw_last_why(), SCW_NOT_XMAS);
    CHECK_EQ(heard_n, 0);
    /* UTC Dec 24 02:00 at -05:00: Dec 23 here */
    power_up(2026, 12, 24, 2, 0);
    radio_up();
    offset_q = -20;
    run_ms(30000);
    CHECK_EQ(startup_cw_last_why(), SCW_NOT_XMAS);
    /* UTC Dec 26 03:00 at -05:00: Dec 25 here: plays */
    power_up(2026, 12, 26, 3, 0);
    radio_up();
    offset_q = -20;
    run_ms(STARTUP_CW_SETTLE_MS + 500);
    CHECK_EQ(startup_cw_state(), SCW_S_PLAYING);
    startup_cw_input(&a_key);
    /* no clock at all: waited for, then left out, silent */
    power_up(2026, 12, 24, 12, 0);
    gps.time_ok = clock_on = 0;
    radio_up();
    run_ms(STARTUP_CW_CLOCK_WAIT_MS - 500);
    CHECK_EQ(startup_cw_state(), SCW_S_WAIT);
    run_ms(1000);
    CHECK_EQ(startup_cw_last_why(), SCW_NO_CLOCK);
    CHECK_EQ(heard_n, 0);
    /* a clock gone stale (the GPS lost): no */
    power_up(2026, 12, 24, 12, 0);
    clock_on = 0;
    gps.rmc_ms = now - 10000;           /* the last time heard 10 s ago */
    radio_up();
    run_ms(STARTUP_CW_CLOCK_WAIT_MS + 3000);
    CHECK_EQ(startup_cw_last_why(), SCW_NO_CLOCK);
    /* the clock in time (a GPS fix 10 s after): plays */
    power_up(2026, 12, 24, 12, 0);
    gps.time_ok = clock_on = 0;
    radio_up();
    run_ms(10000);
    gps.time_ok = clock_on = 1;
    run_ms(500);
    CHECK_EQ(startup_cw_state(), SCW_S_PLAYING);
    startup_cw_input(&a_key);
    /* the AF knob, before it and while it plays: the volume, no more (HW
     * 2026-12-25: turned up to hear it, it stopped); another dial stops it */
    power_up(2026, 12, 25, 20, 0);
    radio_up();
    startup_cw_input(&af_turn);
    run_ms(STARTUP_CW_SETTLE_MS + 500);
    CHECK_EQ(startup_cw_state(), SCW_S_PLAYING);
    startup_cw_input(&af_turn);
    run_ms(200);
    CHECK_EQ(startup_cw_state(), SCW_S_PLAYING);
    CHECK(morse_play_greeting());
    startup_cw_input(&multi_turn);
    CHECK_EQ(startup_cw_state(), SCW_S_DONE);
    /* AF 0, the headset alone, back from an app, touched first, OFF */
    power_up(2026, 12, 24, 12, 0);
    radio_up();
    radio.volume = 0;
    run_ms(STARTUP_CW_SETTLE_MS + 500);
    CHECK_EQ(startup_cw_last_why(), SCW_MUTED);
    power_up(2026, 12, 24, 12, 0);
    radio_up();
    bt_alone = 1;
    run_ms(STARTUP_CW_SETTLE_MS + 500);
    CHECK_EQ(startup_cw_last_why(), SCW_HEADSET);
    power_up(2026, 12, 24, 12, 0);
    radio_up();
    from_app = 1;
    run_ms(STARTUP_CW_SETTLE_MS + 500);
    CHECK_EQ(startup_cw_last_why(), SCW_APP);
    power_up(2026, 12, 24, 12, 0);
    radio_up();
    run_ms(1000);
    startup_cw_input(&a_key);
    run_ms(STARTUP_CW_SETTLE_MS);
    CHECK_EQ(startup_cw_last_why(), SCW_TOUCHED);
    power_up(2026, 12, 24, 12, 0);
    settings_get(&s);
    s.startup_cw = STARTUP_CW_OFF;
    settings_set(&s);
    radio_up();
    run_ms(STARTUP_CW_SETTLE_MS + 500);
    CHECK_EQ(startup_cw_last_why(), SCW_OFF);
    CHECK_EQ(heard_n, 0);
    s.startup_cw = 0;
    settings_set(&s);
    /* the MORSE page open: the trainer keeps the line */
    power_up(2026, 12, 24, 12, 0);
    morse_play_open(1);
    radio_up();
    run_ms(STARTUP_CW_SETTLE_MS + 500);
    CHECK_EQ(startup_cw_last_why(), SCW_BUSY);
    morse_play_open(0);
    CHECK(!dsp_replay);
}

int main(void)
{
    tx_guard_init();
    test_date();
    test_text();
    test_decide();
    test_play();
    for (int how = 0; how < 4; how++)
        stop_by(how);
    test_chip();
    test_left_out();
    CHECK(!tx_seen);                    /* tx_guard asked nothing, nothing keyed, ever */
    CHECK_EQ(asks, 0);
    CHECK_EQ(radio_want_tx, -1);
    return check_done("test_startup_cw");
}
