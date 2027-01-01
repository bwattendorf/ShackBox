/* AllStar's view of NET VOICE: see as_ui.h */
#include "as_ui.h"
#include "as_run.h"
#include "cfg_file.h"
#include "entry.h"
#include "lang.h"
#include "lib.h"
#include "menu_ui.h"
#include "net_get.h"
#include "popup.h"
#include "sd_paths.h"
#include "secret_kbd.h"
#include "theme.h"

#define X0    10
#define ROW_H 26
#define STEP  29
#define ROWS  4
#define KEY_X 314
#define KEY_W (LV_HOR_RES - KEY_X - 10)

enum { V_NONE, V_MAIN, V_SETUP };
enum { K_CALL, K_END, K_SETUP, K_NODE, K_PASS, K_ON, K_OFF, K_BACK };
enum { F_NONE, F_READING, F_WRITING };

static struct {
    lv_obj_t *root, *box;
    int top;
    uint8_t view, built, leave, drawn;
    uint8_t to_setup;                   /* SETUP as soon as the file is read (as_ui_setup) */
    lv_obj_t *status, *line, *msg, *row[ROWS], *row_t[ROWS], *k_end, *node, *pass, *k_on, *k_off;
} p;
static struct as_cfg cfg;               /* the page's copy */
static uint8_t loaded, file;
static char buf[1024];                  /* lent to cfg_file.h; the password in it: wiped after */

static void build(int view);

/* ------------------------------------------------------------ the card's file */

static void save(void)
{
    int n;

    as_run_cfg(&cfg);
    if (file != F_NONE)
        return;                         /* one under way: written again after it (update) */
    n = as_cfg_write(&cfg, buf, sizeof buf, 0);
    if (n < 0)
        return;
    file = F_WRITING;
    cfg_file_write(SDF_ALLSTAR, buf, n);
}

static void file_poll(void)
{
    int st = cfg_file_state();

    if (file == F_NONE || st == CFG_F_BUSY)
        return;
    if (file == F_READING) {
        if (st == CFG_F_READ)
            as_cfg_parse(&cfg, buf, cfg_file_len());
        else
            as_cfg_default(&cfg);
        loaded = 1;
        as_run_cfg(&cfg);
        p.drawn = 0;
    } else if (st == CFG_F_NOCARD || st == CFG_F_FAILED) {
        menu_ui_note(tr(STR_ALLSTAR_NOT_SAVED));
    }
    net_get_wipe(buf, sizeof buf);
    file = F_NONE;
}

int as_ui_saving(void)
{
    return file == F_WRITING;
}

/* ------------------------------------------------------------ the keys */

static void connect_to(uint32_t node)
{
    int r = as_run_connect(node);

    if (r == AS_RUN_OK) {
        as_fav_add(&cfg, node, 0);
        save();
        p.built = 0;                    /* the rows in their new order */
        return;
    }
    if (r == AS_RUN_GATE) {
        struct as_status s;

        as_run_status(&s);
        menu_ui_note(tr_id(s.block == AS_OFF ? STR_ALLSTAR_IS_OFF : s.block == AS_NO_NODE ? STR_ALLSTAR_NEED_NODE :
                           s.block == AS_NO_PASSWORD ? STR_ALLSTAR_NEED_PASS :
                           s.block == AS_NO_WIFI ? STR_NETVOICE_NEED_WIFI : STR_ALLSTAR_NOT_YET));
        return;
    }
    menu_ui_note(tr_id(r == AS_RUN_TERMINAL ? STR_ALLSTAR_TERM_ON : r == AS_RUN_NODE ? STR_ALLSTAR_BAD_NODE :
                       r == AS_RUN_OTHER ? STR_ECHOLINK_OTHER :
                       STR_ALLSTAR_NO_MEM));
}

static uint32_t number(const char *t)
{
    uint32_t v = 0;

    for (; *t >= '0' && *t <= '9' && v < AS_NODE_MAX; t++)
        v = v * 10 + (uint32_t)(*t - '0');
    return v > AS_NODE_MAX ? 0 : v;
}

static void call_done(const char *t)
{
    if (t[0])
        connect_to(number(t));
}

static void node_done(const char *t)
{
    cfg.node = number(t);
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
    char t[12] = "";

    if (!loaded)
        return;
    switch ((int)(intptr_t)lv_event_get_user_data(e)) {
    case K_CALL:
        ui_entry_open(tr(STR_ALLSTAR_WHICH), UI_ENTRY_DIGITS, "", 7, call_done);
        break;
    case K_END:
        as_run_end();
        break;
    case K_SETUP:
        build(V_SETUP);
        break;
    case K_NODE:
        if (cfg.node)
            format(t, sizeof t, "%u", (unsigned)cfg.node);
        ui_entry_open(tr(STR_ALLSTAR_MY_NODE), UI_ENTRY_DIGITS, t, 7, node_done);
        ui_entry_web_enter_ok();        /* a setting: nothing sent */
        break;
    case K_PASS:
        ui_secret_kbd_open(tr(STR_ALLSTAR_PASS), tr(STR_ALLSTAR_SHOW), AS_PW - 1, pass_done);
        break;
    case K_ON:
    case K_OFF:
        cfg.on = (intptr_t)lv_event_get_user_data(e) == K_ON;
        if (!cfg.on)
            as_run_end();
        save();
        p.drawn = 0;
        break;
    case K_BACK:
        as_ui_back();
        break;
    }
}

static void on_row(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);

    if (loaded && i < cfg.n_fav)
        connect_to(cfg.fav[i].node);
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
        p.line = words(X0, 24, &ui_font_semi_14, UI_DIM, "");
        p.msg = words(X0, 42, &ui_font_semi_14, UI_CYAN, "");
        for (int i = 0; i < ROWS; i++)
            p.row[i] = key(X0, 62 + i * STEP, 296, ROW_H, on_row, i, "", &p.row_t[i]);
        key(KEY_X, 62, KEY_W, ROW_H, on_key, K_CALL, tr(STR_ALLSTAR_CALL), 0);
        p.k_end = key(KEY_X, 62 + STEP, KEY_W, ROW_H, on_key, K_END, tr(STR_ALLSTAR_END), 0);
        key(KEY_X, 62 + 2 * STEP, KEY_W, ROW_H, on_key, K_SETUP, tr(STR_ALLSTAR_SETUP), 0);
        l = words(X0, 62 + ROWS * STEP, &ui_font_semi_10, UI_DIM, "AllStarLink and AllStar are trademarks of AllStarLink, Inc.\n"
                  "ShackBox is not affiliated with or endorsed by it.");
        (void)l;
    } else {
        words(X0, 14, &ui_font_semi_14, UI_DIM, tr(STR_ALLSTAR_MY_NODE));
        key(170, 8, 200, ROW_H + 2, on_key, K_NODE, "", &p.node);
        words(X0, 48, &ui_font_semi_14, UI_DIM, tr(STR_ALLSTAR_PASS));
        key(170, 42, 200, ROW_H + 2, on_key, K_PASS, "", &p.pass);
        words(X0, 82, &ui_font_semi_14, UI_DIM, "AllStar");
        p.k_on = key(170, 76, 70, ROW_H + 2, on_key, K_ON, tr(STR_DISP_ON), 0);
        p.k_off = key(246, 76, 70, ROW_H + 2, on_key, K_OFF, tr(STR_DISP_OFF), 0);
        l = words(X0, 114, &ui_font_semi_14, UI_DIM, tr(STR_ALLSTAR_HELP));
        lv_obj_set_width(l, 350);
        lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    }
    k = ui_box(p.box, LV_HOR_RES - 10 - UI_POPUP_RETURN_W, UI_PAGE_RETURN_Y - p.top, UI_POPUP_RETURN_W, UI_POPUP_RETURN_H);
    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, on_key, LV_EVENT_CLICKED, (void *)(intptr_t)K_BACK);
    ui_return_icon(k);
}

void as_ui_open(lv_obj_t *root, int top)
{
    memset(&p, 0, sizeof p);
    p.root = root;
    p.top = top;
    if (as_run_have_cfg()) {            /* read since the start: what is in use */
        as_run_cfg_get(&cfg);
        loaded = 1;
    } else {
        loaded = 0;
        file = F_READING;
        cfg_file_read(SDF_ALLSTAR, buf, sizeof buf);
    }
    build(V_MAIN);
}

int as_ui_is_open(void)
{
    return p.view != V_NONE;
}

void as_ui_setup(void)
{
    if (p.view == V_MAIN)
        p.to_setup = 1;
}

int as_ui_in_setup(void)
{
    return p.to_setup || p.view == V_SETUP;
}

static void leave(void)
{
    if (p.box)
        lv_obj_delete(p.box);
    memset(&p, 0, sizeof p);
}

int as_ui_back(void)
{
    if (p.view == V_SETUP) {
        build(V_MAIN);
        return 1;
    }
    if (p.view == V_MAIN) {
        if (as_run_on())
            menu_ui_note(tr(STR_ALLSTAR_PTT));  /* still linked: the PTT is still its */
        p.leave = 1;                    /* at the next update: a key of the box may be calling */
        return 1;
    }
    return 0;
}

void as_ui_closed(void)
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
    static const uint16_t t[ASE_N] = {
        0, STR_ALLSTAR_E_ENDED, STR_ALLSTAR_E_NET, STR_ALLSTAR_E_LOGIN, STR_ALLSTAR_E_LOGIN, STR_ALLSTAR_E_REG,
        STR_ALLSTAR_E_NONODE, STR_ALLSTAR_E_NOANSWER, STR_ALLSTAR_E_REFUSED, STR_ALLSTAR_E_THEM, STR_ALLSTAR_E_LOST,
    };

    return e > 0 && e < ASE_N ? t[e] : 0;
}

static const char *fav_name(uint32_t node)
{
    for (int i = 0; i < cfg.n_fav; i++)
        if (cfg.fav[i].node == node)
            return cfg.fav[i].name;
    return "";
}

static void text(lv_obj_t *l, const char *t)
{
    if (lv_strcmp(lv_label_get_text(l), t))
        lv_label_set_text(l, t);
}

static void draw_main(const struct as_status *s)
{
    char t[96];
    const char *l;

    switch (s->phase) {
    case ASP_UP:
        lv_snprintf(t, sizeof t, "%s %u %s  %u:%02u", tr(STR_ALLSTAR_LINKED), (unsigned)s->to, fav_name(s->to),
                    (unsigned)(s->up_s / 60), (unsigned)(s->up_s % 60));
        break;
    case ASP_REGISTER:
        lv_snprintf(t, sizeof t, "%s", tr(STR_ALLSTAR_REGISTERING));
        break;
    case ASP_LOOKUP:
    case ASP_CALL:
        lv_snprintf(t, sizeof t, "%s %u...", tr(STR_ALLSTAR_CALLING), (unsigned)s->to);
        break;
    default:
        lv_snprintf(t, sizeof t, "%s", s->end ? tr_id(end_str(s->end)) : tr(STR_NETVOICE_NOT_LINKED));
        break;
    }
    text(p.status, t);
    lv_obj_set_style_text_color(p.status, ui_c(s->phase == ASP_UP ? UI_GREEN : s->end > ASE_BY_US ? UI_AMBER : UI_FG), 0);
    if (s->talking) {
        lv_snprintf(t, sizeof t, "%s  %u:%02u", tr(STR_NETVOICE_TALKING), (unsigned)(s->talk_s / 60),
                    (unsigned)(s->talk_s % 60));
        l = t;
    } else if (s->heard) {
        l = tr(STR_ALLSTAR_HEARD);
    } else if (s->on && s->talk_why == AST_TX_OFF) {
        l = tr(STR_ALLSTAR_TX_OFF);
    } else {
        l = s->on ? tr(STR_ALLSTAR_PTT) : tr(STR_ALLSTAR_PICK);
    }
    text(p.line, l);
    lv_obj_set_style_text_color(p.line, ui_c(s->talking ? UI_RED : s->heard ? UI_GREEN : UI_DIM), 0);
    text(p.msg, s->message);
    ui_tile_style(p.k_end, s->on ? UI_TILE_CYAN : UI_TILE_OFF);
    for (int i = 0; i < ROWS; i++) {
        if (i < cfg.n_fav) {
            lv_snprintf(t, sizeof t, "%u  %s", (unsigned)cfg.fav[i].node, cfg.fav[i].name);
            text(p.row_t[i], t);
            lv_obj_remove_flag(p.row[i], LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(p.row[i], LV_OBJ_FLAG_HIDDEN);
        }
    }
}

static void draw_setup(void)
{
    char t[16];

    lv_snprintf(t, sizeof t, "%u", (unsigned)cfg.node);
    text(p.node, cfg.node ? t : tr(STR_ALLSTAR_NOT_SET));
    text(p.pass, cfg.pw[0] ? "********" : tr(STR_ALLSTAR_NOT_SET));
    ui_tile_style(p.k_on, cfg.on ? UI_TILE_CYAN : UI_TILE_NORMAL);
    ui_tile_style(p.k_off, cfg.on ? UI_TILE_NORMAL : UI_TILE_CYAN);
}

void as_ui_update(void)
{
    static struct as_status was;
    struct as_status s;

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
    as_run_status(&s);
    s.rx_frames = s.tx_frames = s.lost = 0;     /* not shown */
    if (p.drawn && !memcmp(&s, &was, sizeof s))
        return;
    was = s;
    p.drawn = 1;
    if (p.view == V_MAIN)
        draw_main(&s);
    else
        draw_setup();
}
