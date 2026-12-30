/* The Transverter page: see xvert_ui.h */
#include <stdint.h>
#include "FreeRTOS.h"
#include "cfg_file.h"
#include "lang.h"
#include "lib.h"
#include "menu_ui.h"
#include "popup.h"
#include "sd_paths.h"
#include "theme.h"
#include "xvert_run.h"
#include "xvert_ui.h"

#define FILE_MAX 3072
#define KEY_H    26
#define ROW_H    29
#define COL_W    232

enum { K_ACCEPT = XVERT_MAX, K_OFF };

static struct {
    lv_obj_t *root, *row[XVERT_MAX], *row_txt[XVERT_MAX], *rx, *tx, *say, *accept, *off;
    void (*exit)(void);
    char *buf;
    int reading, n, sel, bad, why, state;
    uint32_t shown;
} u;
static struct xvert list[XVERT_MAX];

static void done(void)
{
    if (u.buf) {
        cfg_file_cancel();
        vPortFree(u.buf);
        u.buf = 0;
    }
}

static void on_return(lv_event_t *e)
{
    (void)e;
    if (u.exit)
        u.exit();
}

static void on_key(lv_event_t *ev)
{
    int k = (int)(intptr_t)lv_event_get_user_data(ev), r = 0;

    if (k < XVERT_MAX) {
        if (k < u.n)
            u.sel = k;
    } else if (k == K_OFF) {
        if (xvert_run_state() != XVR_OFF) {
            r = xvert_run_off();
            menu_ui_note(r ? tr(STR_CP_TRANSMITTING) : tr(STR_XVERT_OFF_NOTE));
        }
    } else if (u.sel < u.n) {
        r = xvert_run_accept(&list[u.sel]);
        menu_ui_note(r == -1 ? tr(STR_CP_TRANSMITTING) : r ? tr(STR_XVERT_NO_RX)
                     : list[u.sel].max_pct && xvert_run_tx_locked() ? tr(STR_XVERT_LOCKED) : tr(STR_XVERT_ON_NOTE));
    }
    xvert_ui_update();
}

static lv_obj_t *key(int x, int y, int w, int h, int id, const char *name, lv_obj_t **txt)
{
    lv_obj_t *k = ui_box(u.root, x, y, w, h), *l;

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, on_key, LV_EVENT_CLICKED, (void *)(intptr_t)id);
    l = ui_text(k, &ui_font_semi_14, UI_FG, name);
    lv_obj_center(l);
    if (txt)
        *txt = l;
    return k;
}

static lv_obj_t *text(int y, int colour)
{
    lv_obj_t *l = ui_text(u.root, &ui_font_semi_14, colour, "");

    lv_obj_set_pos(l, 12, y);
    lv_obj_set_width(l, LV_HOR_RES - 24);
    return l;
}

void xvert_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    int y = top + 4;
    lv_obj_t *k;

    done();
    memset(&u, 0, sizeof u);
    u.root = root;
    u.exit = exit;
    for (int i = 0; i < XVERT_MAX; i++) {
        u.row[i] = key(8 + i % 2 * (COL_W + 0), y + i / 2 * ROW_H, COL_W - 4, KEY_H, i, "", &u.row_txt[i]);
        lv_obj_add_flag(u.row[i], LV_OBJ_FLAG_HIDDEN);
    }
    y += 4 * ROW_H + 2;
    u.rx = text(y, UI_FG);
    u.tx = text(y + 18, UI_FG);
    u.say = text(y + 36, UI_AMBER);
    y = LV_VER_RES - 23 - UI_POPUP_RETURN_H - 6;
    u.accept = key(8, y, 120, UI_POPUP_RETURN_H, K_ACCEPT, tr(STR_XVERT_ACCEPT), 0);
    u.off = key(136, y, 80, UI_POPUP_RETURN_H, K_OFF, tr(STR_RADIO_OFF), 0);
    k = ui_box(root, LV_HOR_RES - 10 - UI_POPUP_RETURN_W, y, UI_POPUP_RETURN_W, UI_POPUP_RETURN_H);
    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, on_return, LV_EVENT_CLICKED, 0);
    ui_return_icon(k);
    u.state = CFG_F_BIG;                /* no memory for it: said as too large */
    u.buf = pvPortMalloc(FILE_MAX);
    if (u.buf) {
        cfg_file_read(SDF_TRANSVERT, u.buf, FILE_MAX);
        u.state = CFG_F_BUSY;
    }
    xvert_ui_update();
}

/* the list read: the one in use chosen again, by its name */
static void take(void)
{
    const struct xvert *x = xvert_run_now();

    u.state = cfg_file_state();
    if (u.state == CFG_F_READ)
        u.n = xvert_parse(u.buf, (uint32_t)cfg_file_len(), list, &u.bad, &u.why);
    done();
    for (int i = 0; x && i < u.n; i++)
        if (!lv_strcmp(list[i].name, x->name))
            u.sel = i;
}

static void say(char *t, int size)
{
    const struct xvert *x = u.sel < u.n ? &list[u.sel] : 0, *on = xvert_run_now();

    t[0] = 0;
    if (xvert_run_state() == XVR_WAS_ON)
        format(t, size, "%s", tr(STR_XVERT_WAS_ON));
    else if (u.state == CFG_F_BUSY)
        ;
    else if (u.state == CFG_F_NOFILE)
        format(t, size, "%s", tr(STR_XVERT_NO_FILE));
    else if (u.state == CFG_F_BIG)
        format(t, size, "%s", tr(STR_XVERT_BIG));
    else if (u.state != CFG_F_READ)
        format(t, size, "%s", tr(STR_XVERT_NO_CARD));
    else if (u.bad)
        lv_snprintf(t, (uint32_t)size, tr(STR_XVERT_BAD), u.bad, xvert_why(u.why));
    else if (!x)
        format(t, size, "%s", tr(STR_XVERT_EMPTY));
    else if (on && x->max_pct && xvert_run_tx_locked())
        format(t, size, "%s", tr(STR_XVERT_LOCKED));
    else if (x->rx_high)
        format(t, size, "%s", tr(STR_XVERT_TURNED));
    else
        format(t, size, "%s", tr(STR_XVERT_CONNECT));
}

/* "RX 10489.750.00 MHz (radio 432.500.00 MHz)" */
static void pair(lv_obj_t *l, const char *what, int64_t air, uint32_t hz, const char *more)
{
    char a[24], r[24], t[96];

    xvert_text(a, sizeof a, air);
    xvert_text(r, sizeof r, hz);
    lv_snprintf(t, sizeof t, tr(STR_XVERT_PAIR), what, a, r);
    if (lv_strlen(t) + lv_strlen(more) < sizeof t)
        lv_strcat(t, more);
    lv_label_set_text(l, t);
}

void xvert_ui_update(void)
{
    const struct xvert *on = xvert_run_now(), *x;
    uint32_t now, tx;
    char t[96], more[24];

    if (!u.root)
        return;
    if (u.buf && cfg_file_state() != CFG_F_BUSY)
        take();
    now = 1u + (uint32_t)u.sel * 7 + (uint32_t)u.n * 64 + (uint32_t)u.state * 1024 + (uint32_t)xvert_run_state() * 16384
        + (xvert_run_tx_locked() ? 65536u : 0);
    if (now == u.shown)
        return;
    u.shown = now;
    for (int i = 0; i < XVERT_MAX; i++) {
        if (i >= u.n) {
            lv_obj_add_flag(u.row[i], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        lv_obj_remove_flag(u.row[i], LV_OBJ_FLAG_HIDDEN);
        lv_snprintf(t, sizeof t, on && !lv_strcmp(on->name, list[i].name) ? "%s: %s" : "%s", list[i].name, tr(STR_RADIO_ON));
        lv_label_set_text(u.row_txt[i], t);
        ui_tile_style(u.row[i], i == u.sel ? UI_TILE_CYAN : UI_TILE_NORMAL);
    }
    x = u.sel < u.n ? &list[u.sel] : 0;
    if (x) {
        pair(u.rx, "RX", xvert_rx_air(x, x->if_rx), x->if_rx, "");
        if (!x->max_pct || !xvert_tx_for(x, x->if_rx, &tx)) {
            lv_label_set_text(u.tx, tr(STR_XVERT_RX_ONLY));
        } else {
            lv_snprintf(more, sizeof more, ", %d%% max", x->max_pct);
            pair(u.tx, "TX", xvert_tx_air(x, tx), tx, more);
        }
    } else {
        lv_label_set_text(u.rx, "");
        lv_label_set_text(u.tx, "");
    }
    say(t, sizeof t);
    lv_label_set_text(u.say, t);
    ui_tile_style(u.accept, x ? UI_TILE_NORMAL : UI_TILE_OFF);
    ui_tile_style(u.off, xvert_run_state() == XVR_OFF ? UI_TILE_CYAN : UI_TILE_NORMAL);
}

void xvert_ui_closed(void)
{
    done();
    u.root = 0;
}

void xvert_ui_value(char *t, int size)
{
    const struct xvert *x = xvert_run_now();

    format(t, size, "%s", x ? x->name : xvert_run_state() == XVR_WAS_ON ? "?" : tr(STR_RADIO_OFF));
}
