/* The SCAN page (scan_ui.c), MENU > RADIO > SCAN, and the scan itself (scan.h)
 * while it runs.
 *
 *                             SCAN
 *   [ PROGRAM SCAN   144.000 - 148.000 MHz, 20 kHz FM ]
 *   [ MEMORY SCAN    3 channels                       ]
 *   RESUME  [ ON ]   on after a signal ends; OFF: ends on it
 *                                                    [return]
 *
 * PROGRAM scans the band the radio is on (the band key's range) in its
 * mode and tuning step; on GENE, outside the bands, the scope's window.
 * MEMORY goes along the memory channels that hold one, each in its mode.
 * Either starts at once and closes the menu; a chip in the status bar
 * says it is scanning ("SCAN" amber, "HOLD" on a signal). A touch on the
 * chip, any key but the AF knob's push, or the MAIN dial stops it, where it is. The squelch
 * decides: turn SQL up until the noise is quiet first. In the digital voice
 * modes the mode's decoder decides, whatever SQL is (dv_look.h). */
#ifndef SCAN_UI_H
#define SCAN_UI_H

#include "lvgl.h"

void scan_ui_build(lv_obj_t *root, int top, void (*exit)(void), void (*done)(void));
void scan_ui_update(void);              /* often, while the page is open */
void scan_ui_closed(void);              /* the page's @root deleted */

/* the scan itself, from radio_ui.c (the gui task) */
void scan_ui_poll(void);                /* often: drives the scan and its chip */
void scan_ui_turn(void);                /* every loop of the gui task: a scan goes as fast as the readings come
                                           (scan_look.h), its tune's frequency sent at once */
int scan_ui_running(void);
int scan_ui_hopping(void);              /* ... and going from channel to channel, on no signal */
struct scan_look;
struct scan_sql;
struct radio_look;
struct dv_look;
void scan_ui_sql(struct scan_sql *q, const struct radio_look *r);        /* what the squelch goes by, for that reading */
void scan_ui_look(struct scan_look *l, uint32_t now_ms);        /* the radio's last reading, to a scan's eye */
/* something on the channel the radio is on: the squelch, or in a digital
 * voice mode its decoder (dv_look.h). @l the scan's own, zeroed as it
 * starts; once a poll. @looking: the scan is not receiving, so that the
 * decoder may be started again on a channel it has just come to */
int scan_ui_open(struct dv_look *l, uint32_t now_ms, int looking);
extern volatile int scan_ui_eager;      /* the console's "scan time" measures: its tunes' frequencies at once too */
void scan_ui_stop(void);

#endif
