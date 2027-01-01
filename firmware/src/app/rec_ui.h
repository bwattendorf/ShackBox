/* The RECORD page (rec_ui.c), MENU > RADIO > RECORD: the receive audio recorded
 * to the card (rec.h), and the recordings.
 *
 *                            RECORD
 *   RECORDING  REC00012.WAV                            [  REC   ]
 *   1:23         Size 2.6 MB                           [ DELETE ]
 *                Free 12.3 GB, 108:00:00 at 16 kHz     [   ▲    ]
 *   what came of the last job / Playback: not yet      [   ▼    ]
 *   REC00012.WAV   1:23    2.6 MB                      [ return ]
 *   REC00011.WAV   0:42    1.3 MB
 *
 * REC starts a recording (once the card's free space is counted), STOP
 * ends it and names the file. It goes on with the page closed, until
 * STOP, a full card, 2 GB or switching off. A touch on a row, ▲ ▼ or the
 * MAIN dial picks a recording; DELETE then asks, and a second DELETE
 * within 3 s deletes it (RECORD's own files only, never the one being
 * recorded). Playback is not here: the DSP plays the ARM's sound only in
 * the digital voice modes (dsp/main.c play_out), so there is no way to the
 * speaker for it yet. */
#ifndef REC_UI_H
#define REC_UI_H

#include "lvgl.h"

void rec_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void rec_ui_update(void);               /* often, while the page is open */
void rec_ui_closed(void);               /* the page's @root deleted; a recording goes on */
void rec_ui_dial(int steps);            /* the MAIN dial: the recording picked */

#endif
