/* Why the program started, in plain words for the log (start_why.c),
 * from what the RZ/A1H kept across the start:
 *
 *   DSFR   (0xFCFF1808) the deep-standby cancel factor: which source woke
 *          the chip out of deep standby. Bit 10 is PWRK (P8_7), the POWER
 *          key (docs/ic705/BOARD.md "Power on"); the hook (705SDB4x) starts
 *          BOOT.BIN only when it is set, and nothing clears it before
 *          APP.BIN runs (power_off clears it on the way down).
 *   DSSSR  (0xFCFF1804) the deep-standby cancel sources as found at the
 *          start. ShackBox's power_off arms PWRK alone (drivers/power.c),
 *          and a POWER wake proves PWRK was armed, but on the radio the
 *          register reads 0 by the time APP.BIN starts (the wake-up or the
 *          stock loader clears it; the emulator keeps it): the log says
 *          what is left set, not what was armed (docs/BOOT_USB.md).
 *   WRCSR  (0xFCFE0004) bit 7, WOVF: the chip's watchdog overflowed. A
 *          watchdog reset is not a POWER wake, so the hook starts the
 *          stock firmware then, and BOOT.BIN reads and clears WOVF at the
 *          next ShackBox start (its own log line): APP.BIN sees it only if
 *          BOOT.BIN did not.
 *
 * The bits other than PWRK are named by number only: their pins are not
 * in docs/ic705 yet. Nothing here writes a register; main.c reads them.
 * The hook's and BOOT.BIN's start decisions are not touched. */
#ifndef START_WHY_H
#define START_WHY_H

#include <stdint.h>

#define START_DSFR_PWRK (1u << 10)      /* the POWER key's wake (BOARD.md) */
#define START_WRCSR_WOVF 0x80u          /* the chip's watchdog overflowed (drivers/wdt.c) */

/* the line for the log into @out (@size bytes, always ended), from the
 * registers as read; its length */
int start_why_text(char *out, int size, uint16_t dsfr, uint16_t dsssr, uint8_t wrcsr);
/* the same, @restart 1 when the radio's rails were already on at the
 * start: a restart since the switch-on (the console's, a crash's), back
 * from an app, or BOOT.BIN's own screen came first (it lights the LCD,
 * which raises the rails: its USB status screen, a failed start). DSFR
 * still holds this power-on's wake then, as nothing clears it before the
 * next switch-off, so the line does not say "switched on with POWER" for
 * this start (seen on the radio 2026-12-23 after a USB restart) */
int start_why_text_at(char *out, int size, uint16_t dsfr, uint16_t dsssr, uint8_t wrcsr, int restart);

#endif
