/* CWSKIM.BIN's work (apps/cwskim/skim_run.c) on the receive audio the app
 * gets (apps/rxkit/rx_feed.c: 16 kHz into the ring, 12 kHz out through the
 * library's converter), with shackbox-modes' own skimmer and alerts (its
 * PC build): two CW stations calling CQ in noise are spotted at their
 * offsets and speeds, the one on the watch list (SKIMCALL.TXT's text,
 * comments and all) is an alert and the other is not, NEXT walks the
 * ranked signals, and the offsets give the RF frequency the dial and
 * mode say. Receive only: tx_guard.c (linked) never sees a request, a
 * key-up or a refusal from any of it. */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "host.h"
#include "radio.h"
#include "rx_feed.h"
#include "shackbox_skimalert.h"
#include "skim_run.h"
#include "tx_guard.h"

#ifndef CWSKIM_NO_LIB
#define FS 16000

/* the xorshift noise of the crate's own tests (crates/skimmer/tests/common.rs) */
static uint64_t rng = 7;
static double uni(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 7;
    rng ^= rng << 17;
    return ((double)(rng >> 11) + 0.5) / (double)(1ull << 53);
}
static double gauss(void)
{
    double a = uni(), b = uni();

    return sqrt(-2.0 * log(a)) * cos(2.0 * M_PI * b);
}

/* Morse, PARIS timing: the keying of @text at @wpm into @key from @at
 * (samples at FS), repeated with 2 s between, up to @len */
static const char *morse(char c)
{
    static const char *const letters[26] = { ".-", "-...", "-.-.", "-..", ".", "..-.", "--.", "....", "..", ".---",
        "-.-", ".-..", "--", "-.", "---", ".--.", "--.-", ".-.", "...", "-", "..-", "...-", ".--", "-..-", "-.--", "--.." };
    static const char *const digits[10] = { "-----", ".----", "..---", "...--", "....-", ".....", "-....", "--...",
        "---..", "----." };

    return c >= 'A' && c <= 'Z' ? letters[c - 'A'] : c >= '0' && c <= '9' ? digits[c - '0'] : 0;
}

static void keying(unsigned char *key, int len, int at, const char *text, double wpm)
{
    int dit = (int)(1.2 / wpm * FS);

    while (at < len) {
        for (const char *p = text; *p && at < len; p++) {
            const char *m = morse(*p);

            if (*p == ' ') {
                at += 4 * dit;          /* 3 after the letter, 7 a word */
                continue;
            }
            for (; m && *m; m++) {
                int n = *m == '.' ? dit : 3 * dit;

                for (int i = 0; i < n && at + i < len; i++)
                    key[at + i] = 1;
                at += n + dit;
            }
            at += 2 * dit;
        }
        at += 2 * FS;
    }
}

#define SECS 40
#define LEN  (SECS * FS)
static unsigned char key1[LEN], key2[LEN];
static int16_t band[LEN];

/* two stations: @amp peak, 5 ms raised-cosine edges, noise @sigma */
static void make_band(double sigma)
{
    int ramp = FS / 200, e1 = 0, e2 = 0;
    double ph1 = 0, ph2 = 0;

    keying(key1, LEN, FS / 3, "CQ CQ DE K1ABC K1ABC K", 20.0);
    keying(key2, LEN, FS, "CQ CQ DE W9XYZ W9XYZ K", 25.0);
    for (int i = 0; i < LEN; i++) {
        double v;

        e1 = key1[i] ? (e1 < ramp ? e1 + 1 : ramp) : (e1 > 0 ? e1 - 1 : 0);
        e2 = key2[i] ? (e2 < ramp ? e2 + 1 : ramp) : (e2 > 0 ? e2 - 1 : 0);
        ph1 += 2 * M_PI * 700.0 / FS;
        ph2 += 2 * M_PI * 1300.0 / FS;
        v = 4000.0 * (0.5 - 0.5 * cos(M_PI * e1 / ramp)) * sin(ph1) +
            3000.0 * (0.5 - 0.5 * cos(M_PI * e2 / ramp)) * sin(ph2) + sigma * gauss();
        band[i] = (int16_t)(v > 32767 ? 32767 : v < -32767 ? -32767 : v);
    }
}

/* the app's path: the radio task's samples into the ring, the app's task
 * pumping it to the skimmer every 50 ms (800 samples) */
static void run_band(void)
{
    for (int i = 0; i < LEN; i += 800) {
        for (int j = i; j < i + 800 && j < LEN; j++)
            rx_feed_sample(band[j]);
        rx_feed_pump(rx_feed_written());
    }
}

static int no_requests(void)
{
    int why, n = 0;

    for (int s = 0; s < TXG_SRC_N; s++)
        n += (int)tx_guard_refusals(s, &why);
    return n == 0 && tx_guard_keyed_src() == -1;
}

static const struct skim_spot_line *find(const struct skim_view *v, const char *call)
{
    for (int i = 0; i < v->n_spots; i++)
        if (!strcmp(v->spot[i].call, call))
            return &v->spot[i];
    return 0;
}

static struct skim_view v;

static void watch_list(void)
{
    static const char file[] = "# wanted calls\r\nw9xyz  # a comment\nVERYLONGCALLSIGN1 ,K2AA;\n";

    CHECK_EQ(skim_run_watch(file, (int)strlen(file)), 2);       /* W9XYZ, K2AA: the long word is no call */
    CHECK_EQ(skim_run_watch("", 0), 0);
    CHECK_EQ(skim_run_watch(0, 10), 0);
    CHECK_EQ(skim_run_watch("W9XYZ", 5), 1);
}

static void spots_and_alerts(void)
{
    const struct skim_spot_line *a, *b;
    struct skim_spot_line n1, n2, n3;

    CHECK_EQ(rx_feed_start(skim_run_audio), 0);
    CHECK_EQ(skim_run_start(), 0);
    make_band(250.0);
    run_band();
    skim_run_view(&v);
    printf("test_cwskim: %lu s, %d spots, %lu alerts, %d channels\n", (unsigned long)(v.audio_ms / 1000u),
           v.n_spots, (unsigned long)v.alerts, v.n_chan);
    for (int i = 0; i < v.n_spots; i++)
        printf("  %s %ld dHz %u wpm x10 %ld ddB alert %d\n", v.spot[i].call, (long)v.spot[i].offset_dhz,
               v.spot[i].wpm_x10, (long)v.spot[i].snr_ddb, v.spot[i].alert);
    CHECK(v.audio_ms >= (SECS - 1) * 1000u && v.audio_ms <= SECS * 1000u);    /* 16 kHz in, 12 kHz decoded */
    a = find(&v, "K1ABC");
    b = find(&v, "W9XYZ");
    CHECK(a != 0);
    CHECK(b != 0);
    CHECK_EQ(v.n_spots, 2);             /* each once, nothing else */
    CHECK_EQ(v.spots, 2u);
    if (a) {
        CHECK(a->offset_dhz > 6900 && a->offset_dhz < 7100);
        CHECK(a->wpm_x10 > 170 && a->wpm_x10 < 230);
        CHECK_EQ(a->alert, 0);          /* not on the list */
    }
    if (b) {
        CHECK(b->offset_dhz > 12900 && b->offset_dhz < 13100);
        CHECK(b->wpm_x10 > 212 && b->wpm_x10 < 288);
        CHECK_EQ(b->alert, SBX_SKIMALERT_WATCH);
    }
    CHECK_EQ(v.alerts, 1u);
    CHECK_STR(v.last_alert.call, "W9XYZ");
    CHECK_EQ(v.watch, 1);
    /* NEXT: both, each once, then round again */
    CHECK_EQ(skim_run_next(&n1), 1);
    CHECK_EQ(skim_run_next(&n2), 1);
    CHECK(strcmp(n1.call, n2.call) != 0);
    CHECK(!strcmp(n1.call, "K1ABC") || !strcmp(n1.call, "W9XYZ"));
    CHECK(!strcmp(n2.call, "K1ABC") || !strcmp(n2.call, "W9XYZ"));
    CHECK_EQ(skim_run_next(&n3), 1);
    CHECK_STR(n3.call, n1.call);
    /* CLEAR: everything heard forgotten, the watch list kept */
    CHECK_EQ(skim_run_start(), 0);
    skim_run_view(&v);
    CHECK_EQ(v.n_spots, 0);
    CHECK_EQ(v.spots, 0u);
    CHECK_EQ(v.watch, 1);
    CHECK_EQ(skim_run_next(&n1), 0);
    skim_run_stop();
    CHECK(no_requests());
}

/* noise alone: nothing spotted, nothing alerted */
static void noise_alone(void)
{
    CHECK_EQ(skim_run_start(), 0);
    for (int i = 0; i < 20 * FS; i += 800) {
        for (int j = 0; j < 800; j++)
            rx_feed_sample((int16_t)(300.0 * gauss()));
        rx_feed_pump(rx_feed_written());
    }
    skim_run_view(&v);
    CHECK_EQ(v.spots, 0u);
    CHECK_EQ(v.alerts, 0u);
    skim_run_stop();
    CHECK(no_requests());
}

/* the ring: a reader a ring behind skips to the newest, counting what it lost */
static void ring_overrun(void)
{
    uint32_t lost = rx_feed_lost(), from = rx_feed_written();

    CHECK_EQ(skim_run_start(), 0);
    for (int i = 0; i < RX_FEED_RING; i++)
        rx_feed_sample(0);
    CHECK_EQ(rx_feed_pump(rx_feed_written()), 0u);
    CHECK_EQ(rx_feed_lost() - lost, (uint32_t)RX_FEED_RING);
    CHECK_EQ(rx_feed_read_at(), rx_feed_written());
    CHECK_EQ(rx_feed_seek(from), -1);   /* gone */
    CHECK_EQ(rx_feed_seek(rx_feed_written() - 100), 0);
    CHECK_EQ(rx_feed_pump(rx_feed_written()), 100u);
    skim_run_stop();
}

/* where to tune: the dial and the audio offset */
static void rf_of_offset(void)
{
    CHECK_EQ(skim_run_rf(14025000u, RADIO_USB, 600, 7004), 14025700u);
    CHECK_EQ(skim_run_rf(7030000u, RADIO_LSB, 600, 7004), 7029300u);
    CHECK_EQ(skim_run_rf(14025000u, RADIO_CW, 600, 6000), 14025000u);  /* at the pitch: the dial */
    CHECK_EQ(skim_run_rf(14025000u, RADIO_CW, 600, 7000), 14025100u);
    CHECK_EQ(skim_run_rf(14025000u, RADIO_CWR, 600, 7000), 14024900u);
    CHECK_EQ(skim_run_rf(14025000u, RADIO_FM, 600, 7000), 0u);
}

#endif

int main(void)
{
#ifdef CWSKIM_NO_LIB
    printf("test_cwskim: not run: no shackbox-modes PC build with the skimmer (SBX_MODES_HOST_LIB)\n");
    return check_done("test_cwskim");
#else
    watch_list();
    spots_and_alerts();
    noise_alone();
    ring_overrun();
    rf_of_offset();
#endif
    return check_done("test_cwskim");
}
