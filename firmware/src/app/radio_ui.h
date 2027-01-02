/* The radio's screens and what the controls do (radio_ui.c): the bridge
 * between the radio (drivers/radio.c) and the widgets (src/ui). In the gui
 * task, like every LVGL call. */
#ifndef RADIO_UI_H
#define RADIO_UI_H

#include <stdint.h>
#include "input.h"

#define RADIO_UI_START_HZ 102100000     /* with no station saved */

/* the station to start on: the one saved (SETTINGS.BIN) if the radio
 * covers it, else RADIO_UI_START_HZ; shown until the receiver is up. Any
 * task. */
uint32_t radio_ui_start_hz(void);
int radio_ui_start_mode(void);          /* ... and its mode (RADIO_*) */
/* the band key (ui/band_popup.h) whose range @hz is in; GENE outside them */
int radio_ui_band_key(uint32_t hz);
/* the band's name: the key's, or "630M": received like any frequency (the
 * GENE key's), no key of its own on the stock grid, and never transmitted
 * on (tx_guard.c: in no plan) */
#define RADIO_UI_630M_LO 472000u
#define RADIO_UI_630M_HI 479000u
/* 60 m, as the world has it (each country a part): under GENE's key, the
 * stock screen's sixteen being taken, but named and in USB, its convention */
#define RADIO_UI_60M_LO 5250000u
#define RADIO_UI_60M_HI 5450000u
const char *radio_ui_band_label(uint32_t hz);
/* the band key called @name on the band/mode chip ("20M", "70CM", "GENE";
 * any case): its index, -1 none (any task; app/band_cmd.h) */
int radio_ui_band_named(const char *name);
/* band key @k as a touch on it in the BAND popup: where that band was
 * left (SETTINGS.BIN), else its default; receive tuning only (any task) */
void radio_ui_band_go(int k);
/* the range of the band key @hz is in, into @lo, @hi: 1; 0 for GENE (none) */
int radio_ui_band_edges(uint32_t hz, uint32_t *lo, uint32_t *hi);
/* @mode's tuning step (TS) as @num / @den Hz (8.33 kHz: 25000 / 3), as if
 * TS were on */
void radio_ui_ts(int mode, uint32_t *num, uint32_t *den);
/* The receive filter as the FILTER popup and the chip have it, a line
 * for the console's "filter" (and the simulator's UI test):
 *   USB FIL3: 3.0k 2.4k 4.5k* | SOFT | PBT +150 | kept 0 0 7 +3
 * the mode, its filter, FIL1..3's widths (* a preset), the shape (-
 * where the mode has one only), the PBT shift, Hz, and what the settings
 * keep (fil_preset, pbt in steps). Into @out, @size bytes. */
void radio_ui_filter_text(char *out, int size);
struct settings;
/* what the radio is on, into @s: as the station to start on, and as the
 * band key's place to go back to. Any task. */
void radio_ui_vfo_load(const struct settings *s);      /* VFO B as saved (vfo_ab.h), once at the start */
void radio_ui_remember(struct settings *s);
/* the CW keyer's settings (radio_key, drivers/radio.h) into the saved
 * settings, all of them (keyer_saved) */
void radio_ui_keyer_save(void);
/* RF POWER and MONITOR as MULTI's popup, over the FT8 page (its PWR key):
 * MULTI and a touch set them, as on the main screen */
void radio_ui_power_popup(void);

void radio_ui_create(void);             /* the main screen, built-in layout, not shown */
/* "ui warn" (ui_cmd.c): the PA protection's bubble for five seconds with
 * made-up figures, to see it without transmitting */
extern volatile int radio_ui_warn_test;
/* Builds the main screen from a layout file's @text (0: the built-in one)
 * and puts it in place of the old one; @result says what came of it.
 * 0 if done; on a mistake the old screen stays, and the screen says why. */
int radio_ui_layout(const char *text, char *result, int size);
void radio_ui_show(void);               /* load it */
int radio_ui_shown(void);
/* An input event: tuning, volume, MULTI, the soft keys' popups.
 * Returns 1 if it was used. */
int radio_ui_input(const struct input_event *e);
void radio_ui_update(void);             /* every 100 ms: the radio's state onto the screen */
void radio_ui_demo(int on);             /* made-up scope lines and spots, for screenshots */
/* a few seconds of @text (copied) at the bottom of the screen, over
 * whatever is shown */
void radio_ui_toast(const char *text);

#endif
