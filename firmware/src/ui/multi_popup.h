/* The MULTI popup (multi_popup.c), as stock has it: a column down the
 * right of the screen, four places, the rest of the screen still in sight
 * (not dimmed):
 *
 *                                         | RF POWER      |  selected: lit
 *                                         | ==========    |
 *                                         | 144M      50% |
 *                                         | MIC GAIN      |
 *                                         | ======        |
 *                                         |           50% |
 *                                         | COMP          |
 *                                         | OFF         5 |
 *                                         | MONITOR       |
 *                                         | OFF       50% |
 *                                         |    [return]   |
 *
 * The items are the mode's (the app's choice); a place may be empty. The
 * first is selected when it opens; a touch selects another. Turning MULTI
 * adjusts the selected one: the app is called with the steps and updates
 * the values. A second MULTI push, the return key, a touch outside or EXIT
 * closes it; it does not close by itself.
 *
 * The app owns the items: it keeps their values and calls
 * ui_multi_popup_refresh() after changing them. */
#ifndef UI_MULTI_POPUP_H
#define UI_MULTI_POPUP_H

#include <stdbool.h>
#include "lvgl.h"

#define UI_MULTI_PLACES 4

struct ui_multi_item {
    const char *name;                   /* "RF POWER"; 0: an empty place */
    char left[8];                       /* small, bottom left: "144M", "OFF"; may be "" */
    char value[12];                     /* bottom right: "50%", "20WPM" */
    int level;                          /* bar 0..100; < 0: no bar */
    bool amber;                         /* the bar amber (RF POWER), else cyan */
};

/* @steps: MULTI's clicks; or a touch on the place: UI_MULTI_PICKED if the
 * touch picked it, UI_MULTI_AGAIN if it was the picked one already (what a
 * touch switches, MONITOR's and TPF's ON/OFF) */
#define UI_MULTI_PICKED 0x4000
#define UI_MULTI_AGAIN  0x4001
typedef void (*ui_multi_adjust_cb)(int item, int steps);

/* @items: UI_MULTI_PLACES of them, top to bottom */
void ui_multi_popup_open(struct ui_multi_item *items, ui_multi_adjust_cb adjust);
bool ui_multi_popup_is_open(void);
void ui_multi_popup_turn(int steps);    /* the MULTI knob */
void ui_multi_popup_push(void);         /* the MULTI knob pressed: closes it */
void ui_multi_popup_refresh(void);      /* values changed */

#endif
