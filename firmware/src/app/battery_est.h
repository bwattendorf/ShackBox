/* Battery time-left on the base radio (battery_est.c).
 *
 * The runtime estimator from shackbox-modes (crates/battery, header
 * include/shackbox_battery.h, functions sbx_batt_*) is fed once a second
 * from the charger's own ADC (drivers/charger.c): the pack voltage and the
 * discharge current the chip measures, with the transmit flag. From that it
 * says, when the data is good enough, about how many minutes are left on the
 * BP-272 pack. It is receive/measure only: nothing here keys the radio, and
 * the pack is taken to be the BP-272, the smaller, unless the operator
 * says BP-307 on SET > Battery. On external power (the DC jack or USB) there is no pack runtime, so
 * no number is shown. See docs/cloud/b4-battery.md.
 *
 * The estimator REFUSES to guess while the data is thin, the voltage swings
 * or the draw is tiny: battery_est_read then reports a non-number kind and
 * the UI shows the plain source instead of a figure. */
#ifndef BATTERY_EST_H
#define BATTERY_EST_H

#include <stdint.h>

/* What the estimator can say, for the UI. */
enum battery_est_kind {
    BATTERY_EST_NONE,       /* no number yet: too little or implausible data */
    BATTERY_EST_MINUTES,    /* a figure: @minutes >= 0 */
    BATTERY_EST_EXTERNAL,   /* on external DC or USB: no pack runtime */
    BATTERY_EST_CHARGING,   /* the pack is charging, not discharging */
    BATTERY_EST_NOLOAD,     /* the draw is too small to divide by */
    BATTERY_EST_UNSETTLED,  /* the voltage is swinging too much to read */
};

struct battery_est {
    enum battery_est_kind kind;
    int minutes;            /* when kind == BATTERY_EST_MINUTES, >= 0 */
    int confidence;         /* SBX_BATT_CONF_LOW/MED/HIGH, else -1 (no number) */
    int percent;            /* state of charge 0..100, else -1 (not known) */
};

/* Set the estimator up for a BP-272 pack. Call once at start. */
void battery_est_init(void);

/* The pack fitted, as the operator says on SET > Battery (settings.batt_pack):
 * the radio cannot tell. Another than before: the estimate starts afresh. */
enum { BATTERY_PACK_BP272, BATTERY_PACK_BP307 };
#define BATTERY_BP307_MAH 3050          /* its minimum, from dealers' data: Icom's own sheet not seen */
void battery_est_pack(int pack);

/* Drop the smoothed history, keep the setup (as if the pack were swapped). */
void battery_est_reset(void);

/* Feed one reading (the pure core; battery_est_poll reads the globals and
 * calls this, and the host test drives it directly):
 *   @t_ms       a monotonic clock in milliseconds
 *   @ok         the charger answered (charger.ok); 0 means no reading
 *   @power      CHARGER_ON_BATTERY / _USB / _DC (charger.h, charger_power())
 *   @no_battery charger_no_battery(): a source is on and no pack is seen
 *   @vbat_mv    the pack voltage the charger measured
 *   @vbus_mv    the input (source) voltage
 *   @idchg_ma   the current out of the pack (the load on battery)
 *   @iin_ma     the current from the source
 *   @tx         the radio is transmitting
 * On battery it feeds the pack reading (voltage and draw); on a source it
 * feeds the reading as external, which the estimator reports as no pack
 * runtime. A reading with no charger, or a source present with no pack, is
 * skipped and nothing changes. main.c calls this once a second, right after
 * charger_poll(), with the charger's fields and radio_tx.on. */
void battery_est_feed(uint32_t t_ms, int ok, int power, int no_battery,
                      int vbat_mv, int vbus_mv, int idchg_ma, int iin_ma, int tx);

/* The verdict to show at @now_ms (rate-limited inside, so the figure moves
 * gently). @out is always filled. */
void battery_est_read(struct battery_est *out, uint32_t now_ms);

/* The pack's own resistance as measured from what the voltage falls by when
 * transmitting, mOhm; -1 not measured yet. An estimate. */
int battery_est_r_mohm(void);

#endif
