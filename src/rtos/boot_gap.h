/* The heap's second part: the end of BOOT.BIN's megabyte (board.h).
 *
 * BOOT.BIN runs from 0x20700000 only before APP.BIN; once APP.BIN runs,
 * nothing there is used except one way back: when the card fails
 * recover_main() (watchdog.c) jumps to the BOOT.BIN still in RAM. That
 * needs BOOT.BIN's code and data untouched; it clears its own .bss and
 * takes its stack at the top of RAM. So the part of the megabyte past
 * BOOT.BIN's .bss (the .bootgap section, rtos/app.ld) can be heap, as
 * long as the BOOT.BIN in RAM really ends below it.
 *
 * Which this reads from BOOT.BIN itself, in RAM: its first three
 * instructions (boot/start.S) load the stack, __bss_start and __bss_end
 * from literals PC-relative, and __bss_end is where BOOT.BIN's footprint
 * ends. Anything else at 0x20700000, or a BOOT.BIN that ends past the gap,
 * and the gap is left alone: the heap is the part in .bss only
 * (rtos/heap.c, heap_size.h). tools/boot_gap.py checks at build time that
 * the BOOT.BIN built with APP.BIN reads back right and ends below it. */
#ifndef BOOT_GAP_H
#define BOOT_GAP_H

#include <stdint.h>

/* the end of BOOT.BIN's .bss read from its first three loads at @boot
 * (a copy of BOOT.BIN's first 4 KB at least), or 0 if they are not
 * BOOT.BIN's (boot/start.S) */
uint32_t boot_gap_boot_end(const uint32_t *boot);

/* whether the RAM from @gap_start to @gap_end (radio addresses) may be
 * heap with the BOOT.BIN at @boot in RAM: 1 yes; 0 no, with the reason in
 * @why. @boot_end: BOOT.BIN's end as read (0 if unknown) */
int boot_gap_usable(const uint32_t *boot, uint32_t gap_start, uint32_t gap_end,
                    uint32_t *boot_end, const char **why);

#endif
