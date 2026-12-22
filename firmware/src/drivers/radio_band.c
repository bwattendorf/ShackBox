/* The band records and the tune gate: see radio_band.h. No hardware here
 * (radio_lo_bad is radio.c's). */
#include "radio.h"
#include "radio_band.h"
#include "rx800.h"

/* The stock firmware's 29 band records (0x20307A9C, 24 bytes each; DSP.md
 * "Bands"), by their lower edge. The front end follows the record the
 * frequency falls in, so tuning past an edge switches filters on its own,
 * as the stock firmware does. What each record puts on port 6 and port 3
 * was read in the emulator with one frequency per record (DSP.md "Every
 * band record", 2026-12-10) [VM]. */
static const uint32_t band_from[RADIO_BAND_RECORDS] = {
       30000,   1600000,   2000000,   3400000,   4700000,   6000000,   6900000,
     7300001,   8000000,  11000000,  13900000,  14350001,  15000000,  20000000,
    20900000,  21450001,  22000000,  25000000,  26000000,  30000000,  33000000,
    40000000,  45000000,  50000000,  60000000,  74800000, 108000000, 137000000,
   400000000,
};

int radio_band_of(uint32_t hz)
{
    int b = -1;

    if (hz < band_from[0] || hz >= RADIO_BAND_TOP)
        return -1;
    for (int i = 0; i < RADIO_BAND_RECORDS && hz >= band_from[i]; i++)
        b = i;
    return b;
}

int radio_can_tune(uint32_t hz)
{
    int b = radio_band_of(hz);

    /* every band record, 19..24 (30 .. 74.8 MHz, 4 m's 70 MHz in record 24)
     * included: the emulator's stock firmware refused those, so their
     * front end is stock's tables, not checked on the bench (receiving 4 m:
     * docs/TX_4M.md). 200 .. 400 MHz, which stock does not receive, is
     * open: band record 27's front end (the 144 MHz path), to see what
     * comes through.
     *
     * With the 800 MHz option (RX800=1) the gate is rx800_tune_ok
     * (drivers/rx800.h): the US cellular segments never, and above 470 MHz
     * only 851..868 MHz while SET > Function > 800 MHz RX is on, the V/UHF
     * LO is locked, and neither the passband nor any image or harmonic
     * product reaches cellular (47 CFR 15.121). Every tuning entry point
     * (the dial, a typed frequency, a memory channel, the scanner, the
     * console, CI-V) reaches the hardware through radio_set, which calls
     * this. Without the option: the normal bands only. */
#ifdef SBX_RX800
    return rx800_tune_ok(hz, b >= 0, b >= 0 ? 0 : radio_lo_bad());
#else
    return b >= 0;
#endif
}

/* the last displayed frequency tuned below 470 MHz (0: none yet). Written
 * and read by the task that owns RSPI3 (radio_set, radio_poll). */
static uint32_t last_low;

int radio_band_route(uint32_t shown, uint32_t rx_hz, struct radio_route *r)
{
    int b = radio_band_of(rx_hz);

    if (!radio_can_tune(rx_hz))
        return -1;
    r->band = b;
    r->sub_hz = rx_hz;
#ifdef SBX_RX800
    /* the displayed one too, when either is above the band table: RIT
     * must never leave a refused frequency on the screen */
    if ((rx800_above(shown) || rx800_above(rx_hz)) && !radio_can_tune(shown))
        return -1;
    if (b < 0) {
        /* the gate passed it above 470 MHz: the harmonic route, the UHF
         * front end and the sub-CPU at (f - IF) / 2, so its LO's second
         * harmonic mixes @rx_hz down to the IF (rx800.h) */
        r->band = RADIO_BAND_RX800;
        r->sub_hz = rx800_sub_hz(rx_hz);
    }
#else
    (void)shown;
#endif
    return 0;
}

void radio_band_tuned(uint32_t shown, uint32_t rx_hz)
{
    if (shown < RADIO_BAND_TOP && rx_hz < RADIO_BAND_TOP)
        last_low = shown;
}

uint32_t radio_band_watch(uint32_t shown, uint32_t rx_hz)
{
    struct radio_route r;

    if (shown < RADIO_BAND_TOP && rx_hz < RADIO_BAND_TOP)
        return 0;                       /* the normal bands: nothing changes */
    if (radio_band_route(shown, rx_hz, &r) == 0)
        return 0;
    return last_low ? last_low : RADIO_BAND_FALLBACK_HZ;
}

/* From 200 to 400 MHz the radio has no transmit path: the VHF transmit
 * chain has a fixed 144..148 MHz band-pass before the PA (service manual
 * p76) and UHF's is 430..450 MHz, neither switched by us. On 222 MHz (FM,
 * 10 %, dummy load) the carrier came out about 38 dB under 145.5 MHz's
 * with a spur 540 kHz off only 6 dB under it, and the PA drew 0.28 A
 * against 0.86 A: no drive reaches it [HW, 2026-12-15]. From 470 MHz up
 * (the 800 MHz receive option) there is none either: receive only. */
int radio_tx_path_at(uint32_t hz)
{
    return hz < RADIO_BAND_TOP && (hz < 200000000u || hz >= 400000000u);
}
