/* The scope's view popup (view_popup.c), opened by a touch on the view
 * chip in the scope's header, in the popups' style (popup.h):
 *
 *   SCOPE VIEW
 *   [ SP+WF ][ SPEC ][  WF  ][  3D  ][ SET ]
 *                                       [return]
 *
 * at the bottom of the screen, over the scope. A touch on a view picks it
 * and closes the popup, so the scope shows it; the return key, a touch
 * outside or EXIT close it with nothing picked. */
#ifndef UI_VIEW_POPUP_INCLUDED
#define UI_VIEW_POPUP_INCLUDED

/* the screen's geometry, for the tests that touch it: the card ... */
#define UI_VIEW_CARD_X 8
#define UI_VIEW_CARD_W 464
#define UI_VIEW_CARD_H 124
#define UI_VIEW_CARD_Y (268 - UI_VIEW_CARD_H)
/* ... and tile i at card x 14 + i * 88, y 30, 82 x 40 */
#define UI_VIEW_TILE_X0    14
#define UI_VIEW_TILE_PITCH 88
#define UI_VIEW_TILE_Y     30
#define UI_VIEW_TILE_W     82
#define UI_VIEW_TILE_H     40

/* @n views named @names, @current marked; @chosen gets the one touched */
void ui_view_popup_open(const char *const *names, int n, int current, void (*chosen)(int view));

#endif
