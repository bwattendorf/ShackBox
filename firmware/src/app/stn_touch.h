/* The one way to the station page from a list row, a map marker or a call
 * on the screen (stn_touch.c), so every page does it alike:
 *
 *   STN_TAP   a tap opens it: where a tap did nothing before
 *   STN_HOLD  holding it opens it: where a tap already does something
 *             (picks the row, tunes, answers). The hold is all of that
 *             touch: when the finger goes, the row's own tap does not come.
 *
 * The page says which station when it is touched, not before (a list moves):
 * its pick() fills the question with what the page knows, the call, the
 * place it sent, when it was heard. It returns 0 for a row with no station;
 * nothing opens then and a tap there does what it did. The GUI task. */
#ifndef STN_TOUCH_H
#define STN_TOUCH_H

#include "lvgl.h"
#include "stn_ui.h"

enum { STN_TAP, STN_HOLD };

/* the station under the touch into @o (cleared, h.ago_s STN_AGO_NONE): 1,
 * or 0 none there. @user: the page's (a row's number) */
typedef int (*stn_pick_fn)(intptr_t user, struct stn_open *o);

/* @obj (made clickable) opens the station page on STN_TAP or STN_HOLD */
void stn_touch(lv_obj_t *obj, int how, stn_pick_fn pick, intptr_t user);

/* the same from a soft key: 1 if it opened */
int stn_pick_open(stn_pick_fn pick, intptr_t user);

/* the call alone: a page with nothing more to say */
void stn_open_call(const char *call);

#endif
