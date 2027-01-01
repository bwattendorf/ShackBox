/* The script's "fit" (sim.h): what is on the screen now, checked for
 * four layout faults the eye catches on the radio, so a test can catch
 * them on the PC first:
 *
 *   off screen  (but for a list's rows, reached by scrolling it up or down)
 *               a key (a clickable object) not wholly on the 480 x 272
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
 *   too wide    a caption that sizes to its own text (a key or button
 *               label, not a set width) wider than the styled box it sits
 *               in, so it spills over the box's edges, measured with the
 *               font's own glyph widths (NAVTEX/SSTV "AUTO SAVE", WEFAX
 *               "NEW CHART"/"SLANT AUTO"; see too_wide below; 2026-12-25).
 *               2026-12-22);
 *   cut off     ("fit text" only) a text wider or higher than its own box,
 *               or lying partly outside the box it is in or the screen (the
 *               code plug's "no transmit until ..." in a note's box, both
 *               ends lost, 2026-12-25).
 *
 * The page or panel opened last (the screen's last visible child: what
 * lies under it is not seen) and the top layer (the popups), visible
 * objects only. Each fault is a line "fit: off screen ...", "fit:
 * covered ...", "fit: over text ..." or "fit: too wide ..."; then
 * "fit: N faults". */
#include <stdio.h>
#include <string.h>
#include "lvgl.h"
#include "sim.h"

#define FIT_MIN 3

static int faults, texts;

/* the widest hard line of @txt (split on '\n') in @font, real glyph widths */
static int line_width(const char *txt, const lv_font_t *font, int32_t ls)
{
    int32_t best = 0;

    for (const char *p = txt; *p;) {
        const char *nl = strchr(p, '\n');
        uint32_t len = nl ? (uint32_t)(nl - p) : (uint32_t)strlen(p);
        int32_t w = lv_text_get_width(p, len, font, ls);

        if (w > best)
            best = w;
        if (!nl)
            break;
        p = nl + 1;
    }
    return (int)best;
}

/* a styled box that holds a caption: a button, a key or a tile (a visible
 * fill or border), not the screen or a see-through layout group */
static int holds_caption(lv_obj_t *o)
{
    return o && o != lv_screen_active() && o != lv_layer_top() &&
           (lv_obj_get_style_bg_opa(o, LV_PART_MAIN) > LV_OPA_TRANSP ||
            lv_obj_get_style_border_width(o, LV_PART_MAIN) > 0);
}

/* A caption whose real text (the font's own glyph widths) is wider than the
 * box it sits in (fit.c's head, "too wide"): a key or button label that
 * sizes to its own text (not a set width) placed in a styled box that is
 * narrower than the text, so it spills over the box's edges on the radio
 * (NAVTEX/SSTV "AUTO SAVE" in a 64 px key; WEFAX "NEW CHART"/"SLANT AUTO" in
 * an 88 px button; SSTV's "TX locked (bench first)"). A label of a set
 * width (a list cell, a help line) is left to the covered and over-text
 * checks, so a cell meant to clip long names is not called a fault. */
static int too_wide(lv_obj_t *o)
{
    const char *txt;
    const lv_font_t *font;
    int32_t ls;
    lv_obj_t *p;

    if (!lv_obj_check_type(o, &lv_label_class))
        return 0;
    txt = lv_label_get_text(o);
    if (!txt[0])
        return 0;
    if (lv_obj_get_style_width(o, LV_PART_MAIN) != LV_SIZE_CONTENT)
        return 0;                       /* a set width: not a sizes-to-text caption */
    p = lv_obj_get_parent(o);
    if (!holds_caption(p))
        return 0;
    font = lv_obj_get_style_text_font(o, LV_PART_MAIN);
    ls = lv_obj_get_style_text_letter_space(o, LV_PART_MAIN);
    return line_width(txt, font, ls) > (int)lv_obj_get_width(p);
}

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

/* @c is in a list that scrolls up and down (its direction set to that; an
 * object's own default is every way) and is on the screen itself: a key of
 * it above or below is reached by scrolling */
static int in_list(lv_obj_t *c)
{
    for (lv_obj_t *p = lv_obj_get_parent(c); p; p = lv_obj_get_parent(p)) {
        lv_area_t a;

        lv_obj_get_coords(p, &a);
        if (lv_obj_has_flag(p, LV_OBJ_FLAG_SCROLLABLE) && lv_obj_get_scroll_dir(p) == LV_DIR_VER)
            return a.x1 >= 0 && a.y1 >= 0 && a.x2 < LV_HOR_RES && a.y2 < LV_VER_RES;
    }
    return 0;
}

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
        (a.x1 < 0 || a.x2 >= LV_HOR_RES || ((a.y1 < 0 || a.y2 >= LV_VER_RES) && !in_list(c)))) {
        say_area("off screen", c, &a);
        faults++;
    }
    /* a list whose own end is below the screen: its last rows cannot be scrolled to */
    if (lv_obj_has_flag(c, LV_OBJ_FLAG_SCROLLABLE) && lv_obj_get_scroll_dir(c) == LV_DIR_VER &&
        (a.y1 < 0 || a.y2 >= LV_VER_RES)) {
        say_area("off screen", c, &a);
        faults++;
    }
    if (too_wide(c)) {
        say_area("too wide", c, &a);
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

/* Every visible object of the screen, not just the page opened last: for a
 * card app that draws straight on the screen (a receive-only app on the
 * kit, apps/rxkit/rx_ui.c) rather than inside one page object, where every
 * widget is a direct child of the screen and nothing lies under anything.
 * The label-fit host test (tools/test_label_fit.py) uses it; sim_fit stays
 * for ShackBox's own stacked pages. */
int sim_fit_all(void)
{
    lv_refr_now(0);
    faults = 0;
    walk(lv_screen_active());
    walk(lv_layer_top());
    printf("fit: %d faults\n", faults);
    return faults;
}

/* "fit dots": the visible texts too long for their label, ended by dots */
static int dots(lv_obj_t *o)
{
    int n = 0;

    if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN))
        return 0;
    if (lv_obj_check_type(o, &lv_label_class) && lv_label_get_long_mode(o) == LV_LABEL_LONG_DOT) {
        const char *t = lv_label_get_text(o);
        size_t l = strlen(t);

        if (l >= 3 && !strcmp(t + l - 3, "...")) {
            printf("dots: \"%s\"\n", t);
            n++;
        }
    }
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++)
        n += dots(lv_obj_get_child(o, (int32_t)i));
    return n;
}

void sim_fit_dots(void)
{
    lv_obj_update_layout(lv_layer_top());
    printf("dots: %d texts cut\n", dots(lv_layer_top()));
}

/* "texts": what the screen says now, for a test to read: every visible
 * text of the page opened last and of the popups, a line each ("text:
 * "..."", a line break in it as a space). One that its box or the screen
 * cuts off (cut_off, as "fit text" finds it) is "text cut off: "..."": the
 * eye does not get all of it. Then "texts: N" */
static int say_texts(lv_obj_t *o)
{
    int n = 0;

    if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN))
        return 0;
    if (has_text(o)) {
        printf("%s", cut_off(o) ? "text cut off: \"" : "text: \"");
        for (const char *p = lv_label_get_text(o); *p; p++)
            putchar(*p == '\n' ? ' ' : *p);
        printf("\"\n");
        n++;
    }
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++)
        n += say_texts(lv_obj_get_child(o, (int32_t)i));
    return n;
}

void sim_texts(void)
{
    lv_obj_t *scr = lv_screen_active();
    int n = 0;

    lv_refr_now(0);                     /* the layout as it would be drawn */
    for (int32_t i = (int32_t)lv_obj_get_child_count(scr) - 1; i >= 0; i--)
        if (!lv_obj_has_flag(lv_obj_get_child(scr, i), LV_OBJ_FLAG_HIDDEN)) {
            n += say_texts(lv_obj_get_child(scr, i));       /* the page opened last */
            break;
        }
    n += say_texts(lv_layer_top());
    printf("texts: %d\n", n);
}
