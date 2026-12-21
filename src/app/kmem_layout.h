/* MENU > DIGITAL > KEYER's layout (kmem_ui.c), in the page's own
 * coordinates (the menu frame under the status bar, its title bar @top
 * high), apart from the screen code so test_kmem can check that every key
 * is on the 480x272 screen, clear of the others and of the memory rows:
 *
 *   > M1  CQ TEST N0CALL TEST                       [SEND]
 *     M2  K1ABC 599 001                             [LOAD]
 *     ...                                           [SAVE]
 *                                                   [MACRO]
 *     M8  73
 *   [CALL K1ABC] [NR 001] [RST 599] [CUT off]
 *   TX: Transmit OFF (SET > Function > Transmit)
 *   KEYER.TXT: 8 memories read                     [ <- ]
 *
 * Keys are KMEM_KEY_W x KMEM_KEY_H, as the DIGITAL pages' key column
 * (dig_ui.h DIG_UI_KEY_W, 26 high); CALL is wider for the call it shows. */
#ifndef KMEM_LAYOUT_H
#define KMEM_LAYOUT_H

#include "board.h"                      /* LCD_W, LCD_H */

#define KMEM_LBL_X   10                 /* the left margin */
#define KMEM_ROW_H   17                 /* a memory's row */
#define KMEM_KEY_W   64
#define KMEM_KEY_H   26
#define KMEM_CALL_W  110
#define KMEM_GAP     6                  /* between keys */
#define KMEM_KEYS_X  (LCD_W - 10 - KMEM_KEY_W)   /* the key column, 10 from the right edge */
#define KMEM_ROWS_W  (KMEM_KEYS_X - KMEM_GAP - KMEM_LBL_X)
#define KMEM_STATUS_H 22                /* the status bar over the page (ui/status_bar.h) */
#define KMEM_PAGE_H  (LCD_H - KMEM_STATUS_H)
#define KMEM_RET_W   88                 /* the return key (ui/popup.h UI_POPUP_RETURN_W, _H) */
#define KMEM_RET_H   36

enum { KMEM_K_CALL, KMEM_K_NR, KMEM_K_RST, KMEM_K_CUT, KMEM_K_SEND, KMEM_K_LOAD, KMEM_K_SAVE, KMEM_K_MACRO,
       KMEM_K_RETURN, KMEM_K_N };

struct kmem_box {
    int x, y, w, h;
};

/* the first memory row's top */
static inline int kmem_rows_y(int top)
{
    return top + 4;
}

/* key @k's place (KMEM_K_*) */
static inline struct kmem_box kmem_key_box(int top, int k)
{
    int col = kmem_rows_y(top), row = kmem_rows_y(top) + 8 * KMEM_ROW_H + 4;
    struct kmem_box b = { 0, 0, KMEM_KEY_W, KMEM_KEY_H };

    switch (k) {
    case KMEM_K_CALL:
        b.x = KMEM_LBL_X, b.y = row, b.w = KMEM_CALL_W;
        break;
    case KMEM_K_NR:
    case KMEM_K_RST:
    case KMEM_K_CUT:
        b.x = KMEM_LBL_X + KMEM_CALL_W + KMEM_GAP + (k - KMEM_K_NR) * (KMEM_KEY_W + KMEM_GAP), b.y = row;
        break;
    case KMEM_K_SEND:
    case KMEM_K_LOAD:
    case KMEM_K_SAVE:
    case KMEM_K_MACRO:                  /* the rows: the memories or the text macros */
        b.x = KMEM_KEYS_X, b.y = col + (k - KMEM_K_SEND) * (KMEM_KEY_H + KMEM_GAP);
        break;
    default:                            /* KMEM_K_RETURN, bottom right as every page's */
        b = (struct kmem_box){ LCD_W - 10 - KMEM_RET_W, LCD_H - 23 - KMEM_RET_H - 6, KMEM_RET_W, KMEM_RET_H };
        break;
    }
    return b;
}

#endif
