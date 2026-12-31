/* The watchdog of FreeRTOS programs, and the way back to BOOT.BIN.
 *
 * The chip's own watchdog would reset it, and after a reset the hook starts
 * the stock firmware (it starts the card only after a press of POWER). So
 * the watchdog here is OSTM1, interrupting every TX_GUARD_FAST_MS (2 ms) at
 * a priority that FreeRTOS never masks. Every 0.1 s of those: if the
 * remote task has not fed it for WATCHDOG_SECONDS, the program is taken
 * as hung. Then, as after an abort or a failed assert (hooks.c),
 * rtos_recover() starts BOOT.BIN again from the card, in remote mode, with
 * why on its screen: a corrected APP.BIN can be sent and started without
 * touching the radio.
 *
 * Transmit: every 0.1 s it also watches the radio task's heartbeat while
 * it transmits (tx_guard_watch) and forces the transmitter off if it
 * stops. Every interrupt, while keyed, it checks the SWR itself
 * (radio_tx_swr_fast; tx_guard.h tx_guard_swr_fast): over 5:1 on five
 * samples in a row (8-10 ms) and the transmitter is off at the fifth,
 * whatever task is hung or busy, the screen's included. recover_main()
 * turns it off first of all.
 *
 * Not caught: a hang with interrupts off. */
#include "board.h"
#include "dma_stop.h"
#include "irq.h"
#include "lib.h"
#include "mmu.h"
#include "radio.h"
#include "tx_guard.h"
#include "remote.h"
#include "usb.h"
#include "watchdog.h"
#include "wdt.h"

#define STBCR5      REG8(0xFCFE0428)
#define MSTP50      (1u << 0)           /* OSTM1 */
#define OSTM0       0xFCFEC000u
#define OSTM1       0xFCFEC400u
#define OSTM_CMP(b) REG32((b) + 0x00)
#define OSTM_TS(b)  REG8((b) + 0x14)
#define OSTM_TT(b)  REG8((b) + 0x18)
#define OSTM_CTL(b) REG8((b) + 0x20)
#define OSTM1_IRQ   135
#define OSTM_HZ     32000000u

extern volatile uint32_t ulPortInterruptNesting;        /* FreeRTOS port.c */

#define IRQ_PRIO_WATCHDOG 8             /* above configMAX_API_CALL_INTERRUPT_PRIORITY */

#define FAST_PER_TENTH (100 / TX_GUARD_FAST_MS)     /* interrupts in 0.1 s */

static volatile uint32_t fed;
static int running;                     /* OSTM1 started (the kicks come) */
static uint32_t seen, starving, fast_n;

void watchdog_feed(void)
{
    fed++;
}

static void watchdog_tick(void)
{
    char why[48];

    radio_tx_swr_fast();                /* keyed: SWR over 5:1 stops it here */
    if (watchdog_hw_kick_ok(starving))  /* the chip's watchdog, if on (wdt.h) */
        wdt_kick();
    if (++fast_n < FAST_PER_TENTH)
        return;
    fast_n = 0;
    if (tx_guard_watch())               /* keyed, and the radio task stopped beating */
        radio_tx_force_off(1);
    if (fed != seen) {
        seen = fed;
        starving = 0;
    } else if (++starving >= WATCHDOG_SECONDS * 10) {
        format(why, sizeof why, "hung: no remote task for %u s", WATCHDOG_SECONDS);
        rtos_recover(why);
    }
}

void watchdog_start(void)
{
    STBCR5 &= ~MSTP50;
    (void)STBCR5;
    OSTM_TT(OSTM1) = 1;
    OSTM_CTL(OSTM1) = 0x00;             /* interval mode, no interrupt at the start */
    OSTM_CMP(OSTM1) = OSTM_HZ / 1000 * TX_GUARD_FAST_MS - 1;
    irq_attach(OSTM1_IRQ, watchdog_tick, IRQ_PRIO_WATCHDOG, IRQ_EDGE);
    OSTM_TS(OSTM1) = 1;
    running = 1;
}

void watchdog_stop(void)
{
    wdt_stop();                         /* nothing kicks it from now on */
    OSTM_TT(OSTM1) = 1;
}

void watchdog_hw(int on)
{
    if (on && running)
        wdt_start();
    else if (!on)
        wdt_stop();
}

/* start.S: rtos_recover() switches to SVC mode, interrupts off, on a fresh
 * stack, and comes here. Nothing of FreeRTOS is used any more. */
void __attribute__((noreturn)) recover_main(const char *why)
{
    static char text[REMOTE_WHY_SIZE];  /* the first reason: kept if something fails on the way back too */
    uint32_t n = 0;

    radio_tx_force_off(0);              /* before anything else */
    wdt_stop();                         /* BOOT.BIN does not kick it */
    /* From the watchdog's interrupt the kernel still counts one running: the
     * first lock taken below (the card's) then failed port.c's assert, and
     * "port.c line 434" was shown in place of "hung: ..." (#252) */
    ulPortInterruptNesting = 0;
    if (!text[0])
        for (; n < sizeof text - 1 && why[n]; n++)      /* @why may be on the old stack */
            text[n] = why[n];
    OSTM_TT(OSTM0) = 1;                 /* the tick and the watchdog stopped */
    OSTM_TT(OSTM1) = 1;
    irq_stop();
    transfer_cancel();
    remote_no_wait();
    say("\nAPP.BIN stopped: %s\n", text);
    start_boot(text);                   /* from the card; returns if it cannot */

    /* the card failed us: BOOT.BIN as it still is in RAM */
    for (n = 0; n < REMOTE_WHY_SIZE; n++)
        REMOTE_WHY[n] = text[n];
    REMOTE_STAY = REMOTE_STAY_MAGIC;
    usb_stop();
    radio_tx_force_off(0);              /* once more, whole: the first may have come in the middle of a DAC's word */
    /* every DMA channel, as boot_again does: one may still be writing into
     * the RAM BOOT.BIN and the next APP.BIN use (the band scope) */
    dma_stop_all();
    mmu_off();                          /* the hand-over state; I-cache emptied */
    ((void (*)(void))RAM_BOOT)();
    for (;;)
        ;
}
