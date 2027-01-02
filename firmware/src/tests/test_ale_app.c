/* ALE.BIN's work (apps/ale/ale_run.c) with shackbox-modes' own 2G ALE
 * receiver (its PC build): a call (TO W1A, THIS IS K0B, THIS WAS K0B) is
 * encoded here independently (FED-STD-1045A: extended Golay (24,12) on
 * each half, interleave + stuff bit, three copies, 49 Gray-mapped 8-FSK
 * tones, phase continuous at 12 kHz, the rate the kit's feed gives
 * ale_run_audio), pushed in blocks, and read back as a heard-stations
 * list (W1A as a TO, K0B heard). Pure noise is heard as nothing. The word
 * type names are right, and tx_guard (linked) never sees a request, a
 * key-up or a refusal: receive only. */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "ale_run.h"
#include "host.h"
#include "shackbox_ale.h"
#include "tx_guard.h"

#ifndef ALE_NO_LIB

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define RATE 12000              /* ale_run's rate (rx_feed's 12 kHz output) */
#define L    (RATE / 125)       /* 96 samples a symbol */

static const int FREQ[8] = { 750, 1000, 1500, 1250, 2500, 2250, 1750, 2000 };

/* 12 data bits -> 24-bit extended-Golay codeword (generator 0xAE3, MIL-STD-188-141B A.5.2.2.2) */
static unsigned golay_encode(unsigned d)
{
    unsigned x, c23, overall;

    d &= 0xFFF;
    x = d << 11;
    for (int k = 22; k >= 11; k--)
        if (x & (1u << k))
            x ^= 0xAE3u << (k - 11);
    c23 = (d << 11) | (x & 0x7FF);
    overall = (unsigned)(__builtin_popcount(c23) & 1);
    return (c23 << 1) | overall;
}

/* one 24-bit word -> 49 tribit tone values (0..7) */
static void word_tones(unsigned word24, unsigned char tones[49])
{
    unsigned a = golay_encode((word24 >> 12) & 0xFFF);
    unsigned b = golay_encode(word24 & 0xFFF) ^ 0xFFF;  /* G13..G24 inverted */
    unsigned char w49[49], stream[147];

    for (int k = 0; k < 24; k++) {
        w49[2 * k] = (unsigned char)((a >> (23 - k)) & 1);
        w49[2 * k + 1] = (unsigned char)((b >> (23 - k)) & 1);
    }
    w49[48] = 0;
    for (int c = 0; c < 3; c++)
        memcpy(stream + c * 49, w49, 49);
    for (int t = 0; t < 49; t++)
        tones[t] = (unsigned char)((stream[3 * t] << 2) | (stream[3 * t + 1] << 1) | stream[3 * t + 2]);
}

static unsigned mk_word(int pre, const char *c)
{
    return ((unsigned)(pre & 7) << 21) | ((unsigned)(c[0] & 0x7F) << 14) |
           ((unsigned)(c[1] & 0x7F) << 7) | (unsigned)(c[2] & 0x7F);
}

static int16_t audio[RATE * 20];
static long nsamp;

static uint64_t rng = 99;
static double uni(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 7;
    rng ^= rng << 17;
    return ((double)(rng >> 11) + 0.5) / (double)(1ull << 53);
}
static double gauss(void)
{
    return sqrt(-2.0 * log(uni())) * cos(2.0 * M_PI * uni());
}

static void add_tones(const unsigned char *tones, int n, double *ph)
{
    for (int i = 0; i < n; i++) {
        double f = FREQ[tones[i]];

        for (int s = 0; s < L; s++) {
            *ph += 2.0 * M_PI * f / RATE;
            if (nsamp < (long)(sizeof audio / sizeof audio[0]))
                audio[nsamp++] = (int16_t)(9000.0 * sin(*ph));
        }
    }
}

/* a whole call (a 24-tone lead-in, the three words, trailing silence) into
 * audio[] at 12 kHz */
static void make_call(void)
{
    const unsigned words[3] = {
        mk_word(SBX_ALE_TO, "W1A"),
        mk_word(SBX_ALE_TIS, "K0B"),
        mk_word(SBX_ALE_TWAS, "K0B"),
    };
    unsigned char lead[24], zero[70];
    double ph = 0.0;

    nsamp = 0;
    for (int i = 0; i < 24; i++)
        lead[i] = (unsigned char)(i % 8);
    add_tones(lead, 24, &ph);
    for (int w = 0; w < 3; w++) {
        unsigned char tones[49];

        word_tones(words[w], tones);
        add_tones(tones, 49, &ph);
    }
    memset(zero, 0, sizeof zero);
    add_tones(zero, (int)(sizeof zero), &ph);
}

static int no_requests(void)
{
    int why, n = 0;

    for (int s = 0; s < TXG_SRC_N; s++)
        n += (int)tx_guard_refusals(s, &why);
    return n == 0 && tx_guard_keyed_src() == -1;
}

static unsigned char work[1 << 16] __attribute__((aligned(8)));
static struct ale_view v;

static const struct ale_heard_line *find(const struct ale_view *view, const char *call)
{
    for (int i = 0; i < view->n_heard; i++)
        if (!strcmp(view->heard[i].call, call))
            return &view->heard[i];
    return 0;
}

static void a_call_is_heard(void)
{
    const struct ale_heard_line *w1a, *k0b;

    CHECK(sbx_ale_work_size() <= sizeof work);
    CHECK_EQ(ale_run_start(work, sizeof work), 0);
    make_call();
    for (long i = 0; i < nsamp; i += 512)
        ale_run_audio(audio + i, (int)(nsamp - i < 512 ? nsamp - i : 512));
    ale_run_view(&v);
    printf("test_ale_app: %lu words, %lu soundings, %lu calls, %d heard\n",
           (unsigned long)v.words, (unsigned long)v.soundings, (unsigned long)v.sections, v.n_heard);
    for (int i = 0; i < v.n_heard; i++)
        printf("  %s %s q%u x%u snd%u @%lus\n", v.heard[i].call, ale_run_type(v.heard[i].kind),
               v.heard[i].quality, v.heard[i].count, v.heard[i].sounding,
               (unsigned long)v.heard[i].last_seconds);
    CHECK(v.words >= 3);
    w1a = find(&v, "W1A");
    k0b = find(&v, "K0B");
    CHECK(w1a != 0);
    CHECK(k0b != 0);
    if (w1a)
        CHECK_EQ(w1a->kind, SBX_ALE_TO);
    /* the heard list is freshest first: no older station sits above a newer */
    for (int i = 1; i < v.n_heard; i++)
        CHECK(v.heard[i - 1].last_seconds >= v.heard[i].last_seconds);
    /* CLEAR forgets the list */
    ale_run_reset();
    ale_run_view(&v);
    CHECK_EQ(v.n_heard, 0);
    CHECK_EQ(v.words, 0u);
    ale_run_stop();
    CHECK(no_requests());
}

/* noise alone: nothing heard */
static void noise_alone(void)
{
    int16_t block[512];

    CHECK_EQ(ale_run_start(work, sizeof work), 0);
    for (int b = 0; b < RATE * 10 / 512; b++) {
        for (int j = 0; j < 512; j++)
            block[j] = (int16_t)(300.0 * gauss());
        ale_run_audio(block, 512);
    }
    ale_run_view(&v);
    CHECK_EQ(v.n_heard, 0);
    CHECK_EQ(v.words, 0u);
    ale_run_stop();
    CHECK(no_requests());
}

/* start refuses a work area too small, and a view with nothing lent is empty */
static void guards(void)
{
    char small[8];

    CHECK_EQ(ale_run_start(0, 0), -1);
    CHECK_EQ(ale_run_start(small, sizeof small), -1);
    ale_run_view(&v);                   /* safe with no receiver */
    CHECK_EQ(v.n_heard, 0);
    CHECK_EQ(v.last_kind, -1);
}

/* the word-type names */
/* the calling channels: HFLINK's list of 15 July 2019, kHz */
static void channels(void)
{
    static const uint32_t khz10[ALE_CHANS] = { 35960, 71020, 101455, 141090, 181060, 210960, 249260, 281460 };

    for (int i = 0; i < ALE_CHANS; i++)
        CHECK_EQ(ale_chan_hz[i], khz10[i] * 100u);
    /* the scan goes round those not left out, each once, and stays on the only one */
    for (uint32_t skip = 0; skip < 1u << ALE_CHANS; skip++)
        for (int at = 0; at < ALE_CHANS; at++) {
            uint32_t seen = 0;
            int c = at;

            for (int k = 0; k < ALE_CHANS; k++) {
                c = ale_chan_next(c, skip);
                CHECK(c >= 0 && c < ALE_CHANS);
                seen |= 1u << c;
            }
            if ((~skip & 0xFFu & ~(1u << at)) != 0)
                CHECK_EQ(seen & ~(1u << at), ~skip & 0xFFu & ~(1u << at));
            else
                CHECK_EQ(seen, 1u << at);
        }
    CHECK_EQ(ale_chan_next(7, 0), 0);
    CHECK_EQ(ale_chan_next(2, 1u << 3 | 1u << 4), 5);
}

static void type_names(void)
{
    CHECK_STR(ale_run_type(SBX_ALE_TO), "TO");
    CHECK_STR(ale_run_type(SBX_ALE_TIS), "TIS");
    CHECK_STR(ale_run_type(SBX_ALE_TWAS), "TWAS");
    CHECK_STR(ale_run_type(SBX_ALE_FROM), "FROM");
    CHECK_STR(ale_run_type(99), "?");
}

#endif

int main(void)
{
#ifdef ALE_NO_LIB
    printf("test_ale_app: not run: no shackbox-modes PC build with the ALE receiver (SBX_MODES_HOST_LIB)\n");
    return check_done("test_ale_app");
#else
    guards();
    type_names();
    channels();
    a_call_is_heard();
    noise_alone();
#endif
    return check_done("test_ale_app");
}
