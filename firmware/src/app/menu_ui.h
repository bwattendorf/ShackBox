/* The MENU and QUICK MENU pages (menu_ui.c), tiles as the stock radio's.
 *
 *   MENU key    the MENU screen: one page of ten tiles, a folder each and
 *               SET (menu_nav.h):
 *                 RADIO DV DIGITAL CW PACKET / LISTEN FIELD MAPS TOOLS SET
 *               A folder is a page of tiles as MENU's, two when it holds
 *               more than ten (DV), the page numbers under them. Every
 *               mode, app and tool has one tile, in one folder. MENU
 *               again: closed. CD is the RX HISTORY (call_ui.h).
 *   SET         every settings page, a row each: four rows a page, the
 *               up / down / return column at the right; the main dial
 *               moves the choice
 *   QUICK key   the QUICK MENU: a list of what this mode offers
 *   EXIT        back to the page this one was opened from; from the
 *               first, closed
 *
 * Pages change at the next update, never in a touch's own handler (LVGL
 * still uses the object touched). */
#ifndef MENU_UI_H
#define MENU_UI_H

#include "input.h"
#include "menu_nav.h"

void menu_ui_open(void);                /* the MENU key */
void menu_ui_open_multi(void);          /* MULTI held on the main screen: MENU, its first tile picked */
void menu_ui_quick(void);               /* the QUICK key */
/* page @p opened from what is shown: the radio's screen (a key: SCAN,
 * MPAD) or a page (its key to another one); EXIT on it comes back there */
void menu_ui_show(enum page p);
int menu_ui_is_open(void);
/* the console's `ui open` (any task): page @p opened at the next update,
 * as a touch on its tile would (@sub: a folder's tile page, 0 the first),
 * popups over the screen closed; nothing on it pressed. EXIT on it goes
 * where menu_nav.h's table says (menu_nav_back). */
void menu_ui_ask(enum page p, int sub);
/* back from a card app (main.c, at the start): the page its hand-over
 * names (@page: where it was started from, app_tiles.h app_tile_back)
 * opened as by menu_ui_ask, a folder on the tile page with the app's tile,
 * a list (SET > App Settings) on the row that started app @file. Nothing
 * for the radio's screen. */
void menu_ui_back_from_app(int page, const char *file);
/* the menu closed at the next update, back to the radio's screen (a
 * page's own key: PRESETS' preset that opens the radio's screen) */
void menu_ui_close(void);
/* MENU > FIELD > EMERGENCY's confirm screen, asked by the quick
 * presses (emg_ui_key): its CANCEL closes the menu */
void menu_ui_emergency(void);
/* the page open, as its title says ("SET", "CLOCK"; a folder "MENU DV",
 * on its second page of tiles "MENU DV 2"), "none" (menu_nav.h): the
 * console's "ui page" */
const char *menu_ui_page(void);
const char *menu_ui_page_before(void);  /* the last page besides SET, SD CARD and SYSTEM CHECK; "" none */
/* the keys and dials while a page is open: 1 if taken */
int menu_ui_input(const struct input_event *e);
/* often (radio_ui_update); @dv: the radio in a digital voice mode */
void menu_ui_update(int dv);
/* a short note in the middle of the screen, ~1.5 s ("not yet") */
void menu_ui_note(const char *text);
/* the last note shown, whoever showed it; *@seq counts them */
const char *menu_ui_note_last(unsigned *seq);
/* a download that ended (upd_ui.c): @text, a key @open to its page, and CANCEL;
 * -1 another question is on the screen */
int menu_ui_update_said(const char *text, const char *open);
/* @text with a key @yes, which calls @on_yes, and CANCEL; -1 another
 * question is on the screen */
int menu_ui_yes(const char *text, const char *yes, void (*on_yes)(void));
/* the same from any other task: @t (a text that stays) shown by the gui
 * task's next update */
void menu_ui_note_ask(const char *t);
/* the APPS list: the picture of the app in @file (its tile's, app_tiles.h;
 * any other app's the generic one) drawn at
 * @o's left, as MENU's tiles draw theirs (40 x 30; @o at least 30 high);
 * called again, it replaces the one before */
struct lv_obj_t;                        /* (lvgl.h: lv_obj_t) */
void menu_ui_app_icon(struct lv_obj_t *o, const char *file);
/* the same with its frame in @colour (UI_AMBER, UI_RED: a warning) */
void menu_ui_note_in(const char *text, uint32_t colour);
/* SET > DV My Station: what @mode would send that is not set ("MY CALL",
 * "DMR ID" ...), 0 if nothing (drivers/radio.c radio_tx_check); in D-STAR
 * also the DR route, unless tx_guard source @src sends its own header
 * (hs_air.h hs_air_own_header: the hotspot) */
const char *menu_ui_tx_missing(int mode, int src);

/* 1: what is being handled came from a hand on the radio, not from the
 * console or the web page */
int menu_ui_by_hand(void);

#endif
