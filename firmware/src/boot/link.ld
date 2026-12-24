/* BOOT.BIN: everything in RAM from 0x20700000, the entry
 * point first. objcopy -O binary gives the file to put on the card. */
ENTRY(_start)
MEMORY { RAM (rwx) : ORIGIN = 0x20700000, LENGTH = 1M }
SECTIONS {
    __image_start = ORIGIN(RAM);
    .text : { KEEP(*(.text.start)) *(.text*) *(.rodata*) . = ALIGN(4); } > RAM
    .data : { *(.data*) . = ALIGN(4); } > RAM
    .bss (NOLOAD) : { __bss_start = .; *(.bss*) *(COMMON) . = ALIGN(4); __bss_end = .; } > RAM
    /DISCARD/ : { *(.ARM.*) *(.comment) }
    /* include/stage_mem.h: the room put has in the staging area, all of
       it (board.h RAM_STAGE..RAM_TRAMP), as before; none of
       BOOT.BIN's buffers are there (APP.BIN's .stagemem, rtos/app.ld) */
    __stage_room = 0x209C0000 - 0x20840000;
    __stagemem_start = 0;
    __stagemem_end = 0;
    /* nothing kept past the staging area while it runs (transfer.c ram_free) */
    __kept_start = 0;
    __kept_end = 0;
}
