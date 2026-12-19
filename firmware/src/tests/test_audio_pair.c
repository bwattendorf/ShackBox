/* The receive audio's words as ShackBox's decoders get them
 * (drivers/audio_pair.c): upstream's WFM stereo sends a 17 word, the right
 * channel, after each 1A; the decoders' mono stays one sample per 1A, the
 * right never a sample of its own. tools/test_audio_mono.py checks that
 * app/main.c's fan-out goes through it. */
#include <stdio.h>
#include "host.h"
#include "../drivers/audio_pair.c"

/* the stream as scope_rx.c word() splits it: the tag in bits 31..24, the
 * sample in 23..8 */
#define W(tag, s) ((uint32_t)(tag) << 24 | (uint32_t)(uint16_t)(int16_t)(s) << 8)

static int16_t got[4096];
static int n_got;

static void feed(struct audio_pair *p, uint32_t w)
{
    int16_t m;

    if (w >> 24 == 0x1A && audio_pair_left(p, (int16_t)(w >> 8), &m))
        got[n_got++] = m;
    if (w >> 24 == 0x17 && audio_pair_right(p, (int16_t)(w >> 8), &m))
        got[n_got++] = m;
}

/* the right channel far from the left: were it taken as a sample, the
 * output would have it, or twice the samples */
#define RIGHT -30000

static void stereo(void)
{
    struct audio_pair p = { 0 };
    int bad = 0;

    n_got = 0;
    for (int i = 0; i < 1600; i++) {    /* 0.1 s at 16 kHz */
        feed(&p, W(0x1A, 1000 + i));
        feed(&p, W(0x17, RIGHT));
    }
    CHECK_EQ(n_got, 1600);              /* 16 kHz, not 32 */
    for (int i = 0; i < n_got; i++) {
        if (got[i] != (int16_t)((1000 + i + RIGHT) / 2))
            bad++;
        if (got[i] == RIGHT)
            bad++;
    }
    CHECK_EQ(bad, 0);
    printf("stereo: 1600 pairs, %d mono samples, (L+R)/2 each\n", n_got);
}

static void mono(void)
{
    struct audio_pair p = { 0 };
    int bad = 0;

    n_got = 0;
    for (int i = 0; i < 1600; i++)
        feed(&p, W(0x1A, i - 800));
    CHECK_EQ(n_got, 1599);              /* the last waits for the next 1A */
    for (int i = 0; i < n_got; i++)
        bad += got[i] != i - 800;
    CHECK_EQ(bad, 0);
    feed(&p, W(0x1A, 5));
    CHECK_EQ(n_got, 1600);
    CHECK_EQ(got[1599], 799);
}

/* stereo starting and stopping (the pilot found and lost), a 17 lost, a
 * stray 17 with no 1A: one sample per 1A always, the stray 17 nothing */
static void mixed(void)
{
    struct audio_pair p = { 0 };

    n_got = 0;
    feed(&p, W(0x17, RIGHT));           /* stray, before any 1A */
    CHECK_EQ(n_got, 0);
    feed(&p, W(0x1A, 100));
    feed(&p, W(0x1A, 200));             /* mono: 100 out */
    CHECK_EQ(n_got, 1);
    CHECK_EQ(got[0], 100);
    feed(&p, W(0x17, 400));             /* stereo from here: (200 + 400) / 2 */
    CHECK_EQ(n_got, 2);
    CHECK_EQ(got[1], 300);
    feed(&p, W(0x17, RIGHT));           /* a second 17: nothing */
    CHECK_EQ(n_got, 2);
    feed(&p, W(0x1A, -100));
    feed(&p, W(0x1A, -200));            /* its 17 lost: -100 as it is */
    CHECK_EQ(n_got, 3);
    CHECK_EQ(got[2], -100);
    feed(&p, W(0x17, -400));
    CHECK_EQ(n_got, 4);
    CHECK_EQ(got[3], -300);
    feed(&p, W(0x1A, 32767));
    feed(&p, W(0x17, 32767));           /* full scale both: no overflow */
    CHECK_EQ(got[4], 32767);
    feed(&p, W(0x1A, -32768));
    feed(&p, W(0x17, -32768));
    CHECK_EQ(got[5], -32768);
    CHECK_EQ(n_got, 6);
    for (int i = 0; i < n_got; i++)
        CHECK(got[i] != RIGHT);
}

int main(void)
{
    stereo();
    mono();
    mixed();
    return check_done("test_audio_pair");
}
