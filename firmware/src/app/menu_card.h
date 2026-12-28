/* The operator's own MENU on the card (menu_card.c):
 * \SHACKBOX\CONFIG\MENU.TXT (menu_lay.h has the text's form), read once at
 * start and written when an edit ends. As theme_card.h: the remote task,
 * the card's owner, does the reading and writing; the GUI task asks and
 * takes. No RAM but a few words: the menu and the text are heap blocks. */
#ifndef MENU_CARD_H
#define MENU_CARD_H

#include "menu_lay.h"

/* ---- the GUI task */
/* the menu read at start, a heap block now the caller's (vPortFree), or 0 */
struct menu_lay *menu_card_take(void);
/* @l written (copied now as text): 1 asked, 0 the last one is still being
 * written (ask again), -1 no memory for it */
int menu_card_save(const struct menu_lay *l);
/* how the last write went, told once: 1 written, -1 not, 0 nothing new */
int menu_card_said(void);

/* ---- the remote task */
void menu_card_start(void);             /* once, the card open (main.c card_ready) */
void menu_card_poll(void);

#endif
