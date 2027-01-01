/* EchoLink's view of NET VOICE: see el_ui.h */
#include "el_ui.h"
#include "cfg_file.h"
#include "el_run.h"
#include "entry.h"
#include "lang.h"
#include "lib.h"
#include "menu_ui.h"
#include "net_get.h"
#include "popup.h"
#include "sd_paths.h"
#include "secret_kbd.h"
#include "settings.h"
#include "theme.h"

#define X0    10
#define ROW_H 26
#define STEP  29
#define ROWS  4
#define ROW_Y 62
#define ROW_W 296
#define KEY_X 314
#define KEY_W (LV_HOR_RES - KEY_X - 10)
#define SET_X 170
#define SET_W 200

enum { V_NONE, V_MAIN, V_SETUP };
enum { K_FIND, K_MORE, K_END, K_SETUP, K_CALL, K_NAME, K_PLACE, K_PASS, K_ON, K_OFF, K_BACK };
enum { F_NONE, F_READING, F_WRITING };

static struct {
    lv_obj_t *root, *box;
    int top;
    uint8_t view, built, leave, drawn;
    uint8_t to_setup;                   /* SETUP as soon as the file is read (el_ui_setup) */
    lv_obj_t *status, *line, *text, *row[ROWS], *row_t[ROWS], *k_more, *k_end;
    lv_obj_t *call, *name, *place, *pass, *k_on, *k_off;
    int first;                          /* the first station shown: those found, then the favorites */
} p;
static struct el_cfg cfg;               /* the page's copy */
static uint8_t loaded, file;
static char buf[1024];                  /* lent to cfg_file.h; the password in it: wiped after */
static struct sbx_el_entry found[EL_FOUND];
static int n_found;

static void build(int view);

/* ------------------------------------------------------------ the card's file */

static void save(void)
{
    int n;

    el_run_cfg(&cfg);
    if (file != F_NONE)
        return;                         /* one under way: written again after it (file_poll) */
    n = el_cfg_write(&cfg, buf, sizeof buf, 0);
    if (n < 0)
        return;
    file = F_WRITING;
    cfg_file_write(SDF_ECHOLINK, buf, n);
}

static void file_poll(void)
{
    int st = cfg_file_state();

    if (file == F_NONE || st == CFG_F_BUSY)
        return;
    if (file == F_READING) {
        if (st == CFG_F_READ)
            el_cfg_parse(&cfg, buf, cfg_file_len());
        else
            el_cfg_default(&cfg);
        loaded = 1;
        el_run_cfg(&cfg);
        p.drawn = 0;
    } else if (st == CFG_F_NOCARD || st == CFG_F_FAILED) {
        menu_ui_note(tr(STR_ALLSTAR_NOT_SAVED));
    }
    net_get_wipe(buf, sizeof buf);
    file = F_NONE;
}

int el_ui_saving(void)
{
    return file == F_WRITING;
}

/* ------------------------------------------------------------ the keys */

static void refused(int r)
{
    static const uint16_t why[] = { 0, STR_ECHOLINK_IS_OFF, STR_ECHOLINK_NEED_CALL, STR_ECHOLINK_LINK_CALL,
                                    STR_ECHOLINK_NEED_PASS, STR_NETVOICE_NEED_WIFI };
    struct el_status s;

    if (r == EL_RUN_GATE) {
        el_run_status(&s);
        if (s.block && s.block < sizeof why / sizeof why[0])
            menu_ui_note(tr_id(why[s.block]));
        return;
    }
    menu_ui_note(tr_id(r == EL_RUN_OTHER ? STR_ECHOLINK_OTHER : r == EL_RUN_CALL ? STR_ECHOLINK_BAD_CALL :
                       STR_ALLSTAR_NO_MEM));
}

static void find_done(const char *t)
{
    int r;

    if (!t[0])
        return;
    r = el_run_search(t);
    if (r)
        refused(r);
    p.first = 0;
    p.drawn = 0;
}

static void call_done(const char *t)
{
    if (!t[0])
        cfg.call[0] = 0;                /* My Station's again */
    else if (!el_call(t, cfg.call))
        menu_ui_note(tr(STR_ECHOLINK_BAD_CALL));
    save();
    p.drawn = 0;
}

static void name_done(const char *t)
{
    format(cfg.name, sizeof cfg.name, "%s", t);
    save();
    p.drawn = 0;
}

static void place_done(const char *t)
{
    format(cfg.place, sizeof cfg.place, "%s", t);
    save();
    p.drawn = 0;
}

static void pass_done(const char *t)
{
    net_get_wipe(cfg.pw, sizeof cfg.pw);
    format(cfg.pw, sizeof cfg.pw, "%s", t);
    save();
    p.drawn = 0;
}

static void on_key(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);

    if (!loaded && k != K_BACK)
        return;
    switch (k) {
    case K_FIND:
        ui_entry_open(tr(STR_ECHOLINK_WHO), UI_ENTRY_CALL, "", EL_CALL - 1, find_done);
        break;
    case K_MORE:
        p.first += ROWS;
        if (p.first >= n_found + cfg.n_fav)
            p.first = 0;
        p.drawn = 0;
        break;
    case K_END:
        el_run_end();
        break;
    case K_SETUP:
        build(V_SETUP);
        break;
    case K_CALL:
        ui_entry_open(tr(STR_ECHOLINK_CALL), UI_ENTRY_CALL, cfg.call, EL_CALL - 1, call_done);
        ui_entry_web_enter_ok();        /* a setting: nothing sent */
        break;
    case K_NAME:
        ui_entry_open(tr(STR_ECHOLINK_NAME), UI_ENTRY_LINE, cfg.name, EL_NAME - 1, name_done);
        ui_entry_web_enter_ok();
        break;
    case K_PLACE:
        ui_entry_open(tr(STR_ECHOLINK_PLACE), UI_ENTRY_LINE, cfg.place, EL_PLACE - 1, place_done);
        ui_entry_web_enter_ok();
        break;
    case K_PASS:
        ui_secret_kbd_open(tr(STR_ECHOLINK_PASS), tr(STR_ALLSTAR_SHOW), EL_PW - 1, pass_done);
        break;
    case K_ON:
    case K_OFF:
        cfg.on = k == K_ON;
        if (!cfg.on)
            el_run_end();
        save();
        p.drawn = 0;
        break;
    case K_BACK:
        el_ui_back();
        break;
    }
}

/* the station of row @i: one found, else a favorite; 0 none */
static const char *row_call(int i)
{
    int at = p.first + i;

    if (at < n_found)
        return found[at].call;
    return at - n_found < cfg.n_fav ? cfg.fav[at - n_found] : 0;
}

static void on_row(lv_event_t *e)
{
    const char *c = row_call((int)(intptr_t)lv_event_get_user_data(e));
    char call[EL_CALL];
    int r;

    if (!loaded || !c)
        return;
    format(call, sizeof call, "%s", c);
    r = el_run_connect(call);
    if (r) {
        refused(r);
        return;
    }
    el_fav_add(&cfg, call);
    save();
    p.first = 0;
    p.drawn = 0;
}

/* ------------------------------------------------------------ the views */

static lv_obj_t *key(int x, int y, int w, int h, lv_event_cb_t cb, int arg, const char *t, lv_obj_t **txt)
{
    lv_obj_t *b = ui_box(p.box, x, y, w, h), *l;

    ui_tile_style(b, UI_TILE_NORMAL);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, (void *)(intptr_t)arg);
    l = ui_text(b, &ui_font_semi_14, UI_FG, t);
    if (txt) {
        *txt = l;
        lv_obj_set_pos(l, 8, (h - 16) / 2);
        lv_obj_set_width(l, w - 12);
        lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
        lv_obj_set_height(l, lv_font_get_line_height(&ui_font_semi_14));
    } else {
        lv_obj_center(l);
    }
    return b;
}

static lv_obj_t *words(int x, int y, const lv_font_t *f, uint32_t colour, const char *t)
{
    lv_obj_t *l = ui_text(p.box, f, colour, t);

    lv_obj_set_pos(l, x, y);
    return l;
}

static lv_obj_t *setting(int i, int str, int arg)
{
    lv_obj_t *t;

    words(X0, 9 + i * STEP, &ui_font_semi_14, UI_DIM, tr_id(str));
    key(SET_X, 4 + i * STEP, SET_W, ROW_H, on_key, arg, "", &t);
    return t;
}

static void build(int view)
{
    lv_obj_t *k, *l;

    if (p.box)
        lv_obj_delete(p.box);
    p.box = ui_box(p.root, 0, p.top, LV_HOR_RES, LV_VER_RES - 23 - p.top);
    lv_obj_set_style_bg_color(p.box, ui_c(UI_BG1), 0);
    lv_obj_set_style_bg_opa(p.box, LV_OPA_COVER, 0);
    lv_obj_add_flag(p.box, LV_OBJ_FLAG_CLICKABLE);     /* the page under it takes no touch */
    p.view = (uint8_t)view;
    p.built = 1;
    p.drawn = 0;
    if (view == V_MAIN) {
        p.status = words(X0, 4, &ui_font_bold_16, UI_FG, "");
        p.line = words(X0, 26, &ui_font_semi_14, UI_DIM, "");
        for (int i = 0; i < ROWS; i++)
            p.row[i] = key(X0, ROW_Y + i * STEP, ROW_W, ROW_H, on_row, i, "", &p.row_t[i]);
        p.text = words(X0, ROW_Y - 14, &ui_font_semi_14, UI_CYAN, "");
        lv_obj_set_size(p.text, ROW_W, ROWS * STEP + 12);
        lv_label_set_long_mode(p.text, LV_LABEL_LONG_CLIP);
        key(KEY_X, ROW_Y, KEY_W, ROW_H, on_key, K_FIND, tr(STR_ECHOLINK_FIND), 0);
        p.k_more = key(KEY_X, ROW_Y + STEP, KEY_W, ROW_H, on_key, K_MORE, tr(STR_ECHOLINK_MORE), 0);
        p.k_end = key(KEY_X, ROW_Y + 2 * STEP, KEY_W, ROW_H, on_key, K_END, tr(STR_ALLSTAR_END), 0);
        key(KEY_X, ROW_Y + 3 * STEP, KEY_W, ROW_H, on_key, K_SETUP, tr(STR_ALLSTAR_SETUP), 0);
        words(X0, ROW_Y + ROWS * STEP, &ui_font_semi_10, UI_DIM,
              "EchoLink is a trademark of Synergenics, LLC.\n"
              "ShackBox is not affiliated with or endorsed by it.");
    } else {
        p.call = setting(0, STR_ECHOLINK_CALL, K_CALL);
        p.name = setting(1, STR_ECHOLINK_NAME, K_NAME);
        p.place = setting(2, STR_ECHOLINK_PLACE, K_PLACE);
        p.pass = setting(3, STR_ECHOLINK_PASS, K_PASS);
        words(X0, 9 + 4 * STEP, &ui_font_semi_14, UI_DIM, "EchoLink");
        p.k_on = key(SET_X, 4 + 4 * STEP, 97, ROW_H, on_key, K_ON, tr(STR_DISP_ON), 0);
        p.k_off = key(SET_X + 103, 4 + 4 * STEP, 97, ROW_H, on_key, K_OFF, tr(STR_DISP_OFF), 0);
        l = words(X0, 4 + 5 * STEP, &ui_font_semi_10, UI_DIM, tr(STR_ECHOLINK_HELP));
        lv_obj_set_width(l, 380);
        lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    }
    k = ui_box(p.box, LV_HOR_RES - 10 - UI_POPUP_RETURN_W, UI_PAGE_RETURN_Y - p.top, UI_POPUP_RETURN_W, UI_POPUP_RETURN_H);
    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, on_key, LV_EVENT_CLICKED, (void *)(intptr_t)K_BACK);
    ui_return_icon(k);
}

void el_ui_open(lv_obj_t *root, int top)
{
    memset(&p, 0, sizeof p);
    p.root = root;
    p.top = top;
    if (el_run_have_cfg()) {            /* read since the start: what is in use */
        el_run_cfg_get(&cfg);
        loaded = 1;
        el_run_cfg(&cfg);               /* My Station's call sign may be another now */
    } else {
        loaded = 0;
        file = F_READING;
        cfg_file_read(SDF_ECHOLINK, buf, sizeof buf);
    }
    build(V_MAIN);
}

int el_ui_is_open(void)
{
    return p.view != V_NONE;
}

void el_ui_setup(void)
{
    if (p.view == V_MAIN)
        p.to_setup = 1;
}

int el_ui_in_setup(void)
{
    return p.to_setup || p.view == V_SETUP;
}

static void leave(void)
{
    if (p.box)
        lv_obj_delete(p.box);
    memset(&p, 0, sizeof p);
}

int el_ui_back(void)
{
    if (p.view == V_SETUP) {
        build(V_MAIN);
        return 1;
    }
    if (p.view == V_MAIN) {
        if (el_run_on())
            menu_ui_note(tr(STR_ECHOLINK_PTT));         /* still connected: the PTT is still its */
        p.leave = 1;                    /* at the next update: a key of the box may be calling */
        return 1;
    }
    return 0;
}

void el_ui_closed(void)
{
    memset(&p, 0, sizeof p);            /* its objects went with the page */
    if (file == F_READING) {
        file = F_NONE;
        net_get_wipe(buf, sizeof buf);
    }
}

/* ------------------------------------------------------------ what is shown */

static int end_str(int e)
{
    static const uint16_t t[ELE_N] = {
        0, STR_ALLSTAR_E_ENDED, STR_ALLSTAR_E_NET, STR_ECHOLINK_E_DIR, STR_ECHOLINK_E_LOGIN, STR_ECHOLINK_E_PASS,
        STR_ECHOLINK_E_NONE, STR_ALLSTAR_E_NOANSWER, STR_ECHOLINK_E_REFUSED, STR_ECHOLINK_E_THEM, STR_ALLSTAR_E_LOST,
        0,
    };

    return e > 0 && e < ELE_N ? t[e] : 0;
}

static void text(lv_obj_t *l, const char *t)
{
    if (lv_strcmp(lv_label_get_text(l), t))
        lv_label_set_text(l, t);
}

static void show(lv_obj_t *o, int on)
{
    if (on)
        lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}

static void draw_main(const struct el_status *s)
{
    int up = s->phase == ELP_UP, bad = s->end > ELE_BY_US && s->end != ELE_LISTED;
    char t[96];
    const char *l;

    switch (s->phase) {
    case ELP_UP:
        lv_snprintf(t, sizeof t, "%s %s %s  %u:%02u", tr(STR_ECHOLINK_CONTACT), s->who[0] ? s->who : s->what, s->name,
                    (unsigned)(s->up_s / 60), (unsigned)(s->up_s % 60));
        break;
    case ELP_SIGN_IN:
        lv_snprintf(t, sizeof t, "%s", tr(STR_ECHOLINK_SIGNING));
        break;
    case ELP_LIST:
        lv_snprintf(t, sizeof t, "%s", tr(STR_ECHOLINK_READING));
        break;
    case ELP_CALL:
        lv_snprintf(t, sizeof t, "%s %s...", tr(STR_ALLSTAR_CALLING), s->what);
        break;
    default:
        if (s->end == ELE_LISTED)
            lv_snprintf(t, sizeof t, tr(STR_ECHOLINK_FOUND), (unsigned)n_found, s->what);
        else
            lv_snprintf(t, sizeof t, "%s", s->end ? tr_id(end_str(s->end)) : tr(STR_ALLSTAR_E_ENDED));
        break;
    }
    text(p.status, t);
    lv_obj_set_style_text_color(p.status, ui_c(up ? UI_GREEN : bad ? UI_AMBER : UI_FG), 0);
    if (s->talking) {
        lv_snprintf(t, sizeof t, "%s  %u:%02u", tr(STR_NETVOICE_TALKING), (unsigned)(s->talk_s / 60),
                    (unsigned)(s->talk_s % 60));
        l = t;
    } else if (s->hearing) {
        l = tr(STR_ALLSTAR_HEARD);
    } else if (up && s->talk_why == ELT_TX_OFF) {
        l = tr(STR_ALLSTAR_TX_OFF);
    } else if (up && s->other_codec) {
        l = tr(STR_ECHOLINK_CODEC);
    } else {
        l = s->on ? tr(STR_ECHOLINK_PTT) : tr(STR_ECHOLINK_PICK);
    }
    text(p.line, l);
    lv_obj_set_style_text_color(p.line, ui_c(s->talking ? UI_RED : s->hearing ? UI_GREEN : UI_DIM), 0);
    text(p.text, up ? s->text : "");
    show(p.text, up);
    ui_tile_style(p.k_end, s->on ? UI_TILE_CYAN : UI_TILE_OFF);
    ui_tile_style(p.k_more, !up && n_found + cfg.n_fav > ROWS ? UI_TILE_NORMAL : UI_TILE_OFF);
    for (int i = 0; i < ROWS; i++) {
        const char *c = up ? 0 : row_call(i);
        int at = p.first + i;

        show(p.row[i], c != 0);
        if (!c)
            continue;
        if (at < n_found)
            lv_snprintf(t, sizeof t, "%s  %s%s%s", c, found[at].desc, found[at].busy ? "  " : "",
                        found[at].busy ? tr(STR_ECHOLINK_BUSY) : "");
        else
            lv_snprintf(t, sizeof t, "%s", c);
        text(p.row_t[i], t);
    }
}

static void draw_setup(void)
{
    struct settings s;

    settings_get(&s);
    text(p.call, cfg.call[0] ? cfg.call : s.ft8_call[0] ? s.ft8_call : tr(STR_ALLSTAR_NOT_SET));
    text(p.name, cfg.name[0] ? cfg.name : tr(STR_ALLSTAR_NOT_SET));
    text(p.place, cfg.place[0] ? cfg.place : tr(STR_ALLSTAR_NOT_SET));
    text(p.pass, cfg.pw[0] ? "********" : tr(STR_ALLSTAR_NOT_SET));
    ui_tile_style(p.k_on, cfg.on ? UI_TILE_CYAN : UI_TILE_NORMAL);
    ui_tile_style(p.k_off, cfg.on ? UI_TILE_NORMAL : UI_TILE_CYAN);
}

void el_ui_update(void)
{
    static struct el_status was, s;     /* off the gui task's stack */

    file_poll();
    if (p.view == V_NONE)
        return;
    if (p.leave) {
        if (file == F_NONE)             /* the card first: a few ms */
            leave();
        return;
    }
    if (!p.built)
        build(p.view);
    if (p.to_setup && loaded) {         /* what SETUP shows is read now */
        p.to_setup = 0;
        build(V_SETUP);
    }
    el_run_status(&s);
    s.heard = s.sent = s.lost = 0;      /* not shown */
    if (p.drawn && !memcmp(&s, &was, sizeof s))
        return;
    was = s;
    p.drawn = 1;
    n_found = el_run_found(found, EL_FOUND);
    if (p.first >= n_found + cfg.n_fav)
        p.first = 0;
    if (p.view == V_MAIN)
        draw_main(&s);
    else
        draw_setup();
}
