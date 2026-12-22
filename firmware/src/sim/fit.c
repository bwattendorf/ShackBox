/* The script's "fit" (sim.h): what is on the screen now, checked for two
 * layout faults the eye catches on the radio, so a test can catch them on
 * the PC first:
 *
 *   off screen  a key (a clickable object) not wholly on the 480 x 272
 *               screen: part of it cut off (RPT DIR's return key, found
 *               2026-12-18);
 *   covered     a text (a label) that a later box of the same parent, one
 *               with a background, drawn over it, overlaps by FIT_MIN
 *               pixels or more each way (Field Day's NODE popup title under
 *               the entry field, 2026-12-18).
 *   over text   two texts (labels) of the same parent, both with text, that
 *               overlap by FIT_MIN pixels or more each way, so one runs into
 *               the other (SCANNER's source line over "Nothing heard
 *               (receive only)", 2026-12-22). Labels merely side by side,
 *               or one above another, touch by a pixel or two of line
 *               spacing and are not a fault.
 *
 * The page or panel opened last (the screen's last visible child: what
 * lies under it is not seen) and the top layer (the popups), visible
 * objects only. Each fault is a line "fit: off screen ..." or "fit:
 * covered ..."; then "fit: N faults". */
#include <stdio.h>
#include "lvgl.h"
#include "sim.h"

#define FIT_MIN 3

static int faults;

static const char *text_of(lv_obj_t *o)
{
    return lv_obj_check_type(o, &lv_label_class) ? lv_label_get_text(o) : "";
}

static void say_area(const char *what, lv_obj_t *o, const lv_area_t *a)
{
    printf("fit: %s %d,%d-%d,%d \"%s\"\n", what, (int)a->x1, (int)a->y1, (int)a->x2, (int)a->y2, text_of(o));
}

/* a box that hides what is under it: not a label (a label's box takes in
 * its line spacing, and texts side by side touch), with a background */
static int hides(lv_obj_t *o)
{
    return !lv_obj_check_type(o, &lv_label_class) && lv_obj_get_style_bg_opa(o, LV_PART_MAIN) > LV_OPA_TRANSP;
}

/* @a and @b overlap by FIT_MIN pixels or more each way (a pixel or two of
 * a box's edge over a text's spacing is not a fault) */
static int overlap(const lv_area_t *a, const lv_area_t *b)
{
    int w = (a->x2 < b->x2 ? a->x2 : b->x2) - (a->x1 > b->x1 ? a->x1 : b->x1) + 1;
    int h = (a->y2 < b->y2 ? a->y2 : b->y2) - (a->y1 > b->y1 ? a->y1 : b->y1) + 1;

    return w >= FIT_MIN && h >= FIT_MIN;
}

/* two labels run into each other: FIT_MIN or more of horizontal overlap AND
 * on the same baseline (their vertical centres within FIT_MIN). Labels
 * stacked as a name over its value (a softkey's two lines) are offset in y
 * and so are not flagged; labels side by side with a gap do not overlap. */
static int runs_in(const lv_area_t *a, const lv_area_t *b)
{
    int w = (a->x2 < b->x2 ? a->x2 : b->x2) - (a->x1 > b->x1 ? a->x1 : b->x1) + 1;
    int ca = (a->y1 + a->y2) / 2, cb = (b->y1 + b->y2) / 2;
    int dy = ca > cb ? ca - cb : cb - ca;

    return w >= FIT_MIN && dy <= FIT_MIN;
}

static void walk(lv_obj_t *parent);

/* @parent's child @i, and all under it */
static void check(lv_obj_t *parent, uint32_t i)
{
    uint32_t n = lv_obj_get_child_count(parent);
    lv_obj_t *c = lv_obj_get_child(parent, (int32_t)i);
    lv_area_t a;

    if (lv_obj_has_flag(c, LV_OBJ_FLAG_HIDDEN))
        return;
    lv_obj_get_coords(c, &a);
    if (lv_obj_has_flag(c, LV_OBJ_FLAG_CLICKABLE) &&
        (a.x1 < 0 || a.y1 < 0 || a.x2 >= LV_HOR_RES || a.y2 >= LV_VER_RES)) {
        say_area("off screen", c, &a);
        faults++;
    }
    if (lv_obj_check_type(c, &lv_label_class) && lv_label_get_text(c)[0])
        for (uint32_t j = i + 1; j < n; j++) {
            lv_obj_t *s = lv_obj_get_child(parent, (int32_t)j);
            int s_text = lv_obj_check_type(s, &lv_label_class) && lv_label_get_text(s)[0];
            lv_area_t b;

            if (lv_obj_has_flag(s, LV_OBJ_FLAG_HIDDEN) || !(hides(s) || s_text))
                continue;
            lv_obj_get_coords(s, &b);
            if (s_text ? runs_in(&a, &b) : overlap(&a, &b)) {
                say_area(s_text ? "over text" : "covered", c, &a);
                say_area("  by", s, &b);
                faults++;
            }
        }
    walk(c);
}

static void walk(lv_obj_t *parent)
{
    uint32_t n = lv_obj_get_child_count(parent);

    for (uint32_t i = 0; i < n; i++)
        check(parent, i);
}

int sim_fit(void)
{
    lv_obj_t *scr = lv_screen_active();

    lv_refr_now(0);                     /* the layout as it would be drawn */
    faults = 0;
    for (int32_t i = (int32_t)lv_obj_get_child_count(scr) - 1; i >= 0; i--)
        if (!lv_obj_has_flag(lv_obj_get_child(scr, i), LV_OBJ_FLAG_HIDDEN)) {
            check(scr, (uint32_t)i);    /* the page opened last */
            break;
        }
    walk(lv_layer_top());
    printf("fit: %d faults\n", faults);
    return faults;
}
