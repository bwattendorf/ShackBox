/* VOX's levels on the SHARC (#118): dsp/voxlvl.c, float32 as the SHARC
 * runs it, fed 48 kHz frames as main.c does, polled as status.c answers
 * the ARM's polls (one every 480 frames here: 10 ms).
 *
 * Before: our program measured neither the microphone nor the speaker for
 * the ARM (no VOX).
 *
 * Checked: off at the start and after 5B 00 00 00: no answer, every poll
 * the status code's as before; on: every VOX_LVL_EVERY'th poll answers
 * 2A 00 mm ss; the level of a sine at 0, -10, -30, -50 and -70 dBFS within
 * 1 dB (2 units) of 255 + 2 dBFS, of silence 0; the microphone's is the
 * peak since the last answer (a 1 ms burst between answers is seen, and
 * gone at the next); the speaker's follower: still within 3 dB of a tone
 * 100 ms after it stops and under it by at least 20 dB after 2 s (the gaps
 * in speech still count for anti-VOX, a silence ends it); 5B on again
 * starts from silence. */
#include "host.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "../dsp/fmath.c"
#include "../dsp/voxlvl.c"

#define FRAMES_A_POLL 480

/* @n frames of a @db dBFS 1 kHz sine at the mic (@mic) or the speaker */
static void tone(int n, double db, int mic)
{
    static long k;
    double a = db <= -200 ? 0.0 : pow(10.0, db / 20.0);

    for (int i = 0; i < n; i++, k++) {
        float x = (float)(a * sin(2.0 * M_PI * 1000.0 * (double)k / 48000.0));

        vox_lvl_frame(mic ? x : 0.0f, mic ? 0.0f : x);
    }
}

/* polls until an answer: the word, -1 none in 2 * VOX_LVL_EVERY */
static int answer(void)
{
    int w;

    for (int i = 0; i < 2 * VOX_LVL_EVERY; i++) {
        tone(FRAMES_A_POLL / 4, -300, 1);       /* (the frames between polls go on) */
        if (vox_lvl_poll(&w))
            return w;
    }
    return -1;
}

static void words(void)
{
    int w, n = 0;

    CHECK(!vox_lvl_on());
    for (int i = 0; i < 100; i++)
        n += vox_lvl_poll(&w);
    CHECK_EQ(n, 0);                             /* off: no answer of ours */
    vox_lvl_word(0x5B000001);
    CHECK(vox_lvl_on());
    for (int i = 0; i < 100 * VOX_LVL_EVERY; i++)
        if (vox_lvl_poll(&w)) {
            n++;
            CHECK_EQ(w & 0xFFFF0000, 0x2A000000);
            CHECK_EQ((unsigned)w >> 28, 2u);    /* a type that ends a frame (drivers/dsp.c) */
        }
    CHECK_EQ(n, 100);
    vox_lvl_word(0x5B000000);
    CHECK(!vox_lvl_on());
    n = 0;
    for (int i = 0; i < 100; i++)
        n += vox_lvl_poll(&w);
    CHECK_EQ(n, 0);
    CHECK_EQ(VOX_LVL_WORD, 0x5B);
}

static void levels(void)
{
    static const double dbs[] = { 0.0, -0.5, -10.0, -30.0, -50.0, -70.0 };

    for (int i = 0; i < (int)(sizeof dbs / sizeof dbs[0]); i++) {
        double want = 255.0 + 2.0 * dbs[i];
        int w, mic, spk;

        vox_lvl_word(0x5B000000);
        vox_lvl_word(0x5B000001);
        answer();                               /* the first, from the start */
        tone(4800, dbs[i], 1);
        w = answer();
        mic = (w >> 8) & 0xFF;
        if (fabs(mic - (want > 255 ? 255 : want)) > 2.0)
            printf("  mic at %.1f dBFS: %d, want %.0f\n", dbs[i], mic, want);
        CHECK(fabs(mic - (want > 255 ? 255 : want)) <= 2.0);
        tone(48000, dbs[i], 0);                 /* the speaker: a second */
        w = answer();
        spk = w & 0xFF;
        CHECK(fabs(spk - want) <= 2.0);
        CHECK(((w >> 8) & 0xFF) <= 2);          /* the mic silent meanwhile */
    }
    CHECK_EQ(vox_lvl_of(0.0f), 0);
    CHECK_EQ(vox_lvl_of(1.0f), 255);
    CHECK_EQ(vox_lvl_of(2.0f), 255);
    CHECK_EQ(vox_lvl_of(1e-9f), 0);
    for (int db = -127; db <= 0; db++) {        /* every dB: 2 units each */
        int v = vox_lvl_of((float)pow(10.0, db / 20.0));

        CHECK(abs(v - (255 + 2 * db)) <= 1);
    }
}

/* the microphone's peak: since the last answer, then gone */
static void mic_peak(void)
{
    int w;

    vox_lvl_word(0x5B000000);
    vox_lvl_word(0x5B000001);
    answer();
    tone(48, -6.0, 1);                          /* 1 ms of -6 dBFS */
    w = answer();
    CHECK(abs(((w >> 8) & 0xFF) - 243) <= 2);
    w = answer();
    CHECK(((w >> 8) & 0xFF) <= 2);              /* the next: silence again */
}

/* the speaker's follower holds through speech's gaps, a silence ends it */
static void speaker_follower(void)
{
    int w;

    vox_lvl_word(0x5B000000);
    vox_lvl_word(0x5B000001);
    tone(48000, -10.0, 0);
    answer();
    for (int i = 0; i < 10; i++)                /* about 100 ms of nothing, polled as the ARM does */
        w = answer();
    CHECK((w & 0xFF) >= 235 - 6);               /* within 3 dB */
    for (int i = 0; i < 190; i++)               /* to 2 s */
        w = answer();
    CHECK((w & 0xFF) <= 235 - 40);              /* 20 dB under at least */
    /* on again: from silence, not the last tone */
    tone(48000, -10.0, 0);
    vox_lvl_word(0x5B000000);
    vox_lvl_word(0x5B000001);
    w = answer();
    CHECK((w & 0xFF) <= 2);
}

int main(void)
{
    words();
    levels();
    mic_peak();
    speaker_follower();
    return check_done("test_vox_lvl");
}
