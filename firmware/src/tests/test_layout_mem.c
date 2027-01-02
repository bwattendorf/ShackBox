/* ui/layout.c's parse (the file's text copied, its JSON tree) taken from
 * the counted heap only while a screen is built, and all of it given back
 * whatever the build's end: built, a JSON mistake, a widget mistake. With
 * no room, the build is refused with the reason and nothing is made (the
 * screen shown stays, radio_ui_layout). Built with AddressSanitizer: a
 * widget or ui_layout_update reading the parse after it went back is a
 * use after free. LVGL and the widgets are stand-ins here that copy what
 * they are given, as LVGL's labels do. */
#include "rtos.h"
#include "../ui/layout.c"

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

/* ---- stand-ins: objects are cells of one array; texts are copied */
struct cell {
    char text[48];
    int hidden;
};
static int n_flags;                     /* HIDDEN set or cleared: the widget drawn again */
static struct cell cells[256];
static int n_cells, n_screens;
static char said[16][48];               /* every text given to a widget, in order */
static int n_said;

/* @s has @sub in it */
static int has(const char *s, const char *sub)
{
    for (; *s; s++) {
        int i = 0;

        while (sub[i] && s[i] == sub[i])
            i++;
        if (!sub[i])
            return 1;
    }
    return !sub[0];
}

static lv_obj_t *cell(const char *text)
{
    struct cell *c = &cells[n_cells < 255 ? n_cells++ : 255];

    format(c->text, (int)(sizeof c->text), "%s", text ? text : "");
    c->hidden = 0;
    if (text && text[0] && n_said < 16)
        format(said[n_said++], (int)(sizeof said[0]), "%s", text);
    return (lv_obj_t *)c;
}

lv_font_t ui_font_bold_16, ui_font_bold_18, ui_font_bold_28, ui_font_semi_10, ui_font_semi_12, ui_font_semi_14;
const lv_font_t ui_font_freq_36;
uint32_t ui_th[UI_ROLES];

lv_color_t lv_color_hex(uint32_t c)
{
    lv_color_t r = { (uint8_t)c, (uint8_t)(c >> 8), (uint8_t)(c >> 16) };

    return r;
}
void *lv_event_get_user_data(lv_event_t *e) { (void)e; return 0; }
int32_t lv_font_get_line_height(const lv_font_t *f) { (void)f; return 16; }
char *lv_label_get_text(const lv_obj_t *o) { return ((struct cell *)o)->text; }
void lv_label_set_long_mode(lv_obj_t *o, lv_label_long_mode_t m) { (void)o, (void)m; }
void lv_label_set_text(lv_obj_t *o, const char *t)
{
    format(((struct cell *)o)->text, (int)(sizeof cells[0].text), "%s", t);
}
lv_event_dsc_t *lv_obj_add_event_cb(lv_obj_t *o, lv_event_cb_t cb, lv_event_code_t f, void *u)
{
    (void)o, (void)cb, (void)f, (void)u;
    return 0;
}
void lv_obj_add_flag(lv_obj_t *o, lv_obj_flag_t f)
{
    if (f & LV_OBJ_FLAG_HIDDEN)
        ((struct cell *)o)->hidden = 1, n_flags++;
}
void lv_obj_remove_flag(lv_obj_t *o, lv_obj_flag_t f)
{
    if (f & LV_OBJ_FLAG_HIDDEN)
        ((struct cell *)o)->hidden = 0, n_flags++;
}
bool lv_obj_has_flag(const lv_obj_t *o, lv_obj_flag_t f)
{
    return f == LV_OBJ_FLAG_HIDDEN && ((const struct cell *)o)->hidden;
}
void lv_obj_align(lv_obj_t *o, lv_align_t a, int32_t x, int32_t y) { (void)o, (void)a, (void)x, (void)y; }
lv_obj_t *lv_obj_create(lv_obj_t *parent)
{
    n_screens += !parent;
    return cell(0);
}
void lv_obj_delete(lv_obj_t *o) { (void)o; }
lv_style_value_t lv_obj_get_style_prop(const lv_obj_t *o, lv_part_t p, lv_style_prop_t q)
{
    lv_style_value_t v = { .ptr = &ui_font_semi_14 };

    (void)o, (void)p, (void)q;
    return v;
}
void lv_obj_set_ext_click_area(lv_obj_t *o, int32_t s) { (void)o, (void)s; }
void lv_obj_set_height(lv_obj_t *o, int32_t h) { (void)o, (void)h; }
void lv_obj_set_width(lv_obj_t *o, int32_t w) { (void)o, (void)w; }
void lv_obj_set_y(lv_obj_t *o, int32_t y) { (void)o, (void)y; }
void lv_obj_set_style_bg_color(lv_obj_t *o, lv_color_t c, lv_style_selector_t s) { (void)o, (void)c, (void)s; }
void lv_obj_set_style_bg_grad_color(lv_obj_t *o, lv_color_t c, lv_style_selector_t s) { (void)o, (void)c, (void)s; }
void lv_obj_set_style_bg_opa(lv_obj_t *o, lv_opa_t v, lv_style_selector_t s) { (void)o, (void)v, (void)s; }
void lv_obj_set_style_border_width(lv_obj_t *o, int32_t v, lv_style_selector_t s) { (void)o, (void)v, (void)s; }
void lv_obj_set_style_radius(lv_obj_t *o, int32_t v, lv_style_selector_t s) { (void)o, (void)v, (void)s; }
int lv_strcmp(const char *a, const char *b) { return strcmp(a, b); }
size_t lv_strlcpy(char *d, const char *s, size_t n)
{
    format(d, (int)(n), "%s", s);
    return strlen(s);
}

lv_obj_t *ui_box(lv_obj_t *p, int x, int y, int w, int h) { (void)p, (void)x, (void)y, (void)w, (void)h; return cell(0); }
lv_obj_t *ui_text(lv_obj_t *p, const lv_font_t *f, uint32_t c, const char *t) { (void)p, (void)f, (void)c; return cell(t); }
lv_obj_t *ui_chip_create(lv_obj_t *p, const lv_font_t *f, int x, int y, int w, int h, const char *t)
{
    (void)p, (void)f, (void)x, (void)y, (void)w, (void)h;
    return cell(t);
}
void ui_chip_set_look(lv_obj_t *o, enum ui_chip_look l) { (void)o, (void)l; }
void ui_chip_set_text(lv_obj_t *o, const char *t) { lv_label_set_text(o, t); }
lv_obj_t *ui_freq_create(lv_obj_t *p, int x, int y) { (void)p, (void)x, (void)y; return cell(0); }
void ui_freq_set(lv_obj_t *o, uint32_t hz) { (void)o, (void)hz; }
void ui_freq_set_tx(lv_obj_t *o, bool on) { (void)o, (void)on; }
void ui_freq_set_step(lv_obj_t *o, uint32_t s) { (void)o, (void)s; }
lv_obj_t *ui_meter_create(lv_obj_t *p, int x, int y) { (void)p, (void)x, (void)y; return cell(0); }
void ui_meter_set(lv_obj_t *o, const struct ui_meter *m) { (void)o, (void)m; }
void ui_meter_set_compact(lv_obj_t *o) { (void)o; }
void ui_meter_set_needle(lv_obj_t *o) { (void)o; }
void ui_panel_style(lv_obj_t *o, int r, uint32_t f, uint32_t t, uint32_t e) { (void)o, (void)r, (void)f, (void)t, (void)e; }
lv_obj_t *ui_scope_create(lv_obj_t *p, int y) { (void)p, (void)y; return cell(0); }
void ui_scope_set_geometry(lv_obj_t *o, int y, int h, int e) { (void)o, (void)y, (void)h, (void)e; }
void ui_screen_style(lv_obj_t *o) { (void)o; }
lv_obj_t *ui_smeter_create(lv_obj_t *p, int x, int y) { (void)p, (void)x, (void)y; return cell(0); }
void ui_smeter_set(lv_obj_t *o, int db) { (void)o, (void)db; }
lv_obj_t *ui_softkeys_create_right(lv_obj_t *p, int count, int slots, ui_softkey_cb cb)
{
    (void)p, (void)count, (void)slots, (void)cb;
    return cell(0);
}
void ui_softkeys_enable(lv_obj_t *o, int i, bool e) { (void)o, (void)i, (void)e; }
void ui_softkeys_hold(lv_obj_t *o, int i, ui_softkey_cb cb) { (void)o, (void)i, (void)cb; }
void ui_softkeys_names_only(lv_obj_t *o) { (void)o; }
void ui_softkeys_set(lv_obj_t *o, int i, const char *name, const char *value, bool active)
{
    (void)o, (void)i, (void)active;
    cell(name);
    cell(value);
}
lv_obj_t *ui_status_bar_create(lv_obj_t *p) { (void)p; return cell(0); }
void ui_status_bar_set(lv_obj_t *o, const struct ui_status *s) { (void)o, (void)s; }

/* ---- the app */
static const char *const binds[] = { "mode" };
static const char *const actions[] = { "menu" };
static int gets;
static const char *value = "USB";
static bool enabled = true;

static void get(int bind, struct ui_value *v)
{
    (void)bind;
    gets++;
    v->text = value;
    v->enabled = enabled;
}

static void act(int action)
{
    (void)action;
}

static const struct ui_layout_app app_ = { binds, 1, actions, 1, get, act };

static const char good[] =
    "{ // a screen of each kind of widget that takes a text\n"
    "  \"colors\": { \"sky\": \"#40C0FF\" },\n"
    "  \"styles\": { \"big\": { \"font\": \"bold_18\" } },\n"
    "  \"main\": [\n"
    "    { \"type\": \"label\", \"x\": 1, \"y\": 2, \"text\": \"HELLO\", \"color\": \"sky\", \"style\": \"big\" },\n"
    "    { \"type\": \"label\", \"x\": 1, \"y\": 20, \"text\": \"\", \"bind\": \"mode\" },\n"
    "    { \"type\": \"chip\", \"x\": 1, \"y\": 40, \"text\": \"NB\", \"tap\": \"menu\" },\n"
    "    { \"type\": \"softkeys\", \"keys\": [ { \"name\": \"AGC\", \"text\": \"FAST\" } ] },\n"
    "  ],\n"
    "}\n";

static void fresh(void)
{
    n_cells = n_screens = n_said = gets = 0;
}

/* built, and everything it took back; the widgets have their own texts */
static void test_built(void)
{
    char err[96];
    size_t used = host_heap_used;
    int blocks = host_heap_blocks;
    lv_obj_t *scr;

    fresh();
    scr = ui_layout_build(good, &app_, err, sizeof err);
    CHECK(scr != 0);
    CHECK_STR(err, "");
    CHECK_EQ(host_heap_used, used);
    CHECK_EQ(host_heap_blocks, blocks);
    CHECK_EQ(n_screens, 1);
    CHECK_STR(said[0], "HELLO");
    CHECK_STR(said[1], "NB");
    CHECK_STR(said[2], "AGC");
    CHECK_STR(said[3], "FAST");
    /* the bound label is given its value after the parse went back */
    CHECK(gets > 0);
    ui_layout_update();
    CHECK_EQ(host_heap_used, used);
    /* and again: the second build takes and gives back as the first */
    CHECK(ui_layout_build(good, &app_, err, sizeof err) != 0);
    CHECK_EQ(host_heap_used, used);
    CHECK_EQ(host_heap_blocks, blocks);
}

/* a panel and a chip, updated in every tick: shown or hidden only when that
 * changes, as LVGL draws all of it again each time */
static void test_shown_once(void)
{
    static const char two[] =
        "{ \"main\": [\n"
        "  { \"type\": \"panel\", \"x\": 0, \"y\": 0, \"w\": 480, \"h\": 100, \"bind\": \"mode\", \"children\": [] },\n"
        "  { \"type\": \"chip\", \"x\": 1, \"y\": 140, \"bind\": \"mode\" },\n"
        "] }\n";
    char err[96];

    fresh();
    CHECK(ui_layout_build(two, &app_, err, sizeof err) != 0);
    CHECK_STR(err, "");
    n_flags = 0;
    for (int i = 0; i < 10; i++)
        ui_layout_update();
    CHECK_EQ(n_flags, 0);
    value = "";                         /* no text: the chip goes, once */
    for (int i = 0; i < 10; i++)
        ui_layout_update();
    CHECK_EQ(n_flags, 1);
    enabled = false;                    /* ... the panel */
    for (int i = 0; i < 10; i++)
        ui_layout_update();
    CHECK_EQ(n_flags, 2);
    value = "USB", enabled = true;      /* both back */
    for (int i = 0; i < 10; i++)
        ui_layout_update();
    CHECK_EQ(n_flags, 4);
}

/* a mistake in the JSON, or in a widget: refused, the parse given back */
static void test_refused(void)
{
    char err[96];
    size_t used = host_heap_used;

    fresh();
    CHECK(ui_layout_build("{ \"main\": [ { \"type\": ", &app_, err, sizeof err) == 0);
    CHECK(has(err, "line"));
    CHECK_EQ(host_heap_used, used);
    CHECK_EQ(n_screens, 0);
    CHECK(ui_layout_build("{ \"main\": [ { \"type\": \"lable\" } ] }", &app_, err, sizeof err) == 0);
    CHECK(has(err, "unknown type"));
    CHECK_EQ(host_heap_used, used);
    CHECK(ui_layout_build("{ \"colors\": {} }", &app_, err, sizeof err) == 0);
    CHECK(has(err, "main"));
    CHECK_EQ(host_heap_used, used);
}

/* no room in the heap (its margin kept for the rest): refused before
 * anything is made, the malloc-failed hook never reached; with the room
 * back it builds */
static void test_no_room(void)
{
    char err[96];
    size_t used = host_heap_used;
    void *fill = pvPortMalloc(HOST_HEAP - host_heap_used - HEAP_MARGIN - sizeof(struct parse));

    CHECK(fill != 0);
    fresh();
    CHECK(ui_layout_build(good, &app_, err, sizeof err) == 0);
    CHECK(has(err, "no memory"));
    CHECK_EQ(n_screens, 0);
    CHECK_EQ(n_cells, 0);
    CHECK_EQ(host_heap_full, 0);
    vPortFree(fill);
    CHECK_EQ(host_heap_used, used);
    CHECK(ui_layout_build(good, &app_, err, sizeof err) != 0);
    CHECK_EQ(host_heap_used, used);
}

int main(void)
{
    test_built();
    test_shown_once();
    test_refused();
    test_no_room();
    return check_done("layout_mem");
}
