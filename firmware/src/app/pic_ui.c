/* The PICTURE page: see pic_ui.h */
#include <string.h>
#include "dv_send.h"
#include "log.h"
#include "menu_ui.h"
#include "pic.h"
#include "pic_ui.h"
#include "popup.h"
#include "sd_text.h"
#include "theme.h"
#include "tx_guard.h"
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

enum { LIVE, HISTORY, VIEWER, SEND, VIEWS };

static int size = 1, quality;           /* SEND's, as dvpic.h's format: 320 x 240 at 25, some 45 s */

/* what is said beside a picture coming in or going out */
struct facts {
    lv_obj_t *box, *v[4], *percent, *parts, *bar, *file;
};

static struct {
    lv_obj_t *root, *body[VIEWS];
    void (*exit)(void);
    int view, from, back;               /* shown; the viewer was opened from; SEND from */
    int sel, top;                       /* in the list; the first card's, a multiple of COLS */
    unsigned list_seq, draw_seq;
    struct pic_status s;
    /* LIVE */
    lv_obj_t *live, *tile, *state, *note, *error, *cap_text;
    struct facts rx;
    lv_image_dsc_t live_dsc;
    /* HISTORY */
    lv_obj_t *card[PIC_THUMB_N], *thumb[PIC_THUMB_N], *what[PIC_THUMB_N], *who[PIC_THUMB_N], *when[PIC_THUMB_N],
        *got[PIC_THUMB_N], *none;
    lv_image_dsc_t thumb_dsc[PIC_THUMB_N];
    /* VIEWER */
    lv_obj_t *frame, *image, *shown, *line, *zoom_text, *nav, *nav_part;
    lv_image_dsc_t view_dsc;
    int zoom, cx, cy, dx, dy;           /* asked for; dragged by, so far */
    /* SEND */
    lv_obj_t *preview, *said, *size_text, *quality_text, *go, *why;
    lv_image_dsc_t preview_dsc;
    struct facts tx;
    char name[13];                      /* the file */
    /* DELETE */
    lv_obj_t *sure;                     /* the question, over the page; 0 none */
    char del_name[13];
    unsigned deleted;
} p;

/* the picture going out, or the last one: kept with the page closed */
static struct {
    char name[13];
    int size, quality;
    uint32_t sent, bytes;               /* gone out: whole packets, or all; of so many */
    int on, over;                       /* being sent; how the last one ended, a string's id, 0 none */
    unsigned note_seq;                  /* the notes shown before this try */
    int tried;                          /* a touch on SEND, its reason not known yet */
    uint32_t over_at;                   /* ms */
    char why[96];                       /* why it did not go out or was cut, "" none */
    int away;                           /* its page left meanwhile: the strip */
} run;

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

/* a file's name without ".JPG": how long */
static int stem(const char *name)
{
    int n = 0;

    while (name[n] && name[n] != '.')
        n++;
    return n;
}

/* the buffer is about to hold something else: nothing drawn from it until
 * it does (update) */
static void hide_pixels(void)
{
    show(p.live, 0);
    show(p.tile, 0);
    show(p.image, 0);
    show(p.preview, 0);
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
    else if (p.view == SEND)
        pic_ask_send(p.name, size << 3 | quality);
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

/* the picture to send: the one picked, or the next one from there on, @by
 * 1 or -1; the RAW files are none: 1, or 0 there is none */
static int pick_jpg(int i, int by)
{
    struct pic_file f;

    for (; i >= 0 && !pic_list(i, &f); i += by)
        if (f.jpg) {
            pick(i);
            memcpy(p.name, f.name, sizeof p.name);
            return 1;
        }
    return 0;
}

/* a try begins, or what the last one said no longer matters */
static void forget_why(int tried)
{
    run.tried = tried;
    menu_ui_note_last(&run.note_seq);
    run.why[0] = 0;
}

/* why the last try did not go out or was cut: the note's words, kept on the
 * page (the note itself is gone in 1.5 s) */
static void keep_why(void)
{
    unsigned seq;
    const char *t = menu_ui_note_last(&seq);

    if (!run.tried || run.on)
        return;
    if (run.over == STR_PIC_SENT || lv_tick_elaps(run.over_at) > 2000) {
        run.tried = 0;
    } else if (seq != run.note_seq) {
        int i;

        run.tried = 0;
        for (i = 0; t[i] && i < (int)sizeof run.why - 1; i++)
            run.why[i] = t[i] == '\n' ? ' ' : t[i];
        run.why[i] = 0;
        LOGW("SEND: %s", run.why);
    }
}

/* every turn, the page open or not: is it over, and why */
static void send_step(void)
{
    int all, at;

    if (run.on && dv_send_busy() != DVS_PIC) {  /* over: all of it, a part, none */
        run.on = 0;
        run.over_at = lv_tick_get();
        at = (int)dv_send_pic_at(&all);
        run.over = !at ? STR_PIC_NOT_SENT : all ? STR_PIC_SENT : STR_PIC_STOPPED;
        if (at && !all)
            at = at > 40 ? at - 40 : 0; /* its last blocks may not have gone out */
        run.sent += (uint32_t)at;
    }
    keep_why();
}

/* SEND's page on the one going out, or that has just ended */
static void open_run(int back)
{
    memcpy(p.name, run.name, sizeof p.name);
    size = run.size;
    quality = run.quality;
    p.back = back;
    go(SEND);
}

/* made anew: another picture, size or quality. Never while it is sent */
static void remake(void)
{
    forget_why(0);
    run.over = 0;
    run.sent = 0;
    hide_pixels();
    ask();
}

static void on_send_page(lv_event_t *e)
{
    int from = p.view;

    (void)e;
    if (run.on) {                       /* one at a time: that one */
        open_run(from);
        return;
    }
    if (!pick_jpg(p.sel, 1) && !pick_jpg(p.sel, -1)) {
        menu_ui_note(tr(STR_PIC_NO_PICTURE_TO_SEND));
        return;
    }
    p.back = from;
    forget_why(0);
    run.over = 0;
    run.sent = 0;
    go(SEND);
}

static void step_send(int by)
{
    if (!run.on && by && pick_jpg(p.sel + by, by < 0 ? -1 : 1))
        remake();
}

static void on_size(lv_event_t *e)
{
    (void)e;
    if (run.on)
        return;
    size = (size + 1) % 3;
    remake();
}

static void on_quality(lv_event_t *e)
{
    (void)e;
    if (run.on)
        return;
    quality = (quality + 1) % 3;
    remake();
}

static void send_stop(void)
{
    if (run.on)
        dv_send_stop();
}

/* SEND, its rest if a part has gone out, and STOP while it does: only
 * ever by this key */
static void on_send(lv_event_t *e)
{
    int why;

    (void)e;
    if (run.on) {
        send_stop();
        return;
    }
    if (p.s.send != PIC_S_READY)
        return;
    if (run.sent >= p.s.send_bytes)
        run.sent = 0;                     /* the whole again */
    forget_why(1);
    run.over_at = lv_tick_get();
    memcpy(run.name, p.name, sizeof run.name);
    run.size = size;
    run.quality = quality;
    run.bytes = p.s.send_bytes;
    why = pic_send_start(run.sent);
    run.over = 0;
    run.on = why == TXG_OK;
    if (why != TXG_OK)
        menu_ui_note(why == TXG_LOCKED && !dv_send_locked(DVS_PIC) ? tr(STR_PIC_D_STAR_MODE_FIRST) : tx_guard_why_text(why));
}

static void on_view(lv_event_t *e)
{
    (void)e;
    open_viewer();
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
    else if (p.view == SEND)
        step_send(-1);
    else
        pick(p.sel - COLS);
}

static void on_down(lv_event_t *e)
{
    (void)e;
    if (p.view == VIEWER)
        step_view(1);
    else if (p.view == SEND)
        step_send(1);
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

static void build_facts(lv_obj_t *in, struct facts *f, const uint16_t names[4])
{
    f->box = ui_box(in, INFO_X, TOP, INFO_W, PIC_LIVE_H);
    for (int i = 0; i < 4; i++) {
        lv_label_set_text(line(f->box, &ui_font_semi_12, UI_DIM, 0, 31 * i, INFO_W), tr_id(names[i]));
        f->v[i] = line(f->box, &ui_font_semi_14, UI_FG, 0, 31 * i + 13, INFO_W);
    }
    f->percent = line(f->box, &ui_font_bold_28, UI_GREEN, 0, 130, INFO_W);
    f->parts = line(f->box, &ui_font_semi_14, UI_DIM, 0, 164, INFO_W);
    plain(f->box, 0, 184, INFO_W, 6, UI_EDGE);
    f->bar = plain(f->box, 0, 184, 1, 6, UI_GREEN);
    f->file = line(f->box, &ui_font_semi_12, UI_DIM, 0, 198, INFO_W);
}

/* @done of @all in @c, the words below it left to the caller */
static void set_done(struct facts *f, int done, int all, uint32_t c)
{
    char t[12];

    lv_snprintf(t, sizeof t, "%d%%", (int)((int64_t)done * 100 / all));
    set_text(f->percent, t);
    lv_obj_set_width(f->bar, LV_MAX(1, (int)((int64_t)INFO_W * done / all)));
    lv_obj_set_style_text_color(f->percent, ui_c(c), 0);
    lv_obj_set_style_bg_color(f->bar, ui_c(c), 0);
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

    build_facts(in, &p.rx, names);

    word(key(LIVE, 0, on_history), tr(STR_PIC_HISTORY));
    p.cap_text = named(key(LIVE, 1, on_capture), tr(STR_PIC_CAPTURE));
    word(key(LIVE, 2, on_send_page), tr(STR_PIC_SEND));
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

    word(key(VIEWER, 0, on_send_page), tr(STR_PIC_SEND));
    p.zoom_text = named(key(VIEWER, 1, on_zoom), tr(STR_PIC_ZOOM));
    arrows(VIEWER);
    word(key(VIEWER, 4, on_delete), tr(STR_PIC_DELETE));
    return_key(VIEWER);
}

static void build_send(void)
{
    static const uint16_t names[4] = { STR_PIC_FROM, STR_PIC_TO, STR_PIC_TIME, STR_PIC_DATA };
    lv_obj_t *in = p.body[SEND], *f = plain(in, 3, TOP, PIC_LIVE_W, PIC_LIVE_H, UI_PANEL), *k;

    p.said = middle(f, &ui_font_bold_16, UI_DIM, 100, PIC_LIVE_W - 16);
    p.preview = lv_image_create(f);
    p.why = middle(f, &ui_font_semi_14, UI_AMBER, 0, PIC_LIVE_W);
    lv_obj_align(p.why, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_style_bg_color(p.why, ui_c(UI_PANEL), 0);
    lv_obj_set_style_bg_opa(p.why, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(p.why, 5, 0);
    show(p.why, 0);
    build_facts(in, &p.tx, names);
    p.size_text = named(key(SEND, 0, on_size), tr(STR_PIC_SIZE));
    p.quality_text = named(key(SEND, 1, on_quality), tr(STR_PIC_QUALITY));
    arrows(SEND);
    k = key(SEND, 4, on_send);
    p.go = ui_text(k, &ui_font_bold_16, UI_FG, "");
    lv_obj_center(p.go);
    return_key(SEND);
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
    build_send();
    pic_status(&p.s);
    p.deleted = p.s.deleted;
    if (run.on || run.away)
        open_run(LIVE);
    else
        go(LIVE);
}

/* ------------------------------------------------------------ the strip */

#define STRIP_W 150
#define STRIP_H 30
#define STRIP_MIC 44                    /* wider while talking: the seconds left */

static lv_obj_t *strip, *strip_text, *strip_stop;

static void on_strip(lv_event_t *e)
{
    (void)e;
    if (p.root)
        open_run(p.view == SEND ? p.back : p.view);
    else
        menu_ui_ask(P_PIC, 0);
}

static void on_strip_stop(lv_event_t *e)
{
    (void)e;
    send_stop();
}

void pic_ui_strip(void)
{
    int seen = p.root && p.view == SEND, left, talk, secs, w, at;
    char t[24];

    send_step();
    if (seen)
        run.away = 0;
    else if (run.on)
        run.away = 1;
    left = run.sent && run.sent < run.bytes;    /* time to touch it for the REST */
    if (run.away && !run.on && lv_tick_elaps(run.over_at) > (left ? 60000 : 8000)) {
        run.away = 0;
        run.sent = 0;
    }
    if (!run.away) {
        if (strip)
            lv_obj_delete(strip);
        strip = 0;
        return;
    }
    if (!strip) {
        strip = ui_box(lv_layer_top(), 0, 0, STRIP_W, STRIP_H);
        ui_panel_style(strip, 6, UI_PANEL, UI_PANEL_HI, UI_RED);
        lv_obj_add_flag(strip, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(strip, on_strip, LV_EVENT_CLICKED, 0);
        strip_text = ui_text(strip, &ui_font_bold_16, UI_FG, "");
        lv_obj_align(strip_text, LV_ALIGN_LEFT_MID, 8, 0);
        strip_stop = ui_box(strip, STRIP_W - 58, 2, 56, STRIP_H - 4);
        ui_tile_style(strip_stop, UI_TILE_NORMAL);
        lv_obj_add_flag(strip_stop, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_ext_click_area(strip_stop, 6);
        lv_obj_add_event_cb(strip_stop, on_strip_stop, LV_EVENT_CLICKED, 0);
        lv_obj_center(ui_text(strip_stop, &ui_font_bold_16, UI_RED, tr(STR_PIC_STOP)));
    }
    talk = run.on && dv_send_talking(&secs);
    w = STRIP_W + (talk ? STRIP_MIC : 0);
    if (lv_obj_get_width(strip) != w) {
        lv_obj_set_width(strip, w);
        lv_obj_set_x(strip_stop, w - 58);
    }
    /* the main screen: right of the frequency; a page: over its title, at the left */
    lv_obj_set_pos(strip, menu_ui_is_open() ? 2 : LV_HOR_RES - w - 2, 25);
    if (lv_obj_get_index(strip) != (int32_t)lv_obj_get_child_count(lv_layer_top()) - 1)
        lv_obj_move_foreground(strip);  /* a page opened since lies on this layer too */
    show(strip_stop, run.on);
    at = run.on && run.bytes ? (int)((int64_t)(run.sent + dv_send_pic_at(0)) * 100 / run.bytes) : 0;
    if (talk)                           /* the PTT held: voice with it, for so long yet */
        lv_snprintf(t, sizeof t, "MIC %d%% %ds", at, secs);
    else if (run.on)
        lv_snprintf(t, sizeof t, "PIC %d%%", at);
    else
        lv_snprintf(t, sizeof t, "%s", tr_id(left ? STR_PIC_STOPPED : run.over ? run.over : STR_PIC_NOT_SENT));
    set_text(strip_text, t);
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
    show(p.rx.box, a->all != 0);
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
        /* over, with parts missing: amber */
        set_done(&p.rx, a->got, a->all, s->live_on || a->got == a->all ? UI_GREEN : UI_AMBER);
        set_text(p.rx.v[0], a->my[0] ? a->my : "-");
        set_text(p.rx.v[1], a->to[0] ? a->to : "-");
        lv_snprintf(t, sizeof t, "%d x %d", s->live_w, s->live_h);
        set_text(p.rx.v[2], t);
        set_text(p.rx.v[3], s->live_quality < 50 ? tr(STR_PIC_LOW) : s->live_quality == 50 ? tr(STR_PIC_STANDARD) : tr(STR_PIC_HIGH));
        lv_snprintf(t, sizeof t, "%d / %d", a->got, a->all);
        set_text(p.rx.parts, t);
        lv_snprintf(t, sizeof t, "%.8s", s->live_name);
        set_text(p.rx.file, s->live_on ? tr(STR_PIC_RECEIVING) : t);
        lv_obj_set_style_text_color(p.rx.file, ui_c(s->live_on ? UI_GREEN : UI_DIM), 0);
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

static void update_send(void)
{
    static const uint16_t why[] = {
        [PIC_S_BUSY] = STR_PIC_PREPARING, [PIC_S_LONG] = STR_PIC_TOO_MUCH_DATA, [PIC_S_CALL] = STR_PIC_SET_MY_STATION_FIRST,
        [PIC_S_FAILED] = STR_PIC_CAN_T_SEND_THIS_FILE,
    };
    const struct pic_status *s = &p.s;
    int ready = s->send == PIC_S_READY && s->mode == PIC_SEND && pic_pixels(), at, secs;
    char t[24];

    if (ready && !run.on)
        run.sent = pic_send_rest(run.sent);     /* from a packet's start */
    set_text(p.why, run.why);
    show(p.why, run.why[0] && !run.on);
    lv_snprintf(t, sizeof t, "%d", 160 << size);
    set_text(p.size_text, t);
    lv_snprintf(t, sizeof t, "%d%%", 25 * (quality + 1));
    set_text(p.quality_text, t);
    lv_obj_set_style_text_color(p.size_text, ui_c(run.on ? UI_FAINT : UI_CYAN), 0);
    lv_obj_set_style_text_color(p.quality_text, ui_c(run.on ? UI_FAINT : UI_CYAN), 0);
    set_text(p.go, run.on ? tr(STR_PIC_STOP) : ready && run.sent && run.sent < s->send_bytes ? tr(STR_PIC_THE_REST) : tr(STR_PIC_SEND));
    lv_obj_set_style_text_color(p.go, ui_c(run.on ? UI_RED : ready ? UI_GREEN : UI_FAINT), 0);
    show(p.said, !ready);
    show(p.tx.box, ready);
    if (!ready) {
        show(p.preview, 0);
        if (s->no_buffer)
            set_text(p.said, tr(STR_PIC_NO_MEMORY_TO_SHOW));
        else if (s->send > PIC_S_NONE && s->send < (int)(sizeof why / sizeof why[0]) && why[s->send])
            set_text(p.said, tr_id(why[s->send]));
        lv_obj_set_style_text_color(p.said, ui_c(s->send == PIC_S_BUSY ? UI_DIM : UI_AMBER), 0);
        return;
    }
    if (p.draw_seq != s->draw_seq) {
        p.draw_seq = s->draw_seq;
        set_image(p.preview, &p.preview_dsc, pic_pixels(), PIC_LIVE_W, PIC_LIVE_H, PIC_LIVE_W);
    }
    set_text(p.tx.v[0], s->send_my);
    set_text(p.tx.v[1], "CQCQCQ");
    if (s->send_s > DV_SEND_PIC_MAX_S)  /* in so many transmissions */
        lv_snprintf(t, sizeof t, "%d s, %dx", s->send_s, (s->send_s + DV_SEND_PIC_MAX_S - 1) / DV_SEND_PIC_MAX_S);
    else
        lv_snprintf(t, sizeof t, "%d s", s->send_s);
    set_text(p.tx.v[2], t);
    sd_text_bytes(t, sizeof t, s->send_bytes);
    set_text(p.tx.v[3], t);
    at = (int)(run.sent + (run.on ? dv_send_pic_at(0) : 0));
    set_done(&p.tx, at, (int)s->send_bytes, !run.on && run.sent && run.sent < s->send_bytes ? UI_AMBER : UI_GREEN);
    if (run.on && dv_send_talking(&secs))
        lv_snprintf(t, sizeof t, "MIC %d s", secs);
    else
        lv_snprintf(t, sizeof t, "%s", tr(STR_PIC_SENDING));
    set_text(p.tx.parts, run.on ? t : run.over ? tr_id(run.over) : tr(STR_PIC_READY));
    lv_obj_set_style_text_color(p.tx.parts, ui_c(run.on ? UI_RED : UI_DIM), 0);
    lv_snprintf(t, sizeof t, "%.*s", stem(p.name), p.name);
    set_text(p.tx.file, t);
}

void pic_ui_update(void)
{
    if (!p.root)
        return;
    pic_status(&p.s);
    if (p.s.list_seq != p.list_seq) {   /* another file: the cards anew; the viewer keeps its own */
        struct pic_file f;

        p.list_seq = p.s.list_seq;
        if (p.view == SEND)
            for (int i = 0; !pic_list(i, &f); i++)
                if (!strcmp(f.name, p.name))
                    p.sel = i;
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
    else if (p.view == SEND)
        update_send();
    else
        update_viewer();
}

void pic_ui_dial(int steps)
{
    if (p.sure)
        return;
    if (p.view == VIEWER)
        step_view(steps);
    else if (p.view == SEND)
        step_send(steps);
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
    else if (p.view == VIEWER)          /* never SEND: that is a touch's */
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
    if (p.view == SEND) {               /* one going out goes on: the strip shows it */
        go(p.back);
        return 1;
    }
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
    lv_image_cache_drop(&p.preview_dsc);
    for (int i = 0; i < PIC_THUMB_N; i++)
        lv_image_cache_drop(&p.thumb_dsc[i]);
    pic_ask(PIC_CLOSE, 0);              /* the root and all in it already deleted */
    p.root = p.sure = 0;
}
