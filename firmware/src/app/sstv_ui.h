/* The SSTV page (sstv_ui.c), a tile of MENU > DIGITAL. While it is
 * open the radio decodes Martin M1 / M2, Scottie S1 / S2 / DX, Robot 36 /
 * 72 and PD50..PD290 pictures from the receive audio (sstv_rx.h); on the
 * air only part of one Robot 36 picture (ISS) was received so far, and the
 * page says so. In a fade the state is NO SIGNAL and the lines go on; the
 * status line says when the signal is back, and when a picture was joined
 * late (sstv_pd.h). A
 * PD picture is scaled into the 320-wide picture (PD120: 320 x 248, "Line
 * n of 248"); a Robot picture is 320 x 240.
 *
 *   14.230.00 USB               SSTV
 *   +----------------------+  RECEIVING                  [  SAVE   ]
 *   |                      |  Martin M1                  [AUTO SAVE]
 *   |  the picture, 320 x  |  Line 123 of 256            [   ON    ]
 *   |  256 shown whole at  |  Audio -23 dB  [=====    ]  [  CLEAR  ]
 *   |  240 x 192 as its    |  SSTV0003.BMP               [  VIEW   ]
 *   |  lines come          |  what the card did          [  SEND   ]
 *   +----------------------+  Martin, Scottie, Robot...  [ return  ]
 *                             TX locked (bench check first)
 *   the squelch, the mode, or what is going on
 *
 * SAVE writes the picture to \IC-705\SSTV\SSTVnnnn.BMP (sstv_pic.h has
 * the format); AUTO SAVE does so at each picture's end; CLEAR blanks it
 * and the decoder looks anew. VIEW shows the saved pictures, the newest
 * first (an unsaved picture is dropped: VIEW twice); MULTI or a touch on
 * the picture steps to the next, VIEW (or EXIT) is back to receiving.
 * MULTI does nothing else: the decoder has no slant or tuning knob.
 * SEND (sstv_tx.h; locked until its bench check, the key says so): the
 * picture on the page, received or VIEWed from the card, sent as SSTV.
 * The first press picks: MULTI turns through the modes (Robot 36 to
 * Martin M1, the status line says which and how long), EXIT drops it;
 * the second sends one picture in USB at the dial (the tones at dial +
 * 1100..2300 Hz); a press while sending (or closing the page) stops it. */
#ifndef SSTV_UI_H
#define SSTV_UI_H

#include "lvgl.h"

void sstv_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void sstv_ui_update(void);              /* often, while the page is open */
void sstv_ui_closed(void);              /* the page's @root deleted: decoding stops */
void sstv_ui_dial(int steps);           /* MULTI turned: the next saved picture, when viewing */
int sstv_ui_back(void);                 /* EXIT: 1 if it left the saved pictures */

#endif
