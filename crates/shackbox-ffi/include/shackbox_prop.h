/* Simple HF propagation estimate for ShackBox (shackbox-modes,
 * crates/propagation and crates/shackbox-ffi/src/prop_if.rs).
 *
 * MUF and LUF for a path between two Maidenhead locators, from the 10.7 cm
 * solar flux, the planetary K index and the time of day, with a per-hour
 * table of which amateur bands are open. It is an ESTIMATE from published
 * textbook/ITU relations (secant law, Chapman layer, Covington, D-region
 * absorption; see crates/propagation and docs/PROVENANCE.md), never
 * measured data: show it as an estimate. The flux and K come from the same
 * NOAA SWPC numbers the WEATHER page reads (sfi_x10 tenths of a solar flux
 * unit; kp_x10 the planetary K in tenths, i.e. the WEATHER page's kp_x100
 * divided by ten). Stateless, no network, no transmit. Integers and
 * pointers only; call from any one task. Tested on the PC only. */
#ifndef SHACKBOX_PROP_H
#define SHACKBOX_PROP_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Band state codes, and errors (negative). */
#define SBX_PROP_ABSORBED 0 /* below the LUF (daytime absorption) */
#define SBX_PROP_OPEN     1 /* between LUF and MUF: path open */
#define SBX_PROP_CLOSED   2 /* above the MUF: layer will not reflect */
#define SBX_PROP_BAD_GRID (-1)
#define SBX_PROP_BAD_ARG  (-2)

/* One path estimate. Frequencies kHz, distance km; no floats. */
struct sbx_prop_est {
    uint32_t dist_km;  /* ground range used (short or long path) */
    uint32_t hops;     /* hops the path takes */
    uint32_t muf_khz;  /* maximum usable frequency */
    uint32_t luf_khz;  /* lowest usable frequency (0 at night) */
    uint32_t fof2_khz; /* mid-point foF2 used */
    uint32_t ssn;      /* sunspot number the flux implies (Covington) */
    uint32_t day;      /* 1 if the Sun is up at the path mid-point */
};

/* 1 if grid is a valid 4- or 6-character locator, else 0. */
int sbx_prop_grid_valid(const char *grid);

/* Fill *out with the estimate for grid_a -> grid_b. long_path non-zero
 * uses the long way round. Returns 0, SBX_PROP_BAD_GRID for a bad locator,
 * or SBX_PROP_BAD_ARG for a null out (nothing written on error). utc_secs
 * is Unix time (seconds since 1970 UTC). */
int sbx_prop_estimate(const char *grid_a, const char *grid_b, uint16_t sfi_x10,
                      uint16_t kp_x10, uint32_t utc_secs, int long_path,
                      struct sbx_prop_est *out);

/* How many HF bands the band calls cover. */
int sbx_prop_band_count(void);
/* Band i's name ("160m" ...) as a C string, or "" out of range. */
const char *sbx_prop_band_name(int i);
/* Band i's representative dial frequency, kHz (0 out of range). */
uint32_t sbx_prop_band_khz(int i);

/* Band `band`'s state on this path/moment: SBX_PROP_ABSORBED/_OPEN/_CLOSED,
 * or SBX_PROP_BAD_GRID / SBX_PROP_BAD_ARG. */
int sbx_prop_band_state(const char *grid_a, const char *grid_b, uint16_t sfi_x10,
                        uint16_t kp_x10, uint32_t utc_secs, int long_path, int band);

/* Fill masks[0..sbx_prop_band_count()) with a 24-bit mask per band of the
 * UTC hours it is open on day-of-year doy (bit h set = open at hour h),
 * short path. len must be at least sbx_prop_band_count(). Returns the band
 * count written, SBX_PROP_BAD_GRID, or SBX_PROP_BAD_ARG (nothing written
 * on error). */
int sbx_prop_band_open_mask(const char *grid_a, const char *grid_b, uint16_t sfi_x10,
                            uint16_t kp_x10, uint16_t doy, uint32_t *masks, int len);

#ifdef __cplusplus
}
#endif

#endif /* SHACKBOX_PROP_H */
