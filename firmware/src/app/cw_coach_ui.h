/* COACH on the CW page (cw_ui.c): a panel under the decoded text that says
 * what the other station sent, what comes next, and the words to send.
 *
 *   K1ABC  579  TOM  NEW YORK            14 WPM, you 20
 *   They gave you a report. SEND yours.
 *   2/3  K1ABC DE W1BAW R TNX UR 579 579 BK
 *   [ANSWER][CALL][599][AGN?][QRS][BACK][NEXT][SEND]
 *
 * The messages are the library's contact helper's (shackbox_cwassist.h):
 * CQ, report, 73; or answer, report, 73. Nothing goes out by itself: one
 * touch of SEND (AGN?, QRS) sends one message, the one on the panel,
 * through the KEYER page's way out (kmem_send, kmem.h), so Transmit OFF
 * refuses it. With a key or paddle: send it by hand, then NEXT. A call heard
 * is used only once CALL is touched. The reading and the advice:
 * cw_coach.h. The GUI task. */
#ifndef CW_COACH_UI_H
#define CW_COACH_UI_H

#include "lvgl.h"

/* the panel on @root at @x, @y, @w wide (CW_COACH_UI_TALL high), a contact begun */
#define CW_COACH_UI_TALL 94
void cw_coach_ui_open(lv_obj_t *root, int x, int y, int w);
void cw_coach_ui_close(void);           /* its objects deleted (or gone with the page: @root deleted) */
void cw_coach_ui_gone(void);
int cw_coach_ui_is_open(void);
void cw_coach_ui_new(void);             /* a new contact: what was heard forgotten (CLEAR) */
/* often: @text decoded, its change count, the sender's speed (0 not known)
 * and the tone over the noise, dB */
void cw_coach_ui_update(const char *text, uint32_t seq, int wpm, int snr_db);
/* the newest word's meaning ("KN: only the station called may answer"), "" none */
const char *cw_coach_ui_word(void);

#endif
