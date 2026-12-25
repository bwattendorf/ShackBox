/* NWRSAME.BIN's work (apps/nwrsame/same_run.c) on the receive audio the
 * app gets (apps/rxkit/rx_feed.c: 16 kHz into the ring, 12 kHz out through
 * the library's converter), with shackbox-modes' own SAME receiver (its PC
 * build): a tornado-warning SAME header, built here from 47 CFR 11.31 (not
 * with the library), is decoded with its event, counties and expiry; the
 * county filter marks it for_me or not; the event line names a known code
 * and falls back to a category for an unknown one; COUNTIES.TXT parsing
 * takes clean codes and drops junk; an End Of Message is seen. Receive
 * only: tx_guard.c (linked) never sees a request, a key-up or a refusal. */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "host.h"
#include "radio.h"
#include "rx_feed.h"
#include "same_run.h"
#include "tx_guard.h"

#ifndef NWRSAME_NO_LIB
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define FS 16000                        /* rx_feed's input rate */
#define CAP (FS * 6)
static int16_t audio[CAP];
static int alen;
static double ph;

static void emit_bit(int one)
{
    double f = one ? 2083.3 : 1562.5;
    double per = (double)FS / 520.833333;
    static double t;
    double end = t + per;

    while (t < end && alen < CAP) {
        ph += 2.0 * M_PI * f / FS;
        audio[alen++] = (int16_t)(8000.0 * sin(ph));
        t += 1.0;
    }
}

static void send_byte(uint8_t v)        /* least-significant bit first (11.31(c)) */
{
    for (int k = 0; k < 8; k++)
        emit_bit((v >> k) & 1);
}

static void burst(const char *msg)
{
    for (int i = 0; i < 16; i++)
        send_byte(0xAB);                /* the preamble */
    for (const char *p = msg; *p; p++)
        send_byte((uint8_t)*p);
}

static void transmission(const char *msg)       /* three copies, the SAME way */
{
    alen = 0;
    ph = 0.0;
    for (int i = 0; i < FS / 20; i++)
        audio[alen++] = 0;              /* 50 ms lead-in */
    for (int i = 0; i < 3; i++)
        burst(msg);
    for (int i = 0; i < FS / 10; i++)
        audio[alen++] = 0;              /* 100 ms trail */
}

/* the app's path: the radio task's 16 kHz samples into the ring, the app's
 * task pumping to the receiver in 50 ms pieces (800 samples) */
static void run(void)
{
    for (int i = 0; i < alen; i += 800) {
        for (int j = i; j < i + 800 && j < alen; j++)
            rx_feed_sample(audio[j]);
        rx_feed_pump(rx_feed_written());
    }
    same_run_flush();
}

static int no_requests(void)
{
    int why, n = 0;

    for (int s = 0; s < TXG_SRC_N; s++)
        n += (int)tx_guard_refusals(s, &why);
    return n == 0 && tx_guard_keyed_src() == -1;
}

static struct same_view v;

static const char *const hdr = "ZCZC-WXR-TOR-039173-139069+0030-1822115-KABC/NWS-";

static void decode_one(void)
{
    char ev[SAME_EVENT_MAX];

    CHECK_EQ(rx_feed_start(same_run_audio), 0);
    CHECK_EQ(same_run_start(RX_FEED_OUT), 0);   /* 12 kHz, the feed's output */
    transmission(hdr);
    run();
    same_run_view(&v);
    printf("test_nwrsame_app: %lu s, %d alerts kept, %lu decoded, %lu bad\n", (unsigned long)(v.audio_ms / 1000u),
           v.n, (unsigned long)v.c.alerts, (unsigned long)v.c.discarded);
    CHECK_EQ(v.n, 1);
    CHECK_EQ(v.c.alerts, 1u);
    CHECK_STR(v.a[0].org, "WXR");
    CHECK_STR(v.a[0].event, "TOR");
    CHECK_STR(v.a[0].station, "KABC/NWS");
    CHECK_EQ(v.a[0].loc_count, 2);
    CHECK_EQ(v.a[0].loc[0], 39173u);
    CHECK_EQ(v.a[0].loc[1], 139069u);
    CHECK_EQ(v.a[0].purge_min, 30);
    CHECK_EQ(v.a[0].issue_day, 182);
    CHECK_EQ(v.a[0].issue_hour, 21);
    CHECK_EQ(v.a[0].issue_min, 15);
    CHECK_EQ(v.a[0].for_me, 1);         /* no filter yet: everything is for me */
    CHECK_STR(v.a[0].text, hdr);
    /* expiry 182 21:15 + 0:30 -> 182 21:45 */
    CHECK_EQ(v.a[0].exp_day, 182);
    CHECK_EQ(v.a[0].exp_hour, 21);
    CHECK_EQ(v.a[0].exp_min, 45);
    same_run_event_line(v.a[0].event, ev, sizeof ev);
    CHECK_STR(ev, "TOR (Tornado Warning)");
}

/* the county filter: a county in the header -> for_me; one not -> not */
static void county_filter(void)
{
    static const char mine[] = "# my area\r\n139069  # one of the two\n";
    static const char other[] = "012086\n";

    CHECK_EQ(same_run_counties(mine, (int)strlen(mine)), 1);
    CHECK_EQ(same_run_start(RX_FEED_OUT), 0);
    transmission(hdr);
    run();
    same_run_view(&v);
    CHECK_EQ(v.n, 1);
    CHECK_EQ(v.a[0].for_me, 1);
    CHECK_EQ(v.counties, 1);

    CHECK_EQ(same_run_counties(other, (int)strlen(other)), 1);
    CHECK_EQ(same_run_start(RX_FEED_OUT), 0);
    transmission(hdr);
    run();
    same_run_view(&v);
    CHECK_EQ(v.n, 1);
    CHECK_EQ(v.a[0].for_me, 0);
    CHECK(v.c.filtered >= 1u);

    CHECK_EQ(same_run_counties("", 0), 0);      /* no filter again */
    CHECK_EQ(same_run_counties(0, 10), 0);
}

/* COUNTIES.TXT parsing: clean 5- and 6-digit codes, comments, junk dropped */
static void counties_parse(void)
{
    static const char file[] = "# counties\r\n039069  # 6 digits\n12086 ,039173;\nNOTACODE 12 1234567\n";

    CHECK_EQ(same_run_counties(file, (int)strlen(file)), 3);    /* 039069, 12086, 039173 */
}

/* unknown codes: the category of the last letter; EOM seen */
static void event_lines_and_eom(void)
{
    char ev[SAME_EVENT_MAX];

    same_run_event_line("ABW", ev, sizeof ev);
    CHECK_STR(ev, "ABW (Warning)");
    same_run_event_line("ZZA", ev, sizeof ev);
    CHECK_STR(ev, "ZZA (Watch)");
    same_run_event_line("ZZZ", ev, sizeof ev);
    CHECK_STR(ev, "ZZZ (alert)");
    same_run_event_line("RWT", ev, sizeof ev);
    CHECK_STR(ev, "RWT (Weekly Test)");
    same_run_event_line("", ev, sizeof ev);
    CHECK_STR(ev, "");

    CHECK_EQ(same_run_start(RX_FEED_OUT), 0);
    transmission("NNNN");
    run();
    same_run_view(&v);
    CHECK_EQ(v.c.eoms, 1u);
    CHECK(v.last_eom_seq != 0u);
}

/* noise alone decodes nothing */
static void noise_alone(void)
{
    static uint64_t rng = 7;

    CHECK_EQ(same_run_start(RX_FEED_OUT), 0);
    for (int i = 0; i < 10 * FS; i += 800) {
        for (int j = 0; j < 800; j++) {
            rng ^= rng << 13;
            rng ^= rng >> 7;
            rng ^= rng << 17;
            rx_feed_sample((int16_t)((int)(rng >> 40) % 600 - 300));
        }
        rx_feed_pump(rx_feed_written());
    }
    same_run_view(&v);
    CHECK_EQ(v.n, 0);
    CHECK_EQ(v.c.alerts, 0u);
}
#endif

int main(void)
{
#ifdef NWRSAME_NO_LIB
    printf("test_nwrsame_app: not run: no shackbox-modes PC build with the SAME receiver (SBX_MODES_HOST_LIB)\n");
    return check_done("test_nwrsame_app");
#else
    decode_one();
    county_filter();
    counties_parse();
    event_lines_and_eom();
    noise_alone();
    CHECK(no_requests());               /* receive only: nothing ever keyed or refused */
    printf("PASS test_nwrsame_app\n");
    return check_done("test_nwrsame_app");
#endif
}
