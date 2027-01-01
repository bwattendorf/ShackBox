/* The MEMORY page (memory_ui.c), MENU > RADIO > MEMORY: the memory channels
 * (memory.h), six at a time.
 *
 *                            MEMORY
 *   001  146.520.00  FM   Calling                  [  up   ]
 *   002  162.550.00  FM   NOAA                     [ down  ]
 *   003  -                                         [ WRITE ]
 *   ...                                            [ CLEAR ]
 *                                                  [ CHIRP ]
 *                                                  [return ]
 *
 * A touch on a channel picks it; a second touch, or MULTI pushed, tunes
 * the radio to it and closes the menu. The MAIN dial moves along them.
 * WRITE puts the frequency and mode the radio is on into the channel
 * picked (its name stays); CLEAR empties it, on a second press within a
 * few seconds. The names come from MEMORY.CSV, written on a computer.
 * For 10 s after WRITE a SAVE TO REPEATERS key puts the same repeater into
 * REPEATER.CSV (rptlist.h, docs/RPTDIR.md): a file, nothing is tuned.
 * CHIRP opens a panel over the page for CHIRP.CSV (chirp_file.h,
 * docs/CHIRP.md): IMPORT reads it and shows how many rows would replace
 * which channels (and what was skipped or not kept) before anything
 * changes; EXPORT writes all the channels, asking before it replaces a
 * file that is there. */
#ifndef MEMORY_UI_H
#define MEMORY_UI_H

#include "lvgl.h"

/* the page in @root (under its title bar, @top high); @exit for its return
 * key, @done when a channel was tuned to (the menu closes) */
void memory_ui_build(lv_obj_t *root, int top, void (*exit)(void), void (*done)(void));
void memory_ui_update(void);            /* often, while it is open */
void memory_ui_closed(void);            /* @root deleted */
void memory_ui_dial(int steps);         /* the MAIN dial: along the channels */
void memory_ui_push(void);              /* MULTI pushed: to the channel picked */

#endif
