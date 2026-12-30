/* A ShackBox app (apps/kit/app_kit.h, docs/APPS.md): everything in RAM from
 * APP_KIT_LOAD (0x20010400, its header 512 bytes below at board.h's
 * APP_MIN), the exception vectors first (rtos/start.S: the entry point,
 * VBAR wants them 32-byte aligned).
 *
 * The program as low as BOOT.BIN loads one, so that the RAM above it, up
 * to BOOT.BIN at 0x20700000, is one span the app may lend (__kit_free_start
 * to __kit_free_end, app_kit_spans): an app that needs megabytes (XARA)
 * gets the most there is in one piece. The MMU table (lib/mmu.c, 16 KB,
 * 16 KB aligned) right after .bss; __bss_end is its end, so start.S clears
 * it with .bss, and the console's "load" keeps off the program (and is
 * refused anyway while the app's spans are lent).
 * BOOTGAP: the end of BOOT.BIN's megabyte, as APP.BIN's rtos/app.ld: lent
 * only when BOOT.BIN in RAM ends below it (rtos/boot_gap.h). Not cleared.
 * STAGELOW: the staging area's first part, in the frame buffer's uncached
 * megabyte (lib/mmu.c; board.h STAGE): the FPGA's and the SHARC's images
 * as read from the card (app/dsp_files.c .lowram, 768 KB), read once at
 * start, where their speed does not matter, so the cached RAM is lent.
 * Not cleared. BOOT.BIN's own copy goes there on the way back (restart.c),
 * when they are no longer wanted; "put", "get" and "load" are refused
 * while an app has lent its spans (remote_stage_lent).
 * HIGH: APP.BIN's .highram (rtos/app.ld HIGH), unused by an app: lent
 * (__kit_high_start to __kit_high_end, app_kit_spans). */
ENTRY(_start)
MEMORY { RAM (rwx) : ORIGIN = 0x20010400, LENGTH = 0x20700000 - 0x20010400
         BOOTGAP (rw) : ORIGIN = 0x20750000, LENGTH = 0x20800000 - 0x20750000
         STAGELOW (rw) : ORIGIN = 0x20840000, LENGTH = 0x20900000 - 0x20840000
         HIGH (rw) : ORIGIN = 0x209D1000, LENGTH = 0x209E8000 - 0x209D1000 }
SECTIONS {
    __image_start = ORIGIN(RAM);
    .text : { KEEP(*(.vectors)) *(.text*) *(.rodata*) . = ALIGN(4); } > RAM
    .data : { *(.data*) . = ALIGN(4); } > RAM
    .bss (NOLOAD) : {
        __bss_start = .;
        /* APP.BIN's .stagemem buffers (include/stage_mem.h), if the app
           links one of their files: its own .bss here, cleared, not in
           the staging area's part it lends */
        *(EXCLUDE_FILE(*mmu.o) .bss*) *(COMMON) *(.stagemem*) *mmu.o(.bss)
        . = ALIGN(4);
        __bss_used = .;
    } > RAM
    .mmu_table (NOLOAD) : ALIGN(0x4000) { __mmu_table = .; *mmu.o(.bss.table) __bss_end = .; } > RAM
    /* the LCD's drawing lines: drawn into for every frame, so cached, here;
       not cleared (filled before they are read) */
    .lowram (NOLOAD) : ALIGN(8) { *lv_port.o(.lowram*) } > RAM
    __kit_free_start = ALIGN(., 4096);
    __kit_free_end = ORIGIN(RAM) + LENGTH(RAM);
    .stagelow (NOLOAD) : { *(.lowram*) } > STAGELOW
    .bootgap (NOLOAD) : { __bootgap_start = .; *(.bootgap*) __bootgap_end = .; } > BOOTGAP
    /* .highram is APP.BIN's place: nothing in an app may use it (the
       ASSERT below); the whole region is lent */
    .highram (NOLOAD) : { *(.highram*) } > HIGH
    __kit_high_start = ORIGIN(HIGH);
    __kit_high_end = ORIGIN(HIGH) + LENGTH(HIGH);
    /* rtos/start.S clears APP.BIN's .midbss (rtos/app.ld MID); an app has none */
    __midbss_start = 0;
    __midbss_end = 0;
    /* include/stage_mem.h: put may use all of the staging area, as before,
       until the app lends its cached part (from then put, get and load are
       refused: remote_stage_lent); restart.c reads BOOT.BIN only into USB's
       window (remote/card.c load_boot, BOOT_FILE_MAX), which is not lent;
       no .stagemem of its own (start.S clears none) */
    __stage_room = 0x209C0000 - 0x20840000;
    __stagemem_start = 0;
    __stagemem_end = 0;
    __kept_start = 0;                   /* transfer.c ram_free: load is refused while lent */
    __kept_end = 0;
    /* asked for by the unwinder, should anything still bring it in (app_kit_sdk.c) */
    PROVIDE(__exidx_start = 0);
    PROVIDE(__exidx_end = 0);
    /DISCARD/ : { *(.ARM.exidx*) *(.comment) }
}
ASSERT(__kit_free_end > __kit_free_start, "the app does not fit below BOOT.BIN")
ASSERT(SIZEOF(.bootgap) <= LENGTH(BOOTGAP), "BOOTGAP overflows")
ASSERT(SIZEOF(.highram) == 0, "an app has .highram buffers: that is APP.BIN's place, lent")
