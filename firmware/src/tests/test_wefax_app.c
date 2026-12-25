/* WEFAX.BIN's work (apps/wefax/wefax_run.c) on the receive audio the app
 * gets (apps/rxkit/rx_feed.c: 16 kHz into the ring, 12 kHz out through the
 * library's converter), with shackbox-modes' own WEFAX receiver (its PC
 * build): a chart from the library's own encoder (IOC 576, 120 LPM: left
 * half black, right half white, a black bar across lines 40 to 59) is
 * received whole, and the screen's rows keep its shape (a row every
 * 1810 / 456 lines) and its picture. A new chart starts the rows again;
 * the work area must be lent and big enough; the LPM key's order.
 * Receive only: tx_guard.c (linked) never sees a request, a key-up or a
 * refusal from any of it. The encoder here makes the test's audio only:
 * the app has no transmit path. */
#include <stdio.h>
#include <string.h>
#include "host.h"
#include "rx_feed.h"
#include "tx_guard.h"
#include "wefax_run.h"

#ifndef WEFAX_NO_LIB
#include "shackbox_wefax.h"

#define FS     16000
#define LINES  120

static uint8_t work[96 * 1024] __attribute__((aligned(8)));

static void picture(int y, uint8_t *grey)
{
    int w = (int)sbx_wefax_width(576);

    for (int x = 0; x < w; x++)
        grey[x] = (y >= 40 && y < 60) || x < w / 2 ? 0 : 255;
}

static int no_requests(void)
{
    int why, n = 0;

    for (int s = 0; s < TXG_SRC_N; s++)
        n += (int)tx_guard_refusals(s, &why);
    return n == 0 && tx_guard_keyed_src() == -1;
}

/* the chart's audio from the library's encoder, as the radio's feed gives it */
static uint32_t send_chart(void)
{
    int16_t b[800];
    uint32_t n, total = 0;

    CHECK_EQ(sbx_wefax_tx_start(576, 120, LINES, FS, picture), 1);
    while ((n = sbx_wefax_tx_read(b, 800)) > 0) {
        for (uint32_t i = 0; i < n; i++)
            rx_feed_sample(b[i]);
        rx_feed_pump(rx_feed_written());
        total += n;
    }
    for (int i = 0; i < 4 * FS; i++) {  /* then quiet: the receiver's last lines out */
        rx_feed_sample(0);
        if (i % 800 == 799)
            rx_feed_pump(rx_feed_written());
    }
    rx_feed_pump(rx_feed_written());
    return total;
}

static double mean(const uint8_t *row, int a, int b)
{
    double s = 0;

    for (int x = a; x < b; x++)
        s += row[x];
    return s / (b - a);
}

static void one_chart(void)
{
    struct wefax_status s;
    const uint8_t *rows;
    uint32_t n, sent, want = (uint32_t)LINES * WEFAX_VIEW_W / 1810u;

    CHECK_EQ(wefax_run_start(work, 1000), -1);  /* too small */
    CHECK_EQ(wefax_run_start(0, sizeof work), -1);
    CHECK_EQ(wefax_run_start(work, sizeof work), 0);
    CHECK(sbx_wefax_work_size() <= sizeof work);
    CHECK_EQ(rx_feed_start(wefax_run_audio), 0);
    wefax_run_status(&s);
    CHECK_EQ(s.state, WEFAX_WAITING);
    CHECK_EQ(s.lpm, 120);
    CHECK_EQ(s.auto_slant, 1);
    sent = send_chart();
    wefax_run_status(&s);
    rows = wefax_run_rows(&n);
    printf("test_wefax_app: %lu s sent; state %d, IOC %d, %lu lines, %lu rows, tuning %ld Hz, slant %ld ppm\n",
           (unsigned long)(sent / FS), s.state, s.ioc, (unsigned long)s.lines, (unsigned long)n, (long)s.tuning_hz,
           (long)s.slant_ppm);
    CHECK_EQ(s.state, WEFAX_DONE);
    CHECK_EQ(s.ioc, 576);
    CHECK_EQ(s.started, 1u);
    CHECK_EQ(s.charts, 1u);
    CHECK_EQ(s.lines, (uint32_t)LINES);
    CHECK(n + 1 >= want && n <= want);  /* the chart's shape: 1810 pixels a line, 456 a row */
    CHECK_EQ(s.rows, n);
    CHECK(s.tuning_hz > -10 && s.tuning_hz < 10);
    CHECK(s.audio_ms + 500 >= (sent / FS + 4) * 1000u);
    for (uint32_t r = 0; r < n; r++) {
        const uint8_t *row = rows + r * WEFAX_VIEW_W;
        uint32_t line = r * 1810u / WEFAX_VIEW_W;   /* the row's first line */

        CHECK(mean(row, 2, WEFAX_VIEW_W * 4 / 100) > 200);     /* the white margin */
        if (line >= 42 && line + 5 < 58) {
            CHECK(mean(row, WEFAX_VIEW_W / 10, WEFAX_VIEW_W - 10) < 40);      /* the bar */
        } else if (line + 5 < 40 || line > 62) {
            CHECK(mean(row, WEFAX_VIEW_W / 10, WEFAX_VIEW_W * 45 / 100) < 40);    /* black left */
            CHECK(mean(row, WEFAX_VIEW_W * 55 / 100, WEFAX_VIEW_W - 4) > 215);    /* white right */
        }
    }
    /* NEW CHART: waiting again; the next chart's rows from the top */
    wefax_run_reset();
    wefax_run_status(&s);
    CHECK_EQ(s.state, WEFAX_WAITING);
    CHECK_EQ(wefax_run_set_lpm(30), 0);         /* out of 60..240 */
    CHECK_EQ(wefax_run_set_lpm(120), 1);
    wefax_run_auto_slant(0);
    wefax_run_status(&s);
    CHECK_EQ(s.auto_slant, 0);
    wefax_run_auto_slant(1);
    send_chart();
    wefax_run_status(&s);
    wefax_run_rows(&n);
    CHECK_EQ(s.started, 2u);
    CHECK_EQ(s.state, WEFAX_DONE);
    CHECK(n + 1 >= want && n <= want);          /* this chart's rows, not both */
    wefax_run_stop();
    CHECK(no_requests());
}

/* noise alone: no chart begins */
static void no_chart_in_noise(void)
{
    struct wefax_status s;
    uint64_t r = 99;

    CHECK_EQ(wefax_run_start(work, sizeof work), 0);
    for (int i = 0; i < 30 * FS; i++) {
        r ^= r << 13, r ^= r >> 7, r ^= r << 17;
        rx_feed_sample((int16_t)((int)(r % 4001) - 2000));
        if (i % 800 == 799)
            rx_feed_pump(rx_feed_written());
    }
    wefax_run_status(&s);
    CHECK_EQ(s.started, 0u);
    CHECK_EQ(s.state, WEFAX_WAITING);
    wefax_run_stop();
    CHECK(no_requests());
}
#endif

int main(void)
{
#ifdef WEFAX_NO_LIB
    printf("test_wefax_app: not run: no shackbox-modes PC build with WEFAX (SBX_MODES_HOST_LIB)\n");
#else
    CHECK_EQ(wefax_run_next_lpm(120), 90);
    CHECK_EQ(wefax_run_next_lpm(90), 60);
    CHECK_EQ(wefax_run_next_lpm(60), 240);
    CHECK_EQ(wefax_run_next_lpm(240), 120);
    one_chart();
    no_chart_in_noise();
#endif
    return check_done("test_wefax_app");
}
