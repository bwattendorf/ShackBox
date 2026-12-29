/* The FILTER page's settings (rx_filter.c; the page filter_ui.c): the
 * manual notch, the CW peak, bass and treble of what is heard (#145). Our
 * DSP program does the filtering (src/dsp/rxf.h); voice_radio.c sends it
 * the words (drivers/rx_dsp.h) when a setting changes. Receive only: no
 * byte or word here has to do with transmit. Pure. */
#ifndef RX_FILTER_H
#define RX_FILTER_H

#include <stdint.h>

struct settings;

/* rxf_flags: bits 7 and 6 are 0; a byte with either set is damaged: all off */
#define RXF_F_NOTCH   0x01
#define RXF_F_NWIDTH  0x06              /* the notch's width, 0 MID, 1 NAR, 2 WIDE (3 MID) */
#define RXF_F_PEAK    0x08
#define RXF_F_PWIDTH  0x30              /* the peak's, the same way */

#define RXF_HZ_MIN  100
#define RXF_HZ_MAX  3500
#define RXF_HZ_STEP 20
#define RXF_HZ_DEF  1000
#define RXF_TONE_MAX 5                  /* bass and treble: -5..5, 2 dB each */

/* widths as the DSP's words and the page have them */
enum { RXF_WIDE, RXF_MID, RXF_NAR };

struct rx_filter {
    int notch, notch_hz, notch_w;       /* 0/1, Hz, RXF_WIDE.. */
    int peak, peak_w;
    int bass, treble;
};

void rx_filter_get(const struct settings *s, struct rx_filter *f);
/* @f into @s, each value held to its range */
void rx_filter_put(struct settings *s, const struct rx_filter *f);
int rx_filter_next_width(int w);        /* MID -> NAR -> WIDE -> MID */
/* does the filter work in radio mode @mode (RADIO_...)? */
int rx_filter_notch_ok(int mode);
int rx_filter_peak_ok(int mode);
/* the three words for the DSP (rx_dsp.h's rx_dsp_notch, _peak, _tone) */
void rx_filter_want(const struct settings *s);

#endif
