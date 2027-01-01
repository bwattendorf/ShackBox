/* dig_ui.c's waterfall (the CW, RTTY, PSK and NAVTEX pages), row by row.
 * With sound coming in: a row a turn, the others down one. With none (the
 * feed stopped, or every sample the same: the squelch shut, the audio
 * muted): no row, and after half a second the note over it that says so,
 * gone with the first new sound. It drew a row every turn whatever came
 * in, the last one again and again: a waterfall that stood still with
 * nothing to say why (#254).
 *
 * LVGL is stand-ins here: which objects there are, their words, hidden or
 * not. The pixels are the page's own (dig_ui.c's wf_px), the spectrum and
 * the rule the real ones (audio_spec.c, dig_tune.c). */
#include <stdio.h>
#include "rtos.h"
#include "../app/dig_ui.c"

/* ---------------------------------------------------------- stand-ins */

struct obj {
    char text[128];
    int hidden, front;
};
static struct obj objs[64];
static int n_objs;
#define O(o) ((struct obj *)(o))

static lv_obj_t *obj_new(const char *t)
{
    struct obj *o = &objs[n_objs < 63 ? n_objs++ : 63];

    memset(o, 0, sizeof *o);
    snprintf(o->text, sizeof o->text, "%s", t);
    return (lv_obj_t *)o;
}

uint32_t ui_th[UI_ROLES];
uint8_t ui_th_radius;
lv_font_t ui_font_semi_12, ui_font_semi_14, ui_font_bold_16;

lv_obj_t *ui_box(lv_obj_t *p, int x, int y, int w, int h) { return obj_new(""); }
lv_obj_t *ui_text(lv_obj_t *p, const lv_font_t *f, uint32_t c, const char *t) { return obj_new(t); }
void ui_panel_style(lv_obj_t *o, int radius, uint32_t fill, uint32_t top, uint32_t edge) {}
void ui_tile_style(lv_obj_t *o, enum ui_tile_look look) {}
void ui_return_icon(lv_obj_t *o) {}

lv_obj_t *lv_canvas_create(lv_obj_t *p) { return obj_new("(canvas)"); }
void lv_canvas_set_buffer(lv_obj_t *o, void *buf, int32_t w, int32_t h, lv_color_format_t cf) {}
void lv_label_set_text(lv_obj_t *o, const char *t) { snprintf(O(o)->text, sizeof O(o)->text, "%s", t); }
void lv_label_set_long_mode(lv_obj_t *o, lv_label_long_mode_t m) {}
void lv_obj_add_flag(lv_obj_t *o, lv_obj_flag_t f) { if (f & LV_OBJ_FLAG_HIDDEN) O(o)->hidden = 1; }
void lv_obj_remove_flag(lv_obj_t *o, lv_obj_flag_t f) { if (f & LV_OBJ_FLAG_HIDDEN) O(o)->hidden = 0; }
void lv_obj_move_to_index(lv_obj_t *o, int32_t index) { O(o)->front = index == -1; }
void lv_obj_align(lv_obj_t *o, lv_align_t a, int32_t x, int32_t y) {}
void lv_obj_align_to(lv_obj_t *o, const lv_obj_t *base, lv_align_t a, int32_t x, int32_t y) {}
void lv_obj_center(lv_obj_t *o) {}
void lv_obj_set_pos(lv_obj_t *o, int32_t x, int32_t y) {}
void lv_obj_set_x(lv_obj_t *o, int32_t x) {}
void lv_obj_set_width(lv_obj_t *o, int32_t w) {}
void lv_obj_set_ext_click_area(lv_obj_t *o, int32_t n) {}
void lv_obj_invalidate(const lv_obj_t *o) {}
void lv_obj_get_coords(const lv_obj_t *o, lv_area_t *a) { memset(a, 0, sizeof *a); }
void lv_obj_set_style_bg_opa(lv_obj_t *o, lv_opa_t v, lv_style_selector_t s) {}
void lv_obj_set_style_bg_color(lv_obj_t *o, lv_color_t v, lv_style_selector_t s) {}
void lv_obj_set_style_pad_left(lv_obj_t *o, int32_t v, lv_style_selector_t s) {}
void lv_obj_set_style_pad_right(lv_obj_t *o, int32_t v, lv_style_selector_t s) {}
lv_event_dsc_t *lv_obj_add_event_cb(lv_obj_t *o, lv_event_cb_t cb, lv_event_code_t code, void *ud) { return 0; }
void *lv_event_get_user_data(lv_event_t *e) { return 0; }
lv_indev_t *lv_indev_active(void) { return 0; }
void lv_indev_get_point(const lv_indev_t *i, lv_point_t *p) { p->x = p->y = 0; }
int32_t lv_text_get_width(const char *t, uint32_t n, const lv_font_t *f, int32_t space) { return (int32_t)n * 7; }
lv_display_t *lv_display_get_default(void) { return 0; }
int32_t lv_display_get_horizontal_resolution(const lv_display_t *d) { return 480; }
lv_color_t lv_color_hex(uint32_t c) { lv_color_t r = { 0 }; return r; }
int lv_snprintf(char *b, size_t n, const char *f, ...)
{
    va_list ap;
    int r;

    va_start(ap, f);
    r = vsnprintf(b, n, f, ap);
    va_end(ap);
    return r;
}

/* the radio, the heap, the decoder's text */
int kit_rx_get(int rx, struct kit_rx *out)
{
    memset(out, 0, sizeof *out);
    out->up = out->open = 1;
    out->hz = 517000;
    out->mode = KIT_USB;
    return 0;
}
const char *kit_mode_name(int mode) { return "USB"; }
static int no_room;
void *page_mem_take(size_t n, const char *what) { return no_room ? 0 : pvPortMalloc(n); }
uint32_t dig_rx_text(char *out, int cap, uint32_t seen) { return seen; }

/* ------------------------------------------- the audio the page is given */

static int16_t newest[AUDIO_SPEC_N];
static uint32_t heard = 12345;          /* samples so far: some before the page opened */
static unsigned seed = 7;

uint32_t dig_rx_audio(int16_t *out, int n)
{
    memcpy(out, newest + AUDIO_SPEC_N - n, (size_t)n * sizeof *out);
    return heard;
}

/* 100 ms more of the 8 kHz audio: noise to +-@amp, or every sample @dc */
static void sound(int amp, int dc)
{
    for (int i = 0; i < AUDIO_SPEC_N; i++) {
        seed = seed * 1103515245u + 12345u;
        newest[i] = (int16_t)(dc + (amp ? (int)(seed >> 16) % (2 * amp + 1) - amp : 0));
    }
    heard += 800;
}

/* ---------------------------------------------------------------- the page */

#define ROW_BYTES (DIG_UI_WF_W * sizeof(uint16_t))
static struct dig_page page;
static uint16_t before[DIG_UI_WF_H * DIG_UI_WF_W];

static struct obj *note(void)
{
    for (int i = 0; i < n_objs; i++)
        if (!strcmp(objs[i].text, tr(STR_DIG_NO_AUDIO)))
            return &objs[i];
    return 0;
}

static int shows_note(void)
{
    return note() && !note()->hidden;
}

/* the waterfall's next turn (100 ms later): 1 a row came on top and the
 * others went down one, 0 the pixels are what they were, -1 anything else */
static int turn(void)
{
    int r;

    memcpy(before, wf_px, sizeof before);
    host_rtos_ticks += 100;
    r = dig_page_update(&page);
    CHECK_EQ(r, 1);                     /* a row's turn, sound or none: the levels are fresh (CW's meter) */
    CHECK_EQ(dig_page_update(&page), 0);        /* and not again before its time */
    if (!memcmp(wf_px, before, sizeof before))
        return 0;
    return !memcmp(wf_px + DIG_UI_WF_W, before, sizeof before - ROW_BYTES) ? 1 : -1;
}

static int db_any(void)
{
    for (int k = 0; k < page.bins; k++)
        if (page.db[k])
            return 1;
    return 0;
}

static void open_page(void)
{
    static const char *const scale[4] = { "0", "1", "2", "3 kHz" };

    n_objs = 0;
    dig_page_build(&page, obj_new("(root)"), 22, 0, 3000, scale, 300);
}

int main(void)
{
    int32_t floor10;

    open_page();
    CHECK(wf_px != 0);
    CHECK(note() != 0);
    CHECK(!shows_note());               /* there, and not shown */

    /* sound coming in: a row a turn, each its own; no note */
    for (int i = 0; i < 12; i++) {
        sound(800, 0);
        CHECK_EQ(turn(), 1);
        CHECK(memcmp(wf_px, wf_px + DIG_UI_WF_W, ROW_BYTES) != 0);
        CHECK(!shows_note());
        CHECK(db_any());
    }
    floor10 = page.floor10;
    CHECK(floor10 > 0);

    /* the feed stops (the count stands, the last samples still there): no
     * row is added, and after DIG_QUIET_ROWS turns the note says so */
    for (int i = 1; i <= DIG_QUIET_ROWS + 4; i++) {
        CHECK_EQ(turn(), 0);
        CHECK_EQ(shows_note(), i >= DIG_QUIET_ROWS);
        CHECK(!db_any());               /* silence's levels, */
        CHECK_EQ(page.floor10, floor10);        /* the floor where the sound left it */
    }
    CHECK(note() && note()->front);     /* over the page's marker lines */

    /* sound again: the note goes at once, the rows go on */
    sound(800, 0);
    CHECK_EQ(turn(), 1);
    CHECK(!shows_note());
    CHECK(db_any());

    /* samples still coming, every one 0 (the squelch shut): the same */
    for (int i = 1; i <= DIG_QUIET_ROWS + 2; i++) {
        sound(0, 0);
        CHECK_EQ(turn(), 0);
        CHECK_EQ(shows_note(), i >= DIG_QUIET_ROWS);
    }
    sound(800, 0);
    CHECK_EQ(turn(), 1);
    CHECK(!shows_note());
    /* or every one the same other value */
    for (int i = 1; i <= DIG_QUIET_ROWS; i++) {
        sound(0, -3);
        CHECK_EQ(turn(), 0);
    }
    CHECK(shows_note());

    /* the quietest sound there is (a count or two) is sound: rows, no note */
    for (int i = 0; i < DIG_QUIET_ROWS + 2; i++) {
        sound(1, 0);
        CHECK(turn() != 0);
        CHECK(!shows_note());
    }

    /* a short gap (a retune's mute): rows wait, no note comes and goes */
    sound(800, 0);
    CHECK_EQ(turn(), 1);
    for (int i = 1; i < DIG_QUIET_ROWS; i++) {
        sound(0, 0);
        CHECK_EQ(turn(), 0);
        CHECK(!shows_note());
    }
    sound(800, 0);
    CHECK_EQ(turn(), 1);
    CHECK(!shows_note());

    /* closed and opened again while nothing comes in: said again, after its half second */
    dig_page_closed(&page);
    CHECK(wf_px == 0);
    open_page();
    CHECK(!shows_note());
    for (int i = 1; i <= DIG_QUIET_ROWS; i++) {
        host_rtos_ticks += 100;
        CHECK_EQ(dig_page_update(&page), 1);
    }
    CHECK(shows_note());
    dig_page_closed(&page);

    /* no room for the waterfall's pixels: its own note stands in its place,
     * no second one; the turns go on (the levels, for a touch) */
    no_room = 1;
    open_page();
    CHECK(wf_px == 0);
    CHECK(note() == 0);
    for (int i = 0; i < DIG_QUIET_ROWS + 2; i++) {
        host_rtos_ticks += 100;
        CHECK_EQ(dig_page_update(&page), 1);
    }
    sound(800, 0);
    host_rtos_ticks += 100;
    CHECK_EQ(dig_page_update(&page), 1);
    CHECK(db_any());
    dig_page_closed(&page);
    return check_done("test_dig_ui");
}
