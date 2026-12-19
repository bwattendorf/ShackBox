/* The RZ/A1H's watchdog timer (wdt.h). Its registers take 16-bit writes
 * with a key in the upper byte (WTCSR, WRCSR clear: 0xA5; WTCNT, WRCSR
 * set: 0x5A) and are read as bytes (RZ/A1H hardware manual, WDT). */
#include "board.h"
#include "wdt.h"

#define WTCSR_W  REG16(0xFCFE0000)      /* control and status (write, key 0xA5) */
#define WTCSR_R  REG8(0xFCFE0000)
#define WTCNT_W  REG16(0xFCFE0002)      /* the count (write, key 0x5A) */
#define WRCSR_W  REG16(0xFCFE0004)      /* reset control (keys 0xA5: clear WOVF, 0x5A: RSTE) */
#define WRCSR_R  REG8(0xFCFE0004)

#define WT_IT    0x40                   /* WTCSR: watchdog timer mode (not interval) */
#define TME      0x20                   /* WTCSR: counting */
#define CKS_MAX  0x07                   /* WTCSR: P0 / 16384 */
#define WOVF     0x80                   /* WRCSR: the count overflowed (a WDT reset) */
#define RSTE     0x40                   /* WRCSR: an overflow resets the chip */

static int running;

void wdt_start(void)
{
    WTCSR_W = 0xA500 | WT_IT | CKS_MAX;         /* stopped while set up */
    WTCNT_W = 0x5A00;                           /* from 0 */
    WRCSR_W = 0x5A00 | RSTE;                    /* an overflow resets */
    WTCSR_W = 0xA500 | WT_IT | TME | CKS_MAX;   /* counting */
    running = 1;
}

void wdt_kick(void)
{
    if (running)
        WTCNT_W = 0x5A00;
}

void wdt_stop(void)
{
    WTCSR_W = 0xA500 | WT_IT | CKS_MAX;         /* TME off: stopped */
    WRCSR_W = 0x5A00;                           /* RSTE off */
    running = 0;
}

int wdt_running(void)
{
    return running;
}

uint8_t wdt_flags(void)
{
    return WRCSR_R;
}

int wdt_was_reset(void)
{
    if (!(WRCSR_R & WOVF))
        return 0;
    WRCSR_W = 0xA500;                           /* WOVF cleared (it reads as set first) */
    return 1;
}
