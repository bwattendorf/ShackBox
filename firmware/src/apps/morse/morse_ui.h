/* MENU > CW > MORSE (morse_ui.c, docs/MORSE.md): the Morse trainer
 * and its game, the screen over morse_run.h. Sound on the speaker only
 * (the side tone); it NEVER keys the radio: while the page is open the
 * KEY jack's paddle is the trainer's, not the keyer's (morse_play.h).
 *
 *   [GEN] [ECHO] [KOCH] [GAME] [SET]               START
 *   GROUPS  20 WPM                                 KIND
 *   KMRSU UKMRS ...  (each group shown once played) FILE
 *   keyed: ...
 *   [   DIT   ] [   DAH   ]   (or [ KEY ] for a straight key)   RETURN
 *
 * KOCH: the lesson and its new character, LESSON - and +, START plays
 * its characters. GAME: letters fall; key each before it lands. SET: the
 * trainer's settings, a row picked by touch, its value by MULTI or + / -;
 * saved to \SHACKBOX\MORSE\TRAINER.SET when you leave SET or the page. */
#ifndef MORSE_UI_H
#define MORSE_UI_H

#include "lvgl.h"

void morse_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void morse_ui_update(void);             /* often, while the page is open */
void morse_ui_dial(int counts);         /* MULTI turned: a step a detent (4 counts) */
void morse_ui_closed(void);             /* the page's @root deleted: saved, practice off */
void morse_ui_setup(void);              /* the page on its SET tab (kit_page.h setup; a tab: it stays) */

#endif
