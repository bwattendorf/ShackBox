/* The low battery (batt_low.c): a warning on the screen and in the log
 * when the supply is low, and a clean power-off (the POWER key's:
 * app_switch_off, the settings saved, the log written to the card)
 * before it is low enough for the chip to brown out.
 *
 * The reading is radio_vd_mv (drivers/radio.c): AN7, BTVIN, the battery
 * through a divider (0.359), the status bar's figure, read about once a
 * second while receiving. The battery is the BP-272, two Li-ion cells:
 * 7.4 V nominal, charged to 8.384 V (the charger's MaxChargeVoltage,
 * docs/ic705/IO_MAP.md).
 *
 *   BATT_LOW_MV  6900  stock's own low mark: one red bar at 6.9 V
 *                      (docs/ic705/BOARD.md, AN7 0x300), 3.45 V a cell;
 *   BATT_OFF_MV  6600  3.3 V a cell, the end of a Li-ion cell's useful
 *                      charge under load, and above where the radio fell
 *                      back to stock (a chip reset) on 2026-12-18: the
 *                      battery read ~6.8 V falling to 6.5 V (CLAUDE.md
 *                      Fix, int14 self-test), so this switches off first;
 *   BATT_CLEAR_MV 7100 the warning ends only above this (hysteresis: a
 *                      charger or a lighter load lifts the reading).
 *
 * A threshold counts only after BATT_SECONDS readings in a row below it,
 * never while transmitting (the supply sags under the PA's current: a
 * transmission does not count either way), and a reading below
 * BATT_SANE_MV, or none yet (-1), is no reading: an ADC that does not run
 * never switches the radio off. On external DC (13.8 V) nothing happens. */
#ifndef BATT_LOW_H
#define BATT_LOW_H

#define BATT_LOW_MV     6900
#define BATT_CLEAR_MV   7100
#define BATT_OFF_MV     6600
#define BATT_SANE_MV    5000
#define BATT_SECONDS    10

enum batt_event {
    BATT_NONE,                          /* nothing new */
    BATT_WARN,                          /* low now: say so (once until it clears) */
    BATT_CLEAR,                         /* no longer low */
    BATT_OFF,                           /* switch off now (once) */
};

struct batt_low {
    int low_n, off_n;                   /* readings in a row below each mark */
    int warned, off;                    /* BATT_WARN said and not cleared; BATT_OFF said */
};

/* one reading, @mv (once a second; -1 none), @transmitting: what to do */
enum batt_event batt_low_step(struct batt_low *b, int mv, int transmitting);

/* The status bar's notes by the percentage: BATTERY LOW once at 15 % or
 * under, BATTERY EMPTY once at 5 % or under, again after it was over 20 %.
 * Never by a transmission's readings (the voltage sags under the PA's load:
 * a full pack said LOW, a tester's report 2026-12-31), and only after
 * BATT_NOTE_N readings in a row: the charger's ADC gives a reading one poll
 * late, so the first after a transmission can still be from it. */
#define BATT_NOTE_N 3

struct batt_note {
    int warned;                         /* 15 or 5: the last note's; 0 none */
    int n;                              /* low readings in a row */
};

/* one new reading, @percent (-1 none), @fed: charging, or on external DC;
 * 15 or 5: the note to show now; 0 none */
int batt_note_step(struct batt_note *b, int percent, int fed, int transmitting);

#endif
