/* rtos/watchdog.c recover_main when the card failed (start_boot returns):
 * the transmitter off first, the watchdogs and interrupts stopped, why
 * kept for BOOT.BIN, and every DMA channel stopped before the jump to the
 * BOOT.BIN still in RAM (as remote/restart.c boot_again does before its
 * own), so no channel writes over the program that starts. */
#include <setjmp.h>
#include "host.h"
#include "board.h"
#include "remote.h"
#include "dma_stop.h"

/* the hand-over words in a buffer of the test's, not at RAM_TRAMP */
static char why_buf[REMOTE_WHY_SIZE];
#undef REMOTE_WHY
#define REMOTE_WHY why_buf

/* the kernel's: 1 while an interrupt runs, as the watchdog's does when it
 * finds the program hung */
volatile uint32_t ulPortInterruptNesting;

/* the jump to BOOT.BIN: recorded, then back to the test */
static jmp_buf back;
static uint32_t at_jump[DMA_STOP_CHANNELS];
static int jumped, order_n;
static char order[16][24];

static int same(const char *a, const char *b)
{
    while (*a && *a == *b)
        a++, b++;
    return *a == *b;
}

static void note(const char *what)
{
    int n = 0;

    if (order_n >= 16)
        return;
    for (; n < 23 && what[n]; n++)
        order[order_n][n] = what[n];
    order[order_n++][n] = 0;
}

static void boot_in_ram(void)
{
    for (int c = 0; c < DMA_STOP_CHANNELS; c++)
        at_jump[c] = REG32(DMA_STOP_CHCTRL(c));
    jumped++;
    note("jump");
    longjmp(back, 1);
}
#undef RAM_BOOT
#define RAM_BOOT ((uintptr_t)boot_in_ram)

#include "../rtos/watchdog.c"

/* what recover_main calls, recorded */
void radio_tx_force_off(int why) { (void)why; note("tx off"); }
void irq_attach(unsigned id, void (*fn)(void), unsigned prio, enum irq_trigger trigger) { (void)id; (void)fn; (void)prio; (void)trigger; }
void irq_stop(void) { note("irq stop"); }
void transfer_cancel(void) { note("transfer"); }
void say(const char *fmt, ...) { (void)fmt; note("say"); }
void remote_no_wait(void) { note("no wait"); }
static int card_ok;
static int kernel_asserts;
void start_boot(const char *why)
{
    (void)why;
    note("start_boot");
    if (ulPortInterruptNesting && !kernel_asserts++)    /* the card's locks: port.c vPortEnterCritical */
        rtos_recover("assert failed: port.c line 434");
    if (card_ok)
        boot_in_ram();
}
void usb_stop(void) { note("usb stop"); }
void mmu_off(void) { note("mmu off"); }
int tx_guard_watch(void) { return 0; }
void radio_tx_swr_fast(void) {}
void __attribute__((noreturn)) rtos_recover(const char *why) { recover_main(why); }
void wdt_kick(void) {}
void wdt_start(void) {}
void wdt_stop(void) { note("wdt stop"); }

static int index_of(const char *what)
{
    for (int i = 0; i < order_n; i++)
        if (same(order[i], what))
            return i;
    return -1;
}

int main(void)
{
    /* the card failed: BOOT.BIN as it is in RAM */
    for (int c = 0; c < DMA_STOP_CHANNELS; c++)
        REG32(DMA_STOP_CHCTRL(c)) = 0x1;    /* SETEN: running */
    card_ok = 0;
    ulPortInterruptNesting = 1;             /* found by the watchdog's interrupt */
    if (!setjmp(back))
        recover_main("hung: a test");
    CHECK_EQ(jumped, 1);
    for (int c = 0; c < DMA_STOP_CHANNELS; c++)
        CHECK_EQ(at_jump[c], DMA_STOP_CLREN | DMA_STOP_SWRST);   /* stopped and reset before the jump */
    CHECK_EQ(index_of("tx off"), 0);                /* first of all */
    CHECK(index_of("wdt stop") > 0);
    CHECK(index_of("irq stop") > 0 && index_of("irq stop") < index_of("start_boot"));
    /* the tick is stopped: say() may not wait for a network client from here on */
    CHECK(index_of("no wait") > 0 && index_of("no wait") < index_of("say"));
    CHECK(index_of("mmu off") > index_of("start_boot") && index_of("mmu off") < index_of("jump"));
    CHECK_STR(why_buf, "hung: a test");
    CHECK_EQ(REMOTE_STAY, REMOTE_STAY_MAGIC);
    CHECK_EQ(kernel_asserts, 0);

    /* something else fails on the way back: the first reason is the one shown */
    if (!setjmp(back))
        recover_main("data abort at 00000000");
    CHECK_STR(why_buf, "hung: a test");

    /* the channel addresses: 0..7 and 8..15, 0x40 apart */
    CHECK_EQ(DMA_STOP_CHCTRL(0), 0xE8200028u);
    CHECK_EQ(DMA_STOP_CHCTRL(7), 0xE8200028u + 7 * 0x40);
    CHECK_EQ(DMA_STOP_CHCTRL(8), 0xE8200428u);
    CHECK_EQ(DMA_STOP_CHCTRL(15), 0xE8200428u + 7 * 0x40);
    return check_done("test_recover");
}
