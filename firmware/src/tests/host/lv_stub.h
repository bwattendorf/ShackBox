/* The host tests' LVGL for a module's own screens (ui/entry.c, ui/popup.c, a
 * page): no drawing, only which objects there are, their words and their
 * callbacks, so that a test can touch a key by its name and look at every
 * word shown. Include it once, first. */
#ifndef LV_STUB_H
#define LV_STUB_H

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include "lib.h"
#include "lvgl.h"
#include "theme.h"
#include "theme_set.h"

struct stub {
    int live;
    int dead;                           /* lv_obj_delete_async: gone at stub_turn() */
    struct stub *parent;
    lv_event_cb_t cb;                   /* its LV_EVENT_CLICKED */
    void *ud;
    lv_event_cb_t held;                 /* its LV_EVENT_PRESSED and RELEASED */
    char text[600];
    int w;
};
#define STUBS 400
static struct stub stub_o[STUBS];
static struct stub stub_top, stub_page;
static uint32_t stub_idle_ms;           /* lv_display_get_inactive_time */
static struct { struct stub *o; void *ud; lv_event_code_t code; } stub_ev;
static uint32_t stub_tick;              /* lv_tick_get */

uint32_t ui_th[UI_ROLES];
uint8_t ui_th_radius;
lv_font_t ui_font_semi_10, ui_font_semi_12, ui_font_semi_14, ui_font_bold_16, ui_font_bold_18;

static struct stub *stub_new(struct stub *parent, const char *text)
{
    for (int i = 0; i < STUBS; i++) {
        struct stub *o = &stub_o[i];

        if (o->live)
            continue;
        memset(o, 0, sizeof *o);
        o->live = 1;
        o->parent = parent;
        snprintf(o->text, sizeof o->text, "%s", text);
        return o;
    }
    fprintf(stderr, "lv_stub: STUBS too few\n");
    exit(1);
}

static void stub_free(struct stub *o)
{
    for (int i = 0; i < STUBS; i++)
        if (stub_o[i].live && stub_o[i].parent == o)
            stub_free(&stub_o[i]);
    if (o != &stub_page && o != &stub_top)
        memset(o, 0, sizeof *o);
}

/* what LVGL does at its next turn: the closed popups' objects go */
static __attribute__((unused)) void stub_turn(void)
{
    for (int i = 0; i < STUBS; i++)
        if (stub_o[i].live && stub_o[i].dead)
            stub_free(&stub_o[i]);
}

static int stub_hidden(const struct stub *o)
{
    for (; o; o = o->parent)
        if (o->dead)
            return 1;
    return 0;
}

static int stub_popup(const struct stub *o)
{
    for (; o; o = o->parent)
        if (o == &stub_top)
            return 1;
    return 0;
}

/* the key with @text on it touched: 1, or 0 none in reach (a popup open: its
 * own only) */
static __attribute__((unused)) int stub_touch(const char *text)
{
    int over = 0;

    for (int i = 0; i < STUBS; i++)
        over |= stub_o[i].live && !stub_hidden(&stub_o[i]) && stub_popup(&stub_o[i]);
    for (int i = 0; i < STUBS; i++) {
        struct stub *o = &stub_o[i], *k = o->parent;

        if (!o->live || stub_hidden(o) || !k || !k->cb || strcmp(o->text, text) || (over && !stub_popup(o)))
            continue;
        stub_ev.o = k;
        stub_ev.ud = k->ud;
        stub_ev.code = LV_EVENT_CLICKED;
        k->cb((lv_event_t *)&stub_ev);
        return 1;
    }
    return 0;
}

/* the finger goes down on the key with @text (LV_EVENT_PRESSED), or up */
static __attribute__((unused)) int stub_hold(const char *text, lv_event_code_t code)
{
    for (int i = 0; i < STUBS; i++) {
        struct stub *o = &stub_o[i], *k = o->parent;

        if (!o->live || stub_hidden(o) || !k || !k->held || strcmp(o->text, text))
            continue;
        stub_ev.o = k;
        stub_ev.code = code;
        k->held((lv_event_t *)&stub_ev);
        return 1;
    }
    return 0;
}

static int stub_in(const char *in, const char *t)
{
    for (; *in; in++)
        if (!strncmp(in, t, strlen(t)))
            return 1;
    return 0;
}

/* 1 if @text is part of a word in sight */
static __attribute__((unused)) int stub_shows(const char *text)
{
    for (int i = 0; i < STUBS; i++)
        if (stub_o[i].live && !stub_hidden(&stub_o[i]) && stub_in(stub_o[i].text, text))
            return 1;
    return 0;
}

#define S(o) ((struct stub *)(o))
lv_obj_t *ui_box(lv_obj_t *p, int x, int y, int w, int h)
{
    struct stub *o = stub_new(S(p), "");

    o->w = w;
    return (lv_obj_t *)o;
}
lv_obj_t *ui_text(lv_obj_t *p, const lv_font_t *f, uint32_t c, const char *t)
{
    return (lv_obj_t *)stub_new(S(p), t);
}
void ui_panel_style(lv_obj_t *o, int radius, uint32_t fill, uint32_t top, uint32_t edge) {}
void ui_tile_style(lv_obj_t *o, enum ui_tile_look look) {}

lv_event_dsc_t *lv_obj_add_event_cb(lv_obj_t *o, lv_event_cb_t cb, lv_event_code_t code, void *ud)
{
    if (code == LV_EVENT_CLICKED) {
        S(o)->cb = cb;
        S(o)->ud = ud;
    }
    if (code == LV_EVENT_PRESSED || code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST)
        S(o)->held = cb;
    return 0;
}
void *lv_event_get_user_data(lv_event_t *e) { return stub_ev.ud; }
lv_event_code_t lv_event_get_code(lv_event_t *e) { return stub_ev.code; }
void *lv_event_get_target(lv_event_t *e) { return stub_ev.o; }
lv_layer_t *lv_event_get_layer(lv_event_t *e) { return 0; }
void lv_label_set_text(lv_obj_t *o, const char *t)
{
    memset(S(o)->text, 0, sizeof S(o)->text);   /* the longer one before it: not in RAM any more */
    snprintf(S(o)->text, sizeof S(o)->text, "%s", t);
}
void lv_label_set_text_static(lv_obj_t *o, const char *t) { lv_label_set_text(o, t); }
uint32_t lv_tick_get(void) { return stub_tick; }
uint32_t lv_tick_elaps(uint32_t t) { return stub_tick - t; }
void lv_label_set_long_mode(lv_obj_t *o, lv_label_long_mode_t m) {}
int lv_snprintf(char *b, size_t n, const char *f, ...)
{
    va_list ap;
    int r;

    va_start(ap, f);
    r = vsnprintf(b, n, f, ap);
    va_end(ap);
    return r;
}
void *lv_malloc(size_t n) { return malloc(n); }
void lv_free(void *p) { free(p); }
void lv_obj_clean(lv_obj_t *o) { stub_free(S(o)); }
void lv_obj_delete(lv_obj_t *o) { stub_free(S(o)); }
void lv_obj_delete_async(lv_obj_t *o) { S(o)->dead = 1; }
lv_obj_t *lv_layer_top(void) { return (lv_obj_t *)&stub_top; }
lv_obj_t *lv_obj_get_parent(const lv_obj_t *o) { return (lv_obj_t *)S(o)->parent; }
uint32_t lv_obj_get_child_count(const lv_obj_t *o);
lv_obj_t *lv_obj_get_child(const lv_obj_t *o, int32_t n)
{
    if (n < 0)                          /* from the last one, as LVGL's */
        n += (int32_t)lv_obj_get_child_count(o);
    for (int i = 0; i < STUBS; i++)
        if (stub_o[i].live && stub_o[i].parent == S(o) && !n--)
            return (lv_obj_t *)&stub_o[i];
    return 0;
}
uint32_t lv_obj_get_child_count(const lv_obj_t *o)
{
    uint32_t n = 0;

    for (int i = 0; i < STUBS; i++)
        n += stub_o[i].live && stub_o[i].parent == S(o);
    return n;
}
int32_t lv_obj_get_width(const lv_obj_t *o) { return 100; }
int32_t lv_obj_get_height(const lv_obj_t *o) { return 14; }
int32_t lv_font_get_line_height(const lv_font_t *f) { return 14; }
void rtos_recover(const char *why) { exit(1); }    /* LV_ASSERT_MALLOC's */
int32_t lv_text_get_width(const char *t, uint32_t n, const lv_font_t *f, int32_t space) { return (int32_t)n * 8; }
uint32_t lv_display_get_inactive_time(const lv_display_t *d) { return stub_idle_ms; }
lv_display_t *lv_display_get_default(void) { return 0; }
int32_t lv_display_get_horizontal_resolution(const lv_display_t *d) { return 480; }
int32_t lv_display_get_vertical_resolution(const lv_display_t *d) { return 272; }
lv_color_t lv_color_hex(uint32_t c) { lv_color_t r = { 0 }; return r; }
lv_color_t lv_color_black(void) { return lv_color_hex(0); }
void lv_obj_add_flag(lv_obj_t *o, lv_obj_flag_t f) {}
void lv_obj_remove_flag(lv_obj_t *o, lv_obj_flag_t f) {}
void lv_obj_align(lv_obj_t *o, lv_align_t a, int32_t x, int32_t y) {}
void lv_obj_center(lv_obj_t *o) {}
void lv_obj_set_align(lv_obj_t *o, lv_align_t a) {}
void lv_obj_set_pos(lv_obj_t *o, int32_t x, int32_t y) {}
void lv_obj_set_size(lv_obj_t *o, int32_t w, int32_t h) {}
void lv_obj_set_width(lv_obj_t *o, int32_t w) {}
void lv_obj_set_height(lv_obj_t *o, int32_t h) {}
void lv_obj_set_ext_click_area(lv_obj_t *o, int32_t n) {}
void lv_obj_update_layout(const lv_obj_t *o) {}
void lv_obj_set_style_bg_opa(lv_obj_t *o, lv_opa_t v, lv_style_selector_t s) {}
void lv_obj_set_style_bg_color(lv_obj_t *o, lv_color_t v, lv_style_selector_t s) {}
void lv_obj_set_style_text_color(lv_obj_t *o, lv_color_t v, lv_style_selector_t s) {}
void lv_obj_get_coords(const lv_obj_t *o, lv_area_t *a) {}
void lv_draw_line_dsc_init(lv_draw_line_dsc_t *d) {}
void lv_draw_line(lv_layer_t *l, const lv_draw_line_dsc_t *d) {}
void lv_draw_arc_dsc_init(lv_draw_arc_dsc_t *d) {}
void lv_draw_arc(lv_layer_t *l, const lv_draw_arc_dsc_t *d) {}
void lv_draw_triangle_dsc_init(lv_draw_triangle_dsc_t *d) {}
void lv_draw_triangle(lv_layer_t *l, const lv_draw_triangle_dsc_t *d) {}

#endif
