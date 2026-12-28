/* The needle meter's picture, for ui/meter.c (ui_meter_set_needle). */
#ifndef UI_NEEDLE_H
#define UI_NEEDLE_H

#include <stdbool.h>
#include "lvgl.h"

#define UI_NEEDLE_HEIGHT 88             /* the face; its width is the layout's, 150 */

struct ui_needle_mark {
    const char *text;                   /* "": a tick only */
    int pos;                            /* 0..1000 */
};
struct ui_needle {
    const struct ui_needle_mark *up, *low;  /* the scale over the arc, the one inside it */
    int n_up, n_low;
    int red, low_red;                   /* the scales' red marks (1001: none) */
    int pos, peak;                      /* 0..1000, -1 none */
    bool tx;
    const char *tag, *text;             /* "S/Po"; "S9+10" */
};
void ui_needle_draw(lv_layer_t *layer, const lv_area_t *a, const struct ui_needle *n);

#endif
