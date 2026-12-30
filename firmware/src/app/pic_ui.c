/* The PICTURE page: see pic_ui.h */
#include <string.h>
#include "menu_ui.h"
#include "pic.h"
#include "pic_ui.h"
#include "popup.h"
#include "sd_text.h"
#include "theme.h"
#include "sd_paths.h"
#include "tz_clock.h"
#include "lang.h"

#define KEYS_X   (LV_HOR_RES - 70)
#define TOP      3                      /* no title bar: the picture needs its room */
#define KEY_H    36
#define KEY_Y(n) (TOP + (KEY_H + 4) * (n))
#define INFO_X   (3 + PIC_LIVE_W + 5)   /* the live picture's facts, up to the keys */
#define INFO_W   (KEYS_X - INFO_X - 3)
#define COLS     3
#define CARD_W   132
#define CARD_H   118
#define NAV_W    64                     /* the zoomed picture's outline, at most */
#define NAV_H    48
#define DRAG_MIN 6                      /* pixels: less is a touch */

enum { LIVE, HISTORY, VIEWER, VIEWS };

static struct {
    lv_obj_t *root, *body[VIEWS];
    void (*exit)(void);
    int view, from;                     /* shown; the viewer was opened from */
    int sel, top;                       /* in the list; the first card's, a multiple of COLS */
    unsigned list_seq, draw_seq;
    struct pic_status s;
    /* LIVE */
    lv_obj_t *live, *tile, *state, *note, *error, *facts, *fact[4], *percent, *parts, *bar, *file, *cap_text;
    lv_image_dsc_t live_dsc;
    /* HISTORY */
    lv_obj_t *card[PIC_THUMB_N], *thumb[PIC_THUMB_N], *what[PIC_THUMB_N], *who[PIC_THUMB_N], *when[PIC_THUMB_N],
        *got[PIC_THUMB_N], *none;
    lv_image_dsc_t thumb_dsc[PIC_THUMB_N];
    /* VIEWER */
    lv_obj_t *frame, *image, *shown, *line, *zoom_text, *nav, *nav_part;
    lv_image_dsc_t view_dsc;
    int zoom, cx, cy, dx, dy;           /* asked for; dragged by, so far */
    /* DELETE */
    lv_obj_t *sure;                     /* the question, over the page; 0 none */
    char del_name[13];
    unsigned deleted;
} p;

static void set_text(lv_obj_t *o, const char *t)
{
    if (strcmp(lv_label_get_text(o), t))
        lv_label_set_text(o, t);
}

static void show(lv_obj_t *o, int on)
{
    if (on == !lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN))
        return;
    if (on)
        lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}

/* @o shows @px, @w x @h in rows of @stride pixels, as they are now */
static void set_image(lv_obj_t *o, lv_image_dsc_t *d, const uint16_t *px, int w, int h, int stride)
{
    if (d->data != (const uint8_t *)px || (int)d->header.w != w || (int)d->header.h != h) {
        memset(d, 0, sizeof *d);
        d->header.magic = LV_IMAGE_HEADER_MAGIC;
        d->header.cf = LV_COLOR_FORMAT_RGB565;
        d->header.w = (uint32_t)w;
        d->header.h = (uint32_t)h;
        d->header.stride = (uint32_t)stride * 2;
        d->data_size = (uint32_t)(stride * h * 2);
        d->data = (const uint8_t *)px;
        lv_image_set_src(o, d);
    }
    lv_image_cache_drop(d);
    show(o, 1);
    lv_obj_invalidate(o);
}

/* ------------------------------------------------------------ the views */

/* the buffer is about to hold something else: nothing drawn from it until
 * it does (update) */
/* a file's name without ".JPG": how long */
static int stem(const char *name)
{
    int n = 0;

    while (name[n] && name[n] != '.')
        n++;
    return n;
}

static void hide_pixels(void)
{
    show(p.live, 0);
    show(p.tile, 0);
    show(p.image, 0);
    for (int i = 0; i < PIC_THUMB_N; i++)
        show(p.thumb[i], 0);
}

static void ask(void)
{
    struct pic_file f;

    if (p.view == LIVE)
        pic_ask(PIC_LIVE, 0);
    else if (p.view == HISTORY)
        pic_ask_thumbs(p.top);
    else if (!pic_list(p.sel, &f))
        pic_ask_view(f.name, p.zoom, p.cx, p.cy);
}

static void go(int view)
{
    p.view = view;
    for (int i = 0; i < VIEWS; i++)
        show(p.body[i], i == view);
    hide_pixels();
    p.draw_seq = p.s.draw_seq - 1;
    ask();
}

static void pick(int i)
{
    int top;

    if (i >= p.s.n)
        i = p.s.n - 1;
    if (i < 0)
        i = 0;
    p.sel = i;
    top = p.top;
    if (p.sel < top)
        top = p.sel - p.sel % COLS;
    while (p.sel >= top + PIC_THUMB_N)
        top += COLS;
    if (top != p.top) {
        p.top = top;
        if (p.view == HISTORY)
            ask();
    }
}

static void centre_view(void)
{
    p.zoom = 0;
    p.cx = p.cy = p.dx = p.dy = 0;
    lv_obj_set_pos(p.image, 0, 0);
}

static void open_viewer(void)
{
    if (p.sel >= p.s.n) {
        menu_ui_note(tr(STR_PIC_PICTURE_NOTHING_TO_VIEW));
        return;
    }
    centre_view();
    set_text(p.shown, "");
    set_text(p.line, "");
    p.from = p.view;
    go(VIEWER);
}

/* the viewer: the file before or after */
static void step_view(int by)
{
    int was = p.sel;

    pick(p.sel + by);
    if (p.sel == was)
        return;
    centre_view();
    ask();
}

/* ------------------------------------------------------------ the keys */

static void on_history(lv_event_t *e)
{
    (void)e;
    go(HISTORY);
}

static void on_live(lv_event_t *e)
{
    (void)e;
    go(LIVE);
}

static void on_view(lv_event_t *e)
{
    (void)e;
    open_viewer();
}

static void on_close(lv_event_t *e)
{
    (void)e;
    go(p.from == VIEWER ? HISTORY : p.from);
}

static void on_capture(lv_event_t *e)
{
    (void)e;
    pic_set_capture((p.s.capture + 1) % 3);     /* FAST, ANY, OFF */
}

static void on_up(lv_event_t *e)
{
    (void)e;
    if (p.view == VIEWER)
        step_view(-1);
    else
        pick(p.sel - COLS);
}

static void on_down(lv_event_t *e)
{
    (void)e;
    if (p.view == VIEWER)
        step_view(1);
    else
        pick(p.sel + COLS);
}

static void on_card(lv_event_t *e)
{
    int i = p.top + (int)(intptr_t)lv_event_get_user_data(e);

    if (i == p.sel && i < p.s.n)
        open_viewer();                  /* a second touch */
    else
        pick(i);
}

/* ------------------------------------------------------------ DELETE */

static void sure_close(void)
{
    if (p.sure)
        lv_obj_delete_async(p.sure);    /* its own key's handler may be running */
    p.sure = 0;
}

static void on_sure(lv_event_t *e)      /* 0 the one, 1 every RAW file, 2 nothing */
{
    int what = (int)(intptr_t)lv_event_get_user_data(e);

    if (!p.sure)
        return;
    if (what == 0)
        pic_delete(p.del_name);
    else if (what == 1)
        pic_delete_raw();
    sure_close();
}

static void on_delete(lv_event_t *e)
{
    static const uint16_t names[3] = { 0, STR_PIC_ALL_RAW_FILES, STR_PIC_CANCEL };
    struct pic_file f;
    lv_obj_t *b;

    (void)e;
    if (p.sure)
        return;
    if (pic_list(p.sel, &f)) {
        menu_ui_note(tr(STR_PIC_NOTHING_RECEIVED_YET));
        return;
    }
    memcpy(p.del_name, f.name, sizeof p.del_name);
    p.sure = ui_box(p.root, 0, 0, LV_HOR_RES, LV_VER_RES - UI_PAGE_TOP);        /* over all keys */
    lv_obj_set_style_bg_opa(p.sure, LV_OPA_70, 0);
    lv_obj_set_style_bg_color(p.sure, ui_c(0x000000), 0);
    lv_obj_add_flag(p.sure, LV_OBJ_FLAG_CLICKABLE);
    b = ui_box(p.sure, (LV_HOR_RES - 280) / 2, 24, 280, 194);
    ui_panel_style(b, 6, UI_PANEL, UI_PANEL_HI, UI_AMBER);
    lv_obj_align(ui_text(b, &ui_font_bold_16, UI_FG, tr(STR_PIC_DELETE_FROM_CARD)), LV_ALIGN_TOP_MID, 0, 10);
    for (int i = 0; i < 3; i++) {
        lv_obj_t *k = ui_box(b, 14, 40 + 50 * i, 252, 42);

        ui_tile_style(k, UI_TILE_NORMAL);
        lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
        lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(k, on_sure, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_obj_center(ui_text(k, &ui_font_bold_16, i < 2 ? UI_AMBER : UI_FG, i ? tr_id(names[i]) : p.del_name));
    }
}

/* a deletion has ended: said, and the viewer on the file now there */
static void deleted(void)
{
    struct pic_file f;

    p.deleted = p.s.deleted;
    menu_ui_note(p.s.error ? p.s.note : tr(STR_PIC_DELETED));
    if (p.view != VIEWER)
        return;
    for (int i = 0; !pic_list(i, &f); i++)
        if (!strcmp(f.name, p.s.view_name))
            return;                     /* not the one shown */
    if (!p.s.n) {
        go(HISTORY);
        return;
    }
    centre_view();
    ask();
}

/* fitted, 1x, 2x, 4x; 1x left out for a picture that fits as it is */
static void on_zoom(lv_event_t *e)
{
    (void)e;
    if (p.s.view != PIC_V_IMAGE)
        return;
    if (!p.zoom) {
        p.zoom = p.s.pic_w <= PIC_W && p.s.pic_h <= PIC_H ? 2 : 1;
        p.cx = p.s.pic_w / 2;
        p.cy = p.s.pic_h / 2;
    } else {
        p.zoom = p.zoom == 4 ? 0 : 2 * p.zoom;
    }
    ask();
}

/* the zoomed picture dragged: it follows, and is drawn anew where it is let go */
static void on_drag(lv_event_t *e)
{
    lv_event_code_t c = lv_event_get_code(e);
    lv_point_t v;

    if (p.s.view != PIC_V_IMAGE || !p.zoom)
        return;
    if (c == LV_EVENT_PRESSED) {
        p.dx = p.dy = 0;
    } else if (c == LV_EVENT_PRESSING) {
        lv_indev_get_vect(lv_indev_active(), &v);
        p.dx += v.x;
        p.dy += v.y;
        if (LV_ABS(p.dx) + LV_ABS(p.dy) >= DRAG_MIN)
            lv_obj_set_pos(p.image, p.dx, p.dy);
    } else if (LV_ABS(p.dx) + LV_ABS(p.dy) >= DRAG_MIN) {       /* let go */
        p.cx = p.s.view_x + p.s.view_sw / 2 - p.dx / p.zoom;
        p.cy = p.s.view_y + p.s.view_sh / 2 - p.dy / p.zoom;
        p.cx = LV_CLAMP(0, p.cx, p.s.pic_w);
        p.cy = LV_CLAMP(0, p.cy, p.s.pic_h);
        ask();
    }
}

static void on_return(lv_event_t *e)
{
    (void)e;
    if (!pic_ui_back() && p.exit)
        p.exit();
}

static lv_obj_t *key(int view, int n, lv_event_cb_t cb)
{
    lv_obj_t *k = ui_box(p.body[view], KEYS_X, KEY_Y(n), 64, KEY_H);

    ui_tile_style(k, cb ? UI_TILE_NORMAL : UI_TILE_OFF);
    if (cb) {
        lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
        lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, 0);
    }
    return k;
}

static void return_key(int view)
{
    lv_obj_t *k = key(view, 0, on_return);

    lv_obj_set_pos(k, KEYS_X, UI_PAGE_RETURN_Y);
    lv_obj_set_height(k, UI_POPUP_RETURN_H);
    ui_return_icon(k);
}

static void word(lv_obj_t *k, const char *t)
{
    lv_obj_center(ui_text(k, &ui_font_semi_14, UI_FG, t));
}

/* a key with a small name and its value: the value's label */
static lv_obj_t *named(lv_obj_t *k, const char *name)
{
    lv_obj_t *l = ui_text(k, &ui_font_semi_12, UI_DIM, name), *v = ui_text(k, &ui_font_bold_16, UI_FG, "");

    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 1);
    lv_obj_align(v, LV_ALIGN_BOTTOM_MID, 0, -1);
    return v;
}

static void arrows(int view)
{
    lv_obj_center(ui_text(key(view, 2, on_up), &ui_font_bold_28, UI_FG, "\xE2\x96\xB2"));
    lv_obj_center(ui_text(key(view, 3, on_down), &ui_font_bold_28, UI_FG, "\xE2\x96\xBC"));
}

/* ------------------------------------------------------------ building */

/* a label of @w pixels at @x, @y, one line, what does not fit cut off */
static lv_obj_t *line(lv_obj_t *in, const lv_font_t *font, uint32_t c, int x, int y, int w)
{
    lv_obj_t *l = ui_text(in, font, c, "");

    lv_obj_set_pos(l, x, y);
    lv_obj_set_width(l, w);
    lv_label_set_long_mode(l, LV_LABEL_LONG_CLIP);
    return l;
}

/* a label in the middle of @in, @y from its top */
static lv_obj_t *middle(lv_obj_t *in, const lv_font_t *font, uint32_t c, int y, int w)
{
    lv_obj_t *l = ui_text(in, font, c, "");

    lv_obj_set_width(l, w);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, y);
    return l;
}

static lv_obj_t *plain(lv_obj_t *in, int x, int y, int w, int h, uint32_t c)
{
    lv_obj_t *o = ui_box(in, x, y, w, h);

    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(o, ui_c(c), 0);
    return o;
}

static void outline(lv_obj_t *o, uint32_t c, int w)
{
    lv_obj_set_style_border_width(o, w, 0);
    lv_obj_set_style_border_color(o, ui_c(c), 0);
}

static void build_live(void)
{
    static const uint16_t names[4] = { STR_PIC_FROM, STR_PIC_TO, STR_PIC_SIZE, STR_PIC_QUALITY };
    lv_obj_t *in = p.body[LIVE], *f = plain(in, 3, TOP, PIC_LIVE_W, PIC_LIVE_H, UI_PANEL);

    p.state = middle(f, &ui_font_bold_16, UI_DIM, 84, PIC_LIVE_W - 16);
    p.note = middle(f, &ui_font_semi_12, UI_DIM, 128, PIC_LIVE_W - 16);
    p.live = lv_image_create(f);
    p.tile = ui_box(f, 0, 0, 16, 16);
    outline(p.tile, UI_CYAN, 2);
    p.error = middle(f, &ui_font_semi_12, UI_RED, PIC_LIVE_H - 20, PIC_LIVE_W);
    lv_obj_set_style_bg_opa(p.error, LV_OPA_80, 0);
    lv_obj_set_style_bg_color(p.error, ui_c(UI_PANEL), 0);

    p.facts = ui_box(in, INFO_X, TOP, INFO_W, PIC_LIVE_H);
    for (int i = 0; i < 4; i++) {
        lv_label_set_text(line(p.facts, &ui_font_semi_12, UI_DIM, 0, 31 * i, INFO_W), tr_id(names[i]));
        p.fact[i] = line(p.facts, &ui_font_semi_14, UI_FG, 0, 31 * i + 13, INFO_W);
    }
    p.percent = line(p.facts, &ui_font_bold_28, UI_GREEN, 0, 130, INFO_W);
    p.parts = line(p.facts, &ui_font_semi_14, UI_DIM, 0, 164, INFO_W);
    plain(p.facts, 0, 184, INFO_W, 6, UI_EDGE);
    p.bar = plain(p.facts, 0, 184, 1, 6, UI_GREEN);
    p.file = line(p.facts, &ui_font_semi_12, UI_DIM, 0, 198, INFO_W);

    word(key(LIVE, 0, on_history), tr(STR_PIC_HISTORY));
    p.cap_text = named(key(LIVE, 1, on_capture), tr(STR_PIC_CAPTURE));
    lv_obj_center(ui_text(key(LIVE, 2, 0), &ui_font_semi_12, UI_FAINT, tr(STR_PIC_TX_LOCKED)));   /* no sending: not a key */
    return_key(LIVE);
}

static void build_history(void)
{
    lv_obj_t *in = p.body[HISTORY];

    for (int i = 0; i < PIC_THUMB_N; i++) {
        lv_obj_t *c = ui_box(in, 3 + i % COLS * (CARD_W + 3), TOP + i / COLS * (CARD_H + 3), CARD_W, CARD_H);

        ui_panel_style(c, 5, UI_PANEL, UI_PANEL, UI_EDGE);
        lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(c, on_card, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        p.card[i] = c;
        p.thumb[i] = lv_image_create(c);
        lv_obj_align(p.thumb[i], LV_ALIGN_TOP_MID, 0, 4);
        p.what[i] = middle(c, &ui_font_semi_14, UI_DIM, 32, CARD_W - 12);
        p.who[i] = line(c, &ui_font_semi_12, UI_FG, 6, CARD_H - 21, 52);
        p.when[i] = line(c, &ui_font_semi_12, UI_DIM, 58, CARD_H - 21, 34);
        p.got[i] = ui_text(c, &ui_font_semi_12, UI_GREEN, "");
        lv_obj_align(p.got[i], LV_ALIGN_TOP_RIGHT, -6, CARD_H - 21);
    }
    p.none = ui_text(in, &ui_font_bold_16, UI_DIM, "");
    lv_obj_align(p.none, LV_ALIGN_CENTER, -35, 0);

    word(key(HISTORY, 0, on_live), tr(STR_PIC_LIVE));
    word(key(HISTORY, 1, on_view), tr(STR_PIC_VIEW));
    arrows(HISTORY);
    word(key(HISTORY, 4, on_delete), tr(STR_PIC_DELETE));
    return_key(HISTORY);
}

static void build_viewer(void)
{
    lv_obj_t *in = p.body[VIEWER], *f = plain(in, 3, TOP, PIC_W, PIC_H, 0x000000);

    lv_obj_add_flag(f, LV_OBJ_FLAG_CLICKABLE);
    p.frame = f;
    lv_obj_add_event_cb(f, on_drag, LV_EVENT_PRESSED, 0);
    lv_obj_add_event_cb(f, on_drag, LV_EVENT_PRESSING, 0);
    lv_obj_add_event_cb(f, on_drag, LV_EVENT_RELEASED, 0);
    lv_obj_add_event_cb(f, on_drag, LV_EVENT_PRESS_LOST, 0);
    p.shown = ui_text(f, &ui_font_semi_12, UI_FG, "");
    lv_obj_set_width(p.shown, PIC_W - 12);
    lv_label_set_long_mode(p.shown, LV_LABEL_LONG_WRAP);
    lv_obj_set_pos(p.shown, 6, 4);
    p.image = lv_image_create(f);
    lv_obj_add_flag(p.image, LV_OBJ_FLAG_IGNORE_LAYOUT);
    p.nav = ui_box(in, 0, TOP + 6, NAV_W, NAV_H);
    outline(p.nav, UI_FG, 1);
    lv_obj_set_style_bg_opa(p.nav, LV_OPA_50, 0);
    lv_obj_set_style_bg_color(p.nav, ui_c(0x000000), 0);
    p.nav_part = ui_box(p.nav, 0, 0, 8, 8);
    outline(p.nav_part, UI_CYAN, 1);
    p.line = line(in, &ui_font_semi_12, UI_DIM, 6, TOP + PIC_H + 3, PIC_W);

    word(key(VIEWER, 0, on_close), tr(STR_PIC_CLOSE));
    p.zoom_text = named(key(VIEWER, 1, on_zoom), tr(STR_PIC_ZOOM));
    arrows(VIEWER);
    word(key(VIEWER, 4, on_delete), tr(STR_PIC_DELETE));
    return_key(VIEWER);
}

void pic_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    (void)top;
    memset(&p, 0, sizeof p);
    p.root = root;
    p.exit = exit;
    p.list_seq = (unsigned)-1;
    for (int i = 0; i < VIEWS; i++)     /* over the title bar */
        p.body[i] = plain(root, 0, 0, LV_HOR_RES, LV_VER_RES - UI_PAGE_TOP, UI_BG0);
    build_live();
    build_history();
    build_viewer();
    pic_status(&p.s);
    p.deleted = p.s.deleted;
    go(LIVE);
}

/* ------------------------------------------------------------ what they show */

static void update_live(void)
{
    static const uint16_t cap[] = { STR_PIC_OFF, STR_PIC_FAST, STR_PIC_ANY };
    const struct pic_status *s = &p.s;
    const struct pic_about *a = &s->live;
    int here = s->mode == PIC_LIVE && pic_pixels() && a->all;
    char t[96], u[32];

    set_text(p.cap_text, tr_id(cap[s->capture >= 0 && s->capture <= 2 ? s->capture : 0]));
    lv_obj_set_style_text_color(p.cap_text, ui_c(s->capture == PIC_CAP_OFF ? UI_FAINT : UI_CYAN), 0);
    set_text(p.error, s->error ? s->note : "");
    show(p.error, s->error != 0);
    show(p.facts, a->all != 0);
    show(p.state, !here);
    show(p.note, !here);
    if (!here) {
        sd_text_bytes(u, sizeof u, s->fast_bytes + s->simple_bytes);
        if (!s->open)
            lv_snprintf(t, sizeof t, tr(STR_PIC_NO_CARD_NOTHING_CAN));
        else if (s->capture == PIC_CAP_OFF)
            lv_snprintf(t, sizeof t, tr(STR_PIC_CAPTURE_OFF));
        else if (s->in_call)
            lv_snprintf(t, sizeof t, s->capturing ? tr(STR_PIC_RX_DATA_KEPT) : tr(STR_PIC_RX_DATA), s->from[0] ? s->from : "?", u);
        else
            lv_snprintf(t, sizeof t, tr(STR_PIC_LISTENING_FOR_D_STAR));
        set_text(p.state, t);
        lv_obj_set_style_text_color(p.state, ui_c(s->capturing ? UI_GREEN : s->in_call ? UI_FG : UI_DIM), 0);
        sdp_path(SDP_PICTURE, SDP_AT_WRITE, u, sizeof u);
        lv_snprintf(t, sizeof t, tr(STR_PIC_CALLS_WITH_DATA_GO), u);
        set_text(p.note, s->no_buffer ? tr(STR_PIC_NO_MEMORY_TO_SHOW) : t);
    }
    if (a->all) {
        int c = a->got * 100 / a->all;

        set_text(p.fact[0], a->my[0] ? a->my : "-");
        set_text(p.fact[1], a->to[0] ? a->to : "-");
        lv_snprintf(t, sizeof t, "%d x %d", s->live_w, s->live_h);
        set_text(p.fact[2], t);
        set_text(p.fact[3], s->live_quality < 50 ? tr(STR_PIC_LOW) : s->live_quality == 50 ? tr(STR_PIC_STANDARD) : tr(STR_PIC_HIGH));
        lv_snprintf(t, sizeof t, "%d%%", c);
        set_text(p.percent, t);
        lv_snprintf(t, sizeof t, "%d / %d", a->got, a->all);
        set_text(p.parts, t);
        lv_obj_set_width(p.bar, LV_MAX(1, INFO_W * a->got / a->all));
        for (int i = 0; i < 2; i++) {   /* over, with parts missing */
            uint32_t k = s->live_on || a->got == a->all ? UI_GREEN : UI_AMBER;

            if (i)
                lv_obj_set_style_bg_color(p.bar, ui_c(k), 0);
            else
                lv_obj_set_style_text_color(p.percent, ui_c(k), 0);
        }
        lv_snprintf(t, sizeof t, "%.8s", s->live_name);
        set_text(p.file, s->live_on ? tr(STR_PIC_RECEIVING) : t);
        lv_obj_set_style_text_color(p.file, ui_c(s->live_on ? UI_GREEN : UI_DIM), 0);
    }
    if (!here) {
        show(p.live, 0);
        show(p.tile, 0);
        return;
    }
    if (p.draw_seq == s->draw_seq)
        return;
    p.draw_seq = s->draw_seq;
    set_image(p.live, &p.live_dsc, pic_pixels(), PIC_LIVE_W, PIC_LIVE_H, PIC_LIVE_W);
    show(p.tile, s->live_on && s->live_w);
    if (s->live_on && s->live_w) {
        int side = 16 * PIC_LIVE_W / s->live_w;

        lv_obj_set_size(p.tile, side + 2, side + 2);
        lv_obj_set_pos(p.tile, s->live_x * side - 1, s->live_y * side - 1);
    }
}

/* "2026-12-29 14:01 UTC" as the clock's hour here: "15:01", or "" */
static void hour(char *out, int size, const char *when)
{
    int m;

    out[0] = 0;
    if (strlen(when) < 16 || when[13] != ':')
        return;
    m = ((when[11] - '0') * 10 + when[12] - '0') * 60 + (when[14] - '0') * 10 + when[15] - '0';
    m = ((m + tz_clock_offset_q() * 15) % 1440 + 1440) % 1440;
    lv_snprintf(out, (size_t)size, "%02d:%02d", m / 60, m % 60);
}

static void update_history(void)
{
    char t[40], u[16];

    set_text(p.none, p.s.looked && !p.s.n ? tr(STR_PIC_NOTHING_RECEIVED_YET) : "");
    if (p.s.no_buffer)
        set_text(p.none, tr(STR_PIC_NO_MEMORY_TO_SHOW));
    for (int i = 0; i < PIC_THUMB_N; i++) {
        struct pic_file f;
        struct pic_thumb h;
        int there = !pic_list(p.top + i, &f), on = there && p.top + i == p.sel;
        int known = there && p.s.mode == PIC_THUMBS && !pic_thumb(i, &h) && !strcmp(h.name, f.name) && h.done;

        show(p.card[i], there);
        if (!there)
            continue;
        lv_obj_set_style_border_color(p.card[i], ui_c(on ? UI_CYAN : UI_EDGE), 0);
        lv_obj_set_style_bg_color(p.card[i], ui_c(on ? UI_SELECT : UI_PANEL), 0);
        lv_obj_set_style_bg_grad_color(p.card[i], ui_c(on ? UI_SELECT : UI_PANEL), 0);
        t[0] = 0;
        if (!known || !h.w) {           /* no picture: what the file is */
            sd_text_bytes(u, sizeof u, f.bytes);
            lv_snprintf(t, sizeof t, "%s\n%s", f.jpg ? known ? "?" : "..." : tr(STR_PIC_RAW), u);
        }
        set_text(p.what[i], t);
        if (known && h.about.all) {
            set_text(p.who[i], h.about.my[0] ? h.about.my : "-");
            hour(t, sizeof t, h.about.when);
            set_text(p.when[i], t);
            lv_snprintf(t, sizeof t, "%d%%", h.about.got * 100 / h.about.all);
            set_text(p.got[i], t);
            lv_obj_set_style_text_color(p.got[i], ui_c(h.about.got == h.about.all ? UI_GREEN : UI_AMBER), 0);
        } else {                        /* its name, as wide as it is */
            lv_snprintf(t, sizeof t, "%.*s", stem(f.name), f.name);
            set_text(p.who[i], t);
            set_text(p.when[i], "");
            set_text(p.got[i], "");
        }
        lv_obj_set_width(p.who[i], known && h.about.all ? 52 : CARD_W - 12);
        lv_obj_set_style_text_color(p.when[i], ui_c(on ? UI_FG : UI_DIM), 0);
        lv_obj_set_style_text_color(p.what[i], ui_c(on ? UI_FG : UI_DIM), 0);
        if (!known || !h.w || !pic_thumb_pixels(i))
            show(p.thumb[i], 0);
        else if (p.draw_seq != p.s.draw_seq)
            set_image(p.thumb[i], &p.thumb_dsc[i], pic_thumb_pixels(i), h.w, h.h, PIC_THUMB_W);
    }
    p.draw_seq = p.s.draw_seq;
}

static void update_viewer(void)
{
    const struct pic_status *s = &p.s;
    const struct pic_about *a = &s->view_about;
    int image = s->view == PIC_V_IMAGE && s->mode == PIC_VIEW && pic_pixels();
    char t[96], z[8];

    if (s->view == PIC_V_BUSY || s->view == PIC_V_NONE)
        return;                         /* what was there stays until the next is done */
    if (p.draw_seq == s->draw_seq)
        return;
    p.draw_seq = s->draw_seq;
    lv_snprintf(z, sizeof z, "%dx", p.zoom);
    set_text(p.zoom_text, image && p.zoom ? z : tr(STR_PIC_FIT));
    lv_obj_set_style_text_color(p.zoom_text, ui_c(!image ? UI_FAINT : p.zoom ? UI_CYAN : UI_FG), 0);
    show(p.nav, image && p.zoom && (s->view_sw < s->pic_w || s->view_sh < s->pic_h));
    if (!image) {                       /* a long text: scrolled by a drag */
        lv_obj_add_flag(p.frame, LV_OBJ_FLAG_SCROLLABLE);
        show(p.image, 0);
        set_text(p.shown, pic_view_text());
        lv_obj_set_style_text_color(p.shown, ui_c(s->view == PIC_V_FAILED ? UI_RED : UI_FG), 0);
        set_text(p.line, s->view_name);
        return;
    }
    set_text(p.shown, "");
    lv_obj_scroll_to_y(p.frame, 0, LV_ANIM_OFF);
    lv_obj_remove_flag(p.frame, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(p.image, 0, 0);
    set_image(p.image, &p.view_dsc, pic_pixels(), PIC_W, PIC_H, PIC_W);
    if (!lv_obj_has_flag(p.nav, LV_OBJ_FLAG_HIDDEN)) {
        int w = s->pic_w * NAV_H > s->pic_h * NAV_W ? NAV_W : s->pic_w * NAV_H / s->pic_h, h = w * s->pic_h / s->pic_w;

        lv_obj_set_size(p.nav, w, h);
        lv_obj_set_x(p.nav, 3 + PIC_W - 6 - w);
        lv_obj_set_pos(p.nav_part, s->view_x * w / s->pic_w - 1, s->view_y * h / s->pic_h - 1);
        lv_obj_set_size(p.nav_part, LV_MAX(4, s->view_sw * w / s->pic_w), LV_MAX(4, s->view_sh * h / s->pic_h));
    }
    if (a->all)
        lv_snprintf(t, sizeof t, "%.8s   %s%s%s%s%d x %d   %d%%   %s", s->view_name, a->my, a->my[0] ? " > " : "",
                    a->my[0] ? a->to[0] ? a->to : "-" : "", a->my[0] ? "   " : "", s->pic_w, s->pic_h,
                    a->got * 100 / a->all, a->when);
    else
        lv_snprintf(t, sizeof t, "%s   %d x %d", s->view_name, s->pic_w, s->pic_h);
    set_text(p.line, t);
}

void pic_ui_update(void)
{
    if (!p.root)
        return;
    pic_status(&p.s);
    if (p.s.list_seq != p.list_seq) {   /* another file: the cards anew; the viewer keeps its own */
        struct pic_file f;

        p.list_seq = p.s.list_seq;
        if (p.view == VIEWER)
            for (int i = 0; !pic_list(i, &f); i++)
                if (!strcmp(f.name, p.s.view_name))
                    p.sel = i;
        pick(p.sel);
        if (p.view == HISTORY)
            ask();
    }
    if (p.s.deleted != p.deleted)
        deleted();
    if (p.view == LIVE)
        update_live();
    else if (p.view == HISTORY)
        update_history();
    else
        update_viewer();
}

void pic_ui_dial(int steps)
{
    if (p.sure)
        return;
    if (p.view == VIEWER)
        step_view(steps);
    else if (p.view == HISTORY)
        pick(p.sel + steps);
}

void pic_ui_push(void)
{
    if (p.sure)                         /* DELETE's question: a touch answers it, never the knob */
        return;
    if (p.view == LIVE)
        go(HISTORY);
    else if (p.view == HISTORY)
        open_viewer();
    else
        on_zoom(0);
}

int pic_ui_back(void)
{
    if (p.sure) {
        sure_close();
        return 1;
    }
    if (p.view == LIVE)
        return 0;
    go(p.view == VIEWER && p.from != VIEWER ? p.from : LIVE);
    return 1;
}

int pic_ui_shown(void)
{
    return p.root != 0;
}

void pic_ui_closed(void)
{
    lv_image_cache_drop(&p.live_dsc);
    lv_image_cache_drop(&p.view_dsc);
    for (int i = 0; i < PIC_THUMB_N; i++)
        lv_image_cache_drop(&p.thumb_dsc[i]);
    pic_ask(PIC_CLOSE, 0);              /* the root and all in it already deleted */
    p.root = p.sure = 0;
}
