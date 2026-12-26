/* SET > Function > FPGA: which FPGA design the radio starts on
 * (fpga_choice.c). The decisions only, no hardware and no LVGL, so the
 * host test (tests/test_fpga_choice.c) can walk every case; app/main.c
 * does what they say at start, menu_ui.c shows them.
 *
 *   Stock           Icom's FPGA, FPGA.BIN on the card or the image
 *                   flash's: the default, and what every older
 *                   SETTINGS.BIN reads as
 *   Open705         FPGATEST.BIN as the release ships it (va3bpf's open
 *                   design with ShackBox's fixes), measured on the bench,
 *                   and known by its SHA-256 alone (drivers/tx_guard.h
 *                   TXG_RELEASE_FPGA_SHA256): transmits like stock's,
 *                   nothing asked (Bruce, 2026-12-26)
 *   Open705 (test)  any other \IC-705\FPGATEST.BIN, not checked for
 *                   harmonics and spurs: while the radio runs on it,
 *                   transmit is refused until the operator confirms on
 *                   the radio (drivers/tx_guard.h TXG_TEST_FPGA)
 *
 * Open705's is the default (settings.h FPGA_CHOICE_DEFAULT); a Stock
 * saved in the settings stays Stock.
 * The choice is kept in the settings (fpga_choice) and used at the next
 * start: the FPGA is configured once, before the radio runs. Stock's runs
 * whenever ours cannot: FPGATEST.BIN missing, unreadable or not starting. */
#ifndef FPGA_CHOICE_H
#define FPGA_CHOICE_H

#include <stdint.h>

enum { FPGA_STOCK, FPGA_OURS };         /* a choice, or what runs */
#define FPGA_CHOICE_OURS 1              /* settings fpga_choice's byte for FPGA_OURS */

/* the settings' byte: FPGA_OURS for FPGA_CHOICE_OURS only, else FPGA_STOCK
 * (0 in every older file; any other value is not ours to guess at) */
int fpga_choice_decode(uint8_t saved);
/* FPGA_STOCK, FPGA_OURS as the settings' byte */
uint8_t fpga_choice_encode(int choice);
/* 1: the @size bytes at @data are the release's design (size, then SHA-256;
 * about 20 ms). No data, another size or another hash: 0 */
int fpga_choice_is_release(const void *data, uint32_t size);
/* At start, once the radio has started on that same image, tx_guard told
 * tx_guard_test_fpga(1) before: hashed again, as the console's "fpga try"
 * can write over the buffer meanwhile. @before: fpga_choice_is_release's
 * answer before the start. 1: tx_guard has it as the release's; 0: refused
 * and asked, as any test FPGA. */
int fpga_choice_started_release(const void *data, uint32_t size, int before);
/* "Stock", "Open705 (test)", "Open705" for the release's design (@release);
 * anything else "Stock" */
const char *fpga_choice_name(int which, int release);

/* -- at start (app/main.c): @choice decoded, @file FPGATEST.BIN on the
 * card (app/dsp_files.h dsp_files_ours_present) */
/* 1: read FPGATEST.BIN and start the radio on it first */
int fpga_choice_try(int choice, int file);
/* What runs (FPGA_STOCK or FPGA_OURS) once the start is over: @ours_ok 1
 * when FPGATEST.BIN was read and the radio started on it (only looked at
 * when fpga_choice_try said to try), @release the design's (above).
 * *@note: what to tell the operator on the screen, 0 for nothing. */
int fpga_choice_start(int choice, int file, int ours_ok, int release, const char **note);

/* -- SET > Function > FPGA (menu_ui.c) */
/* the row touched: the other choice, set in the settings' byte @saved
 * points at, and nothing else; returns it */
int fpga_choice_toggle(uint8_t *saved);
/* what to say once the row has set @chosen, with @running on now and
 * @file FPGATEST.BIN seen on the card at this start, @release 1 if that is
 * the release's. *@restart 1: the
 * text asks whether to restart now (the choice takes effect then). */
const char *fpga_choice_prompt(int chosen, int running, int file, int release, int *restart);
/* SET > Function > FPGA Running's value: @running, and whether a restart
 * would change it (@chosen, the setting now, differs; ours only with
 * @file, FPGATEST.BIN seen on the card at this start). @release: the one
 * running is the release's */
const char *fpga_choice_running_text(int running, int chosen, int file, int release);

#endif
