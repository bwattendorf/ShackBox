/* Charging with the radio switched off (#143). The CHARGE LED is a pin of
 * the main CPU, so in deep standby it is dark, whatever the charger does.
 * With USB or DC in at the switch-off the CPU therefore stays awake, as
 * the stock firmware's does: the LCD, the SD slot, the rails (receiver,
 * transmitter, FPGA, SHARC) and the POWER LED off, interrupts and DMA off,
 * one loop looking at the charger once a second (charger_poll: its limits
 * and the LED) and at POWER.
 *
 * - The source gone for CHARGE_OFF_GONE looks, the charger silent or no
 *   battery for as many: the real switch-off (power_standby), so the
 *   battery is not drained.
 * - POWER pressed: deep standby at once, woken as the key is let go. The
 *   chip then starts through the hook as after any press: ShackBox. (Held
 *   for the stock firmware: only with the cable out, as the hook sees the
 *   key already let go.)
 * - The chip's own watchdog runs: a hang here restarts the chip instead of
 *   a radio that does not answer POWER.
 *
 * The currents are the ones used while on (charger.c), as before; stock's
 * larger ones "while off" (192..960 mA) are not used. A cable put in after
 * the switch-off wakes nothing: the LED stays dark then. */
#ifndef CHARGE_OFF_H
#define CHARGE_OFF_H

#include <stdint.h>

#define CHARGE_OFF_GONE    3            /* looks in a row, a second each */
#define CHARGE_OFF_LOOK_MS 1000
#define CHARGE_OFF_KEY_MS  30           /* POWER down this long: a press */

enum { CHARGE_OFF_STAY, CHARGE_OFF_LOOK, CHARGE_OFF_SLEEP, CHARGE_OFF_START };

/* the decisions, apart from the hardware (tests/test_charge_off.c) */
struct charge_off {
    uint32_t look_ms;                   /* since the last look */
    uint32_t key_ms;                    /* POWER down for */
    int armed;                          /* POWER seen up since the switch-off */
    int gone;                           /* looks in a row with nothing to charge */
};
void charge_off_begin(struct charge_off *c);
/* @ms since the last call, @key POWER held: LOOK (then charge_off_looked),
 * START, or STAY */
int charge_off_step(struct charge_off *c, uint32_t ms, int key);
/* what a look found, @worth charge_off_worth(): SLEEP or STAY */
int charge_off_looked(struct charge_off *c, int worth);

/* 1: a source is in, the charger answers and there is a battery */
int charge_off_worth(void);
/* after everything else is stopped (main.c app_switch_off), in place of
 * power_off(): charging while off if charge_off_worth(), else power_off() */
void __attribute__((noreturn)) charge_off_run(void);

#endif
