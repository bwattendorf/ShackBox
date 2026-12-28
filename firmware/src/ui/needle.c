/* The needle meter's picture (needle.h), drawn for ui/meter.c: a dark
 * face, the S scale along an arc, the lower scale inside it, the needle
 * from under the face's foot, the reading in figures at the foot.
 *
 * The pivot is below the face, so the arc is wide and shallow, as on a
 * moving-coil meter. A position 0..1000 is an angle A0..A1. */
#include "needle.h"
#include "theme.h"

#define PY   100                        /* the pivot's row, from the face's top; its column is the middle */
#define R    72                         /* the arc between the scales */
#define A0   222                        /* degrees, LVGL's: 270 is up */
#define A1   318
#define FROM 34                         /* the needle shows from here out */
#define LINE 0x787E88

/* the point @r along the angle of position @p; between LVGL's whole
 * degrees by the sine's straight line, so that the needle moves evenly */
static lv_point_t at(const lv_area_t *a, int p, int r)
{
    int t = A0 * 1000 + (A1 - A0) * p, d = t / 1000, f = t % 1000;
    int c = (lv_trigo_cos(d) * (1000 - f) + lv_trigo_cos(d + 1) * f) / 1000;
    int s = (lv_trigo_sin(d) * (1000 - f) + lv_trigo_sin(d + 1) * f) / 1000;
    lv_point_t pt;

    pt.x = (a->x1 + a->x2) / 2 + r * c / LV_TRIGO_SIN_MAX;
    pt.y = a->y1 + PY + r * s / LV_TRIGO_SIN_MAX;
    return pt;
}

static void line_at(lv_layer_t *layer, const lv_area_t *a, int p, int r0, int r1, uint32_t c, int w, int opa)
{
    lv_draw_line_dsc_t l;
    lv_point_t p0 = at(a, p, r0), p1 = at(a, p, r1);

    lv_draw_line_dsc_init(&l);
    l.p1.x = p0.x, l.p1.y = p0.y, l.p2.x = p1.x, l.p2.y = p1.y;
    l.color = ui_c(c);
    l.width = w;
    l.opa = (lv_opa_t)opa;
    l.round_start = l.round_end = w > 2;
    lv_draw_line(layer, &l);
}

/* a scale's ticks from @r0 to @r1 and its figures on the circle @rf */
static void scale(lv_layer_t *layer, const lv_area_t *a, const struct ui_needle_mark *m, int n, int red,
                  int r0, int r1, int rf)
{
    lv_draw_label_dsc_t label;

    lv_draw_label_dsc_init(&label);
    label.font = &ui_font_semi_10;
    label.align = LV_TEXT_ALIGN_CENTER;
    for (int i = 0; i < n; i++) {
        lv_point_t c = at(a, m[i].pos, rf);
        lv_area_t box = { c.x - 16, c.y - 6, c.x + 16, c.y + 6 };

        line_at(layer, a, m[i].pos, r0, r1, m[i].pos >= red ? UI_RED : UI_FG, 1, LV_OPA_COVER);
        if (!m[i].text[0])
            continue;
        label.text = m[i].text;
        label.color = ui_c(m[i].pos >= red ? UI_RED : UI_FG);
        lv_draw_label(layer, &label, &box);
    }
}

void ui_needle_draw(lv_layer_t *layer, const lv_area_t *a, const struct ui_needle *n)
{
    lv_draw_rect_dsc_t face;
    lv_draw_arc_dsc_t arc;
    lv_draw_label_dsc_t label;
    lv_area_t box;

    lv_draw_rect_dsc_init(&face);
    face.radius = 6;
    face.bg_color = ui_c(UI_METER_DARK);
    face.bg_opa = LV_OPA_50;
    face.border_color = ui_c(UI_EDGE);
    face.border_width = 1;
    lv_draw_rect(layer, &face, a);

    /* the arc, red past S9 (its position is a straight share of the angle) */
    lv_draw_arc_dsc_init(&arc);
    arc.center.x = (a->x1 + a->x2) / 2;
    arc.center.y = a->y1 + PY;
    arc.radius = R + 1;
    arc.width = 2;
    arc.start_angle = A0;
    arc.end_angle = A0 + (A1 - A0) * (n->red > 1000 ? 1000 : n->red) / 1000;
    arc.color = ui_c(LINE);
    lv_draw_arc(layer, &arc);
    if (n->red < 1000) {
        arc.start_angle = arc.end_angle;
        arc.end_angle = A1;
        arc.color = ui_c(UI_RED);
        lv_draw_arc(layer, &arc);
    }
    scale(layer, a, n->up, n->n_up, n->red, R, R + 6, R + 13);
    scale(layer, a, n->low, n->n_low, n->low_red, R - 5, R, R - 12);

    if (n->peak > n->pos && n->peak > 0)
        line_at(layer, a, n->peak, R - 5, R + 6, UI_AMBER, 2, LV_OPA_COVER);
    if (n->pos >= 0) {                  /* a wide faint line under a thin bright one */
        uint32_t c = n->tx ? UI_AMBER : UI_CYAN;

        line_at(layer, a, n->pos, FROM, R + 5, c, 5, LV_OPA_30);
        line_at(layer, a, n->pos, FROM, R + 5, c, 2, LV_OPA_COVER);
    }

    /* the foot: which scales, and the reading */
    lv_draw_label_dsc_init(&label);
    label.font = &ui_font_semi_10;
    label.color = ui_c(UI_AMBER);
    label.text = n->tag;
    box = (lv_area_t){ a->x1 + 6, a->y2 - 15, a->x1 + 44, a->y2 - 3 };
    lv_draw_label(layer, &label, &box);
    label.font = &ui_font_bold_16;
    label.color = ui_c(UI_FG);
    label.align = LV_TEXT_ALIGN_CENTER;
    label.text = n->text;
    box = (lv_area_t){ a->x1 + 40, a->y2 - 20, a->x2 - 40, a->y2 - 1 };
    lv_draw_label(layer, &label, &box);
}
