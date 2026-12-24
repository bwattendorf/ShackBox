/* The staging area (board.h RAM_STAGE..RAM_TRAMP, 1.5 MB) shared out while
 * APP.BIN runs: the one place that says who has which part of it. APP.BIN's
 * RAM was full (2026-12-24: 34,848 bytes free against RAM_MARGIN's 32,768),
 * and Bruce OK'd the memory map change ("Yes the memory should change").
 *
 *   0x20840000 - 0x208FFFFF   USB's window (768 KB, kept for it; not cached:
 *                             it shares the frame buffer's megabyte, lib/mmu.c).
 *                             The console's put holds a file here, a bigger one
 *                             goes to the card in pieces this big (transfer.c);
 *                             get's parts go out from here; restart.c reads
 *                             BOOT.BIN here before the copy loop (RAM_TRAMP)
 *                             starts it. Nothing of APP.BIN's own is put here.
 *   0x20900000 - 0x209BFFFF   APP.BIN's .stagemem (768 KB, cached; rtos/app.ld
 *                             STAGEMEM): FT8's ring of the 16 kHz feed (ft8_rx.c,
 *                             512 KB, WSPR's too) and RECORD's ring (rec.c,
 *                             256 KB): all of it, so the link stops if they
 *                             grow. CPU-only buffers (no DMA reads or writes
 *                             them), mapped as APP.BIN's own RAM is (write-back
 *                             cached). rtos/start.S clears it as it clears .bss,
 *                             before main(), so they start all zero as before.
 *
 * Who else uses these addresses, and when:
 *   - BOOT.BIN: the whole staging area for files as they arrive, and a
 *     program's header (boot/main.c), but only while APP.BIN is not running;
 *     APP.BIN, started again, clears .stagemem at its start.
 *   - an app (apps/kit/app_kit.c, docs/APPS.md): it runs in APP.BIN's place
 *     (BOOT.BIN starts it, and APP.BIN again after it, from the card) and
 *     lends STAGE_MEM_START..STAGE_MEM_END to its own heap. An app that links
 *     a file with .stagemem buffers has them in its own .bss
 *     (apps/kit/app.ld), off that part.
 *   - the console's "load" (transfer.c ram_free): refused over .stagemem.
 *   - the hook's frame buffer (hook/link.ld, 0x20900000) and the stock
 *     loader's stack (0x2084B000): before BOOT.BIN, never with APP.BIN.
 *
 * tools/stage_mem.py checks each build against this header: APP.elf's
 * .stagemem inside STAGE_MEM, nothing else of APP.BIN's in the staging area,
 * its put/restart room (__stage_room) USB's window and no more, BOOT.BIN's
 * file no bigger than that room, nothing of an app's own in the part it
 * lends. It reads the numbers below as they are written: keep them plain. */
#ifndef STAGE_MEM_H
#define STAGE_MEM_H

#include <stdint.h>
#include "board.h"

#define STAGE_USB_START  0x20840000u    /* board.h RAM_STAGE */
#define STAGE_USB_END    0x20900000u    /* the frame buffer's uncached megabyte ends (lib/mmu.c) */
#define STAGE_MEM_START  0x20900000u
#define STAGE_MEM_END    0x209C0000u    /* board.h RAM_TRAMP: the copy loop, the hand-over, the log */

#define STAGE_USB_SIZE   (STAGE_USB_END - STAGE_USB_START)
#define STAGE_MEM_SIZE   (STAGE_MEM_END - STAGE_MEM_START)
/* the most a BOOT.BIN file may be: restart.c reads it into USB's window */
#define BOOT_FILE_MAX    STAGE_USB_SIZE

/* USB's budget in APP.BIN's 6 MB (Bruce, 2026-12-24: "Should we reserve
 * space for usb comms"): kept for USB audio's rings and CI-V over USB
 * when they grow; nothing uses it yet. tools/stage_mem.py prints the RAM
 * free with and without it; once those features land the build should
 * want RAM_MARGIN plus this free (src/Makefile). USB itself needs no
 * uncached RAM: drivers/usb.c moves every packet by the CPU through the
 * controller's CFIFO (no DMA), its console and CI-V queues in .bss. */
#define APP_USB_RESERVE  65536u

/* an APP.BIN buffer in .stagemem: zero at the start (start.S), as in .bss */
#define STAGE_MEM __attribute__((section(".stagemem")))

/* The room put has in the staging area in the program running: its link
 * script's __stage_room (APP.BIN's rtos/app.ld: USB's window; BOOT.BIN's
 * and an app's: all of it, STAGE_MAX, as before). A link script without
 * it does not link. restart.c reads BOOT.BIN into USB's window only, in
 * every program (remote/card.c load_boot: BOOT_FILE_MAX). */
#ifndef STAGE_ROOM
extern char __stage_room[];
#define STAGE_ROOM ((uint32_t)__stage_room)
#endif
/* APP.BIN's .stagemem (rtos/app.ld; 0 and 0 in BOOT.BIN and an app) */
#ifndef STAGE_MEM_LO
extern char __stagemem_start[], __stagemem_end[];
#define STAGE_MEM_LO ((uint32_t)__stagemem_start)
#define STAGE_MEM_HI ((uint32_t)__stagemem_end)
#endif

_Static_assert(STAGE_USB_START == RAM_STAGE, "USB's window starts the staging area");
_Static_assert(STAGE_MEM_END == RAM_TRAMP, "the staging area ends at the copy loop");
_Static_assert(STAGE_USB_START >= RAM_FB + LCD_W * LCD_H * 2, "USB's window after the frame buffer");
_Static_assert(STAGE_USB_END == (RAM_FB & ~0xFFFFFu) + 0x100000u,
               "USB's window ends with the frame buffer's uncached megabyte (lib/mmu.c)");
_Static_assert(STAGE_USB_END <= STAGE_MEM_START, "APP.BIN's buffers off USB's window");
_Static_assert(STAGE_MEM_START < STAGE_MEM_END, "STAGE_MEM");
_Static_assert(STAGE_USB_SIZE + STAGE_MEM_SIZE <= STAGE_MAX, "the parts within the staging area");

#endif
