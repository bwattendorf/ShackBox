/* The web page's microphone glue (app/web_mic.c, docs/WEB_MIC_DV.md): it
 * is TRANSPORT ONLY. It forwards packets to shackbox-modes' web
 * microphone (tested behind the real web PTT gate in
 * crates/shackbox-ffi/c/test_webmic.c), counts what is accepted and
 * refused for the status line, and NEVER keys or asks to transmit: it
 * links no transmit code at all (radio_tx_ask / gen_tx are not referenced
 * by web_mic.c, so a key-up from it is impossible by construction; the
 * link step below would fail if it did). Here a stand-in for the modes
 * layer with the same contract (no session / PTT-off refused; a packet
 * taken in while a logged-in page holds PTT) checks the glue's
 * bookkeeping and pass-through, and that a push with no page holding PTT
 * is refused and counted, never keyed. */
#include <stdio.h>
#include <string.h>
#include "host.h"
#include "../app/web_mic.c"

/* -- the modes layer's stand-in (crates/webmic + the web PTT gate). Its
 * real behaviour is tested in crates/shackbox-ffi/c/test_webmic.c; here
 * only the contract the glue relies on. */
static int ptt_on;              /* a logged-in page holds PTT */
static int forged;              /* the next packet fails its signature */
static int last_seq = -1;       /* for a replay */
static int talking;             /* the modes stream state */
static uint32_t peak_v, clipped_v;
static int pushes, pulls, inits;

void sbx_webmic_init(uint32_t gain, uint32_t prefill, uint32_t gap, uint32_t over)
{
    (void)gain;
    (void)prefill;
    (void)gap;
    (void)over;
    inits++;
    last_seq = -1;
    talking = 0;
    peak_v = clipped_v = 0;
}

/* a packet here is just [seq:1][sample:1]; the stand-in reads nothing
 * else. It refuses as the real one would: -4 no session, -10 PTT off, -5
 * forged, -6 replay; otherwise it takes the one sample in. */
int sbx_webmic_push(uint32_t now, const uint8_t *pkt, uint32_t len)
{
    int seq;

    (void)now;
    pushes++;
    if (!pkt || len < 2)
        return -1;
    if (!ptt_on)
        return ptt_on == 0 && talking == 0 && last_seq < 0 ? -4 : -10;
    if (forged) {
        forged = 0;
        talking = 0;            /* the over ends */
        return -5;
    }
    seq = pkt[0];
    if (seq <= last_seq)
        return -6;
    last_seq = seq;
    talking = 1;
    peak_v = pkt[1];
    return 1;
}

int sbx_webmic_pull(uint32_t now, int16_t *out, uint32_t n)
{
    (void)now;
    pulls++;
    if (!out || n == 0 || !talking)
        return 0;
    out[0] = (int16_t)peak_v;
    return 1;
}

int sbx_webmic_state(void)
{
    return talking ? SBX_WEBMIC_TALKING : SBX_WEBMIC_IDLE;
}

int sbx_webmic_level(uint32_t *peak, uint32_t *clipped)
{
    if (peak)
        *peak = peak_v;
    if (clipped)
        *clipped = clipped_v;
    return 0;
}

void sbx_webmic_counters(uint32_t *u, uint32_t *r)
{
    if (u)
        *u = 0;
    if (r)
        *r = 0;
}

static uint8_t pkt_of(int seq, int sample, uint8_t *b)
{
    b[0] = (uint8_t)seq;
    b[1] = (uint8_t)sample;
    return 2;
}

static void fresh(void)
{
    ptt_on = 0;
    forged = 0;
    last_seq = -1;
    talking = 0;
    peak_v = clipped_v = 0;
    pushes = pulls = inits = 0;
    web_mic_init();
}

/* init starts the stream over and zeroes the counters */
static void inits_and_zeroes(void)
{
    uint32_t a = 1, r = 1;

    fresh();
    CHECK_EQ(inits, 1);
    web_mic_counters(&a, &r);
    CHECK_EQ(a, 0u);
    CHECK_EQ(r, 0u);
    CHECK_EQ(web_mic_state(), 0);       /* idle */
}

/* no page holding PTT: every push refused (never keyed), and counted as
 * refused; nothing accepted */
static void refused_without_ptt(void)
{
    uint8_t b[8];
    uint32_t a, r;
    int n = pkt_of(1, 50, b);

    fresh();
    ptt_on = 0;
    for (int i = 0; i < 5; i++)
        CHECK_EQ(web_mic_push(1000 + (uint32_t)i, b, (uint32_t)n), -4);
    web_mic_counters(&a, &r);
    CHECK_EQ(a, 0u);
    CHECK_EQ(r, 5u);
    CHECK_EQ(web_mic_state(), 0);
}

/* a logged-in page holding PTT: packets taken in, counted, played back in
 * order; a replay refused; a forged packet refused and the over ends */
static void takes_in_while_held(void)
{
    uint8_t b[8];
    uint32_t a, r, pk = 0;
    int16_t out[4];
    int n;

    fresh();
    ptt_on = 1;
    n = pkt_of(1, 42, b);
    CHECK_EQ(web_mic_push(1000, b, (uint32_t)n), 1);
    CHECK_EQ(web_mic_state(), SBX_WEBMIC_TALKING);
    CHECK_EQ(web_mic_pull(1010, out, 4), 1);
    CHECK_EQ(out[0], 42);
    web_mic_level(&pk, 0);
    CHECK_EQ(pk, 42u);
    /* a replay (same sequence): refused */
    CHECK_EQ(web_mic_push(1020, b, (uint32_t)n), -6);
    n = pkt_of(2, 7, b);
    CHECK_EQ(web_mic_push(1030, b, (uint32_t)n), 1);
    /* a forged packet: refused, the over ends */
    forged = 1;
    n = pkt_of(3, 9, b);
    CHECK_EQ(web_mic_push(1040, b, (uint32_t)n), -5);
    CHECK_EQ(web_mic_state(), 0);
    web_mic_counters(&a, &r);
    CHECK_EQ(a, 2u);                    /* seq 1 and 2 */
    CHECK_EQ(r, 2u);                    /* the replay and the forgery */
}

/* a NULL packet is refused with -8 and not counted as accepted; pull of
 * NULL or 0 is a no-op */
static void bad_arguments(void)
{
    uint32_t a, r;
    int16_t out[2];

    fresh();
    ptt_on = 1;
    CHECK_EQ(web_mic_push(1000, 0, 10), -8);
    web_mic_counters(&a, &r);
    CHECK_EQ(a, 0u);
    CHECK_EQ(web_mic_pull(1000, 0, 4), 0);
    CHECK_EQ(web_mic_pull(1000, out, 0), 0);
}

/* the longest packet the server takes matches the modes maximum */
static void post_max(void)
{
    CHECK_EQ(WEB_MIC_POST_MAX, SBX_WEBMIC_MAX_PACKET);
    CHECK(WEB_MIC_POST_MAX >= 14 + 2 * 800 + 16);       /* a 100 ms packet fits */
}

int main(void)
{
    inits_and_zeroes();
    refused_without_ptt();
    takes_in_while_held();
    bad_arguments();
    post_max();
    return check_done("test_web_mic");
}
