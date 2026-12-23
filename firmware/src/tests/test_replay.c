/* Instant replay's store (replay_buf.c): the IMA ADPCM coder against its
 * tables' rules and a sine's level and SNR through it; the rates (16 kHz
 * to 8 kHz, 8 kHz to 48 kHz) against their designs and on sines; the ring:
 * its size, its order across the wrap, blocks gone or being written never
 * decoded, a reader at the playback's pace never overtaken. The SHARC's
 * side (src/dsp/replay.c): the 65 word, the ARM's sound in place of the
 * receive audio only while on and not transmitting. replay.c, with the
 * radio's side stood in for: nothing taken from the heap or asked of the
 * feed while OFF, the store's exact cost while ON, a refusal from the heap
 * a note (never the malloc-failed hook); playing starts the DSP's
 * replay, plays all of it at its level and gives the receive audio back
 * when it ends, when stopped (EXIT), on transmit, in a digital voice mode
 * or when the setting changes, while the store goes on keeping the
 * receive audio; saving makes an 8 kHz WAV of it on a card (rec.c) that
 * reads back, and the store is not given back under it. Nothing here can
 * key: replay.c links without any transmit entry point (none is stood in
 * for below), and tools/test_tx_paths.py checks its source. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "rtos.h"
#include "host.h"
#include "../app/replay_buf.c"
#include "../dsp/replay.c"
#include "../fs/fat.c"
#include "../fs/sd_paths.c"              /* rec.c finds RECORD's folders through it (sd-layout) */
#include "../app/recfile.c"
#include "../app/sd_text.c"
#include "../app/rec.c"
#include "../app/page_mem.c"
#include "../app/replay.c"

#define PI 3.14159265358979323846

/* @s holds @part */
static int has(const char *s, const char *part)
{
    for (; *s; s++) {
        int i = 0;

        while (part[i] && s[i] == part[i])
            i++;
        if (!part[i])
            return 1;
    }
    return !*part;
}

static double rms(const int16_t *x, int n)
{
    double e = 0;

    for (int i = 0; i < n; i++)
        e += (double)x[i] * x[i];
    return sqrt(e / n);
}

/* the level of @hz in @x (@n samples at @rate): the amplitude of that sine */
static double tone(const int16_t *x, int n, double hz, double rate)
{
    double c = 0, s = 0;

    for (int i = 0; i < n; i++) {
        c += x[i] * cos(2 * PI * hz * i / rate);
        s += x[i] * sin(2 * PI * hz * i / rate);
    }
    return 2 * sqrt(c * c + s * s) / n;
}

static double db(double a, double b)
{
    return 20 * log10(a / b);
}

/* ------------------------------------------------------------ the coder */

static void test_tables(void)
{
    /* the IMA's step table: 89 steps from 7 to 32767, each 1.1 times the
     * last or so (rounded to whole steps: within 1.06 .. 1.15 at the
     * bottom, 1.09 .. 1.112 from the 20th on) */
    CHECK_EQ((int)(sizeof step_size / sizeof step_size[0]), 89);
    CHECK_EQ(step_size[0], 7);
    CHECK_EQ(step_size[88], 32767);
    for (int i = 1; i < 89; i++) {
        double r = (double)step_size[i] / step_size[i - 1];

        CHECK(step_size[i] > step_size[i - 1]);
        CHECK(r > 1.06 && r < 1.15);
        if (i >= 20)
            CHECK(r > 1.09 && r < 1.112);
    }
    /* the index: down one for the small codes, up 2, 4, 6, 8 for the big */
    for (int c = 0; c < 4; c++)
        CHECK_EQ(index_step[c], -1);
    for (int c = 4; c < 8; c++)
        CHECK_EQ(index_step[c], 2 * (c - 3));
}

/* the coder on its own: decoding each code tracks the encoder's own
 * prediction exactly, and a sine comes back at its level, 20 dB or more
 * over the coding noise */
static void test_coder(void)
{
    static int16_t in[8000], out[8000];
    struct replay_adpcm e = { 0, 0 }, d = { 0, 0 };
    double noise = 0;

    for (int i = 0; i < 8000; i++)
        in[i] = (int16_t)(10000 * sin(2 * PI * 1000 * i / 8000.0) + 3000 * sin(2 * PI * 300 * i / 8000.0));
    for (int i = 0; i < 8000; i++) {
        int code = replay_adpcm_encode(&e, in[i]);

        CHECK(code >= 0 && code < 16);
        out[i] = (int16_t)replay_adpcm_decode(&d, code);
        CHECK_EQ(out[i], e.pred);
        CHECK_EQ(d.index, e.index);
    }
    for (int i = 400; i < 8000; i++)    /* after the step has grown */
        noise += (double)(out[i] - in[i]) * (out[i] - in[i]);
    noise = sqrt(noise / 7600);
    printf("replay: IMA ADPCM, 1 kHz + 300 Hz: SNR %.1f dB, level %.2f dB\n",
           db(rms(in + 400, 7600), noise), db(rms(out + 400, 7600), rms(in + 400, 7600)));
    CHECK(db(rms(in + 400, 7600), noise) > 20);
    CHECK(fabs(db(rms(out + 400, 7600), rms(in + 400, 7600))) < 0.5);

    /* full scale either way: clamped, not wrapped */
    e.pred = 0;
    e.index = 0;
    for (int i = 0; i < 200; i++)
        replay_adpcm_encode(&e, 32767);
    CHECK(e.pred > 32000);
    for (int i = 0; i < 200; i++)
        replay_adpcm_encode(&e, -32768);
    CHECK(e.pred < -32000);
    CHECK(e.index >= 0 && e.index <= 88);
}

/* a block: Microsoft's layout (the first sample and the index in the
 * header, then two samples a byte, the earlier low) and back */
static void test_block(void)
{
    static int16_t in[REPLAY_BLOCK_SAMPLES], out[REPLAY_BLOCK_SAMPLES];
    uint8_t b[REPLAY_BLOCK];
    struct replay_adpcm e;
    int index;

    CHECK_EQ(REPLAY_BLOCK_SAMPLES, 505);
    for (int i = 0; i < REPLAY_BLOCK_SAMPLES; i++)
        in[i] = (int16_t)(8000 * sin(2 * PI * 700 * i / 8000.0) - 1234);
    index = replay_block_encode(in, REPLAY_BLOCK_SAMPLES, 30, b);
    CHECK_EQ(b[0] | b[1] << 8, (uint16_t)in[0]);
    CHECK_EQ(b[2], 30);
    CHECK_EQ(b[3], 0);
    /* the nibbles as the coder makes them, in order */
    e.pred = in[0];
    e.index = 30;
    for (int i = 1; i < REPLAY_BLOCK_SAMPLES; i++) {
        int code = replay_adpcm_encode(&e, in[i]);
        uint8_t byte = b[4 + (i - 1) / 2];

        CHECK_EQ(i & 1 ? byte & 15 : byte >> 4, code);
    }
    CHECK_EQ(index, e.index);
    CHECK_EQ(replay_block_decode(b, out), 0);
    CHECK_EQ(out[0], in[0]);            /* the header's sample, exact */
    CHECK_EQ(out[REPLAY_BLOCK_SAMPLES - 1], e.pred);
    CHECK(fabs(db(rms(out + 50, 455), rms(in + 50, 455))) < 0.5);

    /* a damaged header: not decoded */
    b[2] = 89;
    CHECK_EQ(replay_block_decode(b, out), -1);
    b[2] = 30;
    b[3] = 1;
    CHECK_EQ(replay_block_decode(b, out), -1);

    /* a short block: the rest of it zero */
    replay_block_encode(in, 3, 0, b);
    CHECK(b[4] != 0);
    for (int i = 5; i < REPLAY_BLOCK; i++)
        CHECK_EQ(b[i], 0);
}

/* ------------------------------------------------------------ the rates */

static double blackman(int k, int n)
{
    double u = 2 * PI * k / (n - 1);

    return 0.42 - 0.5 * cos(u) + 0.08 * cos(2 * u);
}

/* the tables against their designs: within 1 LSB but where each was
 * moved so it sums to exactly 1 (32768): the low-pass's two middle taps,
 * one tap of each phase */
static void test_designs(void)
{
    double h[REPLAY_DEC_TAPS], sum = 0, p[REPLAY_UP][REPLAY_UP_TAPS];
    int total = 0, off = 0;

    for (int k = 0; k < REPLAY_DEC_TAPS; k++) {
        double t = k - (REPLAY_DEC_TAPS - 1) / 2.0, x = 2 * PI * 3400.0 / 16000 * t;

        h[k] = 2 * 3400.0 / 16000 * sin(x) / x * blackman(k, REPLAY_DEC_TAPS);
        sum += h[k];
    }
    for (int k = 0; k < REPLAY_DEC_TAPS; k++) {
        total += dec_taps[k];
        if (abs(dec_taps[k] - (int)lround(h[k] / sum * 32768)) > 1) {
            off++;
            CHECK(k == REPLAY_DEC_TAPS / 2 - 1 || k == REPLAY_DEC_TAPS / 2);
        }
    }
    CHECK_EQ(total, 32768);
    CHECK(off <= 2);

    for (int k = 0; k < REPLAY_UP * REPLAY_UP_TAPS; k++) {
        double t = (k - (REPLAY_UP * REPLAY_UP_TAPS - 1) / 2.0) / REPLAY_UP, x = PI * 0.9 * t;

        p[k % REPLAY_UP][k / REPLAY_UP] = 0.9 * (x == 0 ? 1 : sin(x) / x) * blackman(k, REPLAY_UP * REPLAY_UP_TAPS);
    }
    for (int ph = 0; ph < REPLAY_UP; ph++) {
        double s = 0;
        int moved = 0;

        total = 0;
        for (int i = 0; i < REPLAY_UP_TAPS; i++)
            s += p[ph][i];
        for (int i = 0; i < REPLAY_UP_TAPS; i++) {
            total += up_taps[ph][i];
            if (abs(up_taps[ph][i] - (int)lround(p[ph][i] / s * 32768)) > 1)
                moved++;
        }
        CHECK_EQ(total, 32768);
        CHECK(moved <= 1);
    }
}

/* 16 kHz to 8 kHz: 1 kHz through at its level; 6 kHz (it would fold onto
 * 2 kHz) and 4.5 kHz 60 dB down or more; one output for two inputs */
static void test_dec(void)
{
    static int16_t out[8000];
    static const struct { double hz, most_db; } t[] = {
        { 300, 0.1 }, { 1000, 0.1 }, { 2500, 0.2 }, { 4500, -60 }, { 6000, -60 }, { 7000, -60 },
    };

    for (unsigned k = 0; k < sizeof t / sizeof t[0]; k++) {
        struct replay_dec d;
        int n = 0;
        double fold = t[k].hz < 4000 ? t[k].hz : 8000 - t[k].hz;

        memset(&d, 0, sizeof d);
        for (int i = 0; i < 16000; i++) {
            int16_t s = (int16_t)(10000 * sin(2 * PI * t[k].hz * i / 16000.0)), y;

            if (replay_dec_put(&d, s, &y))
                out[n++] = y;
        }
        CHECK_EQ(n, 8000);
        {
            double g = db(tone(out + 100, 7900, fold, 8000) + 1e-3, 10000);

            printf("replay: 16 to 8 kHz, %.0f Hz: %.1f dB\n", t[k].hz, g);
            if (t[k].most_db > 0)
                CHECK(fabs(g) < t[k].most_db);
            else
                CHECK(g < t[k].most_db);
        }
    }
}

/* 8 kHz to 48 kHz: 1 kHz at its level, its image at 7 kHz 40 dB down; a
 * steady level stays exactly (each phase sums to 1) */
static void test_up(void)
{
    static int16_t in[800], out[4800];
    struct replay_up u;
    double g, image;

    memset(&u, 0, sizeof u);
    for (int i = 0; i < 800; i++)
        in[i] = (int16_t)(10000 * sin(2 * PI * 1000 * i / 8000.0));
    replay_up6(&u, in, 800, out);
    g = db(tone(out + 600, 4200, 1000, 48000), 10000);
    image = db(tone(out + 600, 4200, 7000, 48000) + 1e-3, 10000);
    printf("replay: 8 to 48 kHz: 1 kHz %.2f dB, its image at 7 kHz %.1f dB\n", g, image);
    CHECK(fabs(g) < 0.2);
    CHECK(image < -40);

    memset(&u, 0, sizeof u);
    for (int i = 0; i < 800; i++)
        in[i] = 12345;
    replay_up6(&u, in, 800, out);
    for (int i = 600; i < 4800; i++)
        CHECK_EQ(out[i], 12345);
}

/* ------------------------------------------------------------ the ring */

static uint8_t mem[200000] __attribute__((aligned(4)));

/* a block's worth at 8 kHz, every sample @v: its first sample is kept
 * exactly (the header's), so it names the block */
static void put_one_block(struct replay_ring *r, int v)
{
    for (int i = 0; i < REPLAY_BLOCK_SAMPLES; i++)
        replay_ring_put8k(r, (int16_t)v);
}

static void test_ring_size(void)
{
    struct replay_ring r;

    /* 30 s: 240000 samples, 476 blocks of 505; the ring 2 more and the
     * one being written; 256 bytes and a number each */
    CHECK_EQ(replay_ring_blocks(30), 476);
    CHECK_EQ(replay_ring_bytes(30), 479 * 260);
    CHECK_EQ(replay_ring_bytes(10), (159 + 3) * 260);
    CHECK_EQ(replay_ring_bytes(60), (951 + 3) * 260);
    printf("replay: the store for 10 / 20 / 30 / 60 s: %u / %u / %u / %u bytes\n",
           replay_ring_bytes(10), replay_ring_bytes(20), replay_ring_bytes(30), replay_ring_bytes(60));
    replay_ring_init(&r, mem, 30);
    CHECK_EQ(r.keep, 476);
    CHECK_EQ(r.n, 479);
    CHECK((uint8_t *)r.blocks + r.n * REPLAY_BLOCK <= mem + replay_ring_bytes(30));
    CHECK((uint8_t *)(r.seq + r.n) <= r.blocks);
}

/* the order across the wrap; what is gone, and what is being written,
 * not read */
static void test_ring_order(void)
{
    static int16_t out[REPLAY_BLOCK_SAMPLES];
    struct replay_ring r;
    uint32_t first, last;

    replay_ring_init(&r, mem, 1);       /* 1 s: 16 blocks, a ring of 19 */
    CHECK_EQ(r.keep, 16);
    CHECK_EQ(r.n, 19);
    CHECK_EQ(replay_ring_snap(&r, &first, &last), 0);
    CHECK_EQ(replay_ring_read(&r, 1, out), -1);         /* not yet */

    /* five blocks: all five, the oldest first */
    for (int b = 1; b <= 5; b++)
        put_one_block(&r, b * 100);
    CHECK_EQ(replay_ring_snap(&r, &first, &last), 5);
    CHECK_EQ(first, 1);
    CHECK_EQ(last, 5);
    for (uint32_t no = first; no <= last; no++) {
        CHECK_EQ(replay_ring_read(&r, no, out), 0);
        CHECK_EQ(out[0], (int16_t)(no * 100));
    }
    CHECK_EQ(replay_ring_read(&r, 6, out), -1);         /* half: not yet a block */

    /* round the ring three times: the length's worth, the newest last */
    for (int b = 6; b <= 60; b++)
        put_one_block(&r, b * 100);
    CHECK_EQ(replay_ring_snap(&r, &first, &last), 16);
    CHECK_EQ(first, 45);
    CHECK_EQ(last, 60);
    for (uint32_t no = first; no <= last; no++) {
        CHECK_EQ(replay_ring_read(&r, no, out), 0);
        CHECK_EQ(out[0], (int16_t)(no * 100));
        for (int i = 405; i < REPLAY_BLOCK_SAMPLES; i++)        /* a steady level comes back to it */
            CHECK(abs(out[i] - (int)(no * 100)) <= 8);
    }
    /* block 42 shares its slot with 61, the next written: refused already;
     * 43 (the oldest the guard keeps) read */
    CHECK_EQ(replay_ring_read(&r, 42, out), -1);
    CHECK_EQ(replay_ring_read(&r, 43, out), 0);
    replay_ring_put8k(&r, 1);           /* 61 begun: 43 still there */
    CHECK_EQ(r.seq[(61 - 1) % r.n], 0);
    CHECK_EQ(replay_ring_read(&r, 43, out), 0);
    for (int i = 1; i < REPLAY_BLOCK_SAMPLES; i++)
        replay_ring_put8k(&r, 1);       /* 61 done: 43 refused, 44 read */
    CHECK_EQ(replay_ring_read(&r, 43, out), -1);
    CHECK_EQ(replay_ring_read(&r, 44, out), 0);
    CHECK_EQ(replay_ring_read(&r, 61, out), 0);
    CHECK_EQ(out[0], 1);
    CHECK_EQ(replay_ring_read(&r, 0, out), -1);
    /* a slot's number changed under a reader: refused, never decoded */
    r.seq[(50 - 1) % r.n] = 0;
    CHECK_EQ(replay_ring_read(&r, 50, out), -1);
}

/* a reader at the playback's pace (a block read for each block written)
 * reads every block of the snapshot; one at half the pace is told when the
 * writer has caught it up, and gets nothing stale */
static void test_ring_pace(void)
{
    static int16_t out[REPLAY_BLOCK_SAMPLES];
    struct replay_ring r;
    uint32_t first, last, no;
    int ok = 1;

    replay_ring_init(&r, mem, 1);
    for (int b = 1; b <= 40; b++)
        put_one_block(&r, b);
    for (int i = 0; i < 300; i++)       /* the next block part written */
        replay_ring_put8k(&r, 9999);
    replay_ring_snap(&r, &first, &last);
    for (no = first; no <= last; no++) {
        if (replay_ring_read(&r, no, out) || out[0] != (int16_t)no)
            ok = 0;
        put_one_block(&r, 9999);
    }
    CHECK(ok);

    replay_ring_init(&r, mem, 1);
    for (int b = 1; b <= 40; b++)
        put_one_block(&r, b);
    replay_ring_snap(&r, &first, &last);
    for (no = first; no <= last; no++) {
        if (replay_ring_read(&r, no, out))
            break;
        CHECK_EQ(out[0], (int16_t)no);
        put_one_block(&r, 9999);
        put_one_block(&r, 9999);
    }
    CHECK(no <= last);                  /* caught up, and said so */
}

/* a sine through the whole store at 16 kHz: its level kept, the coding
 * noise 20 dB down or more (against the same audio taken to 8 kHz alone) */
static void test_ring_sine(void)
{
    static int16_t ref[16000], got[16000];
    struct replay_ring r;
    struct replay_dec d;
    uint32_t first, last, n = 0, m = 0;
    double noise = 0;

    replay_ring_init(&r, mem, 2);
    memset(&d, 0, sizeof d);
    for (int i = 0; i < 32000; i++) {
        int16_t s = (int16_t)(12000 * sin(2 * PI * 1200 * i / 16000.0)), y;

        replay_ring_put(&r, s);
        if (replay_dec_put(&d, s, &y))
            ref[m++] = y;
    }
    CHECK_EQ(m, 16000);
    CHECK_EQ(replay_ring_snap(&r, &first, &last), 31);  /* 16000 at 8 kHz: 31 whole blocks */
    CHECK_EQ(first, 1);
    for (uint32_t no = first; no <= last; no++) {
        CHECK_EQ(replay_ring_read(&r, no, got + n), 0);
        n += REPLAY_BLOCK_SAMPLES;
    }
    /* block @first starts at 8 kHz sample (first - 1) * 505 */
    {
        uint32_t at = (first - 1) * REPLAY_BLOCK_SAMPLES;

        for (uint32_t i = 100; i < n; i++)
            noise += (double)(got[i] - ref[at + i]) * (got[i] - ref[at + i]);
        noise = sqrt(noise / (n - 100));
        printf("replay: 1.2 kHz through the store: level %.2f dB, SNR %.1f dB\n",
               db(rms(got + 100, (int)n - 100), rms(ref + at + 100, (int)n - 100)),
               db(rms(ref + at + 100, (int)n - 100), noise));
        CHECK(fabs(db(rms(got + 100, (int)n - 100), rms(ref + at + 100, (int)n - 100))) < 0.5);
        CHECK(db(rms(ref + at + 100, (int)n - 100), noise) > 20);
    }
}

/* ------------------------------------------------------------ the SHARC */

static void test_dsp(void)
{
    replay_on = 0;
    CHECK(replay_out(0.25f, 0, 16384) == 0.25f);        /* off, as at the start */
    replay_word(0x65000001);
    CHECK(replay_on);
    CHECK(replay_out(0.25f, 0, 16384) == 0.5f);         /* the ARM's sound, Q15 */
    CHECK(replay_out(0.25f, 0, -32768) == -1.0f);
    CHECK(replay_out(0.25f, 0, 0) == 0.0f);             /* no sound word: silence, not the receiver */
    CHECK(replay_out(0.25f, 1, 16384) == 0.25f);        /* transmitting: never the replay */
    replay_word(0x65000000);
    CHECK(!replay_on);
    CHECK(replay_out(0.25f, 0, 16384) == 0.25f);
    replay_word(0x65000002);                            /* bit 0 only */
    CHECK(!replay_on);
}

/* ------------------------------------------------------------ replay.c */

/* the radio's side, stood in for */
struct radio_state radio;
struct radio_tx_state radio_tx;
struct play_stats play_stats;
struct gps_state gps;

static int audio_users;                 /* radio_audio_use's mask */
static int dsp_replay;                  /* the 65 word's last value */
static int replay_words;                /* 65 words sent */
static int play_starts;
static int line_ok = 1;                 /* play_audio_put takes the sound */
static int ahead_ms;                    /* what the DSP has yet to play */
static int16_t heard48[48000 * 12];     /* the sound sent, 48 kHz */
static uint32_t heard_n;
static int log_errors;

void log_write(enum log_level level, const char *tag, const char *fmt, ...)
{
    (void)tag, (void)fmt;
    log_errors += level == LOG_ERROR;
}

void radio_audio_use(int who, int on)
{
    audio_users = on ? audio_users | who : audio_users & ~who;
}

void radio_replay_audio(int on)
{
    dsp_replay = on;
    replay_words++;
}

void play_audio_start(void)
{
    play_starts++;
}

int play_audio_put(const int16_t *s, int n)
{
    if (!line_ok)
        return 0;
    for (int i = 0; i < n && heard_n < sizeof heard48 / sizeof heard48[0]; i++)
        heard48[heard_n++] = s[i];
    ahead_ms += n / 48;
    return n;
}

int play_ahead_ms(void)
{
    return ahead_ms;
}

void play_stop(void)
{
}

static double tone_hz = 1000;
static uint32_t fed16;                  /* 16 kHz samples fed, ever */

/* @n polls of 10 ms: the feed's 160 samples of the tone, the poll, the DSP
 * playing 10 ms of what it was sent */
static void polls(int n, int setting)
{
    for (int k = 0; k < n; k++) {
        for (int i = 0; i < 160; i++, fed16++)
            replay_sample((int16_t)(10000 * sin(2 * PI * tone_hz * fed16 / 16000.0)));
        replay_poll(setting);
        ahead_ms = ahead_ms > 10 ? ahead_ms - 10 : 0;
    }
}

static struct replay_status now(void)
{
    struct replay_status s;

    replay_status(&s);
    return s;
}

static void test_alloc(void)
{
    size_t base = host_heap_used;
    struct replay_status s;
    char t[32];

    /* OFF: nothing taken, the feed not asked for, nothing played */
    polls(10, 0);
    CHECK_EQ(host_heap_used, base);
    CHECK_EQ(audio_users & RADIO_AUDIO_REPLAY, 0);
    CHECK(store == 0);
    CHECK_EQ(replay_play(), -1);
    CHECK(has(now().note, "OFF"));
    CHECK_EQ(replay_save(), -1);
    CHECK_EQ(replay_words, 0);

    /* the settings' values: 10, 20, 30, 60, anything else OFF */
    CHECK_EQ(replay_seconds_of(30), 30);
    CHECK_EQ(replay_seconds_of(0), 0);
    CHECK_EQ(replay_seconds_of(31), 0);
    CHECK_EQ(replay_seconds_of(255), 0);
    CHECK_EQ(replay_next_setting(0), 10);
    CHECK_EQ(replay_next_setting(10), 20);
    CHECK_EQ(replay_next_setting(20), 30);
    CHECK_EQ(replay_next_setting(30), 60);
    CHECK_EQ(replay_next_setting(60), 0);
    CHECK_EQ(replay_next_setting(99), 10);       /* a damaged byte: from the start */
    replay_setting_text(0, t, sizeof t);
    CHECK_STR(t, "OFF");
    replay_setting_text(30, t, sizeof t);
    CHECK_STR(t, "30 s");

    /* 30 s: the store's exact cost from the heap, the feed asked for */
    polls(1, 30);
    s = now();
    CHECK_EQ(s.seconds, 30);
    CHECK_EQ(s.bytes, sizeof(struct store) + replay_ring_bytes(30));
    CHECK_EQ(host_heap_used, base + s.bytes);
    CHECK(audio_users & RADIO_AUDIO_REPLAY);
    printf("replay: ON at 30 s takes %u bytes of the heap (the ring %u, the rest %u)\n",
           (unsigned)s.bytes, (unsigned)replay_ring_bytes(30), (unsigned)sizeof(struct store));
    polls(1, 30);                       /* the same: nothing more */
    CHECK_EQ(host_heap_used, base + s.bytes);

    /* a damaged byte reads OFF: all given back */
    polls(1, 77);
    CHECK_EQ(host_heap_used, base);
    CHECK_EQ(audio_users & RADIO_AUDIO_REPLAY, 0);
    CHECK_EQ(now().seconds, 0);

    /* refused by the heap (cut up): a note, the length shown refused, the
     * malloc-failed hook never reached, not asked again every poll */
    host_heap_largest = 50000;
    log_errors = 0;
    polls(20, 30);
    s = now();
    CHECK_EQ(s.seconds, 0);
    CHECK_EQ(s.refused, 30);
    CHECK(has(s.note, "no room"));
    CHECK_EQ(host_heap_full, 0);
    CHECK_EQ(log_errors, 1);            /* page_mem_take's one line */
    CHECK_EQ(host_heap_used, base);
    CHECK_EQ(audio_users & RADIO_AUDIO_REPLAY, 0);
    replay_setting_text(30, t, sizeof t);
    CHECK_STR(t, "30 s: no room");
    CHECK_EQ(replay_play(), -1);
    /* a shorter one fits */
    polls(1, 10);
    s = now();
    CHECK_EQ(s.seconds, 10);
    CHECK_EQ(s.refused, 0);
    CHECK_EQ(host_heap_used, base + sizeof(struct store) + replay_ring_bytes(10));
    host_heap_largest = (size_t)-1;
    polls(1, 0);
    CHECK_EQ(host_heap_used, base);
}

/* the sound sent at 48 kHz: the tone's level in it, dB against the feed's */
static double heard_db(uint32_t from, uint32_t n)
{
    return db(tone(heard48 + from, (int)n, tone_hz, 48000), 10000);
}

static void test_play(void)
{
    struct replay_status s;
    uint32_t done0, total;
    int n;

    /* nothing heard yet: nothing played, the DSP not told */
    polls(1, 10);
    replay_play();
    polls(1, 10);
    CHECK_EQ(store->ring.done, 0);
    CHECK(has(now().note, "nothing heard"));
    CHECK_EQ(dsp_replay, 0);
    CHECK_EQ(replay_words, 0);

    /* 3 s heard, played: the DSP told, all of it sent at its level, the
     * receive audio given back at the end, and kept meanwhile */
    polls(300, 10);
    s = now();
    CHECK(s.heard_ms > 2800 && s.heard_ms <= 3000);
    heard_n = 0;
    replay_words = 0;
    CHECK_EQ(replay_play(), 0);
    CHECK(replay_playing());
    done0 = store->ring.done;
    polls(1, 10);
    s = now();
    CHECK_EQ(s.state, REPLAY_PLAYING);
    CHECK_EQ(dsp_replay, 1);
    CHECK_EQ(replay_words, 1);
    CHECK(play_starts > 0);
    total = s.play_total_ms;
    CHECK(total + 1 >= s.heard_ms - 10 && total <= s.heard_ms + 70);
    for (n = 0; n < 1000 && now().state == REPLAY_PLAYING; n++)
        polls(1, 10);
    CHECK(n >= (int)total / 10 - 6 && n <= (int)total / 10 + 25);    /* in its own time */
    CHECK_EQ(now().state, REPLAY_IDLE);
    CHECK(!replay_playing());
    CHECK_EQ(dsp_replay, 0);            /* the receive audio again */
    CHECK_EQ(replay_words, 2);
    CHECK(has(now().note, "played"));
    CHECK(heard_n >= total * 48 && heard_n <= total * 48 + 4800);
    printf("replay: played %u ms in %d polls; the tone at %.2f dB\n", (unsigned)total, n,
           heard_db(4800, total * 48 - 9600));
    CHECK(fabs(heard_db(4800, total * 48 - 9600)) < 1.0);
    CHECK(store->ring.done - done0 >= (uint32_t)n * 10 * 8 / REPLAY_BLOCK_SAMPLES - 1);  /* kept on */

    /* stopped (EXIT): at the next poll, the receive audio again */
    heard_n = 0;
    replay_play();
    polls(50, 10);
    CHECK_EQ(dsp_replay, 1);
    replay_stop();
    polls(1, 10);
    CHECK_EQ(dsp_replay, 0);
    CHECK_EQ(now().state, REPLAY_IDLE);
    CHECK(has(now().note, "stopped"));
    CHECK(heard_n < 48 * 700);
    replay_stop();                      /* stopped again, or before: nothing */
    polls(1, 10);
    CHECK_EQ(dsp_replay, 0);

    /* a stop asked before the play starts: none */
    replay_play();
    replay_stop();
    polls(2, 10);
    CHECK_EQ(dsp_replay, 0);
    CHECK_EQ(now().state, REPLAY_IDLE);

    /* transmitting: refused, and a replay playing ends at once */
    radio_tx.on = 1;
    replay_words = 0;
    CHECK_EQ(replay_play(), -1);
    CHECK(has(now().note, "transmitting"));
    polls(2, 10);
    CHECK_EQ(replay_words, 0);
    radio_tx.on = 0;
    replay_play();
    polls(5, 10);
    CHECK_EQ(dsp_replay, 1);
    radio_tx.on = 1;
    polls(1, 10);
    CHECK_EQ(dsp_replay, 0);
    CHECK(has(now().note, "transmitting"));
    radio_tx.on = 0;

    /* a digital voice mode: the same */
    radio.mode = RADIO_DV;
    CHECK_EQ(replay_play(), -1);
    radio.mode = RADIO_USB;
    replay_play();
    polls(5, 10);
    radio.mode = RADIO_DMR;
    polls(1, 10);
    CHECK_EQ(dsp_replay, 0);
    radio.mode = RADIO_USB;
    /* #107: FreeDV's speech shares the SHARC play ring: refused, and a
       replay playing ends when FreeDV is chosen */
    radio.mode = RADIO_FDV;
    CHECK_EQ(replay_play(), -1);
    radio.mode = RADIO_USB;
    replay_play();
    polls(5, 10);
    CHECK_EQ(dsp_replay, 1);
    radio.mode = RADIO_FDV;
    polls(1, 10);
    CHECK_EQ(dsp_replay, 0);
    radio.mode = RADIO_USB;

    /* no sound line to the DSP: ended, said so */
    line_ok = 0;
    replay_play();
    polls(2, 10);
    CHECK_EQ(dsp_replay, 0);
    CHECK(has(now().note, "no sound line"));
    line_ok = 1;

    /* the setting changed while playing: ended, then the new store */
    replay_play();
    polls(5, 10);
    CHECK_EQ(dsp_replay, 1);
    polls(1, 20);
    CHECK_EQ(dsp_replay, 0);
    CHECK_EQ(now().seconds, 20);
    CHECK_EQ(now().state, REPLAY_IDLE);
    polls(1, 0);
    CHECK_EQ(dsp_replay, 0);
}

static uint8_t image[16 << 20];

static void test_save_card(void)
{
    static uint8_t buf[1 << 20] __attribute__((aligned(4)));
    uint32_t dir, cluster, size, rate, data;
    struct replay_status s;
    size_t used;
    FILE *fp;
    int n;

    if (system("rm -f replay.img; mkfs.vfat -C -F 16 replay.img 16384 >/dev/null") ||
        !(fp = fopen("replay.img", "rb"))) {
        CHECK(!"mkfs.vfat made an image");
        return;
    }
    CHECK_EQ(fread(image, 1, sizeof image, fp), sizeof image);
    fclose(fp);
    host_card(image, sizeof image);
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(fat_mkdir(0, "IC-705", DATE, 0, &ic705_dir), 0);

    /* 10 s kept of 12 s heard; saved: an 8 kHz WAV of it, the store not
     * given back under the save even when the setting goes OFF */
    tone_hz = 700;
    polls(1200, 10);
    used = host_heap_used;
    CHECK_EQ(replay_save(), 0);
    s = now();
    CHECK(s.saving);
    CHECK_EQ(replay_save(), -1);        /* one at a time */
    CHECK(has(now().note, "already"));
    polls(3, 0);                        /* OFF asked meanwhile: waits */
    CHECK_EQ(host_heap_used, used);
    CHECK(store != 0);
    for (n = 0; n < 20 && now().saving; n++)
        rec_poll();
    s = now();
    CHECK(!s.saving);
    CHECK(has(s.note, "saved REC00001.WAV"));
    polls(1, 0);                        /* now given back */
    CHECK(store == 0);
    CHECK_EQ(fat_find_in(ic705_dir, "REC", 1, &dir, &size), 0);
    CHECK_EQ(fat_find_in(dir, "REC00001.WAV", 0, &cluster, &size), 0);
    CHECK_EQ(fat_load(cluster, size, buf, sizeof buf), 0);
    CHECK_EQ(rec_wav_check(buf, (int)size, &rate, &data), 0);
    CHECK_EQ(rate, 8000);
    CHECK_EQ(data, replay_ring_blocks(10) * REPLAY_BLOCK_SAMPLES * 2);
    CHECK_EQ(size, REC_HEADER + data);
    {
        const int16_t *pcm = (const int16_t *)(const void *)(buf + REC_HEADER);
        double g = db(tone(pcm + 100, (int)(data / 2) - 200, tone_hz, 8000), 10000);

        printf("replay: saved %u bytes at 8 kHz; the tone at %.2f dB\n", (unsigned)data, g);
        CHECK(fabs(g) < 1.0);
    }

    /* OFF meanwhile: saving refused, nothing on the card */
    CHECK_EQ(replay_save(), -1);
    rec_poll();
    CHECK_EQ(fat_find_in(dir, "REC00002.WAV", 0, &cluster, &size), E_NOFILE);
    tone_hz = 1000;
}

int main(void)
{
    test_tables();
    test_coder();
    test_block();
    test_designs();
    test_dec();
    test_up();
    test_ring_size();
    test_ring_order();
    test_ring_pace();
    test_ring_sine();
    test_dsp();
    test_alloc();
    test_play();
    test_save_card();
    return check_done("test_replay");
}
