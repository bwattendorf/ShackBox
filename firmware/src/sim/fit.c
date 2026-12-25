/* The script's "fit" (sim.h): what is on the screen now, checked for
 * three layout faults the eye catches on the radio, so a test can catch
 * them on the PC first:
 *
 *   off screen  a key (a clickable object) not wholly on the 480 x 272
 *               screen: part of it cut off (RPT DIR's return key, found
 *               2026-12-18);
 *   covered     a text (a label) that a later box of the same parent, one
 *               with a background, drawn over it, overlaps by FIT_MIN
 *               pixels or more each way (Field Day's NODE popup title under
 *               the entry field, 2026-12-18);
 *   over text   two texts of the same parent printed over each other:
 *               FIT_MIN pixels or more side to side, and half the lower
 *               one's height or more up and down (texts on lines next to
 *               each other only touch: their boxes take in the line
 *               spacing) (SCANNER's "Nothing heard" and its file's line,
 *               2026-12-22);
 *   cut off     ("fit text" only) a text wider or higher than its own box,
 *               or lying partly outside the box it is in or the screen (the
 *               code plug's "no transmit until ..." in a note's box, both
 *               ends lost, 2026-12-25).
 *
 * The page or panel opened last (the screen's last visible child: what
 * lies under it is not seen) and the top layer (the popups), visible
 * objects only. Each fault is a line "fit: off screen ...", "fit:
 * covered ..." or "fit: over text ..."; then "fit: N faults". */
#include <stdio.h>
#include "lvgl.h"
#include "sim.h"

#define FIT_MIN 3

static int faults, texts;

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

/* @a and @b, two texts, printed over each other (over text, above) */
static int over_text(const lv_area_t *a, const lv_area_t *b)
{
    int ha = a->y2 - a->y1 + 1, hb = b->y2 - b->y1 + 1;
    int h = (a->y2 < b->y2 ? a->y2 : b->y2) - (a->y1 > b->y1 ? a->y1 : b->y1) + 1;

    return overlap(a, b) && 2 * h >= (ha < hb ? ha : hb);
}

/* a text with something in it */
static int has_text(lv_obj_t *o)
{
    return lv_obj_check_type(o, &lv_label_class) && lv_label_get_text(o)[0];
}

/* label @l cut off: by its own size (one made to clip), or its parent's */
static int cut_off(lv_obj_t *l)
{
    int wraps = lv_label_get_long_mode(l) == LV_LABEL_LONG_WRAP;
    lv_area_t a, p, scr = { 0, 0, LV_HOR_RES - 1, LV_VER_RES - 1 };
    lv_obj_t *in = lv_obj_get_parent(l);
    lv_point_t s;

    lv_text_get_size(&s, lv_label_get_text(l), lv_obj_get_style_text_font(l, LV_PART_MAIN),
                     lv_obj_get_style_text_letter_space(l, LV_PART_MAIN), lv_obj_get_style_text_line_space(l, LV_PART_MAIN),
                     wraps ? lv_obj_get_content_width(l) : LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    if (s.x > lv_obj_get_content_width(l) || s.y > lv_obj_get_content_height(l))
        return 1;
    lv_obj_get_coords(l, &a);
    lv_obj_get_coords(in, &p);
    if (lv_obj_get_style_bg_opa(in, LV_PART_MAIN) == LV_OPA_TRANSP)
        p = scr;
    if (a.x1 < 0 || a.y1 < 0 || a.x2 > scr.x2 || a.y2 > scr.y2)
        return 1;
    /* a pixel or two of a line's spacing over a key's edge is not a letter */
    return a.x1 <= p.x1 - FIT_MIN || a.y1 <= p.y1 - FIT_MIN || a.x2 >= p.x2 + FIT_MIN || a.y2 >= p.y2 + FIT_MIN;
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
    if (texts && has_text(c) && cut_off(c)) {
        say_area("cut off", c, &a);
        faults++;
    }
    if (has_text(c))
        for (uint32_t j = i + 1; j < n; j++) {
            lv_obj_t *s = lv_obj_get_child(parent, (int32_t)j);
            lv_area_t b;

            if (lv_obj_has_flag(s, LV_OBJ_FLAG_HIDDEN))
                continue;
            lv_obj_get_coords(s, &b);
            if (hides(s) && overlap(&a, &b)) {
                say_area("covered", c, &a);
                say_area("  by", s, &b);
                faults++;
            } else if (has_text(s) && over_text(&a, &b)) {
                say_area("over text", c, &a);
                say_area("  and", s, &b);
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

int sim_fit_text(void)
{
    int n;

    texts = 1;
    n = sim_fit();
    texts = 0;
    return n;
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
