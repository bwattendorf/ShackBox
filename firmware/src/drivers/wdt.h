/* wdt.c: the RZ/A1H's own watchdog timer (WDT), as a last resort.
 *
 * The program's watchdog (rtos/watchdog.c) is a timer interrupt: it catches
 * a hung task, not a hang with interrupts off or a dead interrupt. The WDT
 * resets the whole chip when it is not kicked for WDT_TIMEOUT_MS; the
 * interrupt of rtos/watchdog.c kicks it while the program is healthy.
 *
 * A chip reset is not a press of POWER, so the hook stands aside and the
 * stock firmware starts (hook/README.md), with everything reset as stock
 * does it; ShackBox comes back with the next POWER press. That is the way
 * out of a frozen radio without pulling the battery.
 *
 * The longest the WDT can wait is 256 counts of P0 (32 MHz) / 16384: 131 ms.
 * So it runs only where something kicks it that often: in APP.BIN with the
 * interrupt of rtos/watchdog.c, and inside the long stretches with
 * interrupts off (the SHARC's boot stream, drivers/dsp.c). It is stopped
 * before every hand-over (BOOT.BIN, switching off), and off unless SET (or
 * the console's "wdt on") asks for it: an unknown long stretch with
 * interrupts off would reset the radio into the stock firmware. */
#ifndef WDT_H
#define WDT_H

#include <stdint.h>

#define WDT_TIMEOUT_MS 131              /* 256 * 16384 / 32 MHz */

void wdt_start(void);                   /* counting from 0, a reset at the overflow */
void wdt_kick(void);                    /* the count back to 0; nothing if not started */
void wdt_stop(void);                    /* stopped, no reset */
int wdt_running(void);
/* 1 if the last reset was the WDT's (WRCSR.WOVF), then cleared */
int wdt_was_reset(void);
/* WRCSR as it reads now (bit 7 WOVF, bit 6 RSTE), nothing cleared: the
 * log's start reason (app/start_why.h). BOOT.BIN clears WOVF before
 * APP.BIN runs (wdt_was_reset, its own log line). */
uint8_t wdt_flags(void);

#endif
