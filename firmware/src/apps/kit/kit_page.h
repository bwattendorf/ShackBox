/* A ShackBox page as an app (docs/APP_PLATFORM.md "A page as an app"): the
 * shared top (the status bar, the title bar), the note over it, the
 * theme, the language and the dials' and keys' meaning, as ShackBox's
 * MENU gives its pages (app/menu_ui.c), so that a page moved out of
 * APP.BIN looks and works as it did.
 *
 * The app fills a struct kit_page and points its app_def at it:
 *
 *   static const struct kit_page page = { .title = STR_NAV_DIGI_NAVTEX,
 *       .build = navtex_ui_build, .update = navtex_ui_update, ... };
 *   const struct app_def app_def = { .name = "NAVTEX", .shell = &kit_page_shell,
 *       .page = &page, ... };
 *
 * The page is built once the card is read (its settings, the theme, the
 * language) and the radio is up, or after KIT_PAGE_WAIT_MS without them.
 * Its exit() closes it (closed()) and goes back to ShackBox. The gui task,
 * all of it. */
#ifndef KIT_PAGE_H
#define KIT_PAGE_H

#include <stdint.h>
#include "input.h"
#include "kit_tune.h"
#include "lvgl.h"

#define KIT_PAGE_TOP 23                 /* the frame, under the status bar (menu_ui.c TOP) */
#define KIT_PAGE_BAR 22                 /* the title bar: what build() gets as @top (menu_ui.c BAR_H) */
#define KIT_PAGE_WAIT_MS 15000

struct kit_page {
    unsigned title;                     /* its name on the title bar, a str_id; 0: the app's name (app_def.name) */
    void (*build)(lv_obj_t *root, int top, void (*exit)(void));
    void (*update)(void);               /* every pass of the gui task */
    void (*closed)(void);
    void (*main_dial)(int steps);       /* MAIN, a step a detent */
    void (*multi)(int steps);           /* MULTI */
    void (*push)(void);                 /* MULTI pushed */
    int (*back)(void);                  /* EXIT: 1 if a view of its own closed first */
    /* MAIN tunes the radio (main_dial 0), the page opens on its mode's
     * usual frequency, and a touch on the frequency (the title bar's left,
     * where the page writes it) lists them (kit_tune.h); 0 none of it */
    const struct kit_tune *tune;
    /* The page's settings, when they are a view of its own (a SETUP key):
     * ShackBox lists them in SET > App Settings and starts the app on them
     * (the launch argument "view=setup", kit_launch.h). setup() shows them,
     * on the page just built; in_setup() says 1 while they are shown, and
     * when they close the app goes back to ShackBox, where it was started
     * from, as a page of ShackBox opened on its settings does. in_setup 0:
     * the settings are one of the page's views (a tab) and the app stays
     * until EXIT. setup 0: the app has none, and opens as ever. */
    void (*setup)(void);
    int (*in_setup)(void);
};

/* the kit's part of it, for app_def.shell (app_kit.h) */
extern const struct kit_shell kit_page_shell;
int kit_page_open(void);                /* 1: built, and not closed */
void kit_page_close(void);              /* the page's closed(), once */

/* SDK: private */
/* back to ShackBox, on its SET > WLAN Set (the network, Root certificates)
 * instead of the page this app was started from */
void kit_page_wlan_set(void);

/* SDK: public */
/* a note over the page for a few seconds (menu_ui_note's look); any page */
void kit_note(const char *t);
void kit_note_in(const char *t, uint32_t colour);

#endif
