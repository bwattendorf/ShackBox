/* VOX (#118): drivers/vox.c's decision, polled every 10 ms as radio.c's
 * radio_poll() does, with a reading from the SHARC every 4th poll (its
 * VOX word takes every 4th status answer while VOX is on, dsp/status.c),
 * and with tx_guard.c's own answers where radio.c asks them (the end:
 * the TOT's cut, as radio.c tx_poll turns VOX OFF after it).
 *
 * Before: no VOX at all (the VOX key refused, radio_ui.c key_vox).
 *
 * Checked: OFF at power-on and after vox_init, never keys while OFF; ON
 * refused with Transmit OFF and outside the voice modes; noise under the
 * threshold never keys (every VOX GAIN, 10 minutes each); one click never
 * keys, speech does within VOX_ATTACK_N readings; the threshold from VOX
 * GAIN (-10 .. -50 dBFS, 50 % at -30); keyed, it lets go after VOX DELAY
 * of quiet (each delay 0.0 .. 2.0 s), not in a gap shorter than it, and
 * holds within VOX_HYST of the threshold; ANTI VOX blocks the speaker's
 * sound picked up by the microphone and lets speech over it through, and
 * off (0 %) it does not; no reading (no DSP of ours, a stopped link): never
 * keys, a VOX transmission lets go and VOX goes OFF; turned off from
 * outside: lets go at once; the TOT cuts a VOX transmission and VOX is
 * then OFF, so the same sound does not key it again; the saved bytes. */
#include "host.h"
#include "lib.h"
#include "../drivers/tx_guard.c"
#include "../drivers/vox.c"

#define MHZ(x) ((uint32_t)((x) * 1000000.0 + 0.5))
#define POLL_MS 10
#define READ_EVERY 4                    /* polls a reading */

static unsigned long long seed = 88172645463325252ull;

static unsigned rnd(unsigned n)
{
    seed ^= seed << 13;
    seed ^= seed >> 7;
    seed ^= seed << 17;
    return (unsigned)(seed >> 33) % n;
}

/* the radio task's side: keyed by VOX or not, as radio.c's by_vox */
static int keyed, polls;

/* one poll; a reading of @mic, @spk on every READ_EVERY'th. The answer */
static int poll(int mic, int spk)
{
    int a;

    if (polls++ % READ_EVERY == 0)
        vox_levels(mic, spk);
    a = vox_poll(POLL_MS, keyed);
    if (a == VOX_KEY)
        keyed = 1;
    else if (a == VOX_UNKEY)
        keyed = 0;
    return a;
}

/* @ms of polls at @mic, @spk: how many key-ups */
static int run(uint32_t ms, int mic, int spk)
{
    int n = 0;

    for (uint32_t t = 0; t < ms; t += POLL_MS)
        n += poll(mic, spk) == VOX_KEY;
    return n;
}

static void fresh_on(void)
{
    vox_init();
    keyed = 0;
    polls = 0;
    CHECK_EQ(vox_set_on(1, 1, 1), 0);
    CHECK(vox_on());
}

static void off_at_start(void)
{
    vox_init();
    keyed = 0;
    CHECK(!vox_on());
    CHECK_EQ(run(5000, VOX_LEVEL_FULL, 0), 0);  /* the loudest: nothing while OFF */
    CHECK(!keyed);
    /* ON refused: Transmit OFF, a mode VOX does not key */
    CHECK_EQ(vox_set_on(1, 0, 1), TXG_TX_OFF);
    CHECK(!vox_on());
    CHECK_EQ(vox_set_on(1, 1, 0), TXG_VOX_MODE);
    CHECK(!vox_on());
    CHECK_EQ(run(5000, VOX_LEVEL_FULL, 0), 0);
    /* ON, then vox_init (power-on again): OFF */
    CHECK_EQ(vox_set_on(1, 1, 1), 0);
    CHECK(vox_on());
    vox_init();
    CHECK(!vox_on());
    CHECK_EQ(vox_gain(), VOX_GAIN_DEFAULT);
    CHECK_EQ(vox_anti(), VOX_ANTI_DEFAULT);
    CHECK_EQ(vox_delay(), VOX_DELAY_DEFAULT);
}

static void thresholds(void)
{
    CHECK_EQ(vox_threshold(0), 255 - 20);       /* -10 dBFS */
    CHECK_EQ(vox_threshold(50), 255 - 60);      /* -30 dBFS, stock's default */
    CHECK_EQ(vox_threshold(100), 255 - 100);    /* -50 dBFS */
    for (int g = 1; g <= 100; g++)
        CHECK(vox_threshold(g) <= vox_threshold(g - 1));    /* more gain, more sensitive */
    CHECK_EQ(vox_threshold(-5), vox_threshold(0));
    CHECK_EQ(vox_threshold(500), vox_threshold(100));
    CHECK_EQ(vox_anti_offset(1), -59);
    CHECK_EQ(vox_anti_offset(50), -20);         /* the speaker's -10 dB */
    CHECK_EQ(vox_anti_offset(100), 20);         /* +10 dB */
    for (int a = 2; a <= 100; a++)
        CHECK(vox_anti_offset(a) >= vox_anti_offset(a - 1));
    vox_init();
    vox_set_gain(150);
    CHECK_EQ(vox_gain(), 100);
    vox_set_anti(-1);
    CHECK_EQ(vox_anti(), 0);
    vox_set_delay(99);
    CHECK_EQ(vox_delay(), VOX_DELAY_MAX);
    vox_set_delay(-3);
    CHECK_EQ(vox_delay(), 0);
}

/* noise under the threshold never keys, at every gain, ten minutes each */
static void noise_never_keys(void)
{
    for (int g = 0; g <= 100; g += 10) {
        int t = vox_threshold(g), n = 0;

        fresh_on();
        vox_set_gain(g);
        vox_set_anti(0);
        for (int i = 0; i < 60000; i++) {      /* 10 min of 10 ms polls */
            int mic = (int)rnd((unsigned)t);   /* 0 .. t - 1 */

            if (i % 97 == 0)
                mic = t - 1;                   /* right under it, now and then in a row */
            n += poll(mic, (int)rnd(256)) == VOX_KEY;
        }
        CHECK_EQ(n, 0);
        CHECK(!keyed);
        CHECK(vox_on());
    }
}

/* one click (a reading over it alone) never keys; speech keys within
 * VOX_ATTACK_N readings */
static void attack(void)
{
    int n = 0, at = -1;

    fresh_on();
    vox_set_anti(0);
    for (int i = 0; i < 6000; i++) {           /* a click every 0.4 s for a minute */
        int mic = i % 40 == 0 ? VOX_LEVEL_FULL : 100;

        n += poll(mic, 0) == VOX_KEY;
    }
    CHECK_EQ(n, 0);
    for (int i = 0; i < 100 && at < 0; i++)
        if (poll(vox_threshold(50), 0) == VOX_KEY)
            at = i;
    CHECK(at >= 0);
    CHECK(at * POLL_MS <= (VOX_ATTACK_N + 1) * READ_EVERY * POLL_MS);
    CHECK(keyed);
}

/* keyed: let go after VOX DELAY of quiet, not before; held through a gap
 * shorter than it; and within VOX_HYST of the threshold */
static void delay_and_hold(void)
{
    for (int d = 0; d <= VOX_DELAY_MAX; d++) {
        uint32_t q = 0;
        int t;

        fresh_on();
        vox_set_anti(0);
        vox_set_delay(d);
        t = vox_threshold(vox_gain());
        CHECK_EQ(run(200, t + 20, 0), 1);       /* speech: keyed once */
        CHECK(keyed);
        /* a gap shorter than the delay (and the reading's step): held */
        if (d >= 2) {
            run((uint32_t)d * 100u - 2 * READ_EVERY * POLL_MS, 50, 0);
            CHECK(keyed);
            run(200, t + 20, 0);
            CHECK(keyed);
        }
        /* quiet: let go no sooner than the delay, within a reading's step after */
        while (keyed && q < 5000) {
            poll(50, 0);
            q += POLL_MS;
        }
        CHECK(!keyed);
        CHECK(q >= (uint32_t)d * 100u);
        CHECK(q <= (uint32_t)d * 100u + READ_EVERY * POLL_MS + POLL_MS);
        CHECK(vox_on());                        /* VOX itself stays on */
    }
    /* within VOX_HYST under the threshold: held for a minute */
    fresh_on();
    vox_set_anti(0);
    CHECK_EQ(run(200, vox_threshold(50) + 10, 0), 1);
    CHECK_EQ(run(60000, vox_threshold(50) - VOX_HYST, 0), 0);
    CHECK(keyed);
    run(1000, vox_threshold(50) - VOX_HYST - 1, 0);    /* under it: let go */
    CHECK(!keyed);
}

/* ANTI VOX: the speaker's sound in the microphone does not key; speech
 * over it does; 0 % is none */
static void anti_vox(void)
{
    int spk = 240, pick = 210;                  /* the speaker at -7.5 dBFS; the mic hears it at -22.5 */

    fresh_on();
    vox_set_anti(VOX_ANTI_DEFAULT);             /* needs spk - 10 dB = 220 */
    CHECK(pick >= vox_threshold(vox_gain()));   /* loud enough to key without anti-VOX */
    CHECK_EQ(run(60000, pick, spk), 0);
    CHECK(!keyed);
    /* the speaker's level moving about, the mic always 15 dB under it */
    for (int i = 0; i < 30000; i++) {
        int s = 200 + (int)rnd(56);

        if (poll(s - 30, s) == VOX_KEY)
            CHECK(!"the speaker's sound keyed VOX");
    }
    CHECK(!keyed);
    /* the operator speaks over the speaker: keyed */
    CHECK_EQ(run(200, 235, spk), 1);
    CHECK(keyed);
    /* off (0 %): the same pick-up keys (it is anti-VOX that held it) */
    fresh_on();
    vox_set_anti(0);
    CHECK_EQ(run(200, pick, spk), 1);
    /* more ANTI VOX holds more: at 100 % the mic must be 10 dB over the speaker */
    fresh_on();
    vox_set_anti(100);
    CHECK_EQ(run(10000, spk + 10, spk), 0);      /* 5 dB over it: not enough */
    CHECK_EQ(run(200, 255, 230), 1);
}

/* no reading: never keys; a VOX transmission lets go, VOX goes OFF */
static void stale(void)
{
    int a = VOX_IDLE;

    vox_init();
    keyed = 0;
    CHECK_EQ(vox_set_on(1, 1, 1), 0);
    for (int i = 0; i < VOX_STALE_MS / POLL_MS + 2; i++)
        a = vox_poll(POLL_MS, keyed);           /* no reading at all (stock's DSP program) */
    CHECK(a == VOX_IDLE);
    CHECK(!vox_on());
    CHECK_STR(vox_why(), "no microphone level");
    /* keyed, then the readings stop */
    fresh_on();
    vox_set_anti(0);
    CHECK_EQ(run(200, 240, 0), 1);
    CHECK(keyed);
    {
        uint32_t t = 0;

        while (keyed && t < 2000) {
            if (vox_poll(POLL_MS, keyed) == VOX_UNKEY)
                keyed = 0;
            t += POLL_MS;
        }
        CHECK(!keyed);
        CHECK(t <= VOX_STALE_MS + POLL_MS);
        CHECK(!vox_on());
    }
    /* a reading with no microphone level: OFF too */
    fresh_on();
    CHECK_EQ(run(100, VOX_LEVEL_NONE, 0), 0);
    CHECK(!vox_on());
    /* readings again do not turn it back on */
    CHECK_EQ(run(2000, 250, 0), 0);
    CHECK(!vox_on());
    CHECK(!keyed);
}

/* turned off from outside while keyed: let go at the next poll */
static void off_while_keyed(void)
{
    fresh_on();
    vox_set_anti(0);
    CHECK_EQ(run(200, 240, 0), 1);
    vox_off("transmit is off (SET > Function)");
    CHECK_EQ(poll(240, 0), VOX_UNKEY);
    CHECK(!keyed);
    CHECK_STR(vox_why(), "transmit is off (SET > Function)");
    CHECK_EQ(run(5000, 250, 0), 0);
    CHECK(!vox_on());
    CHECK_EQ(vox_set_on(1, 1, 1), 0);           /* on again: the note goes */
    CHECK_STR(vox_why(), "");
    CHECK_EQ(vox_set_on(0, 1, 1), 0);
    CHECK(!vox_on());
}

/* The TOT cuts a VOX transmission (tx_guard), and radio.c then turns VOX
 * OFF: the same talking (a radio left on with the TV) never keys again
 * until the operator turns VOX on. The radio's side as radio.c tx_poll
 * does it, tx_guard's answers its own. */
static void tot_cuts_it(void)
{
    int keyups = 0, cut = 0;

    tx_guard_init();
    tx_guard_operator();                /* a hand on the radio since the start (tx_guard.h) */
    tx_guard_set_enabled(1);
    tx_guard_set_tot(1);
    fresh_on();
    vox_set_anti(0);
    for (uint32_t t = 0; t < 10u * 60000u; t += POLL_MS) {     /* 10 minutes of talking */
        int a = poll(240, 0);

        if (a == VOX_KEY) {
            if (tx_guard_may_key(TXG_SRC_VOX, MHZ(146.52), RADIO_FM, 0) == TXG_OK) {
                tx_guard_keyed(1);
                keyups++;
            } else {
                vox_off("refused");
                keyed = 0;
            }
        } else if (a == VOX_UNKEY) {
            tx_guard_keyed(0);
        }
        if (keyed && tx_guard_elapse(POLL_MS) == TXG_TIME_OUT) {
            tx_guard_keyed(0);                  /* radio.c: cut, and VOX OFF */
            vox_off(tx_guard_why_text(TXG_TIME_OUT));
            keyed = 0;
            cut++;
        }
        tx_guard_ptt(0);                        /* no PTT held: the TOT's latch clears at once */
    }
    CHECK_EQ(keyups, 1);
    CHECK_EQ(cut, 1);
    CHECK(!vox_on());
    CHECK_STR(vox_why(), "time-out timer");
    tx_guard_init();
    tx_guard_operator();                /* (a hand) */
}

static void saved_bytes(void)
{
    CHECK_EQ(vox_gain_of(0), VOX_GAIN_DEFAULT);         /* an older file */
    CHECK_EQ(vox_gain_of(1), 0);
    CHECK_EQ(vox_gain_of(101), 100);
    CHECK_EQ(vox_gain_of(102), VOX_GAIN_DEFAULT);
    CHECK_EQ(vox_gain_of(255), VOX_GAIN_DEFAULT);
    CHECK_EQ(vox_anti_of(0), VOX_ANTI_DEFAULT);
    CHECK_EQ(vox_anti_of(1), 0);
    CHECK_EQ(vox_anti_of(101), 100);
    CHECK_EQ(vox_anti_of(200), VOX_ANTI_DEFAULT);
    CHECK_EQ(vox_delay_of(0), VOX_DELAY_DEFAULT);
    CHECK_EQ(vox_delay_of(1), 0);
    CHECK_EQ(vox_delay_of(VOX_DELAY_MAX + 1), VOX_DELAY_MAX);
    CHECK_EQ(vox_delay_of(VOX_DELAY_MAX + 2), VOX_DELAY_DEFAULT);
    for (int v = 0; v <= 100; v++) {
        CHECK_EQ(vox_gain_of(vox_saved(v)), v);
        CHECK_EQ(vox_anti_of(vox_saved(v)), v);
    }
    for (int v = 0; v <= VOX_DELAY_MAX; v++)
        CHECK_EQ(vox_delay_of(vox_saved(v)), v);
}

/* SET > Function's steps (menu_ui.c): VOX GAIN and ANTI VOX the next ten,
 * round to 0; VOX DELAY the next of 0.0 0.1 0.2 0.3 0.5 0.7 1.0 1.5 2.0 s,
 * round; from any value, in range, and every step reached */
static void menu_steps(void)
{
    static const int d[] = { 0, 1, 2, 3, 5, 7, 10, 15, 20 };
    int seen[101] = { 0 };

    CHECK_EQ(vox_next_pct(0), 10);
    CHECK_EQ(vox_next_pct(50), 60);
    CHECK_EQ(vox_next_pct(55), 60);
    CHECK_EQ(vox_next_pct(90), 100);
    CHECK_EQ(vox_next_pct(100), 0);
    CHECK_EQ(vox_next_pct(-5), 0);
    CHECK_EQ(vox_next_pct(250), 0);
    for (int v = 0, i = 0; i < 11; i++, v = vox_next_pct(v))
        seen[v]++;
    for (int v = 0; v <= 100; v += 10)
        CHECK_EQ(seen[v], 1);
    for (int i = 0; i < 9; i++)
        CHECK_EQ(vox_next_delay(d[i]), d[(i + 1) % 9]);
    CHECK_EQ(vox_next_delay(4), 5);
    CHECK_EQ(vox_next_delay(19), 20);
    CHECK_EQ(vox_next_delay(VOX_DELAY_MAX), 0);
    CHECK_EQ(vox_next_delay(-1), 0);
    CHECK_EQ(vox_next_delay(99), 0);
    for (int v = -3; v < 130; v++) {
        CHECK(vox_next_pct(v) >= 0 && vox_next_pct(v) <= 100);
        CHECK(vox_next_delay(v) >= 0 && vox_next_delay(v) <= VOX_DELAY_MAX);
    }
}

int main(void)
{
    off_at_start();
    thresholds();
    noise_never_keys();
    attack();
    delay_and_hold();
    anti_vox();
    stale();
    off_while_keyed();
    tot_cuts_it();
    saved_bytes();
    menu_steps();
    return check_done("test_vox");
}
