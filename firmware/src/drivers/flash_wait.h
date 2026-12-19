/* The DSP/FPGA image flash (IC553) at the DSP's start: read its ID again,
 * bounded, until it answers (Fix 2026-12-19, int16.2 on the radio: after a
 * COLD start "Flash ID 00 00 00" and the DSP never started; after a warm
 * restart 9d 60 15 at once).
 *
 * The cause was the order, not the flash: the flash, the FPGA and the
 * SHARC run from the rails PWRS (P7_15) switches (docs/ic705/IO_MAP.md),
 * which power_off() drops. The stock firmware raises PWRS first thing
 * after a power-on (docs/ic705/BOARD.md); ours raised it only in lcd_on(),
 * which since the start screen's wait (splash.h, commit 63769dd) comes
 * after the dsp task has read the flash. A warm restart found PWRS still
 * high from the run before (BOOT.BIN's screen_on() raises it too). The
 * rails are now on from APP.BIN's main() (power_rails_on(), power.h) and
 * dsp_start() makes sure of them; this wait is the safety net on top, and
 * says how long it took (the log, the debugging screen, the console's "coldstart").
 *
 * The decisions alone, the same on the radio and in the tests
 * (src/tests/test_flash_wait.c); the reads and the clock are the caller's. */
#ifndef FLASH_WAIT_H
#define FLASH_WAIT_H

#include <stdint.h>

/* the rails' time before the first read: lcd_on()'s margin after PWRS */
#define FLASH_RAILS_SETTLE_MS 50
/* how long the ID is read again at most, and how often */
#define FLASH_WAIT_MAX_MS 1000
#define FLASH_WAIT_STEP_MS 10

/* what the caller gives: one ID read (0, or its error, with 3 bytes in
 * @id either way), the time in ms, a pause */
struct flash_wait_ops {
    void *ctx;
    int (*read_id)(void *ctx, uint8_t id[3]);
    uint32_t (*now_ms)(void *ctx);
    void (*pause_ms)(void *ctx, uint32_t ms);
};

/* what came of it */
struct flash_wait_result {
    uint8_t id[3];              /* the last read's */
    int error;                  /* the last read's error (0: it read) */
    uint32_t waited_ms;         /* from the first read to the last */
    uint32_t reads;
};

/* 1 if @id is a flash's answer: not all 00 (no supply: the line low) and
 * not all FF (nothing driving it) */
int flash_id_answers(const uint8_t id[3]);

/* the ms still to wait for the rails, on for @on_ms so far */
uint32_t flash_settle_left(uint32_t on_ms);

/* the ID read until it answers or @max_ms have gone by since the first
 * read, a read every FLASH_WAIT_STEP_MS; 1 if it answered */
int flash_wait_id(const struct flash_wait_ops *ops, uint32_t max_ms, struct flash_wait_result *r);

/* the last start's result (dsp_start), for "coldstart" (app/ui_cmd.c) and the log */
extern struct flash_wait_result flash_wait_last;
extern uint32_t flash_wait_rails_ms;   /* how long the rails had been on at the first read */
extern int flash_wait_rails_raised;    /* 1 if dsp_start found them off and raised them */

#endif
