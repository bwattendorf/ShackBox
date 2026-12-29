/* SET > Online Update: see upd_ui.h */
#include <stdint.h>

#include "FreeRTOS.h"
#include "task.h"
#include "lang.h"
#include "lib.h"
#include "menu_ui.h"
#include "popup.h"
#include "radio.h"
#include "settings.h"
#include "batt_low.h"
#include "theme.h"
#include "tx_guard.h"
#include "upd_run.h"
#include "upd_ui.h"
#include "upd_view.h"
#include "wifi.h"

#define LBL_X 10
#define VAL_X 84
#define ROW_H 22
#define KEY_H 34
#define KEY_W 87                        /* four and the return key fit side by side */

enum { L_RUN, L_OFFER, L_NOTES, L_STATUS, L_N };

static struct {
    lv_obj_t *root;
    lv_obj_t *val[L_N], *hint;
    lv_obj_t *key[UPV_KEYS];
    lv_obj_t *beta;
    struct upd_view v;
    void (*exit)(void);
    uint32_t shown;                     /* the tick last drawn */
} p;

static void view_now(struct upd_view *v)
{
    struct upd_run_status s;
    struct upd_view_in in = { 0 };
    struct wifi_status w;

    upd_run_status(&s);
    wifi_status(&w);
    in.seq = upd_run_seq();
    in.beta = upd_run_beta();
    in.keys = upd_run_keys();
    in.keyed = radio_tx.on;
    in.tx_on = tx_guard_enabled();
    in.battery_ok = radio_vd_mv >= BATT_CLEAR_MV;
    in.wifi_joined = w.on && w.state == WIFI_CONNECTED;
    upd_view_make(&s, &in, v);
}

static void on_key(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    static const int ops[UPV_KEYS] = { UPR_CHECK, UPR_GET, UPR_INSTALL, UPR_ROLLBACK };
    struct upd_view v;

    view_now(&v);                       /* as it is now, not as last drawn */
    if (k < 0 || k >= UPV_KEYS || !v.key_on[k])
        return;
    upd_run_ask(ops[k], k == UPV_GET || k == UPV_INSTALL ? v.consent : 0);
    p.shown = 0;
}

/* BETA BUILDS: ON only after its message is agreed to, OFF at once. The
 * offer shown was the other folder's: CHECK asks again */
static int put_beta(struct settings *s, void *arg)
{
    s->upd_beta = *(const uint8_t *)arg;
    return 1;
}

static void set_beta(uint8_t on)
{
    settings_update(put_beta, &on);
    upd_run_ask(UPR_CHECK, 0);
    p.shown = 0;
}

static void beta_yes(void)
{
    struct upd_view v;

    view_now(&v);                       /* a job may have begun behind the question */
    if (v.beta_on)
        set_beta(1);
}

static void on_beta(lv_event_t *e)
{
    struct upd_view v;

    (void)e;
    view_now(&v);
    if (!v.beta_on)
        return;
    if (upd_run_beta())
        set_beta(0);
    else
        menu_ui_yes(tr(STR_UPD_BETA_ASK), tr(STR_UPD_BETA_YES), beta_yes);
}

static void on_return(lv_event_t *e)
{
    (void)e;
    if (p.exit)
        p.exit();
}

static lv_obj_t *key_h(int x, int y, int w, int h, const char *name, lv_event_cb_t cb, int user)
{
    lv_obj_t *k = ui_box(p.root, x, y, w, h);

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, (void *)(intptr_t)user);
    if (*name) {
        lv_obj_t *l = ui_text(k, &ui_font_semi_12, UI_FAINT, name);

        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_center(l);
    }
    return k;
}

static lv_obj_t *key(int x, int y, int w, const char *name, lv_event_cb_t cb, int user)
{
    return key_h(x, y, w, KEY_H, name, cb, user);
}

void upd_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    static const uint16_t names[L_N] = { STR_UPD_L_RUNNING, STR_UPD_L_OFFERED, STR_UPD_L_NOTES, STR_UPD_L_STATUS };
    static const uint16_t keys[UPV_KEYS] = { STR_UPD_K_CHECK, STR_UPD_K_DOWNLOAD, STR_UPD_K_INSTALL, STR_UPD_K_BACK };
    int h, ky;

    lv_obj_update_layout(root);
    h = lv_obj_get_height(root);
    p.root = root;
    p.exit = exit;
    ky = h - KEY_H - 4;
    for (int i = 0; i < L_N; i++) {
        int y = top + 6 + (i < L_STATUS ? i : i + 1) * ROW_H;   /* the notes may take two lines */
        lv_obj_t *l = ui_text(root, &ui_font_semi_14, UI_DIM, tr_id(names[i]));

        lv_obj_set_pos(l, LBL_X, y + 2);
        p.val[i] = ui_text(root, &ui_font_semi_14, UI_FG, "");
        lv_obj_set_pos(p.val[i], VAL_X, y + 2);
        lv_obj_set_width(p.val[i], LV_HOR_RES - VAL_X - 8);
        lv_label_set_long_mode(p.val[i], LV_LABEL_LONG_WRAP);
        if (i == L_RUN || i == L_OFFER) {     /* one line each: the next row is right under it */
            lv_obj_set_height(p.val[i], ROW_H - 3);
            lv_label_set_long_mode(p.val[i], LV_LABEL_LONG_DOT);
        }
    }
    p.hint = ui_text(root, &ui_font_semi_12, UI_FAINT, "");
    lv_obj_set_pos(p.hint, LBL_X, ky - 22);
    lv_obj_set_width(p.hint, LV_HOR_RES - 2 * LBL_X);
    for (int k = 0; k < UPV_KEYS; k++)
        p.key[k] = key(10 + k * (KEY_W + 6), ky, KEY_W, tr_id(keys[k]), on_key, k);
    ui_return_icon(key(LV_HOR_RES - 10 - UI_POPUP_RETURN_W, ky, UI_POPUP_RETURN_W, "", on_return, -1));
    p.beta = key_h(10, ky - 52, 180, 26, " ", on_beta, 0);
    p.shown = 0;
    upd_ui_update();
}

void upd_ui_closed(void)
{
    p.root = 0;
}

void upd_ui_update(void)
{
    uint32_t now = xTaskGetTickCount();
    struct upd_view *v = &p.v;

    if (!p.root || (p.shown && now - p.shown < pdMS_TO_TICKS(250)))
        return;
    p.shown = now ? now : 1;
    view_now(v);
    lv_label_set_text(p.val[L_RUN], v->running);
    lv_label_set_text(p.val[L_OFFER], v->offered);
    lv_label_set_text(p.val[L_NOTES], v->notes);
    lv_label_set_text(p.val[L_STATUS], v->status);
    lv_obj_set_style_text_color(p.val[L_STATUS], ui_c(v->status_bad ? UI_AMBER : UI_FG), 0);
    lv_label_set_text(p.hint, v->hint);
    lv_obj_set_style_text_color(p.hint, ui_c(v->hint_bad ? UI_AMBER : UI_FAINT), 0);
    {
        lv_obj_t *l = lv_obj_get_child(p.beta, 0);
        int on = upd_run_beta();

        lv_label_set_text(l, on ? tr(STR_UPD_BETA_ON) : tr(STR_UPD_BETA_OFF));
        ui_tile_style(p.beta, !v->beta_on ? UI_TILE_OFF : on ? UI_TILE_AMBER : UI_TILE_NORMAL);
        lv_obj_set_style_text_color(l, ui_c(v->beta_on ? UI_FG : UI_FAINT), 0);
    }
    for (int k = 0; k < UPV_KEYS; k++) {
        ui_tile_style(p.key[k], v->key_on[k] ? UI_TILE_NORMAL : UI_TILE_OFF);
        lv_obj_set_style_text_color(lv_obj_get_child(p.key[k], 0), ui_c(v->key_on[k] ? UI_FG : UI_FAINT), 0);
    }
}

/* a DOWNLOAD that ended with another page open: said in a popup */
void upd_ui_watch(void)
{
    static uint32_t seen;
    struct upd_run_status s;
    struct upd_view v;
    char text[200];
    int ready;

    upd_run_status(&s);
    if (s.ended == seen || radio_tx.on)
        return;
    if (s.op == UPR_GET && !p.root) {
        ready = s.result == 0 && s.downloaded;
        view_now(&v);
        lv_snprintf(text, sizeof text, ready ? tr(STR_UPD_POP_READY) : tr(STR_UPD_POP_STOPPED), v.status);
        if (menu_ui_update_said(text, tr(STR_UPD_POP_OPEN)))
            return;                     /* another question is on the screen: after it */
    }
    seen = s.ended;
}
