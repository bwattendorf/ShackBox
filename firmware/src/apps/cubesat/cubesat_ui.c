/* CUBESAT.BIN's page: see cubesat_ui.h. Receive only. */
#include "cubesat_ui.h"
#include "cubesat_rx.h"
#include "cubesat_data.h"
#include "kit_radio.h"
#include "kit_page.h"
#include "lang.h"
#include "lib.h"
#include "popup.h"
#include "theme.h"

#define BODY_X   8
#define KEYS_X   404
#define KEY_W    72
#define KEY_H    34
#define KEY_DY   38
#define BODY_W   (KEYS_X - 4 - BODY_X)
#define ROW_H    18
#define ROWS     7                      /* frame rows on the main view */
#define SROWS    9                      /* satellite rows on the SATELLITES view */
#define NOTE_Y   (UI_PAGE_RETURN_Y + 8)

enum { V_MAIN, V_SATS };
enum { K_SATS, K_G3RUH, K_SAVE, K_CLEAR, K_N };

static int view;
static int scroll;                      /* V_MAIN: the first frame row shown (0 the newest) */
static int pick, sat_first;             /* V_SATS: the satellite picked, and the first row shown */

static struct {
    void (*exit)(void);
    lv_obj_t *lock, *centre, *counts, *row[ROWS], *note;        /* main view */
    lv_obj_t *s_title, *srow[SROWS], *s_note;                   /* sats view */
    lv_obj_t *key[K_N], *key_lbl[K_N], *ret;
    uint32_t seq_shown;
    int view_shown, scroll_shown;
} u;

/* -------------------------------------------------------------- the keys */

static void on_key(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    struct cubesat_status s;

    cubesat_rx_status(&s);
    if (view == V_SATS) {
        if (k == K_SATS)                /* the top key is TUNE here */
            cubesat_ui_push();          /* tune the pick */
        return;
    }
    switch (k) {
    case K_SATS:
        view = V_SATS;
        pick = 0;
        sat_first = 0;
        break;
    case K_G3RUH:
        cubesat_rx_set_scrambled(!s.scrambled);
        break;
    case K_SAVE:
        cubesat_rx_set_save(!s.save);
        break;
    case K_CLEAR:
        cubesat_rx_clear();
        scroll = 0;
        break;
    }
}

static void on_return(lv_event_t *e)
{
    (void)e;
    if (!cubesat_ui_back())             /* close the SATELLITES view first, else leave */
        u.exit();
}

static lv_obj_t *make_key(lv_obj_t *root, int top, int idx, unsigned str, lv_obj_t **lbl)
{
    lv_obj_t *box = ui_box(root, KEYS_X, top + 2 + idx * KEY_DY, KEY_W, KEY_H);

    ui_tile_style(box, UI_TILE_NORMAL);
    lv_obj_add_flag(box, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(box, on_key, LV_EVENT_CLICKED, (void *)(intptr_t)idx);
    *lbl = ui_text(box, &ui_font_bold_16, UI_FG, tr_id(str));
    lv_obj_center(*lbl);
    return box;
}

/* ------------------------------------------------------------- the build */

static lv_obj_t *row_label(lv_obj_t *root, int x, int y, int w, const lv_font_t *f, uint32_t col)
{
    lv_obj_t *l = ui_text(root, f, col, "");

    lv_obj_set_pos(l, x, y);
    lv_obj_set_width(l, w);
    lv_label_set_long_mode(l, LV_LABEL_LONG_CLIP);
    return l;
}

void cubesat_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    u.exit = exit;
    view = V_MAIN;
    scroll = 0;
    pick = sat_first = 0;
    u.seq_shown = 0xFFFFFFFFu;
    u.view_shown = -1;

    /* the main view */
    u.lock = row_label(root, BODY_X, top + 2, BODY_W, &ui_font_semi_14, UI_GREEN);
    u.centre = row_label(root, BODY_X, top + 22, BODY_W, &ui_font_semi_12, UI_DIM);
    u.counts = row_label(root, BODY_X, top + 40, BODY_W, &ui_font_semi_12, UI_DIM);
    for (int i = 0; i < ROWS; i++)
        u.row[i] = row_label(root, BODY_X, top + 60 + i * ROW_H, BODY_W, &ui_font_semi_14, UI_FG);
    u.note = row_label(root, BODY_X, UI_PAGE_RETURN_Y + 3, BODY_W, &ui_font_semi_12, UI_AMBER);
    lv_label_set_long_mode(u.note, LV_LABEL_LONG_WRAP);         /* two lines, beside the return key */

    /* the SATELLITES view (hidden until SATS) */
    u.s_title = row_label(root, BODY_X, top + 2, BODY_W, &ui_font_bold_16, UI_CYAN);
    lv_label_set_text(u.s_title, tr(STR_CUBESAT_SATELLITES));
    for (int i = 0; i < SROWS; i++)
        u.srow[i] = row_label(root, BODY_X, top + 26 + i * ROW_H, BODY_W, &ui_font_semi_14, UI_FG);
    u.s_note = row_label(root, BODY_X, NOTE_Y, BODY_W, &ui_font_semi_12, UI_AMBER);

    /* the keys */
    u.key[K_SATS] = make_key(root, top, K_SATS, STR_CUBESAT_SATS, &u.key_lbl[K_SATS]);
    u.key[K_G3RUH] = make_key(root, top, K_G3RUH, STR_CUBESAT_G3RUH, &u.key_lbl[K_G3RUH]);
    u.key[K_SAVE] = make_key(root, top, K_SAVE, STR_CUBESAT_SAVE, &u.key_lbl[K_SAVE]);
    u.key[K_CLEAR] = make_key(root, top, K_CLEAR, STR_CUBESAT_CLEAR, &u.key_lbl[K_CLEAR]);

    u.ret = ui_box(root, KEYS_X, UI_PAGE_RETURN_Y, KEY_W, UI_POPUP_RETURN_H);
    ui_tile_style(u.ret, UI_TILE_NORMAL);
    lv_obj_add_flag(u.ret, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(u.ret, on_return, LV_EVENT_CLICKED, 0);
    ui_return_icon(u.ret);
}

/* ------------------------------------------------------------ the update */

/* the satellite's name for the screen and the records ("" -> the NORAD) */
static void sat_name(const struct cube_sat *e, char *out, int cap)
{
    if (e->name[0]) {
        int k = 0;

        for (; e->name[k] && k < cap - 1; k++)
            out[k] = e->name[k];
        out[k] = 0;
    } else {
        format(out, cap, "%lu", (unsigned long)e->catalog);
    }
}

static void show(lv_obj_t *o, int on)
{
    if (on)
        lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}

static void set_view(int v)
{
    int main = v == V_MAIN;

    show(u.lock, main);
    show(u.centre, main);
    show(u.counts, main);
    show(u.note, main);
    for (int i = 0; i < ROWS; i++)
        show(u.row[i], main);
    show(u.s_title, !main);
    show(u.s_note, !main);
    for (int i = 0; i < SROWS; i++)
        show(u.srow[i], !main);
    show(u.key[K_G3RUH], main);
    show(u.key[K_SAVE], main);
    show(u.key[K_CLEAR], main);
    lv_label_set_text(u.key_lbl[K_SATS], tr_id(main ? STR_CUBESAT_SATS : STR_CUBESAT_TUNE));
}

static void update_main(const struct cubesat_status *s)
{
    char t[CUBE_TNC2_MAX + 24];
    int32_t o = s->offset_dhz;

    format(t, sizeof t, tr(STR_CUBESAT_LOCK_OFFSET), tr_id(s->locked ? STR_CUBESAT_LOCK : STR_CUBESAT_HUNTING),
           o < 0 ? "-" : "+", (unsigned long)((o < 0 ? -o : o) / 10), (unsigned long)((o < 0 ? -o : o) % 10));
    lv_label_set_text(u.lock, t);
    lv_obj_set_style_text_color(u.lock, ui_c(s->locked ? UI_GREEN : UI_DIM), 0);

    format(t, sizeof t, tr(STR_CUBESAT_CENTRE_LINE), s->centre_hz,
           tr_id(s->scrambled ? STR_CUBESAT_G3RUH : STR_CUBESAT_NRZI), s->loop_bw);
    lv_label_set_text(u.centre, t);

    format(t, sizeof t, tr(STR_CUBESAT_COUNTS), (unsigned long)s->counts.frames, (unsigned long)s->counts.dropped,
           (unsigned long)s->counts.locks, (unsigned long)s->us_per_s);
    lv_label_set_text(u.counts, t);

    if (scroll > s->n - 1)
        scroll = s->n - 1;
    if (scroll < 0)
        scroll = 0;
    for (int i = 0; i < ROWS; i++) {
        struct cube_frame f;

        if (cubesat_rx_frame(scroll + i, &f) == 0)
            lv_label_set_text(u.row[i], f.text);
        else
            lv_label_set_text(u.row[i], "");
    }
    lv_label_set_long_mode(u.row[0], s->n ? LV_LABEL_LONG_CLIP : LV_LABEL_LONG_WRAP);
    if (s->n == 0) {
        format(t, sizeof t, tr(STR_CUBESAT_NO_FRAMES), s->centre_hz);
        lv_label_set_text(u.row[0], t);
        lv_obj_set_style_text_color(u.row[0], ui_c(UI_DIM), 0);
    } else {
        lv_obj_set_style_text_color(u.row[0], ui_c(UI_FG), 0);
    }

    if (s->tuned[0]) {
        format(t, sizeof t, tr(STR_CUBESAT_TUNED), s->tuned);
        lv_label_set_text(u.note, t);
    } else if (s->save && s->error) {
        lv_label_set_text(u.note, tr(STR_CUBESAT_NO_SAVE));
    } else {
        lv_label_set_text(u.note, tr(STR_CUBESAT_HINT));
    }

    /* G3RUH and SAVE show their state in the tile colour */
    ui_tile_style(u.key[K_G3RUH], s->scrambled ? UI_TILE_CYAN : UI_TILE_NORMAL);
    ui_tile_style(u.key[K_SAVE], s->save ? UI_TILE_CYAN : UI_TILE_NORMAL);
}

static void update_sats(const struct cubesat_status *s)
{
    struct cube_sat_list list;
    char t[48], name[CUBE_NAME];

    cubesat_rx_sats(&list);
    if (list.n == 0) {
        for (int i = 0; i < SROWS; i++)
            lv_label_set_text(u.srow[i], "");
        lv_label_set_text(u.s_note, tr_id(s->sats_state == -2 ? STR_CUBESAT_NO_CARD : STR_CUBESAT_NO_SATS));
        return;
    }
    if (pick >= list.n)
        pick = list.n - 1;
    if (pick < 0)
        pick = 0;
    if (pick < sat_first)
        sat_first = pick;
    if (pick >= sat_first + SROWS)
        sat_first = pick - SROWS + 1;
    for (int i = 0; i < SROWS; i++) {
        int j = sat_first + i;

        if (j < list.n) {
            const struct cube_sat *e = &list.e[j];

            sat_name(e, name, sizeof name);
            format(t, sizeof t, tr(STR_CUBESAT_SAT_ROW), name, (unsigned long)(e->down_hz / 1000000u),
                   (unsigned long)(e->down_hz / 1000u % 1000u), cube_mode_name(e->mode));
            lv_label_set_text(u.srow[i], t);
            lv_obj_set_style_bg_opa(u.srow[i], j == pick ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
            lv_obj_set_style_bg_color(u.srow[i], ui_c(UI_SELECT), 0);
        } else {
            lv_label_set_text(u.srow[i], "");
            lv_obj_set_style_bg_opa(u.srow[i], LV_OPA_TRANSP, 0);
        }
    }
    lv_label_set_text(u.s_note, tr(STR_CUBESAT_PICK));
}

void cubesat_ui_update(void)
{
    struct cubesat_status s;

    cubesat_rx_status(&s);
    if (view != u.view_shown) {
        set_view(view);
        u.view_shown = view;
        u.seq_shown = 0xFFFFFFFFu;      /* redraw the body */
    }
    if (view == V_SATS) {
        update_sats(&s);
        return;
    }
    if (s.seq == u.seq_shown && scroll == u.scroll_shown)
        return;
    u.seq_shown = s.seq;
    u.scroll_shown = scroll;
    update_main(&s);
}

void cubesat_ui_closed(void)
{
    cubesat_rx_stop();                  /* the audio feed off; nothing keyed */
}

/* -------------------------------------------------------------- the dials */

void cubesat_ui_main(int steps)
{
    if (view == V_SATS) {
        pick += steps;
    } else {
        scroll += steps;                /* down the list, older */
    }
}

void cubesat_ui_multi(int steps)
{
    struct cubesat_status s;

    if (view == V_SATS) {
        pick += steps;
        return;
    }
    cubesat_rx_status(&s);
    cubesat_rx_set_centre(s.centre_hz + steps * 10);     /* 10 Hz a step */
}

void cubesat_ui_push(void)
{
    struct cube_sat_list list;
    char name[CUBE_NAME];
    uint32_t dial;
    struct cubesat_status s;

    if (view != V_SATS) {
        /* MULTI pushed on the main view: cycle the loop bandwidth 20/40/80 */
        cubesat_rx_status(&s);
        cubesat_rx_set_loop_bw(s.loop_bw < 40 ? 40 : s.loop_bw < 80 ? 80 : 20);
        return;
    }
    cubesat_rx_sats(&list);
    if (pick < 0 || pick >= list.n)
        return;
    cubesat_rx_status(&s);
    dial = cube_tune_dial(list.e[pick].down_hz, s.centre_hz);
    if (!dial)
        return;
    if (kit_rx_tune(KIT_RX_MAIN, dial, KIT_USB) == 0) {
        sat_name(&list.e[pick], name, sizeof name);
        cubesat_rx_set_tuned(name);
        kit_note(name);
    }
    view = V_MAIN;
}

int cubesat_ui_back(void)
{
    if (view == V_SATS) {
        view = V_MAIN;
        return 1;
    }
    return 0;
}
