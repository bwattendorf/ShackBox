/* The BLUETOOTH page: see bt_ui.h */
#include <string.h>
#include "bt.h"
#include "bt_frames.h"
#include "bt_ui.h"
#include "entry.h"
#include "lib.h"
#include "menu_ui.h"
#include "popup.h"
#include "radio.h"
#include "settings.h"
#include "theme.h"
#include "lang.h"

#define LBL_X   14
#define VAL_X   120
#define ROW_H   30
#define DEVS    3                       /* rows for the list */
#define DEV_H   26
#define DEV_W   360                     /* clear of the return key */
#define KEY_W   68                      /* the keys under the list */

static const uint16_t outs[4] = { STR_BT_AUTO, STR_BT_SPK, STR_BT_HEADSET, STR_BT_BOTH };
static const uint16_t kinds[BT_KINDS] = {
    STR_BT_KIND_OTHER, STR_BT_KIND_KEYBOARD, STR_BT_KIND_MOUSE, STR_BT_KIND_HID, STR_BT_HEADSET_2,
    STR_BT_KIND_AUDIO, STR_BT_KIND_PHONE, STR_BT_KIND_COMPUTER,
};

enum { K_SEARCH, K_PAIR, K_LIST, K_YES, K_NO, KEYS };

static struct {
    lv_obj_t *root;
    int top;
    lv_obj_t *k_on[2], *k_out[4], *status, *dev[DEVS], *dev_name[DEVS], *dev_kind[DEVS], *list_title;
    lv_obj_t *k[KEYS], *k_text[KEYS];
    int first;                          /* the device on the first row */
    int found;                          /* the list shown: 1 what a search found, 0 the paired */
    int pick;                           /* the found device picked for PAIR; -1 none */
    void (*exit)(void);
    char status_shown[64];
    int on_shown, out_shown, paired_shown, found_shown, rows_shown, keys_shown;
    int scans_seen, pairs_seen;
    uint8_t addr_shown[6];
} b;

static void on_return(lv_event_t *e)
{
    (void)e;
    if (b.exit)
        b.exit();
}

static lv_obj_t *key(int x, int y, int w, int h, lv_event_cb_t cb, intptr_t id, const char *name)
{
    lv_obj_t *k = ui_box(b.root, x, y, w, h);

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, (void *)id);
    if (name)
        lv_obj_center(ui_text(k, &ui_font_semi_14, UI_FG, name));
    return k;
}

static void on_power(lv_event_t *e)
{
    int on = (int)(intptr_t)lv_event_get_user_data(e);
    struct settings s;

    settings_get(&s);
    if (s.bt_off == !on)
        return;
    s.bt_off = (uint8_t)!on;
    settings_set(&s);
    if (on)
        bt_start();
    else
        bt_stop();
}

static void on_out(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    struct settings s;

    settings_get(&s);
    s.bt_out = (uint8_t)i;
    settings_set(&s);
    radio_audio_out = i;
}

/* a paired headset touched: the one to connect, from the module's restart */
static void paired_touched(int i)
{
    struct settings s;
    char t[56];
    const char *name;

    if (i >= bt.paired)
        return;                         /* its row is hidden */
    name = bt.dev[i].name[0] ? bt.dev[i].name : tr(STR_BT_THE_HEADSET);
    if (!BT_IS_HEADSET(&bt.dev[i])) {
        menu_ui_note(tr(STR_BT_NOT_A_HEADSET_NOTHING));
        return;
    }
    if (!memcmp(bt.dev[i].addr, bt.addr, 6) && bt.connected) {
        lv_snprintf(t, sizeof t, tr(STR_BT_CONNECTED_ALREADY), name);
        menu_ui_note(t);
        return;
    }
    settings_get(&s);
    memcpy(s.bt_addr, bt.dev[i].addr, 6);
    settings_set(&s);
    memcpy(bt_prefer, bt.dev[i].addr, 6);
    if (s.bt_off) {                     /* kept: connected at the next ON */
        lv_snprintf(t, sizeof t, tr(STR_BT_PICKED_BLUETOOTH_IS_OFF), name);
        menu_ui_note(t);
        return;
    }
    bt_start();                         /* off and on: it connects the new one */
    lv_snprintf(t, sizeof t, tr(STR_BT_CONNECTING), name);
    menu_ui_note(t);
}

static void on_dev(lv_event_t *e)
{
    int i = b.first + (int)(intptr_t)lv_event_get_user_data(e);

    if (!b.found) {
        paired_touched(i);
    } else if (i < bt_found_count(0)) { /* a device found: picked for PAIR */
        b.pick = i;
        b.rows_shown = -1;
    }
}

/* ---- the keys under the list */

static void on_search(void)
{
    if (bt.scanning) {
        bt_scan_stop();
        return;
    }
    if (bt_scan(BT_SCAN_SECS, BT_SCAN_MODES) < 0) {
        menu_ui_note(tr(STR_BT_NOT_NOW));
        return;
    }
    b.found = 1;
    b.first = 0;
    b.pick = -1;
    b.rows_shown = -1;
}

static void on_pair(void)
{
    struct bt_found f;
    char t[64];

    if (bt.pairing) {
        bt_pair_stop();
        return;
    }
    if (!b.found || !bt_found_get(b.pick, &f)) {
        menu_ui_note(tr(STR_BT_PICK_ONE));
        return;
    }
    if (bt_pair(b.pick) < 0) {
        menu_ui_note(tr(STR_BT_NOT_NOW));
        return;
    }
    lv_snprintf(t, sizeof t, tr(STR_BT_PAIRING_WITH), f.name[0] ? f.name : tr(STR_BT_NO_NAME));
    menu_ui_note(t);
}

static void pin_typed(const char *pin)
{
    if (bt.asking)
        bt_pair_answer(1, pin);
}

static void on_key(lv_event_t *e)
{
    switch ((int)(intptr_t)lv_event_get_user_data(e)) {
    case K_SEARCH:
        on_search();
        break;
    case K_PAIR:
        on_pair();
        break;
    case K_LIST:                        /* the other list */
        b.found = !b.found;
        b.first = 0;
        b.rows_shown = -1;
        break;
    case K_YES:                         /* a PIN typed first, else yes to the passkey */
        if (!bt.asking)
            break;
        if (bt.ask.type == 0)
            ui_entry_open(tr(STR_BT_PIN_TITLE), UI_ENTRY_DIGITS, "", 16, pin_typed);
        else
            bt_pair_answer(1, 0);
        break;
    case K_NO:
        if (bt.asking)
            bt_pair_answer(0, 0);
        break;
    }
    b.keys_shown = -1;
}

/* ---- the lists */

static int list_n(void)
{
    return b.found ? bt_found_count(0) : bt.paired;
}

/* the first device shown, within the list */
static int first_ok(int first)
{
    int last = list_n() - DEVS;

    if (first > last)
        first = last;
    return first < 0 ? 0 : first;
}

void bt_ui_dial(int steps)
{
    if (!b.root)
        return;
    b.first = first_ok(b.first + steps);
    b.rows_shown = -1;                  /* the rows again */
}

static lv_obj_t *label(int y, const char *name)
{
    lv_obj_t *l = ui_text(b.root, &ui_font_semi_14, UI_DIM, name);

    lv_obj_set_pos(l, LBL_X, y + 6);
    return l;
}

void bt_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    static const uint16_t names[KEYS] = { STR_BT_SEARCH, STR_BT_PAIR, STR_BT_FOUND_KEY, STR_BT_YES, STR_BT_NO };
    int y = top + 6;

    memset(&b, 0, sizeof b);
    b.root = root;
    b.top = top;
    b.exit = exit;
    b.pick = -1;
    b.on_shown = b.out_shown = b.paired_shown = b.found_shown = b.rows_shown = b.keys_shown = -1;
    b.scans_seen = bt.scans;
    b.pairs_seen = bt.pairs;
    label(y, tr(STR_BT_BLUETOOTH));
    b.k_on[0] = key(VAL_X, y, 64, 26, on_power, 0, tr(STR_BT_OFF));
    b.k_on[1] = key(VAL_X + 70, y, 64, 26, on_power, 1, tr(STR_BT_ON));
    y += ROW_H;
    label(y, tr(STR_BT_STATUS));
    b.status = ui_text(root, &ui_font_bold_16, UI_FG, "");
    lv_obj_set_pos(b.status, VAL_X, y + 5);
    lv_obj_set_width(b.status, LV_HOR_RES - VAL_X - 8);
    lv_label_set_long_mode(b.status, LV_LABEL_LONG_DOT);
    y += ROW_H;
    label(y, tr(STR_BT_AF_OUTPUT));
    for (int i = 0; i < 4; i++)
        b.k_out[i] = key(VAL_X + i * 82, y, 78, 26, on_out, i, tr_id(outs[i]));
    y += ROW_H + 2;
    b.list_title = ui_text(root, &ui_font_semi_14, UI_DIM, "");
    lv_obj_set_pos(b.list_title, LBL_X, y);
    y += 20;
    for (int i = 0; i < DEVS; i++) {
        lv_obj_t *r = ui_box(root, LBL_X, y + i * DEV_H, DEV_W, DEV_H - 2);

        lv_obj_set_style_bg_color(r, ui_c(UI_SELECT), 0);
        lv_obj_set_style_radius(r, 4, 0);
        lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(r, on_dev, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        b.dev[i] = r;
        b.dev_name[i] = ui_text(r, &ui_font_bold_16, UI_FG, "");
        lv_obj_set_width(b.dev_name[i], 160);
        lv_label_set_long_mode(b.dev_name[i], LV_LABEL_LONG_DOT);
        lv_obj_align(b.dev_name[i], LV_ALIGN_LEFT_MID, 8, 0);
        b.dev_kind[i] = ui_text(r, &ui_font_semi_12, UI_DIM, "");
        lv_obj_align(b.dev_kind[i], LV_ALIGN_RIGHT_MID, -8, 0);
    }
    y += DEVS * DEV_H + 2;
    for (int i = 0; i < KEYS; i++) {
        b.k[i] = key(LBL_X + i * (KEY_W + 3), y, KEY_W, 26, on_key, i, 0);
        b.k_text[i] = ui_text(b.k[i], &ui_font_semi_14, UI_FG, tr_id(names[i]));
        lv_obj_center(b.k_text[i]);
    }
    ui_return_icon(key(LV_HOR_RES - 10 - UI_POPUP_RETURN_W, LV_VER_RES - 23 - UI_POPUP_RETURN_H - 6,
                       UI_POPUP_RETURN_W, UI_POPUP_RETURN_H, on_return, 0, 0));
}

static void pick_style(lv_obj_t *k, int on)
{
    lv_obj_set_style_bg_color(k, ui_c(on ? UI_SELECT : UI_UNSEL), 0);
}

static void show(lv_obj_t *o, int on)
{
    if (on)
        lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}

static const char *name_of(const uint8_t *addr)
{
    for (int i = 0; i < bt.paired; i++)
        if (!memcmp(bt.dev[i].addr, addr, 6))
            return bt.dev[i].name[0] ? bt.dev[i].name : tr(STR_BT_THE_HEADSET);
    return tr(STR_BT_THE_HEADSET);
}

/* the status line: a search or pairing first, then the headset's */
static void status_text(char *t, int size, const struct settings *s)
{
    if (s->bt_off || !bt.on)
        lv_snprintf(t, size, tr(STR_BT_OFF_2));
    else if (!bt.booted)
        lv_snprintf(t, size, tr(STR_BT_STARTING));
    else if (bt.asking && bt.ask.type == 0)
        lv_snprintf(t, size, tr(STR_BT_ASK_PIN));
    else if (bt.asking)
        lv_snprintf(t, size, tr(STR_BT_ASK_PASSKEY), bt.ask.digits);
    else if (bt.pairing)
        lv_snprintf(t, size, tr(STR_BT_PAIRING));
    else if (bt.scanning)
        lv_snprintf(t, size, tr(STR_BT_SEARCHING), bt.scanning == 1 ? 1 : 2, bt_found_count(0));
    else if (bt.connected)
        lv_snprintf(t, size, tr(STR_BT_CONNECTED), name_of(bt.addr), bt.audio ? tr(STR_BT_AUDIO_ON) : "");
    else if (bt.paired)
        lv_snprintf(t, size, tr(STR_BT_LOOKING_FOR), name_of(bt.addr));
    else
        lv_snprintf(t, size, tr(STR_BT_NOTHING_PAIRED));
}

/* what ended since: a note for each */
static void ended(void)
{
    char t[64];

    if (b.scans_seen != bt.scans) {
        b.scans_seen = bt.scans;
        b.rows_shown = -1;
        if (b.found && !bt_found_count(0))
            menu_ui_note(tr(STR_BT_FOUND_NONE));
    }
    if (b.pairs_seen != bt.pairs) {
        b.pairs_seen = bt.pairs;
        if (bt.pair_end == 0)
            lv_snprintf(t, sizeof t, tr(STR_BT_PAIR_ENDED_OK));
        else if (bt.pair_end > 0)
            lv_snprintf(t, sizeof t, tr(STR_BT_PAIR_ENDED), bt.pair_end, bt.pair_b1);
        else
            lv_snprintf(t, sizeof t, tr(STR_BT_PAIR_NO_ANSWER));
        menu_ui_note(t);
    }
}

static void rows(void)
{
    char t[64];
    int n = list_n();

    b.first = first_ok(b.first);
    if (b.found)
        lv_snprintf(t, sizeof t, tr_id(n > DEVS ? STR_BT_FOUND_OF_MAIN_DIAL : STR_BT_FOUND_TOUCH),
                    n > DEVS ? b.first + 1 : n, b.first + DEVS, n);
    else if (n > DEVS)
        lv_snprintf(t, sizeof t, tr(STR_BT_PAIRED_OF_MAIN_DIAL), b.first + 1, b.first + DEVS, n);
    else
        lv_snprintf(t, sizeof t, tr(STR_BT_PAIRED_TOUCH_THE_HEADSET));
    lv_label_set_text(b.list_title, t);
    for (int r = 0; r < DEVS; r++) {
        int i = b.first + r, on;
        struct bt_found f;

        show(b.dev[r], i < n);
        if (i >= n)
            continue;
        if (b.found) {
            char a[18];

            if (!bt_found_get(i, &f))
                continue;
            /* on the screen whole: the log and the console only mask it */
            bt_addr_text(a, sizeof a, f.addr, 0);
            lv_label_set_text(b.dev_name[r], f.name[0] ? f.name : tr(STR_BT_NO_NAME));
            lv_snprintf(t, sizeof t, "%s  %s", tr_id(kinds[bt_kind_of(f.cls)]), a);
            lv_label_set_text(b.dev_kind[r], t);
            on = i == b.pick;
        } else {
            lv_label_set_text(b.dev_name[r], bt.dev[i].name[0] ? bt.dev[i].name : tr(STR_BT_NO_NAME));
            lv_label_set_text(b.dev_kind[r], BT_IS_HEADSET(&bt.dev[i]) ? tr(STR_BT_HEADSET_2) : tr(STR_BT_DATA));
            on = !memcmp(bt.dev[i].addr, bt.addr, 6);
        }
        lv_obj_align(b.dev_kind[r], LV_ALIGN_RIGHT_MID, -8, 0);
        lv_obj_set_style_bg_opa(b.dev[r], on ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    }
}

/* the keys' words and which show: YES and NO only while it asks */
static void keys(void)
{
    lv_label_set_text(b.k_text[K_SEARCH], tr_id(bt.scanning ? STR_BT_STOP : STR_BT_SEARCH));
    lv_label_set_text(b.k_text[K_PAIR], tr_id(bt.pairing ? STR_BT_STOP : STR_BT_PAIR));
    lv_label_set_text(b.k_text[K_LIST], tr_id(b.found ? STR_BT_PAIRED_KEY : STR_BT_FOUND_KEY));
    show(b.k[K_YES], bt.asking);
    show(b.k[K_NO], bt.asking);
}

void bt_ui_update(void)
{
    struct settings s;
    char t[64];
    int n, kstate;

    if (!b.root)
        return;
    settings_get(&s);
    if (b.on_shown != !s.bt_off) {
        b.on_shown = !s.bt_off;
        pick_style(b.k_on[0], s.bt_off);
        pick_style(b.k_on[1], !s.bt_off);
    }
    if (b.out_shown != radio_audio_out) {
        b.out_shown = radio_audio_out;
        for (int i = 0; i < 4; i++)
            pick_style(b.k_out[i], i == radio_audio_out);
    }
    status_text(t, sizeof t, &s);
    if (strcmp(t, b.status_shown)) {
        strcpy(b.status_shown, t);
        lv_label_set_text(b.status, t);
    }
    ended();
    n = bt_found_count(0);
    if (b.paired_shown != bt.paired || b.found_shown != n || memcmp(b.addr_shown, bt.addr, 6) ||
        b.rows_shown < 0) {
        b.paired_shown = bt.paired;
        b.found_shown = n;
        b.rows_shown = 1;
        memcpy(b.addr_shown, bt.addr, 6);
        rows();
    }
    kstate = (bt.scanning != 0) | (bt.pairing != 0) << 1 | (bt.asking != 0) << 2 | b.found << 3;
    if (b.keys_shown != kstate) {
        b.keys_shown = kstate;
        keys();
    }
}

void bt_ui_closed(void)
{
    b.root = 0;
    bt_scan_stop();                     /* a search or pairing ends with the page, */
    bt_pair_stop();
    bt_found_forget();                  /* and its list's memory goes back */
}
