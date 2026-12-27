/* The station page: see stn_ui.h. Reads, shows; tunes and keys nothing. */
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "gps.h"
#include "lang.h"
#include "lookup_net.h"
#include "lookup_view.h"
#include "maiden.h"
#include "popup.h"
#include "radio.h"
#include "remote.h"
#include "settings.h"
#include "stn_card.h"
#include "stn_guard.h"
#include "stn_ui.h"
#include "theme.h"
#include "timeset.h"

#define PX      4                       /* the card on the screen, under the status bar */
#define PY      25
#define PW      (LV_HOR_RES - 2 * PX)
#define PH      (LV_VER_RES - PY - 3)
#define ROW_Y   28
#define ROW_H   20
#define NAME_X  12
#define TEXT_X  78
#define EDGE    12
#define NOTE_Y  (ROW_Y + STN_ROWS * ROW_H + 1)          /* two lines: the sources, or why not */
#define KEY_Y   (PH - 8 - UI_POPUP_RETURN_H)
#define KEY_W   104
#define LINE_H  17                      /* SAVED's lines */
#define TICK_MS 200
#define SAID_MS 2000                    /* "not while sending" on the screen */
_Static_assert(2 * LOOKUP_SERVICES * LINE_H <= STN_ROWS * ROW_H, "SAVED's lines in the rows' place");

static void (*fill_heard)(struct stn_open *o);

static struct {
    lv_obj_t *title, *note, *key[2], *key_l[2];
    lv_obj_t *name[STN_ROWS], *text[STN_ROWS], *from[STN_ROWS];
    lv_obj_t *line[LOOKUP_LINES];
    lv_timer_t *tick;
    struct stn_open o;
    struct stn_info i;
    int open, whole, saved;             /* saved: SAVED's lines on show */
    char head[24];                      /* the title's text */
    int why;                            /* LOOK UP touched: STN_WHY_* + 1; 0 not */
    int asked;                          /* ... and it was taken: why follows lookup_net_said() */
    uint32_t since;                     /* ms at the opening: "2 min ago" goes on */
} k;

/* A program without the online look-up (every card app, the simulator):
 * ShackBox's own are lookup_net.c's */
__attribute__((weak)) int lookup_net_ask(const char *call) { (void)call; return -2; }
__attribute__((weak)) int lookup_net_said(const char *call) { (void)call; return -1; }
__attribute__((weak)) void lookup_net_words(char *out, int size) { if (size > 0) out[0] = 0; }

static uint32_t now_ms(void)
{
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

void stn_ui_heard_from(void (*fill)(struct stn_open *o))
{
    fill_heard = fill;
}

int stn_ui_is_open(void)
{
    return k.open;
}

int stn_own_place(int32_t *lat_e6, int32_t *lon_e6)
{
    struct settings s;
    char g[sizeof s.ft8_grid + 1];

    if (gps.fix) {
        *lat_e6 = gps.lat_e6;
        *lon_e6 = gps.lon_e6;
        return 1;
    }
    settings_get(&s);
    memcpy(g, s.ft8_grid, sizeof s.ft8_grid);
    g[sizeof s.ft8_grid] = 0;
    return maiden_pos(g, lat_e6, lon_e6) == 0;
}

static void set(lv_obj_t *l, const char *t)
{
    if (strcmp(lv_label_get_text(l), t))
        lv_label_set_text(l, t);
}

static void show(lv_obj_t *o, int on)
{
    if (on)
        lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}

static void view(struct stn_view *v, struct stn_heard *h, const struct stn_info *i, int whole)
{
    *h = k.o.h;
    if (h->have && h->ago_s != STN_AGO_NONE)
        h->ago_s += (now_ms() - k.since) / 1000;
    memset(v, 0, sizeof *v);
    v->i = i;
    v->h = h;
    v->whole = whole;
    v->now = timeset_unix(&gps, now_ms());
    v->have_own = stn_own_place(&v->own_lat_e6, &v->own_lon_e6);
}

/* the rows: the value as wide as the source beside it leaves it */
static void draw_rows(const struct stn_view *v)
{
    struct stn_row r;

    for (int n = 0; n < STN_ROWS; n++) {
        int w;

        stn_row(v, n, &r);
        set(k.from[n], r.from);
        w = r.from[0] ? lv_text_get_width(r.from, strlen(r.from), &ui_font_semi_12, 0) + 10 : 0;
        lv_obj_set_width(k.text[n], PW - TEXT_X - EDGE - w);
        set(k.text[n], r.text);
        lv_obj_set_style_text_color(k.text[n], ui_c(r.missing ? UI_DIM : UI_FG), 0);
    }
}

/* every saved online answer, two lines each (lookup_view.h) */
static void draw_saved(uint32_t now)
{
    char t[2][LOOKUP_LINE_MAX];
    struct sbx_lookup_rec r;
    int at = 0;

    for (int n = 0; stn_saved(&k.o.q, n, &r) && at + 1 < LOOKUP_LINES; n++, at += 2) {
        lookup_view_rec(&r, now, t[0], t[1]);
        set(k.line[at], t[0]);
        set(k.line[at + 1], t[1]);
    }
    if (!at) {
        struct stn_row row;
        struct stn_heard h;
        struct stn_view v;

        view(&v, &h, &k.i, k.whole);
        stn_row(&v, STN_R_SAVED, &row);
        set(k.line[at++], row.text);
    }
    for (; at < LOOKUP_LINES; at++)
        set(k.line[at], "");
}

/* the last lines: why no look-up, SAVED's credit, or each source */
static void note_text(const struct stn_view *v, int why, int saved, char *t, int size)
{
    if (why) {
        char w[64];                     /* and the service's own words, which it asks to have shown */

        lookup_net_words(w, sizeof w);
        lv_snprintf(t, size, w[0] ? "%s (%s)" : "%s", stn_why_text(why - 1), w);
    } else if (saved) {
        struct sbx_lookup_rec r;
        int aprsfi = 0;

        for (int n = 0; stn_saved(&k.o.q, n, &r); n++)
            aprsfi |= r.source == SBX_LOOKUP_APRSFI;
        lv_snprintf(t, size, "%s", aprsfi ? sbx_lookup_aprsfi_credit() : tr(STR_STN_CARD_ONLY));
    } else {
        stn_looked(v, t, size);
    }
}

static void draw(void)
{
    char t[256];
    struct stn_heard h;
    struct stn_view v;
    struct stn_info i;
    int whole = stn_ask(&k.o.q, STN_ASK_PAGE, &i);

    if (k.asked) {                      /* a call this page did not ask for says -1 */
        int said = lookup_net_said(i.call);

        k.why = said >= 0 ? said + 1 : 0;
        k.asked = said >= 0;
    }
    taskENTER_CRITICAL();               /* the console's task copies it (stn_ui_say) */
    k.i = i;
    k.whole = whole;
    if (i.call[0])
        lv_snprintf(k.head, sizeof k.head, "%s", i.call);
    taskEXIT_CRITICAL();
    view(&v, &h, &k.i, k.whole);
    set(k.title, k.head);
    for (int n = 0; n < STN_ROWS; n++) {
        show(k.name[n], !k.saved);
        show(k.text[n], !k.saved);
        show(k.from[n], !k.saved);
    }
    for (int n = 0; n < LOOKUP_LINES; n++)
        show(k.line[n], k.saved);
    if (k.saved)
        draw_saved(v.now);
    else
        draw_rows(&v);
    note_text(&v, k.why, k.saved, t, sizeof t);
    set(k.note, t);
    lv_obj_set_style_text_color(k.note, ui_c(k.why ? UI_AMBER : UI_DIM), 0);
    set(k.key_l[1], k.saved ? tr(STR_STN_BACK_KEY) : tr(STR_STN_SAVED_KEY));
}

static void on_tick(lv_timer_t *t)
{
    (void)t;
    if (k.open && stn_sending())        /* the page under it has its state and its STOP */
        stn_ui_close();
    if (k.open)
        draw();
}

static void on_look_up(lv_event_t *e)
{
    int r = k.i.call[0] ? lookup_net_ask(k.i.call) : -2;

    k.asked = r == 0;                   /* the remote task asks; draw() says how it stands */
    k.why = 1 + (r == 0 ? STN_WHY_ASKING : r == -1 ? STN_WHY_WAIT : stn_lookup_why(&k.i));
    (void)e;
    draw();
}

static void on_saved(lv_event_t *e)
{
    (void)e;
    k.saved = !k.saved;
    k.why = k.asked = 0;
    draw();
}

static void closed(void)
{
    if (k.tick)
        lv_timer_delete(k.tick);
    k.tick = 0;
    k.open = 0;
}

/* The console's task, not the gui's: what the page shows, made again from
 * its data. A label's text is the gui task's: it may go while it is read. */
void stn_ui_say(void)
{
    static const char *const names[STN_ROWS] = { "name", "place", "where", "ids", "heard", "logs", "saved" };
    char head[sizeof k.head], t[256];
    struct stn_info i;
    struct stn_heard h;
    struct stn_view v;
    struct stn_row row;
    int whole, why, saved, open;

    taskENTER_CRITICAL();
    open = k.open;
    i = k.i;
    whole = k.whole;
    why = k.why;
    saved = k.saved;
    memcpy(head, k.head, sizeof head);
    taskEXIT_CRITICAL();
    say("station: call=\"%s\"\n", open ? head : "-");
    if (!open)
        return;
    view(&v, &h, &i, whole);
    for (int r = 0; r < STN_ROWS; r++) {
        stn_row(&v, r, &row);
        say("station: %s=\"%s|%s\"\n", names[r], row.text, row.from);
    }
    note_text(&v, why, saved, t, sizeof t);
    say("station: note=\"%s\"\n", t);
    say("station: hz=\"%lu\" mode=\"%d\"\n", (unsigned long)radio.hz, (int)radio.mode);
}

void stn_ui_close(void)
{
    while (k.open && ui_popup_is_open())
        ui_popup_close();
}

static lv_obj_t *text(lv_obj_t *card, int x, int y, int w, const lv_font_t *f, uint32_t colour, const char *t)
{
    lv_obj_t *l = ui_text(card, f, colour, t);

    lv_obj_set_pos(l, x, y);
    lv_obj_set_size(l, w, lv_font_get_line_height(f));
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    return l;
}

static void key(lv_obj_t *card, int n, int x, const char *t, lv_event_cb_t cb)
{
    lv_obj_t *b = ui_box(card, x, KEY_Y, KEY_W, UI_POPUP_RETURN_H);

    ui_tile_style(b, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(b, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, 0);
    k.key[n] = b;
    k.key_l[n] = ui_text(b, &ui_font_semi_14, UI_FG, t);
    lv_obj_center(k.key_l[n]);
}

/* left of the pages' keys (STOP is one), and a touch goes through it */
static lv_obj_t *said;
static lv_timer_t *said_end;

static void unsay(lv_timer_t *t)
{
    lv_timer_delete(t);
    lv_obj_delete(said);
    said = 0;
    said_end = 0;
}

static void not_now(void)
{
    if (said_end)
        unsay(said_end);
    said = ui_box(lv_layer_top(), 0, 0, 392, 36);
    ui_panel_style(said, 8, UI_PANEL, UI_PANEL_HI, UI_AMBER);
    lv_obj_center(ui_text(said, &ui_font_semi_14, UI_FG, tr(STR_STN_SENDING)));
    lv_obj_align(said, LV_ALIGN_LEFT_MID, 8, 0);
    said_end = lv_timer_create(unsay, SAID_MS, 0);
}

void stn_ui_open(const struct stn_open *o)
{
    lv_obj_t *card;

    if (k.open)
        return;                         /* one at a time: it lies over every page */
    if (stn_sending()) {
        not_now();
        return;
    }
    memset(&k, 0, sizeof k);
    k.o = *o;
    if (!k.o.h.have)
        k.o.h.ago_s = STN_AGO_NONE;
    if (fill_heard)
        fill_heard(&k.o);
    if (!k.o.h.have && k.o.h.text[0])
        k.o.h.have = 1;                 /* the page's own word, when nothing says more */
    k.o.h.not_kept = !fill_heard;
    k.since = now_ms();
    if (!k.o.q.sent_at && k.o.h.have && k.o.h.ago_s != STN_AGO_NONE && timeset_unix(&gps, k.since))
        k.o.q.sent_at = timeset_unix(&gps, k.since) - k.o.h.ago_s;  /* the place came with what was heard */
    if (k.o.q.call[0] || !k.o.q.id)
        lv_snprintf(k.head, sizeof k.head, "%s", k.o.q.call[0] ? k.o.q.call : "?");
    else
        lv_snprintf(k.head, sizeof k.head, tr(STR_STN_TITLE_ID), (unsigned long)k.o.q.id);
    card = ui_popup_push(PX, PY, PW, PH, "", closed);
    k.title = ui_text(card, &ui_font_bold_18, UI_CYAN, k.head);
    lv_obj_set_pos(k.title, NAME_X, 5);
    for (int n = 0; n < STN_ROWS; n++) {
        int y = ROW_Y + n * ROW_H;

        k.name[n] = text(card, NAME_X, y + 2, TEXT_X - NAME_X - 4, &ui_font_semi_12, UI_DIM, tr_id(stn_row_name(n)));
        k.text[n] = text(card, TEXT_X, y, PW - TEXT_X - EDGE, &ui_font_semi_14, UI_FG, "");
        k.from[n] = text(card, PW - EDGE - 170, y + 2, 170, &ui_font_semi_12, UI_DIM, "");
        lv_obj_set_style_text_align(k.from[n], LV_TEXT_ALIGN_RIGHT, 0);
    }
    for (int n = 0; n < LOOKUP_LINES; n++)
        k.line[n] = text(card, NAME_X, ROW_Y + n * LINE_H, PW - NAME_X - EDGE, n % 2 ? &ui_font_semi_12 : &ui_font_semi_14,
                         n % 2 ? UI_DIM : UI_FG, "");
    k.note = text(card, NAME_X, NOTE_Y, PW - NAME_X - EDGE, &ui_font_semi_12, UI_DIM, "");
    lv_obj_set_height(k.note, KEY_Y - NOTE_Y - 1);
    lv_label_set_long_mode(k.note, LV_LABEL_LONG_WRAP);
    key(card, 0, 10, tr(STR_STN_LOOK_UP), on_look_up);
    key(card, 1, 10 + KEY_W + 8, tr(STR_STN_SAVED_KEY), on_saved);
    k.open = 1;
    k.tick = lv_timer_create(on_tick, TICK_MS, 0);
    draw();
}
