/* The FILTERS page's settings (src/app/rx_filter.c, #145): an old file's
 * zeros are all off, every value kept, damaged bytes read as off or flat,
 * the words for the DSP, and nothing but its three bytes ever changed. */
#include <string.h>
#include "host.h"
#include "../app/rx_filter.c"
#include "../drivers/rx_dsp.c"

int main(void)
{
    static struct settings s, was;
    struct rx_filter f, g;

    rx_filter_get(&s, &f);
    CHECK(!f.notch && !f.peak && f.bass == 0 && f.treble == 0);
    CHECK_EQ(f.notch_hz, 1000);
    CHECK_EQ(f.notch_w, RXF_MID);
    CHECK_EQ(f.peak_w, RXF_MID);
    rx_filter_want(&s);
    CHECK_EQ(rx_dsp_notch, 0x5D0413E8u);
    CHECK_EQ(rx_dsp_peak, 0x5D051000u);
    CHECK_EQ(rx_dsp_tone, 0x5D060000u);
    for (int hz = RXF_HZ_MIN; hz <= RXF_HZ_MAX; hz += RXF_HZ_STEP)
        for (int w = 0; w < 3; w++) {
            f = (struct rx_filter){ 1, hz, w, w == 1, 2 - w, hz / 20 % 11 - 5, w - 3 };
            memset(&s, 0x5A, sizeof s);
            was = s;
            rx_filter_put(&s, &f);
            rx_filter_get(&s, &g);
            CHECK(!memcmp(&f, &g, sizeof f));
            rx_filter_want(&s);
            CHECK_EQ(rx_dsp_notch, rx_dsp_notch_word(1, hz, w));
            was.rxf_notch = s.rxf_notch;
            was.rxf_flags = s.rxf_flags;
            was.rxf_tone = s.rxf_tone;
            CHECK(!memcmp(&s, &was, sizeof s));         /* nothing else in the settings */
        }
    f = (struct rx_filter){ 1, 9999, 1, 1, 1, 99, -99 };        /* held */
    rx_filter_put(&s, &f);
    rx_filter_get(&s, &g);
    CHECK(g.notch_hz == RXF_HZ_MAX && g.bass == 5 && g.treble == -5);
    for (int v = 0; v < 256; v++) {             /* every byte reads as something in range */
        s.rxf_notch = s.rxf_flags = s.rxf_tone = (uint8_t)v;
        rx_filter_get(&s, &g);
        CHECK(g.notch_hz >= RXF_HZ_MIN && g.notch_hz <= RXF_HZ_MAX);
        CHECK(g.bass >= -5 && g.bass <= 5 && g.treble >= -5 && g.treble <= 5);
        if (v & 0xC0)
            CHECK(!g.notch && !g.peak);
    }
    for (int w = RXF_MID, i = 0; i < 3; i++) {
        w = rx_filter_next_width(w);
        CHECK_EQ(w, i == 0 ? RXF_NAR : i == 1 ? RXF_WIDE : RXF_MID);
    }
    for (int m = 0; m < RADIO_MODES; m++) {
        CHECK_EQ(rx_filter_peak_ok(m), m == RADIO_CW || m == RADIO_CWR);
        CHECK(!rx_filter_peak_ok(m) || rx_filter_notch_ok(m));
        CHECK(!(rx_filter_notch_ok(m) && (m == RADIO_FM || m == RADIO_WFM || RADIO_MODE_DV(m))));
    }
    return check_done("test_rx_filter");
}
