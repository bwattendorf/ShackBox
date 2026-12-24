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
 * Integers and pointers only (no float across the ABI).
 *
 * When the radio runs on EXTERNAL DC (the 13.8 V jack or USB-C power)
 * instead of the pack, feed readings through sbx_batt_push_external: there
 * is no pack runtime to report, so the estimate is SBX_BATT_E_EXTERNAL
 * until an ordinary sbx_batt_push (pack) reading resumes it.
 *
 * When there is a number, sbx_batt_confidence rates how far to trust it
 * (low/medium/high) from the amount and steadiness of the data, where the
 * state of charge sits on the curve, and whether the pack resistance is
 * settled.
 *
 * The BP-272 figures, the generic curve and the external-DC range, with
 * sources, are in docs/PROVENANCE.md; the model and its accuracy in
 * docs/cloud/battery-left.md and docs/cloud/battery-time.md. PC-tested
 * only; not yet checked against a real pack log or on a radio. */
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
#define SBX_BATT_E_EXTERNAL    6  /* running on external DC, no pack time (minutes only) */

/* Confidence in a produced estimate (sbx_batt_confidence). */
#define SBX_BATT_CONF_NONE   (-1) /* no number to rate (the estimate is a refusal) */
#define SBX_BATT_CONF_LOW      0
#define SBX_BATT_CONF_MED      1
#define SBX_BATT_CONF_HIGH     2

/* External-DC plausible voltage range, mV (USB-C ~5 V up to the 13.8 V
 * jack with margin); outside it an external reading is ignored. */
#define SBX_BATT_EXT_MIN_MV  4500
#define SBX_BATT_EXT_MAX_MV  16500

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
    uint8_t  last_src;   /* power source of the latest reading: 0 pack, 1 external DC */
};

/* Set up `out` for a pack; capacity and cutoff are clamped. 0, or -1 (NULL). */
int sbx_batt_init(struct sbx_battery *out, int capacity_mah, int cutoff_mv);

/* Drop the smoothed history, keep the configuration. */
void sbx_batt_reset(struct sbx_battery *e);

/* Feed one reading (tx != 0 while transmitting; ma < 0 = charging).
 * 0, -1 (NULL), or -2 (voltage outside a real pack's range: ignored). */
int sbx_batt_push(struct sbx_battery *e, uint32_t t_ms, int mv, int ma, int tx);

/* Feed one reading taken on external DC (the jack or USB-C), not the pack.
 * `mv` is the supply voltage; `ma` the draw (kept for symmetry, not used).
 * Marks the source external, so sbx_batt_minutes then reports
 * -SBX_BATT_E_EXTERNAL until a pack sbx_batt_push resumes it. Returns 0,
 * -1 (NULL), or -2 (voltage outside SBX_BATT_EXT_MIN_MV..MAX: ignored). */
int sbx_batt_push_external(struct sbx_battery *e, uint32_t t_ms, int mv, int ma);

/* Rate-limited minutes left at now_ms: >= 0, or -SBX_BATT_E_*; INT32_MIN if NULL. */
int sbx_batt_minutes(struct sbx_battery *e, uint32_t now_ms);

/* Confidence in the current estimate: SBX_BATT_CONF_LOW/MED/HIGH, or
 * SBX_BATT_CONF_NONE (-1) when the estimate is a refusal. INT32_MIN if NULL. */
int sbx_batt_confidence(const struct sbx_battery *e);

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
