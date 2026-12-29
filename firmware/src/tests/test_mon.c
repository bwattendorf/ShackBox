/* The transmit monitor (src/dsp/mon.c, MULTI > MONITOR) on the host, in
 * float32 as the SHARC runs it.
 *
 * Checked:
 *   - off by default; while on: the source's sample at the level (stock's
 *     50 % until the word says otherwise), only while transmitting, only
 *     with headphones in, not in CW or CW-R (the side tone is theirs) and
 *     not in loopback: 0 every other time;
 *   - the words: 5D 03 vv vv through rxopt_word() sets on/off and the level
 *     (above 100 %: 100), other options leave it alone.
 * That main.c adds it to the headphones' l and r alone, never to the
 * transmitter's, the USB codec's or the web page's samples, is
 * tools/test_dsp_words.py's. */
#include "host.h"
#include <math.h>
#include "../dsp/filt.c"
#include "../dsp/mon.c"
#include "../dsp/tpf.c"
#include "../dsp/rxf.c"
#include "../dsp/rxopt.c"

static int deemph_seen = -1;

/* rxopt.c's other option (wfm.c's): only recorded here */
void wfm_deemph(int us50)
{
    deemph_seen = us50;
}

static int near(float a, float b)
{
    return fabsf(a - b) < 1e-6f;
}

static void test_gate(void)
{
    static const int modes[] = { RX_USB, RX_LSB, RX_RTTY, RX_RTTYR, RX_AM, RX_FM, RX_DSTAR, RX_DMR, RX_M17 };

    CHECK_EQ(mon_on, 0);
    CHECK(near(mon_frame(0.4f, 1, 1, RX_USB, 0), 0.0f));       /* off by default */
    mon_word(0x8000 | 50);
    for (unsigned i = 0; i < sizeof modes / sizeof modes[0]; i++) {
        CHECK(near(mon_frame(0.4f, 1, 1, modes[i], 0), 0.2f));
        CHECK(near(mon_frame(-0.4f, 1, 1, modes[i], 0), -0.2f));
        CHECK(near(mon_frame(0.4f, 0, 1, modes[i], 0), 0.0f));  /* receiving */
        CHECK(near(mon_frame(0.4f, 1, 0, modes[i], 0), 0.0f));  /* the speaker: never */
        CHECK(near(mon_frame(0.4f, 1, 1, modes[i], 1), 0.0f));  /* loopback */
    }
    CHECK(near(mon_frame(0.4f, 1, 1, RX_CW, 0), 0.0f));
    CHECK(near(mon_frame(0.4f, 1, 1, RX_CWR, 0), 0.0f));
    mon_word(50);                                               /* off */
    CHECK(near(mon_frame(0.4f, 1, 1, RX_USB, 0), 0.0f));
}

static void test_words(void)
{
    rxopt_word(0x5D030000 | 0x8000 | 100);
    CHECK_EQ(mon_on, 1);
    CHECK(near(mon_frame(0.5f, 1, 1, RX_USB, 0), 0.5f));
    rxopt_word(0x5D030000 | 0x8000 | 0);
    CHECK(near(mon_frame(0.5f, 1, 1, RX_USB, 0), 0.0f));
    rxopt_word(0x5D030000 | 0x8000 | 0xFF);                     /* held to 100 % */
    CHECK(near(mon_frame(0.5f, 1, 1, RX_USB, 0), 0.5f));
    rxopt_word(0x5D030000 | 0x8000 | 25);
    CHECK(near(mon_frame(0.8f, 1, 1, RX_FM, 0), 0.2f));
    rxopt_word(0x5D020000 | 170);                               /* TPF's: not the monitor */
    CHECK_EQ(mon_on, 1);
    rxopt_word(0x5D010001);
    CHECK_EQ(mon_on, 1);
    CHECK_EQ(deemph_seen, 1);
    rxopt_word(0x5D030000 | 25);
    CHECK_EQ(mon_on, 0);
}

int main(void)
{
    test_gate();
    test_words();
    return check_done("test_mon");
}
