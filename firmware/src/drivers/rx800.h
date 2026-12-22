/* The 800 MHz receive-only build option (rx800.c; docs/RX800.md).
 *
 * The IC-705's V/UHF path reaches only to 470 MHz (drivers/radio_band.c
 * RADIO_BAND_TOP). This option opens part of the 800 MHz public-safety band
 * (851.0..868.0 MHz, e.g. a statewide P25 system) for RECEIVE ONLY, by the
 * harmonic method found on the radio 2026-12-19: the sub-CPU's V/UHF local
 * oscillator is set so its SECOND harmonic mixes the wanted frequency down
 * to the 39.35 MHz first IF (docs/ic705/SUBCPU.md 5). The direct
 * (fundamental) injection cannot lock up there, so only the harmonic is
 * used. Reception up there is weak and UNTESTED: the analog front end and
 * the sub-CPU PLL, not the FPGA, set the real edges (docs/RX800.md).
 *
 * 47 CFR 15.121: a receiver must not tune, or be readily altered to tune,
 * the US cellular segments (824-849 and 869-894 MHz), and must reject them
 * by at least 38 dB. A harmonic mixer also hears its IMAGES and the other
 * LO harmonics' products, and the band-28 front end it borrows (400..470
 * MHz) does not filter anything up here. So the gate below refuses a
 * frequency unless the whole passband, with a tuning-error margin, AND
 * every product of the LO's 1st..3rd harmonics with +-IF and +-2*IF (and
 * the half-IF products of the signal's 2nd harmonic) stay clear of the
 * cellular segments with a 1 MHz guard (rx800_window_clear). The scope's
 * span is held to what passes the same test (rx800_scope_max_khz).
 *
 * Off by default: a SET item the operator turns on (app/menu_ui.c,
 * SET > Function > 800 MHz RX), saved in settings byte rx800_on (872) as
 * the distinctive RX800_ON; anything else reads OFF. Nothing here
 * transmits (drivers/tx_guard.c and drivers/radio_band.c refuse the whole
 * range above 470 MHz). A programmer's reading of the rules, not legal
 * advice; listening laws vary by state and country. */
#ifndef RX800_H
#define RX800_H

#include <stdint.h>

/* the V/UHF first IF: the LO sits this far from the wanted frequency
 * (docs/ic705/SUBCPU.md 5). 39.35 MHz. */
#define RX800_IF_HZ 39350000u

/* Above the normal band table (radio_band.c, 470 MHz): nothing is tuned
 * there without this option, and nothing transmits there in any build. */
#define RX800_EXT_LO_HZ 470000000u

/* The option's range, displayed frequency (Bruce 2026-12-22: the 800 MHz
 * public-safety band; RISCON). Everything else above 470 MHz is refused.
 * The gate trims it further (the passband, the tuning error and the
 * products below); RX800_TOP_HZ itself is in the guard, never tuned. */
#define RX800_BOT_HZ 851000000u
#define RX800_TOP_HZ 868000000u

/* The US cellular segments (47 CFR 15.121), edges inclusive: never tuned,
 * never transmitted, whatever the build or setting. The hard block. */
#define RX800_CELL1_LO_HZ 824000000u
#define RX800_CELL1_HI_HZ 849000000u
#define RX800_CELL2_LO_HZ 869000000u
#define RX800_CELL2_HI_HZ 894000000u
/* and the guard round each: nothing the receiver hears (passband, image,
 * product) may touch 823..850 or 868..895 MHz */
#define RX800_GUARD_HZ 1000000u

/* Half the widest receive filter of any mode (WFM's broadcast channel,
 * about +-100 kHz; 150 kHz with room), used for every mode so a mode or
 * filter change can never widen past the gate. */
#define RX800_HALF_HZ 150000u

/* The tuning error allowed for, Hz at the received frequency. On
 * 2026-12-19 the sub-CPU reported 410.65 MHz for 860 MHz against the
 * computed (860 - 39.35) / 2 = 410.325 MHz: if that 325 kHz is real, the
 * LO's second harmonic is 650 kHz off. 700 kHz covers it.
 * TODO(bench): measure the real error (a known carrier through the
 * attenuator, or a known tower) and set this from the measurement. */
#define RX800_ERR_HZ 700000u

/* The scope: at most this span in the extended range (keeps the window
 * well inside the ADC's 0..32.256 MHz, so nothing folds in from outside
 * it), and at least this one must pass for a frequency to be tuned. */
#define RX800_SCOPE_MAX_KHZ 2000
#define RX800_SCOPE_MIN_KHZ 10

/* 1 if @hz lies in a US cellular segment (edges inclusive) */
static inline int rx800_cellular(uint32_t hz)
{
    return (hz >= RX800_CELL1_LO_HZ && hz <= RX800_CELL1_HI_HZ) ||
           (hz >= RX800_CELL2_LO_HZ && hz <= RX800_CELL2_HI_HZ);
}

/* 1 if @hz is above the normal band table (470 MHz and up) */
static inline int rx800_above(uint32_t hz)
{
    return hz >= RX800_EXT_LO_HZ;
}

/* 1 if an emission from @lo to @hi Hz must not be transmitted: anything
 * reaching 470 MHz or above (no transmit path or plan up there), the
 * cellular segments included. For drivers/tx_guard.c. */
static inline int rx800_tx_refused(uint32_t lo, uint32_t hi)
{
    return rx800_above(lo) || rx800_above(hi) || rx800_cellular(lo) || rx800_cellular(hi);
}

/* The harmonic local oscillator for @hz: (hz + IF) / 2, whose second
 * harmonic mixes @hz down to the IF. 0 below 470 MHz. */
static inline uint32_t rx800_lo_hz(uint32_t hz)
{
    return rx800_above(hz) ? (hz + RX800_IF_HZ) / 2u : 0u;
}

/* The frequency to give the sub-CPU's ordinary V/UHF tune so its own LO
 * (that value + IF) lands on rx800_lo_hz: (hz - IF) / 2. About 410.3 MHz
 * for 860 MHz (the radio reported 410.65, see RX800_ERR_HZ). 0 below
 * 470 MHz. */
static inline uint32_t rx800_sub_hz(uint32_t hz)
{
    return rx800_above(hz) ? (hz - RX800_IF_HZ) / 2u : 0u;
}

/* -- the products a harmonic mixer hears (docs/RX800.md "The image math").
 * With the LO at L = (f + IF) / 2, a signal at RF reaches the IF when
 * n*RF = m*L + k*IF: m the LO harmonic (1..3), n the signal's (1..2), k
 * the IF multiple (+-1, and +-2 for the 2*IF products asked for in the
 * review). m=2 n=1 k=-1 is the wanted signal itself (f). */
struct rx800_product {
    uint8_t m, n;
    int8_t k;
};
extern const struct rx800_product rx800_products[];
extern const int rx800_n_products;

/* The RF range, Hz, product @i responds to while the displayed window is
 * @f_lo..@f_hi, with the passband (RX800_HALF_HZ) and the tuning error
 * (RX800_ERR_HZ) on both sides. */
void rx800_product_range(int i, uint32_t f_lo, uint32_t f_hi, int64_t *lo, int64_t *hi);

/* 1 if an RF range touches a cellular segment or its guard (823..850,
 * 868..895 MHz) */
int rx800_guarded(int64_t lo, int64_t hi);

/* 1 if the displayed window @f_lo..@f_hi (both in Hz) may be received:
 * the window itself (with the passband and tuning error) and every
 * product clear of the guarded segments. */
int rx800_window_clear(uint32_t f_lo, uint32_t f_hi);

/* the saved settings byte: RX800_ON means on, anything else (a fresh
 * install, a reset, an older file, another branch's byte) off. Not 1: a
 * byte another branch put here must not read as ON. */
#define RX800_ON 0x5A

/* the SET item, OFF at power-on */
int rx800_enabled(void);
void rx800_set_enabled(int on);
/* load from the saved byte at start; the byte to save */
void rx800_load(int saved);
int rx800_saved(void);
/* 1 for a byte that means on (RX800_ON); 0 otherwise. For the SET screen. */
int rx800_on_of(int saved);

/* The one gate radio_band.c's radio_can_tune uses. @in_band: the normal
 * band table covers @hz. @lo_bad: the V/UHF LO reads unlocked after it has
 * had time to lock (an unlocked VCO can sit anywhere). Returns 1 only if
 * @hz may be tuned:
 *   - NEVER if rx800_cellular(@hz);
 *   - 1 if @in_band (normal coverage, unchanged);
 *   - else 1 only if the option is on, the LO is not unlocked, @hz is in
 *     RX800_BOT_HZ..RX800_TOP_HZ and rx800_window_clear holds for the
 *     smallest scope window round it. */
int rx800_tune_ok(uint32_t hz, int in_band, int lo_bad);

/* The widest scope span, kHz, at the received frequency @hz above 470 MHz:
 * @normal_khz (the FPGA's own limit), RX800_SCOPE_MAX_KHZ, and the widest
 * centred window that rx800_window_clear passes, whichever is least; at
 * least 1. @normal_khz as it is below 470 MHz. */
int rx800_scope_max_khz(uint32_t hz, int normal_khz);

#endif
