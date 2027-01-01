/* MENU > FIELD > CONTEST (contest_ui.c): a contest log on the radio,
 * ARRL Field Day first. Logging only: nothing on this page keys, tunes or
 * sends anything (no CW or voice keyer: a later item, as is Field Day's
 * networked logging).
 *
 *                              CONTEST
 *   [ FIELD DAY   ] [ MY 1B CT  ] [ 5W batt x5 ]                [  LOG  ]
 *   20M  CW  14.025.00                        2026-06-27 18:05  [ MODE  ]
 *     42  QSOs     SCORE 410        10 min  36/h                [  DEL  ]
 *                  82 pts x5        60 min  42/h                [EXPORT ]
 *   UTC   CALL        BAND MODE EXCH          PTS               [  NEW  ]
 *   18:04 K1ABC       20M  CW   3A CT           2
 *   18:02 N0CALL      20M  CW   1D ENY       DUPE               [return ]
 *   K1ABC logged, 2 points
 *
 * The contest (touch it; Field Day, RST + SERIAL, RST + STATE, RST + ZONE,
 * GRID: contest.h) and our part of the exchange (MY: Field Day's class
 * and section, set once) are kept in the log's first lines; they change
 * only while the log is empty (NEW starts another). Field Day's power
 * (touch it) sets the multiplier and may change at any time.
 *
 * LOG opens the keyboard for their call and exchange on one line
 * ("K1ABC 3A CT"); as it is typed the title says DUPE (this band and kind
 * of mode, as the library judges it), NEW, NEW MULT, or EXCH? for a
 * field that cannot be right. ENT logs it with the radio's frequency and
 * mode (MODE: FT8, FT4, RTTY or PSK31 instead, for data on SSB) and the
 * GPS's UTC time; an exchange missing or wrong opens a second keyboard
 * for it. A dupe is logged (it happened) for no points. DEL removes the
 * last contact (pressed twice); EXPORT writes the Cabrillo and ADIF files;
 * NEW (pressed twice) keeps this log on the card and starts another.
 *
 * Every contact is appended to the card as it is logged (contest_card.h)
 * and read back when the page opens: the log survives a restart. The
 * return key and EXIT go back to where it was opened from. */
#ifndef CONTEST_UI_H
#define CONTEST_UI_H

#include "lvgl.h"

void contest_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void contest_ui_update(void);           /* often, while the page is open */
void contest_ui_closed(void);           /* the page's @root deleted */

#endif
