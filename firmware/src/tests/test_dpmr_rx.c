/* dpmr_rx.c with the decoder's events scripted here (the decoder itself
 * is shackbox-modes' and tested there, on its own test encoder's
 * signals only):
 *
 * - the listener: dpmr_rx_want(1) sets it (and so every keying is
 *   refused, voc_cmd.c), dpmr_rx_want(0) lets it go; its start restarts
 *   the decoder with the polarity chosen; a change of polarity reaches
 *   the decoder on the next samples;
 * - headers, payload frames, IDs, END and a lost call become calls:
 *   IDs, channel code, voice or data (communications mode 0 and 1 voice,
 *   a packet header data), emergency, frames and those with the CCH
 *   failed, how it ended (END, lost, quiet for DPMR_IDLE_MS); late entry
 *   (frames with no header); the same IDs again soon after: the same
 *   call; the ring of DPMR_CALLS, newest first; CLEAR;
 * - a voice call's frames: the four TCH blocks to the vocoder (codec 1,
 *   9 bytes each, as DMR's), not with VOICE off, not for data, not for a
 *   packet call;
 * - the rows and the dPMR446 channels.
 *
 * IDs are made up. */
#include <stdarg.h>
#include <stdio.h>
#include "rtos.h"
#include "../app/recfile.c"
#include "../apps/dpmr/dpmr_rx.c"

struct gps_state gps;
static const struct dv_listen *listening;
void (*dv_voice)(int codec, const uint8_t *b, int n);

void voc_link_listen(const struct dv_listen *l)
{
    listening = l;
}

/* ---- the decoder, scripted ---- */
static struct sbx_dpmr_event script[16];
static int script_n, script_at, inits, invert_now = -1;
static uint32_t pushed;

int sbx_dpmr_init(void)
{
    inits++;
    script_n = script_at = 0;
    return 0;
}

void sbx_dpmr_set_invert(int on)
{
    invert_now = on;
}

void sbx_dpmr_push(const int16_t *x, int n)
{
    pushed += (uint32_t)n;
}

int sbx_dpmr_read(struct sbx_dpmr_event *out)
{
    if (script_at >= script_n)
        return 0;
    *out = script[script_at++];
    return 1;
}

void sbx_dpmr_counts(struct sbx_dpmr_counts *out)
{
    memset(out, 0, sizeof *out);
    out->frames = 7;
}

/* ---- what reached the vocoder ---- */
static int voiced, voice_codec_bad;
static uint8_t last_voice[9];

static void voice(int codec, const uint8_t *b, int n)
{
    if (codec != 1 || n != 9)
        voice_codec_bad++;
    memcpy(last_voice, b, 9);
    voiced++;
}

static struct sbx_dpmr_event ev(int kind)
{
    struct sbx_dpmr_event e;

    memset(&e, 0, sizeof e);
    e.kind = kind;
    e.cc = -1;
    e.crc_ok = 1;
    return e;
}

static struct sbx_dpmr_event header(uint32_t calling, uint32_t called, int mode, int cc)
{
    struct sbx_dpmr_event e = ev(SBX_DPMR_HEADER);

    e.calling = calling;
    e.called = called;
    e.mode = mode;
    e.cc = cc;
    return e;
}

static struct sbx_dpmr_event frame(int mode, int crc_ok, int cc)
{
    struct sbx_dpmr_event e = ev(SBX_DPMR_FRAME);

    e.mode = mode;
    e.crc_ok = crc_ok;
    e.cc = cc;
    for (int b = 0; b < 4; b++)
        for (int i = 0; i < 9; i++)
            e.tch[b][i] = (uint8_t)(b * 16 + i);
    return e;
}

/* the events in, then samples through the listener at @ms */
static void run(uint32_t ms, int n_events, ...)
{
    static int16_t x[120];
    va_list ap;

    script_n = script_at = 0;           /* the last run's all taken */
    va_start(ap, n_events);
    for (int i = 0; i < n_events; i++)
        script[script_n++] = va_arg(ap, struct sbx_dpmr_event);
    va_end(ap);
    host_rtos_ticks = ms;
    listening->rx_samples(x, 120);
}

static void test_listener(void)
{
    struct dpmr_rx_status s;

    dpmr_rx_want(1);
    CHECK(listening != 0);
    CHECK_STR(listening->name, "dPMR");
    CHECK(listening->rx_samples == dpmr_rx_samples);
    dpmr_rx_status(&s);
    CHECK(s.on);
    CHECK(s.voice_on);                  /* voice on at the start */
    dpmr_rx_invert(1);
    listening->rx_start();              /* the vocoders' task takes it: the decoder from the start */
    CHECK_EQ(inits, 1);
    CHECK_EQ(invert_now, 1);
    dpmr_rx_invert(0);
    run(0, 0);
    CHECK_EQ(invert_now, 0);            /* to the decoder with the next samples */
    CHECK_EQ(pushed, 120);
    dpmr_rx_status(&s);
    CHECK_EQ(s.samples, 120);
    CHECK_EQ(s.counts.frames, 7);
    dpmr_rx_want(0);
    CHECK(listening == 0);
    dpmr_rx_status(&s);
    CHECK(!s.on);
}

static void test_calls(void)
{
    struct dpmr_rx_status s;
    struct dpmr_call c;
    char t[96];

    dv_voice = voice;
    gps.time_ok = 1;
    gps.year = 2026;
    gps.month = 12;
    gps.day = 17;
    gps.hh = 15;
    gps.mm = 4;
    gps.ss = 9;
    dpmr_rx_clear();
    dpmr_rx_want(1);
    listening->rx_start();

    /* a voice call: header, frames (one with the CCH failed), END */
    run(1000, 3, header(1234567, 7654321, 0, 12), frame(0, 1, 12), frame(0, 0, -1));
    CHECK_EQ(voiced, 8);                /* four blocks a frame, the failed CCH's too */
    CHECK_EQ(voice_codec_bad, 0);
    CHECK_EQ(last_voice[0], 48);
    CHECK_EQ(last_voice[8], 56);
    CHECK_EQ(dpmr_rx_get(0, &c), 0);
    CHECK_EQ(c.calling, 1234567);
    CHECK_EQ(c.called, 7654321);
    CHECK_EQ(c.cc, 12);
    CHECK(c.voice);
    CHECK(!c.packet);
    CHECK_EQ(c.frames, 2);
    CHECK_EQ(c.bad, 1);
    CHECK_EQ(c.how, DPMR_OPEN);
    CHECK_EQ(c.hh, 15);
    run(1100, 1, ev(SBX_DPMR_END));
    CHECK_EQ(dpmr_rx_get(0, &c), 0);
    CHECK_EQ(c.how, DPMR_ENDED);
    dpmr_row(t, sizeof t, &c);
    CHECK_STR(t, "15:04:09 1234567 > 7654321 CC 12 VOICE 2 END");
    dpmr_rx_status(&s);
    CHECK_EQ(s.n, 1);
    CHECK_EQ(s.cc_heard, 12);
    CHECK_EQ(s.voice_frames, 8);

    /* VOICE off: the call kept, nothing to the vocoder */
    dpmr_rx_voice(0);
    run(2000, 2, header(1234567, 7654321, 1, 12), frame(1, 1, 12));
    CHECK_EQ(voiced, 8);
    CHECK_EQ(dpmr_rx_get(0, &c), 0);
    CHECK(c.voice);
    CHECK_EQ(c.mode, 1);
    dpmr_rx_voice(1);
    /* the same IDs again within DPMR_SAME_MS: the same call */
    run(2500, 1, header(1234567, 7654321, 1, 12));
    dpmr_rx_status(&s);
    CHECK_EQ(s.n, 2);
    /* quiet past DPMR_IDLE_MS: over, no END heard */
    run(2500 + DPMR_IDLE_MS + 1, 0);
    CHECK_EQ(dpmr_rx_get(0, &c), 0);
    CHECK_EQ(c.how, DPMR_QUIET);

    /* data (mode 2) and a packet header: never to the vocoder */
    run(9000, 2, header(1000001, 2000002, 2, 5), frame(2, 1, 5));
    CHECK_EQ(voiced, 8);
    CHECK_EQ(dpmr_rx_get(0, &c), 0);
    CHECK(!c.voice);
    {
        struct sbx_dpmr_event p = header(1000001, 2000002, 0, 5);

        p.header_kind = 1;
        p.emergency = 1;
        run(12000, 2, p, frame(0, 1, 5));
    }
    CHECK_EQ(voiced, 8);
    CHECK_EQ(dpmr_rx_get(0, &c), 0);
    CHECK(c.packet && !c.voice && c.emergency);
    CHECK_EQ(dpmr_rx_get(1, &c), 0);    /* the data call before it: closed by the new one */
    CHECK_EQ(c.how, DPMR_QUIET);
    run(12100, 1, ev(SBX_DPMR_LOST));
    CHECK_EQ(dpmr_rx_get(0, &c), 0);
    CHECK_EQ(c.how, DPMR_LOST);
    dpmr_row(t, sizeof t, &c);
    CHECK_STR(t, "15:04:09 1000001 > 2000002 CC 5 PACKET 1 LOST EMERG");

    /* late entry: frames first, the IDs from the superframe after */
    gps.time_ok = 0;
    run(20000, 1, frame(0, 1, -1));
    CHECK_EQ(voiced, 12);
    CHECK_EQ(dpmr_rx_get(0, &c), 0);
    CHECK_EQ(c.calling, 0);
    CHECK_EQ(c.cc, -1);
    dpmr_row(t, sizeof t, &c);
    CHECK_STR(t, "--:--:-- ? > ? CC -- VOICE 1 ");
    {
        struct sbx_dpmr_event i = ev(SBX_DPMR_IDS);

        i.calling = 0x1234567;          /* over 24 bits: cut to 24 */
        i.called = 42;
        run(20100, 1, i);
    }
    CHECK_EQ(dpmr_rx_get(0, &c), 0);
    CHECK_EQ(c.calling, 0x234567);
    CHECK_EQ(c.called, 42);
    CHECK_EQ(c.frames, 1);              /* the same call */

    /* the ring: the oldest go */
    for (int k = 0; k < DPMR_CALLS + 3; k++)
        run(30000 + (uint32_t)k * 10000, 2, header(100 + (uint32_t)k, 1, 0, 1), ev(SBX_DPMR_END));
    dpmr_rx_status(&s);
    CHECK_EQ(s.n, DPMR_CALLS);
    CHECK_EQ(dpmr_rx_get(0, &c), 0);
    CHECK_EQ(c.calling, 100 + DPMR_CALLS + 2);
    CHECK_EQ(dpmr_rx_get(DPMR_CALLS - 1, &c), 0);
    CHECK_EQ(c.calling, 103);
    CHECK_EQ(dpmr_rx_get(DPMR_CALLS, &c), -1);

    /* closing the page: an open call is over, the list kept until CLEAR */
    run(200000, 1, header(5, 6, 0, 1));
    dpmr_rx_want(0);
    CHECK_EQ(dpmr_rx_get(0, &c), 0);
    CHECK_EQ(c.how, DPMR_QUIET);
    dpmr_rx_clear();
    CHECK_EQ(dpmr_rx_get(0, &c), -1);
}

static void test_bits(void)
{
    CHECK(dpmr_voice_mode(0));
    CHECK(dpmr_voice_mode(1));
    CHECK(!dpmr_voice_mode(2));
    CHECK(!dpmr_voice_mode(3));
    CHECK(!dpmr_voice_mode(7));
    CHECK_EQ(dpmr446_hz(1), 446103125u);
    CHECK_EQ(dpmr446_hz(16), 446196875u);
    CHECK_EQ(dpmr446_hz(0), 0);
    CHECK_EQ(dpmr446_hz(17), 0);
}

int main(void)
{
    test_listener();
    test_calls();
    test_bits();
    return check_done("dpmr_rx");
}
