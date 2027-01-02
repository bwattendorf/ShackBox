/* Leaving: USB off politely, and starting BOOT.BIN again from the card.
 *
 * A new BOOT.BIN cannot be loaded over a program running where it goes, so
 * it goes to the staging area first, and a copy loop (tramp.S) run from
 * RAM_TRAMP copies it into place and jumps to it. Nothing is reset: a reset
 * would start the stock firmware, as the hook starts the card only after a
 * press of POWER. The word REMOTE_STAY tells the new BOOT.BIN to stay in
 * remote mode (start_boot), or to start APP.BIN at once (start_boot_run:
 * "restart", which works over the network as well), or to start an app
 * (start_boot_app, REMOTE_WHY its file name) or APP.BIN after one
 * (start_boot_home) with no screen of its own (docs/APPS.md). */
#include "board.h"
#include "dma_stop.h"
#include "mmu.h"
#include "ontime.h"
#include "radio.h"
#include "remote.h"
#include "tx_leave.h"
#include "usb.h"
#include "wdt.h"
#include "sd_paths.h"
#include "stage_mem.h"

#define LINGER (100 * TICKS_PER_MS)
#define TRAMP  ((uint32_t *)RAM_TRAMP)

extern const uint32_t tramp_start[], tramp_end[];

/* Windows drops what a program has not read yet when the device goes: the
 * last words sent, then a moment for the host to read them */
static void last_words(void)
{
    usb_flush(100);
    for (uint32_t t = ticks(); ticks() - t < LINGER;)
        usb_poll();
}

void remote_leave_usb(void)
{
    last_words();
    usb_stop();
}

void remote_pass_usb(void)
{
    last_words();
    usb_pass_on();
}

/* rtos/ontime_pass.c; BOOT.BIN, which has none, never starts an app or the
 * way back from here */
void ontime_pass_on(int to) __attribute__((weak));

static void boot_again(const char *why, uint32_t magic)
{
    int n = 0;

    /* the next program starts receiving: the transmitter off, and no key-up
     * from here on, while the tasks still run (the load, USB's last words) */
    tx_leave();
    /* into USB's window only, in every program (card.c load_boot,
     * stage_mem.h BOOT_FILE_MAX): APP.BIN's buffers are after it, and an
     * app has lent the rest to its heap */
    const struct header *h = load_boot(STAGE);
    void (*tramp)(const void *, void *, uint32_t, uint32_t) = (void *)TRAMP;

    if (!h) {
        tx_leave_over();                /* this program goes on */
        return;
    }
    say("starting BOOT.BIN, %lu bytes at %08lx\n", h->size, h->load);
    /* to an app and back the PC keeps its port. "restart", "boot" and a
     * program that stopped let it go, as ever: tools/ic705_update.py waits
     * for that, and after a fault USB starts afresh */
    if (magic == REMOTE_APP_MAGIC || magic == REMOTE_HOME_MAGIC)
        remote_pass_usb();
    else
        remote_leave_usb();
    wdt_stop();                         /* BOOT.BIN does not kick the chip's watchdog */
    __asm__ volatile("cpsid if");       /* whatever ran, it stops here */
    radio_tx_force_off(0);              /* once more, now that nothing can run after it */
    /* every DMA channel too: one may still be writing into RAM that the
     * next program is loaded over (the band scope, drivers/scope_rx.c) */
    dma_stop_all();
    /* the PC's time goes along to an app and back; last, with the caches still
     * to be written out (mmu_off) */
    if (ontime_pass_on && (magic == REMOTE_APP_MAGIC || magic == REMOTE_HOME_MAGIC))
        ontime_pass_on(magic == REMOTE_APP_MAGIC ? ONTIME_TO_APP : ONTIME_TO_SHACKBOX);
    mmu_off();                          /* the staged image in RAM, caches off */
    for (const uint32_t *p = tramp_start; p < tramp_end; p++)
        TRAMP[p - tramp_start] = *p;
    if (why)
        for (; n < REMOTE_WHY_SIZE - 1 && why[n]; n++)
            REMOTE_WHY[n] = why[n];
    REMOTE_WHY[n] = 0;
    REMOTE_STAY = magic;
    __asm__ volatile("dsb\n\tisb");
    tramp(STAGE + 512, (void *)h->load, (h->size + 3) / 4, h->entry);
}

void start_boot(const char *why)
{
    boot_again(why, REMOTE_STAY_MAGIC);
}

void start_boot_run(void)
{
    boot_again(0, REMOTE_RUN_MAGIC);
}

void start_boot_app(const char *file)
{
    boot_again(file, REMOTE_APP_MAGIC);
}

void start_boot_home(void)
{
    boot_again(0, REMOTE_HOME_MAGIC);
}
