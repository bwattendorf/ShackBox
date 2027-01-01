/* MENU > RADIO > PRESETS (preset_ui.c): the one-tap presets
 * (docs/PRESETS.md). The list is shackbox-modes' (shackbox_presets.h),
 * read from \SHACKBOX\CONFIG\PRESETS.TXT when the page opens, or its
 * shipped defaults when there is no such file (or no card); the lines it
 * refused are shown with their numbers. A touch on a preset (or MULTI and
 * TUNE) tunes the radio to its frequency, mode and filter (preset.h) and
 * opens its page; a preset outside the receiver's range is refused and
 * nothing is tuned. A preset never turns Transmit on and never keys: it
 * has no way to (preset.h, tools/test_tx_paths.py).
 *
 * The page also edits the list: NEW and EDIT open an editor (name,
 * frequency, mode, filter, the page it opens, and the mode settings a
 * preset carries: FT8 offset, keyer WPM and pitch, APRS path, repeater
 * shift, CTCSS tone, DCS), SAVE commits it through the library's own
 * rules, DELETE drops the picked one, and + RPT adds the nearest
 * repeaters from the last RPT DIR search; each writes the whole file back
 * to the card (cfg_file_write). The editor only shapes a preset; it never
 * tunes, keys, or touches Transmit, the power cap, the PTT or RF POWER.
 *
 * The file's buffer (8 KB) is taken from the heap when the page opens and
 * given back once the file is read or written, or when the page closes.
 * The return key goes back to the list from the editor, and from the
 * list to where PRESETS was opened from; EXIT leaves the page from
 * either (to where it was opened from). */
#ifndef PRESET_UI_H
#define PRESET_UI_H

#include "lvgl.h"

#define PRESET_FILE_MAX (8 * 1024)      /* PRESETS.TXT read/written at most, with its NUL */
#define PRESET_NEAR_MAX 8               /* + RPT adds at most this many */

void preset_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void preset_ui_update(void);            /* often, while the page is open */
void preset_ui_closed(void);            /* the page's @root deleted: the buffer given back */
void preset_ui_dial(int steps);         /* MULTI: the preset picked, or a field stepped */

#endif
