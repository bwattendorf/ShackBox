/* ui/meter.c's scales drawn (figures(): the tag, then the figures at
 * their marks, the first left out under a three-letter tag), built with
 * AddressSanitizer: LVGL's drawing calls are stand-ins here that record
 * the texts. A one-letter tag ("S") must not be read past its end. */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "host.h"
#include "../ui/meter.c"

/* a sanitizer's report ends the test with a status the test loop counts
 * as a failure (src/Makefile: above 1; its default, 1, is not) */
const char *__asan_default_options(void);
const char *__ubsan_default_options(void);
const char *__asan_default_options(void)
{
    return "exitcode=86";
}

const char *__ubsan_default_options(void)
{
    return "exitcode=86";
}

/* ---- stand-ins for LVGL and the theme: the labels drawn, recorded */
lv_font_t ui_font_semi_10;
uint32_t ui_th[UI_ROLES];
static char drawn[16][16];
static int n_drawn;

lv_color_t lv_color_hex(uint32_t c)
{
    lv_color_t r = { (uint8_t)c, (uint8_t)(c >> 8), (uint8_t)(c >> 16) };

    return r;
}

void lv_draw_label_dsc_init(lv_draw_label_dsc_t *d)
{
    memset(d, 0, sizeof *d);
}

void lv_draw_label(lv_layer_t *layer, const lv_draw_label_dsc_t *d, const lv_area_t *box)
{
    (void)layer, (void)box;
    if (n_drawn < 16)
        snprintf(drawn[n_drawn++], sizeof drawn[0], "%s", d->text);
}

void lv_draw_rect_dsc_init(lv_draw_rect_dsc_t *d)
{
    memset(d, 0, sizeof *d);
}

void lv_draw_rect(lv_layer_t *layer, const lv_draw_rect_dsc_t *d, const lv_area_t *box)
{
    (void)layer, (void)d, (void)box;
}

int32_t lv_area_get_width(const lv_area_t *a)
{
    return a->x2 - a->x1 + 1;
}

/* the rest meter.c calls, never reached here */
void *lv_event_get_target(lv_event_t *e) { (void)e; return 0; }
lv_layer_t *lv_event_get_layer(lv_event_t *e) { (void)e; return 0; }
void *lv_event_get_user_data(lv_event_t *e) { (void)e; return 0; }
void lv_free(void *p) { (void)p; }
void *lv_malloc_zeroed(size_t n) { (void)n; return 0; }
lv_event_dsc_t *lv_obj_add_event_cb(lv_obj_t *o, lv_event_cb_t cb, lv_event_code_t f, void *u)
{
    (void)o, (void)cb, (void)f, (void)u;
    return 0;
}
void lv_obj_add_flag(lv_obj_t *o, lv_obj_flag_t f) { (void)o, (void)f; }
void lv_obj_get_coords(const lv_obj_t *o, lv_area_t *a) { (void)o, (void)a; }
void *lv_obj_get_user_data(lv_obj_t *o) { (void)o; return 0; }
void lv_obj_set_user_data(lv_obj_t *o, void *u) { (void)o, (void)u; }
void lv_obj_invalidate(const lv_obj_t *o) { (void)o; }
void lv_obj_set_ext_click_area(lv_obj_t *o, int32_t s) { (void)o, (void)s; }
void lv_obj_set_height(lv_obj_t *o, int32_t h) { (void)o, (void)h; }
int lv_snprintf(char *b, size_t n, const char *f, ...)
{
    va_list v;
    int r;

    va_start(v, f);
    r = vsnprintf(b, n, f, v);
    va_end(v);
    return r;
}
int lv_strcmp(const char *a, const char *b) { return strcmp(a, b); }
size_t lv_strlcpy(char *d, const char *s, size_t n) { return (size_t)snprintf(d, n, "%s", s); }
uint32_t lv_tick_get(void) { return 0; }
void ui_needle_draw(lv_layer_t *l, const lv_area_t *a, const struct ui_needle *n) { (void)l, (void)a, (void)n; }

/* the needle meter's figures */
static const char *reads(struct ui_meter m, int k)
{
    static char t[12];

    reading(t, sizeof t, &m, k);
    return t;
}
lv_obj_t *ui_box(lv_obj_t *p, int x, int y, int w, int h) { (void)p, (void)x, (void)y, (void)w, (void)h; return 0; }

/* @s's figures drawn with or without its tag: the texts, in order */
static void draw_scale(const struct scale *s, bool tag)
{
    lv_layer_t layer;
    lv_area_t a = { 0, 0, W - 1, H - 1 };

    n_drawn = 0;
    figures(&layer, &a, 0, s, tag);
}

static int was_drawn(const char *t)
{
    for (int i = 0; i < n_drawn; i++)
        if (!strcmp(drawn[i], t))
            return 1;
    return 0;
}

int main(void)
{
    /* the S scale: its tag, then every figure, "1" first (a one-letter
     * tag covers nothing) */
    draw_scale(&s_scale, true);
    CHECK_STR(drawn[0], "S");
    CHECK(was_drawn("1"));
    CHECK(was_drawn("+60"));
    draw_scale(&s_small, true);
    CHECK(was_drawn("1"));
    /* two letters: the first figure stays; three: it is left out */
    draw_scale(&lower[UI_METER_PO], true);
    CHECK_STR(drawn[0], "Po");
    CHECK(was_drawn("0"));
    draw_scale(&lower[UI_METER_SWR], true);
    CHECK_STR(drawn[0], "SWR");
    CHECK(!was_drawn("1"));
    CHECK(was_drawn("1.5"));
    draw_scale(&lower[UI_METER_COMP], true);
    CHECK(!was_drawn("0"));
    /* without the tag (the compact meter's) every figure is drawn */
    draw_scale(&lower[UI_METER_SWR], false);
    CHECK(!was_drawn("SWR"));
    CHECK(was_drawn("1"));
    for (int k = 0; k < UI_METER_LOWER_COUNT; k++) {
        draw_scale(&lower[k], true);
        CHECK(n_drawn >= 2);
    }
    {
        struct ui_meter rx = { false, UI_METER_S_NONE, -1, -1, -1, -1, -1, -1, -1 };
        struct ui_meter tx = { true, UI_METER_S_NONE, -1, -1, -1, -1, -1, -1, -1 };

        CHECK_STR(reads(rx, UI_METER_PO), "--");
        rx.s_db = -60; CHECK_STR(reads(rx, UI_METER_PO), "S1");
        rx.s_db = -12; CHECK_STR(reads(rx, UI_METER_SWR), "S7");
        rx.s_db = 0;   CHECK_STR(reads(rx, UI_METER_PO), "S9");
        rx.s_db = 60;  CHECK_STR(reads(rx, UI_METER_PO), "S9+60");
        for (int k = 0; k < UI_METER_LOWER_COUNT; k++)
            CHECK_STR(reads(tx, k), "--");              /* nothing known: nothing made up */
        tx.po_mw = 9960; tx.swr_x10 = 13; tx.alc = 100; tx.comp_db = 12; tx.vd_mv = 13800; tx.id_ma = 1960;
        CHECK_STR(reads(tx, UI_METER_PO), "10.0 W");
        CHECK_STR(reads(tx, UI_METER_SWR), "1.3");
        CHECK_STR(reads(tx, UI_METER_ALC), "100%");
        CHECK_STR(reads(tx, UI_METER_COMP), "12 dB");
        CHECK_STR(reads(tx, UI_METER_VD), "13.8 V");
        CHECK_STR(reads(tx, UI_METER_ID), "2.0 A");
        tx.swr_x10 = 999; CHECK_STR(reads(tx, UI_METER_SWR), ">9.9");
    }
    return check_done("test_meter_draw");
}
