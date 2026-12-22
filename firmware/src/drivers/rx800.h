/* The 800 MHz receive-only build option (rx800.c; docs/RX800.md).
 *
 * The IC-705's V/UHF path reaches only to 470 MHz (drivers/radio.c
 * BAND_TOP). This option opens 470..900 MHz for RECEIVE ONLY, by the
 * harmonic method found on the radio 2026-12-19: the sub-CPU's V/UHF
 * local oscillator is set so its SECOND harmonic mixes the wanted
 * frequency down to the 39.35 MHz first IF (docs/ic705/SUBCPU.md 5). The
 * direct (fundamental) injection cannot lock up there, so only the
 * harmonic is used. Reception above ~470 MHz is weak and UNTESTED: the
 * analog front end and the sub-CPU PLL, not the FPGA, set the real edges
 * (docs/RX800.md). Nothing here transmits (drivers/tx_guard.c refuses the
 * whole range), and the US cellular segments are blocked for receive as
 * well (47 CFR 15.121), in the tuning code itself.
 *
 * The constants and the two range tests are inline so the tuning code
 * (drivers/radio.c) and the transmit guard (drivers/tx_guard.c) share one
 * authoritative cellular block with no link dependency on rx800.c.
 *
 * Off by default: a SET item the operator turns on (app/menu_ui.c,
 * SET > Function > 800 MHz RX), saved in settings byte rx800_on and OFF
 * again after a fresh install or a settings reset (rtos/settings.c).
 * This is a receive-only option: every transmit path stays blocked in
 * this range whatever the setting says. A programmer's reading of the
 * rules, not legal advice; listening laws vary by state and country. */
#ifndef RX800_H
#define RX800_H

#include <stdint.h>

/* the V/UHF first IF: the LO sits this far from the wanted frequency
 * (docs/ic705/SUBCPU.md 5). 39.35 MHz. */
#define RX800_IF_HZ 39350000u

/* the extended receive range, above the normal band table's top
 * (drivers/radio.c BAND_TOP, 470 MHz) up to the harmonic method's top */
#define RX800_EXT_LO_HZ 470000000u
#define RX800_EXT_HI_HZ 900000000u

/* The US cellular segments, blocked for receive AND transmit, in every
 * build and whatever the SET item says (47 CFR 15.121: receivers must not
 * be capable of tuning them). Edges inclusive. */
#define RX800_CELL1_LO_HZ 824000000u
#define RX800_CELL1_HI_HZ 849000000u
#define RX800_CELL2_LO_HZ 869000000u
#define RX800_CELL2_HI_HZ 894000000u

/* 1 if @hz lies in a US cellular segment (edges inclusive): never tuned,
 * never transmitted, whatever the build or setting. The hard block. */
static inline int rx800_cellular(uint32_t hz)
{
    return (hz >= RX800_CELL1_LO_HZ && hz <= RX800_CELL1_HI_HZ) ||
           (hz >= RX800_CELL2_LO_HZ && hz <= RX800_CELL2_HI_HZ);
}

/* 1 if @hz is inside the extended receive range (470..900 MHz). The
 * normal band table (radio.c) still covers up to 470 MHz as before. */
static inline int rx800_extended(uint32_t hz)
{
    return hz >= RX800_EXT_LO_HZ && hz <= RX800_EXT_HI_HZ;
}

/* The harmonic local oscillator for an extended frequency, Hz:
 * (hz + IF) / 2. Its second harmonic, 2*LO = hz + IF, mixes @hz down to
 * the IF. 0 if @hz is not in the extended range. The direct (fundamental)
 * LO, hz + IF, is never used: it cannot lock. */
static inline uint32_t rx800_lo_hz(uint32_t hz)
{
    return rx800_extended(hz) ? (hz + RX800_IF_HZ) / 2u : 0u;
}

/* The frequency to feed the sub-CPU's ordinary V/UHF tune path so its own
 * LO (that value + IF) lands on the harmonic LO above: LO - IF =
 * (hz - IF) / 2. Confirmed on the radio 2026-12-19 (about 410 MHz for
 * 860 MHz). 0 if @hz is not in the extended range. */
static inline uint32_t rx800_sub_hz(uint32_t hz)
{
    return rx800_extended(hz) ? (hz - RX800_IF_HZ) / 2u : 0u;
}

/* the saved settings byte: RX800_ON means the option is on, anything else
 * (a fresh install, a reset, an older file) off */
#define RX800_ON 1

/* the SET item, OFF at power-on and tx_guard-style any-task writes */
int rx800_enabled(void);
void rx800_set_enabled(int on);
/* load from the saved byte at start; the byte to save */
void rx800_load(int saved);
int rx800_saved(void);
/* 1 for a byte that means on (RX800_ON); 0 otherwise. For the SET screen. */
int rx800_on_of(int saved);

/* The one gate drivers/radio.c's radio_can_tune uses. @in_band: whether
 * the normal band table already covers @hz (band_of(hz) >= 0). Returns 1
 * only if @hz may be tuned:
 *   - NEVER if rx800_cellular(@hz): the hard block, any build or setting;
 *   - 1 if @in_band (normal coverage, unchanged);
 *   - else 1 only if the option is on AND @hz is in the extended range
 *     (reached by the harmonic method; the direct path never locks). */
int rx800_tune_ok(uint32_t hz, int in_band);

#endif
