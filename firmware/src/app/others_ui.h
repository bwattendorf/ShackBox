/* The OTHERS page (others_ui.c), SET > Others: stock's Information, from
 * the running program, and its other items, not here yet.
 *
 *                            OTHERS
 *   ShackBox      update 4 (the release's number; "test build" without one)
 *   Radio FW      not read yet
 *   DSP           30601120 / 30601120, from the flash
 *   FPGA          30601120
 *   GPS           3D fix, 9 satellites used
 *   SD card       SDHC, FAT32; started 12 times
 *   Uptime        1:02:03
 *   Memory        81234 bytes of heap free, 11 tasks
 *   [Touch Cal.] [ Clone ] [ Reset ]                     [ return ]
 *    (not yet)
 *
 * The values as the console's "info" and "dsp" give them; the lines'
 * text is others.c's. Touch Screen Calibration is the radio's own (its
 * EEPROM, drivers/touch.c), so not here, still greyed. Clone copies this
 * radio's settings to the card (settings_copy_save, like SET > SD Card >
 * Save copy) so another radio can Load copy them. Reset puts every
 * setting back to its fresh-install default (settings_reset), asked twice;
 * it never turns Transmit on, and leaves the memories, logs and card
 * files alone. */
#ifndef OTHERS_UI_H
#define OTHERS_UI_H

#include "lvgl.h"

extern const char app_name[];           /* main.c: the program's name and version */

/* the page's contents in @root (under its title bar, @top high); @exit is
 * called by the return key */
void others_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void others_ui_update(void);            /* often, while it is open */
void others_ui_closed(void);            /* @root deleted */

#endif
