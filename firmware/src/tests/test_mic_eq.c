/* The transmit microphone equalizer's firmware glue (app/mic_eq.c): the
 * neutral preset names (no product name), Flat as the safe default and an
 * identity, the microphone rule that no preset ever raises the level (the
 * curve is built with sbx_eq_design_mic), the build happening on the first
 * run after a change, a reset clearing the filter memory, and a measured
 * cost. Links the shackbox-modes host library for sbx_eq_* (Makefile
 * TEST_SRC_mic_eq). */
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "host.h"
#include "../app/mic_eq.c"

#define PI 3.14159265358979323846

/* RMS gain of a 1 s tone block through the microphone EQ, in dB (the
 * block is built, EQ'd and measured after the filter has settled) */
static double tone_gain_db(double f)
{
    static int16_t buf[MIC_EQ_RATE];
    double si = 0, so = 0;

    mic_eq_reset();
    for (int i = 0; i < MIC_EQ_RATE; i++)
        buf[i] = (int16_t)lround(4000.0 * sin(2 * PI * f * i / MIC_EQ_RATE));
    for (int i = MIC_EQ_RATE / 2; i < MIC_EQ_RATE; i++)
        si += (double)buf[i] * buf[i];
    mic_eq_run(buf, MIC_EQ_RATE);       /* builds the curve the first time */
    for (int i = MIC_EQ_RATE / 2; i < MIC_EQ_RATE; i++)
        so += (double)buf[i] * buf[i];
    return 10.0 * log10(so / si);
}

static void test_names_are_neutral(void)
{
    const char *want[MIC_EQ_PRESETS] = { "Flat", "Presence", "Warm", "Custom" };
    for (int p = 0; p < MIC_EQ_PRESETS; p++) {
        const char *n = mic_eq_name(p);
        CHECK(strcmp(n, want[p]) == 0);
        /* no product name anywhere */
        char low[16] = { 0 };
        for (int i = 0; n[i] && i < 15; i++)
            low[i] = (char)tolower((unsigned char)n[i]);
        CHECK(strstr(low, "heil") == NULL);
        CHECK(strstr(low, "k9eid") == NULL);
    }
    /* out of range is Flat */
    CHECK(strcmp(mic_eq_name(-1), "Flat") == 0);
    CHECK(strcmp(mic_eq_name(MIC_EQ_PRESETS), "Flat") == 0);
}

static void test_flat_is_the_default_and_identity(void)
{
    int16_t a[6] = { -32768, -1, 0, 7, 1234, 32767 };
    CHECK_EQ(mic_eq_preset(), MIC_EQ_FLAT);
    mic_eq_run(a, 6);                   /* Flat: nothing */
    CHECK(a[0] == -32768 && a[1] == -1 && a[2] == 0 && a[3] == 7 && a[4] == 1234 && a[5] == 32767);
    CHECK_EQ(mic_eq_sections(), 0);
}

static void test_choice_is_seen_at_once_and_built_on_run(void)
{
    mic_eq_set(MIC_EQ_PRESENCE, NULL);
    CHECK_EQ(mic_eq_preset(), MIC_EQ_PRESENCE);  /* the page shows it right away */
    CHECK_EQ(mic_eq_sections(), 0);              /* not built until a run */
    int16_t b[8] = { 0 };
    mic_eq_run(b, 8);                            /* the build happens here */
    CHECK(mic_eq_sections() > 0);
    /* an out-of-range preset falls back to Flat */
    mic_eq_set(99, NULL);
    CHECK_EQ(mic_eq_preset(), MIC_EQ_FLAT);
    mic_eq_run(b, 8);
    CHECK_EQ(mic_eq_sections(), 0);
}

static void test_no_preset_raises_the_level(void)
{
    /* the microphone rule: the loudest point is at most what went in, so
     * no tone comes out louder than it went in. (Built with
     * sbx_eq_design_mic; the plain presets would lift a band.) */
    for (int p = MIC_EQ_PRESENCE; p <= MIC_EQ_WARM; p++) {
        mic_eq_set(p, NULL);
        int16_t prime[8] = { 0 };
        mic_eq_run(prime, 8);                    /* build */
        for (int f = 100; f < MIC_EQ_RATE / 2; f += 50) {
            double g = tone_gain_db(f);
            CHECK(g <= 0.05);                    /* never above 0 dB (a hair for rounding) */
        }
    }
    /* Presence keeps its shape: the presence band well above the cut lows */
    mic_eq_set(MIC_EQ_PRESENCE, NULL);
    int16_t prime[8] = { 0 };
    mic_eq_run(prime, 8);
    CHECK(tone_gain_db(2000.0) - tone_gain_db(150.0) > 5.0);
}

static void test_reset_clears_the_memory(void)
{
    mic_eq_set(MIC_EQ_PRESENCE, NULL);
    int16_t loud[64];
    for (int i = 0; i < 64; i++)
        loud[i] = (int16_t)(i & 1 ? 20000 : -20000);
    mic_eq_run(loud, 64);               /* fills the filter state */
    mic_eq_reset();
    int16_t quiet[64] = { 0 };
    mic_eq_run(quiet, 64);
    for (int i = 0; i < 64; i++)
        CHECK(quiet[i] == 0);           /* silence in, silence out: no carry-over */
}

static void test_custom_gains_are_capped_too(void)
{
    int16_t g[MIC_EQ_BANDS] = { 0, 0, 120, 0, 0 };     /* +12 dB at 800 Hz */
    mic_eq_set(MIC_EQ_CUSTOM, g);
    int16_t prime[8] = { 0 };
    mic_eq_run(prime, 8);
    CHECK(mic_eq_sections() > 0);
    for (int f = 100; f < 6000; f += 50)
        CHECK(tone_gain_db(f) <= 0.05);  /* a boosting Custom curve is cut, never above input */
}

/* built while receiving (mic_eq_poll), before any sample goes through */
static void test_poll_builds_before_the_transmission(void)
{
    mic_eq_set(MIC_EQ_FLAT, NULL);
    mic_eq_poll();
    CHECK(mic_eq_sections() == 0);
    mic_eq_set(MIC_EQ_WARM, NULL);
    CHECK(mic_eq_sections() == 0);
    mic_eq_poll();
    CHECK(mic_eq_sections() > 0);
    mic_eq_set(MIC_EQ_FLAT, NULL);
    mic_eq_poll();
    CHECK(mic_eq_sections() == 0);
}

/* the curve is made for the rate the microphone has: Presence's top is
 * between 1.5 and 3 kHz (at half the rate it would sit an octave up) */
static void test_the_curve_is_for_the_microphones_rate(void)
{
    double best = -200.0;
    int at = 0;

    mic_eq_set(MIC_EQ_PRESENCE, NULL);
    mic_eq_poll();
    for (int f = 300; f <= 8000; f += 100) {
        double g = tone_gain_db(f);

        if (g > best) {
            best = g;
            at = f;
        }
    }
    CHECK(at >= 1500 && at <= 3000);
    if (at < 1500 || at > 3000)
        printf("Presence's top is at %d Hz\n", at);
}

static void measure_cost(void)
{
    /* host measurement (gcc -O2), reported, not a pass/fail: how long a
     * second of microphone takes through the worst (most sections) curve. */
    int worst = 0, sec = 0;
    for (int p = MIC_EQ_PRESENCE; p < MIC_EQ_PRESETS; p++) {
        int16_t g[MIC_EQ_BANDS] = { 120, 120, 120, 120, 120 };
        mic_eq_set(p, g);
        int16_t prime[8] = { 0 };
        mic_eq_run(prime, 8);
        if (mic_eq_sections() > worst) {
            worst = mic_eq_sections();
            sec = p;
        }
    }
    mic_eq_set(sec, (int16_t[MIC_EQ_BANDS]){ 120, 120, 120, 120, 120 });
    static int16_t buf[MIC_EQ_RATE];
    int16_t prime[8] = { 0 };
    mic_eq_run(prime, 8);
    struct timespec t0, t1;
    long reps = 20;
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t0);
    for (long r = 0; r < reps; r++) {
        for (int i = 0; i < MIC_EQ_RATE; i++)
            buf[i] = (int16_t)((i * 73) & 0x3FFF);
        mic_eq_run(buf, MIC_EQ_RATE);
    }
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t1);
    double ns = ((double)(t1.tv_sec - t0.tv_sec) * 1e9 + (t1.tv_nsec - t0.tv_nsec));
    double per = ns / (double)(reps * MIC_EQ_RATE);
    printf("mic_eq cost: %d sections, %.1f ns/sample host gcc -O2 "
           "(one second of 24 kHz microphone = %.2f ms host)\n",
           worst, per, per * MIC_EQ_RATE / 1e6);
    CHECK(worst > 0);
}

int main(void)
{
    test_names_are_neutral();
    test_flat_is_the_default_and_identity();
    test_choice_is_seen_at_once_and_built_on_run();
    test_no_preset_raises_the_level();
    test_reset_clears_the_memory();
    test_custom_gains_are_capped_too();
    test_poll_builds_before_the_transmission();
    test_the_curve_is_for_the_microphones_rate();
    measure_cost();
    return check_done("mic_eq");
}
