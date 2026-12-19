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
 * the FreeRTOS heap (rtos/heap.c, boot_gap.h). Not cleared by start.S:
 * heap.c clears it once it knows BOOT.BIN in RAM ends below it, and
 * tools/boot_gap.py fails the build if the BOOT.BIN built with this one
 * does not. Same cached mapping as RAM (lib/mmu.c). */
MEMORY { RAM (rwx) : ORIGIN = 0x20100000, LENGTH = 6M
         LOW (rw)  : ORIGIN = 0x20010200, LENGTH = 0x20100000 - 0x20010200
         BOOTGAP (rw) : ORIGIN = 0x20750000, LENGTH = 0x20800000 - 0x20750000 }
SECTIONS {
    __image_start = ORIGIN(RAM);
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
}
