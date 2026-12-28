/* The SCOPE SET panel (scope_panel.c): the band scope's settings, each with
 * - and +, over the upper half of the screen and nothing dimmed, so the
 * scope under it shows every touch at once:
 *
 *   SCOPE SET                    [FULL] [RESET] [return]
 *   REF       [-]  +0 dB [+]     STRENGTH  [-]  +2  [+]
 *   ...
 *
 * It knows no setting: radio_ui.c gives the names, the values and what a
 * touch does. */
#ifndef SCOPE_PANEL_H
#define SCOPE_PANEL_H

#define UI_SCOPE_PANEL_ROWS 8

struct ui_scope_panel {
    const char *(*name)(int i);                 /* row 0..7 */
    const char *(*value)(int i, char *buf);     /* @buf 16 */
    void (*step)(int i, int d);                 /* a touch on - or +: -1, 1 */
    int (*full)(int toggle);                    /* the scope over the soft keys: is it; @toggle: the other */
    void (*reset)(void);
};

void ui_scope_panel_open(const struct ui_scope_panel *p);       /* @p static */

/* the geometry, for the tests that touch it: row i at column i % 2, line i / 2 */
#define UI_SPANEL_H     140
#define UI_SPANEL_TOP   30
#define UI_SPANEL_PITCH 27
#define UI_SPANEL_COL   234

#endif
