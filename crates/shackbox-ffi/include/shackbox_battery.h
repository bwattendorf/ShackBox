/* Battery time-left estimator for ShackBox (shackbox-modes, crates/battery
 * and crates/shackbox-ffi/src/battery_if.rs): "about how many minutes are
 * left" on the IC-705's BP-272 Li-ion pack, from a stream of readings (pack
 * voltage, draw, a receive/transmit flag, a timestamp). Receive and
 * transmit are smoothed separately so a key-up does not wreck the estimate;
 * the light-load voltage is mapped to a state of charge with a generic
 * Li-ion curve and combined with the recent average draw. It REFUSES to
 * give a number when the data is too sparse, implausible, swinging, or the
 * pack is charging / barely loaded, and the shown value is rate-limited so
 * it cannot jump. Receive/measure only: nothing here keys the radio.
 * Integers and pointers only (no float across the ABI). The BP-272 figures
 * and the generic curve, with sources, are in docs/PROVENANCE.md; the model
 * and its accuracy in docs/cloud/battery-left.md. PC-tested only; not yet
 * checked against a real pack log or on a radio. */
#ifndef SHACKBOX_BATTERY_H
#define SHACKBOX_BATTERY_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* BP-272: 7.4 V Li-ion. Minimum published capacity (the conservative figure
 * for "time left"); the typical figure is 2000. */
#define SBX_BATT_BP272_MAH   1880
#define SBX_BATT_BP272_TYP_MAH 2000
/* Pack voltage treated as empty (near the radio's brown-out). */
#define SBX_BATT_CUTOFF_MV   6500

/* Reasons, returned negated by sbx_batt_minutes / sbx_batt_soc_permille. */
#define SBX_BATT_E_SPARSE      1  /* too few readings / too short a span yet */
#define SBX_BATT_E_IMPLAUSIBLE 2  /* smoothed voltage outside a real pack's range */
#define SBX_BATT_E_UNSETTLED   3  /* voltage swinging too much to read */
#define SBX_BATT_E_CHARGING    4  /* charging, not discharging (minutes only) */
#define SBX_BATT_E_NOLOAD      5  /* draw too small to divide by (minutes only) */

/* Estimator state, owned by the caller. Treat it as opaque: set it up with
 * sbx_batt_init, then only pass its address. The fields are shown so the
 * size and alignment are fixed; do not read or write them directly. */
struct sbx_battery {
    uint32_t cap_mah;
    int32_t  rx_mv_q;
    int32_t  rx_ma_q;
    int32_t  tx_mv_q;
    int32_t  tx_ma_q;
    int32_t  fast_mv_q;
    int32_t  slow_mv_q;
    int32_t  slow_ref_q;
    int32_t  shown_min_q;
    uint32_t first_t_ms;
    uint32_t last_t_ms;
    uint32_t trend_t_ms;
    uint32_t shown_t_ms;
    uint32_t rx_time_ms;
    uint32_t tx_time_ms;
    uint32_t rx_seen;
    uint32_t tx_seen;
    uint16_t cutoff_mv;
    uint16_t r_mohm;
    uint8_t  have_first;
    uint8_t  have_last;
    uint8_t  have_shown;
    uint8_t  _pad;
};

/* Set up `out` for a pack; capacity and cutoff are clamped. 0, or -1 (NULL). */
int sbx_batt_init(struct sbx_battery *out, int capacity_mah, int cutoff_mv);

/* Drop the smoothed history, keep the configuration. */
void sbx_batt_reset(struct sbx_battery *e);

/* Feed one reading (tx != 0 while transmitting; ma < 0 = charging).
 * 0, -1 (NULL), or -2 (voltage outside a real pack's range: ignored). */
int sbx_batt_push(struct sbx_battery *e, uint32_t t_ms, int mv, int ma, int tx);

/* Rate-limited minutes left at now_ms: >= 0, or -SBX_BATT_E_*; INT32_MIN if NULL. */
int sbx_batt_minutes(struct sbx_battery *e, uint32_t now_ms);

/* State of charge, per-mille 0..1000, or -SBX_BATT_E_{SPARSE,IMPLAUSIBLE,
 * UNSETTLED}; INT32_MIN if NULL. (Does not depend on the load.) */
int sbx_batt_soc_permille(const struct sbx_battery *e);

/* Resting (open-circuit) pack voltage, mV, or -1 before any receive reading;
 * INT32_MIN if NULL. */
int sbx_batt_resting_mv(const struct sbx_battery *e);

/* Internal resistance in use, milliohms (measured if learned, else default);
 * INT32_MIN if NULL. */
int sbx_batt_r_mohm(const struct sbx_battery *e);

#ifdef __cplusplus
}
#endif

#endif
