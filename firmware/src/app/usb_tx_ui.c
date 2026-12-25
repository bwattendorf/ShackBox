/* MENU > DIGITAL > PC TX: see usb_tx_ui.h. Keys only through usb_tx.c
 * (usb_tx_key, usb_tx_stop; CAT: usb_tx_cat_allow, which lets the PC's
 * PTT start PC TX); nothing else here transmits. */
#include "dig_ui.h"
#include "lang.h"
#include "lib.h"
#include "menu_ui.h"
#include "popup.h"
#include "radio.h"
#include "theme.h"
#include "tx_guard.h"
#include "usb_tx.h"
#include "usb_tx_ui.h"

#define INFO_X 6
#define INFO_W (DIG_UI_KEYS_X - 12)
#define LINES  4

static struct {
    lv_obj_t *root, *line[LINES], *key_l, *cat_l;
    void (*exit)(void);
    int built, busy, peak, locked, cat;
} u;

static void on_return(lv_event_t *e)
{
    (void)e;
    if (u.exit)
        u.exit();
}

/* TRANSMIT (STOP while it is on): one touch, one transmission */
static void refused(int why)
{
    menu_ui_note(why == TXG_LOCKED && usb_tx_locked() ? tr(STR_PCTX_LOCKED)
                 : why == TXG_LOCKED ? tr(STR_PCTX_NOT_NOW)
                 : why == TXG_NO_MODE ? tr(STR_PCTX_MODE) : tx_guard_why_text(why));
}

static void on_key(lv_event_t *e)
{
    int why;

    (void)e;
    if (usb_tx_busy()) {
        usb_tx_stop();                  /* CAT off too */
        u.busy = -1;
        return;
    }
    why = usb_tx_key();
    if (why != TXG_OK)
        refused(why);
    u.busy = -1;
}

/* CAT: the PC's PTT may key PC TX (on), or not (off) */
static void on_cat(lv_event_t *e)
{
    int why;

    (void)e;
    if (usb_tx_cat_allowed()) {
        usb_tx_cat_allow(0);
    } else {
        why = usb_tx_cat_allow(1);
        if (why != TXG_OK)
            refused(why);
    }
    u.busy = -1;
}

static lv_obj_t *key(int y, int h, lv_event_cb_t cb, const char *name, lv_obj_t **lbl)
{
    lv_obj_t *k = ui_box(u.root, DIG_UI_KEYS_X, y, DIG_UI_KEY_W, h), *l;

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(0x34445C), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, 0);
    if (name) {
        l = ui_text(k, strlen(name) > 6 ? &ui_font_semi_14 : &ui_font_bold_16, UI_FG, name);  /* CAT OFF, inside its key */
        lv_obj_align(l, LV_ALIGN_CENTER, 0, 0);
        if (lbl)
            *lbl = l;
    }
    return k;
}

void usb_tx_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    memset(&u, 0, sizeof u);
    u.root = root;
    u.exit = exit;
    for (int i = 0; i < LINES; i++) {
        lv_obj_t *l = ui_text(root, i ? &ui_font_semi_14 : &ui_font_bold_16, UI_FG, "");

        lv_obj_set_pos(l, INFO_X, top + 4 + i * 26 + (i == 3 ? 40 : 0));   /* under how to, three rows */
        lv_obj_set_width(l, INFO_W);
        lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
        u.line[i] = l;
    }
    key(top + 4, 50, on_key, tr(STR_PCTX_TRANSMIT), &u.key_l);
    key(top + 60, 50, on_cat, tr(STR_PCTX_CAT_OFF), &u.cat_l);
    ui_return_icon(key(UI_PAGE_RETURN_Y, UI_POPUP_RETURN_H, on_return, 0, 0));
    u.built = 1;
    u.busy = -1;
    usb_tx_ui_update();
}

void usb_tx_ui_update(void)
{
    char t[96];
    int end, busy, peak, locked, cat;

    if (!u.built)
        return;
    end = usb_tx_poll();                /* the arming let go once it is over */
    if (end == USB_TX_END_QUIET)
        menu_ui_note(tr(STR_PCTX_END_QUIET));
    else if (end == USB_TX_END_LOUD)
        menu_ui_note(tr(STR_PCTX_END_LOUD));
    else if (end == USB_TX_END_NO_PROBE)
        menu_ui_note(tr(STR_PCTX_END_NO_PROBE));
    else if (end == USB_TX_END_LINK)
        menu_ui_note(tr(STR_PCTX_END_LINK));
    busy = usb_tx_busy();
    peak = usb_tx_peak();
    locked = usb_tx_locked();
    cat = usb_tx_cat_allowed();
    if (busy == u.busy && peak / 500 == u.peak / 500 && locked == u.locked && cat == u.cat)
        return;
    u.busy = busy;
    u.peak = peak;
    u.locked = locked;
    u.cat = cat;
    lv_label_set_text(u.line[0], busy ? tr(STR_PCTX_ON_AIR) : tr(STR_PCTX_IDLE));
    lv_obj_set_style_text_color(u.line[0], ui_c(busy ? UI_RED : UI_FG), 0);
    lv_snprintf(t, sizeof t, tr(STR_PCTX_LEVEL), peak * 100 / 32767);
    lv_label_set_text(u.line[1], busy ? t : "");
    lv_label_set_text(u.line[2], cat ? tr(STR_PCTX_CAT_HOW) : tr(STR_PCTX_HOW));
    lv_label_set_text(u.line[3], locked ? tr(STR_PCTX_LOCKED) : "");
    lv_obj_set_style_text_color(u.line[3], ui_c(UI_AMBER), 0);
    lv_label_set_text(u.key_l, busy ? tr(STR_PCTX_STOP) : tr(STR_PCTX_TRANSMIT));
    lv_label_set_text(u.cat_l, cat ? tr(STR_PCTX_CAT_ON) : tr(STR_PCTX_CAT_OFF));
}

void usb_tx_ui_closed(void)
{
    if (!u.built)
        return;
    u.built = 0;
    u.root = 0;
    usb_tx_stop();                      /* nobody left to end it: now; CAT off */
}
