/* APP.BIN: everything in RAM from 0x20100000, the exception vectors first
 * (src/rtos/start.S): they are the entry point, and VBAR wants them 32-byte
 * aligned.
 *
 * The MMU translation table (lib/mmu.c, 16 KB, which TTBR0 wants 16 KB
 * aligned) has the top 16 KB of the 6 MB to itself: left among the rest of
 * .bss its alignment cost anything from 0 to 16 KB of padding, as the code
 * before it grew. __bss_end is its end, so start.S clears all of it (the
 * free RAM between too) and "load" (remote/transfer.c) keeps off it.
 * The room between __bss_used and __mmu_table is printed each build and
 * must stay RAM_MARGIN or more (Makefile, tools/ram_margin.py). */
ENTRY(_start)
/* LOW: the RAM under the program, unused while it runs (board.h: the boot
 * stages use it before; only the console's "load" writes there after). Not
 * cleared at start: for buffers filled before they are read (.lowram).
 * BOOTGAP: the end of BOOT.BIN's megabyte, past BOOT.BIN's code, data and
 * .bss (it ends near 0x20745000), unused while APP.BIN runs: the bulk of
 * the FreeRTOS heap (rtos/heap.c, boot_gap.h). From 0x20748000 (the online
 * update, 2026-12-24; 0x2074C000 from ramfree, 2026-12-23; 0x20750000
 * before): each time 16 KB more of it there and 16 KB less in .bss, the
 * heap's size the same, about 12 KB left for BOOT.BIN to grow. Not cleared by start.S:
 * heap.c clears it once it knows BOOT.BIN in RAM ends below it, and
 * tools/boot_gap.py fails the build if the BOOT.BIN built with this one
 * does not. Same cached mapping as RAM (lib/mmu.c).
 * HIGH: the RAM between the log and the stacks (board.h), unused by
 * anything else while the program runs, with 32 KB left free under the
 * stacks. Not cleared at start either (.highram): its users clear or fill
 * it before they read it. The library's ARDOP session (about 38 KB,
 * shackbox-modes ardop_if's static S, all zero at the start) is placed
 * here by its section's name, and app/ardop_mem.c clears it before the
 * library's first call; it is listed before .bss so .bss does not take it.
 * MID: the RAM between the handover block and the log (board.h), unused
 * before 2026-12-24: .midbss, cleared by start.S like .bss, holds the web
 * server's connections (wifi/web.c, 28.9 KB) and the online update's state
 * (app/upd_run.c, upd_ui.c), out of the program's RAM; listed before .bss
 * too.
 * STAGEMEM: the staging area's cached part, after USB's window
 * (include/stage_mem.h, which says who else uses it and when): .stagemem,
 * FT8's ring and RECORD's (STAGE_MEM), cleared by start.S like .bss; the
 * region's length stops the link if they outgrow it, and put and
 * restart.c (__stage_room) keep to the window before it. */
MEMORY { RAM (rwx) : ORIGIN = 0x20100000, LENGTH = 6M
         LOW (rw)  : ORIGIN = 0x20010200, LENGTH = 0x20100000 - 0x20010200
         BOOTGAP (rw) : ORIGIN = 0x20748000, LENGTH = 0x20800000 - 0x20748000
         MID (rw)  : ORIGIN = 0x209C0400, LENGTH = 0x209C8000 - 0x209C0400
         HIGH (rw) : ORIGIN = 0x209D1000, LENGTH = 0x209E8000 - 0x209D1000
         STAGEMEM (rw) : ORIGIN = 0x20900000, LENGTH = 0x209C0000 - 0x20900000 }
SECTIONS {
    __image_start = ORIGIN(RAM);
    .highram (NOLOAD) : {
        . = ALIGN(8);
        __ardop_lib_start = .;
        *(.bss.*8ardop_if1S)
        . = ALIGN(8);
        __ardop_lib_end = .;
        *(.highram*)
        . = ALIGN(4);
    } > HIGH
    .midbss (NOLOAD) : {
        . = ALIGN(8);
        __midbss_start = .;
        *wifi/web.o(.bss.conns)
        *app/upd_run.o(.bss .bss.*)
        *app/upd_ui.o(.bss .bss.*)
        . = ALIGN(4);
        __midbss_end = .;
    } > MID
    .stagemem (NOLOAD) : {
        . = ALIGN(8);
        __stagemem_start = .;
        *(.stagemem*)
        . = ALIGN(8);
        __stagemem_end = .;
    } > STAGEMEM
    .text : { KEEP(*(.vectors)) *(.text*) *(.rodata*) . = ALIGN(4); } > RAM
    .data : { *(.data*) . = ALIGN(4); } > RAM
    .bss (NOLOAD) : {
        __bss_start = .;
        *(EXCLUDE_FILE(*lib/mmu.o) .bss*) *(COMMON) *lib/mmu.o(.bss)
        . = ALIGN(4);
        __bss_used = .;
    } > RAM
    .mmu_table (ORIGIN(RAM) + LENGTH(RAM) - 0x4000) (NOLOAD) : { __mmu_table = .; *lib/mmu.o(.bss.table) __bss_end = .; } > RAM
    .lowram (NOLOAD) : { *(.lowram*) } > LOW
    .bootgap (NOLOAD) : { __bootgap_start = .; *(.bootgap*) __bootgap_end = .; } > BOOTGAP
    /DISCARD/ : { *(.ARM.exidx*) *(.comment) }
    /* include/stage_mem.h: put and restart.c keep to USB's window, the
       staging area's uncached first 768 KB (0x20840000..0x208FFFFF), up
       to .stagemem */
    __stage_room = ORIGIN(STAGEMEM) - 0x20840000;
    /* what "load" (remote/transfer.c ram_free) must not write while
       APP.BIN runs: the copy loop and REMOTE_STAY/WHY (board.h RAM_TRAMP),
       the hand-over, MID, the log, HIGH and the launch block after it
       (board.h RAM_LAUNCH, lib/launch.h), to its end */
    __kept_start = 0x209C0000;
    __kept_end = 0x209E9000;
}
ASSERT(__kept_start <= ORIGIN(MID) && __kept_start <= ORIGIN(HIGH) && __kept_end >= ORIGIN(MID) + LENGTH(MID) &&
       __kept_end == ORIGIN(HIGH) + LENGTH(HIGH) + 0x1000,
       "rtos/app.ld: __kept_start..__kept_end must hold MID, HIGH and the launch block")
/* the library linked with ARDOP: its session went to HIGH (its section
 * name not changed by a new shackbox-modes), not into .bss's margin */
ASSERT(!DEFINED(sbx_ardop_init) || __ardop_lib_end - __ardop_lib_start >= 0x4000,
       "shackbox-modes' ARDOP session (ardop_if S) not placed in .highram: see rtos/app.ld")
