/* The receiver's band records and what it may tune: the pure part of
 * drivers/radio.c, kept apart so the host tests run the radio's own
 * radio_can_tune (tests/test_radio_band.c, built with and without the
 * 800 MHz option, SBX_RX800). No hardware here but radio_lo_bad(), which
 * radio.c gives (a stand-in in the tests). */
#ifndef RADIO_BAND_H
#define RADIO_BAND_H

#include <stdint.h>

#define RADIO_BAND_RECORDS 29
#define RADIO_BAND_TOP 470000000u       /* the last record ends here */
/* the 800 MHz option (rx800.h) borrows the UHF front end, record 28
 * (400..470 MHz), the nearest the IC-705 has */
#define RADIO_BAND_RX800 28
/* where the 800 MHz watch goes when nothing below 470 MHz was tuned yet
 * (radio_band_watch): 2 m FM simplex, which every mode can be tuned to */
#define RADIO_BAND_FALLBACK_HZ 146520000u

/* the stock band record @hz falls in, 0..28; -1 outside 30 kHz..470 MHz */
int radio_band_of(uint32_t hz);

/* What radio_set() puts on the hardware for a frequency: the band record
 * (front end, the DSP's words) and the frequency for the sub-CPU */
struct radio_route {
    int band;
    uint32_t sub_hz;
};

/* @shown the displayed frequency, @rx_hz where the receiver goes (with
 * RIT): 0 with *@r filled, or -1 if the radio must not go there. With the
 * 800 MHz option the harmonic route (record 28, rx800_sub_hz) above 470
 * MHz, and the displayed frequency must pass too (RIT never shows a
 * refused one). */
int radio_band_route(uint32_t shown, uint32_t rx_hz, struct radio_route *r);

/* radio_set() after a tune: remembers the last frequency below 470 MHz */
void radio_band_tuned(uint32_t shown, uint32_t rx_hz);

/* For radio_poll(): 0 while the receiver may stay at @shown/@rx_hz; else
 * the frequency to go back to (the last one tuned below 470 MHz, or
 * RADIO_BAND_FALLBACK_HZ), as when the 800 MHz option is turned OFF or
 * its LO reads unlocked. */
uint32_t radio_band_watch(uint32_t shown, uint32_t rx_hz);

/* 1 if this radio has a transmit path at @hz (radio.c's PA checks):
 * none from 200 to 400 MHz, none from 470 MHz up */
int radio_tx_path_at(uint32_t hz);

/* radio.c's: 1 while the V/UHF LO reads unlocked (P0_4) after it had time
 * to lock on the last frequency sent; 0 below 25 MHz (LO off) or while
 * not receiving */
int radio_lo_bad(void);

#endif
