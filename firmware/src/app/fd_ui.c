/* MENU > DIGITAL > FIELD DAY: see fd_ui.h. Receive only. */
#include <stddef.h>
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "dig_ui.h"
#include "entry.h"
#include "fd_net.h"
#include "fd_ui.h"
#include "gps.h"
#include "heap_room.h"
#include "lang.h"
#include "menu_ui.h"
#include "popup.h"
#include "radio.h"
#include "settings.h"
#include "shackbox_fdnet.h"
#include "theme.h"
#include "timeset.h"
#include "../wifi/udp_bcast.h"

#define LIST_X 2
#define LIST_W (DIG_UI_KEYS_X - 8)
#define ROW_H  18
#define ROWS   9
#define LIST_Y 42

enum { K_NODE, K_CHECK, K_LOG, K_STRIKE, K_N };

/* this node's last entry number, kept in the settings (bytes 400..407,
 * written to the card within SETTINGS_SAVE_DELAY_MS) */
struct last { int node; uint32_t last; };

/* settings_update's: the two fields set together, a change only if they differ */
static int put_last(struct settings *s, void *arg)
{
    const struct last *l = arg;

    if (s->fd_node == l->node && s->fd_last == l->last)
        return 0;
    s->fd_node = (uint8_t)l->node;
    s->fd_last = l->last;
    return 1;
}

/* the two fields read and written in place: no copy of the whole settings */
static void save_last(int node, uint32_t last)
{
    struct last l = { node, last };

    settings_update(put_last, &l);
}

static uint32_t load_last(int node)
{
    struct fd_saved { uint8_t node; uint8_t pad[3]; uint32_t last; } f;     /* bytes 400..407 */

    _Static_assert(offsetof(struct settings, fd_last) - offsetof(struct settings, fd_node) ==
                   offsetof(struct fd_saved, last), "fd_node and fd_last read as one");
    settings_read(offsetof(struct settings, fd_node), &f, sizeof f);
    return f.node == node ? f.last : 0;
}

/* the node kept in the settings, 0 none */
static int saved_node(void)
{
    uint8_t node;

    SETTINGS_FIELD(fd_node, &node);
    return node;
}

static const struct fd_net_io io = { udp_bcast_send, udp_bcast_recv, save_last, load_last };

static struct {
    lv_obj_t *root, *info, *tally, *row[ROWS], *note, *node_val;
    void (*exit)(void);
    int built, want_exch, dirty;
    uint32_t entries_shown;
    char call[FD_NET_CALL_MAX + 1];
    char note_text[96];
} u;

static uint32_t now_ms(void)
{
    return (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;
}

static uint32_t khz_now(void)
{
    return (radio_want_hz ? radio_want_hz : radio.hz) / 1000;
}

/* the GPS's UTC, seconds since 1970; 0 if not known */
static uint32_t utc_now(void)
{
    return timeset_unix(&gps, now_ms());
}

static void say(const char *t)
{
    lv_snprintf(u.note_text, sizeof u.note_text, "%s", t);
    if (u.built)
        lv_label_set_text(u.note, u.note_text);
}

static void said(int r)
{
    switch (r) {
    case 0:  say(tr(STR_FD_LOGGED)); break;
    case 1:  say(tr(STR_FD_LOGGED_DUPE)); break;
    case -1: say(tr(STR_FD_FULL)); break;
    case -3: say(tr(STR_FD_SET_NODE)); break;
    case -4: say(tr(STR_FD_NONE_TO_STRIKE)); break;
    default: say(tr(STR_FD_NOT_VALID)); break;
    }
    u.dirty = 1;
}

/* ------------------------------------------------------------ keys */

static void node_done(const char *text)
{
    int node = 0;

    if (!text || !text[0])
        return;
    for (const char *p = text; *p >= '0' && *p <= '9' && node < 1000; p++)
        node = node * 10 + (*p - '0');
    switch (fd_net_start(node, &io, now_ms())) {
    case 0:                             /* kept for next time (its number, if it is the same node) */
        save_last(node, load_last(node));
        say(tr(STR_FD_NODE_SET));
        break;
    case -6: say(HEAP_NO_ROOM); break;
    default: say(tr(STR_FD_NODE_RANGE)); break;
    }
    u.dirty = 1;
}

static void check_done(const char *text)
{
    int m = fd_net_mode(radio.mode), r;

    if (!text || !text[0])
        return;
    if (m < 0) {
        say(tr(STR_FD_MODE_NOT_LOGGED));
        return;
    }
    r = fd_net_is_dupe(khz_now(), m, text);
    if (!fd_net_on())
        say(tr(STR_FD_SET_NODE));
    else if (r < 0)
        say(tr(STR_FD_NOT_VALID));
    else
        say(r ? tr(STR_FD_DUPE) : tr(STR_FD_NEW));
}

static void exch_done(const char *text)
{
    char cls[FD_NET_EXCH_MAX + 1], sec[FD_NET_EXCH_MAX + 1];
    int m = fd_net_mode(radio.mode);

    if (!text)
        return;
    if (!fd_net_exch(text, cls, sec)) {
        say(tr(STR_FD_EXCH_BAD));
        return;
    }
    if (m < 0) {
        say(tr(STR_FD_MODE_NOT_LOGGED));
        return;
    }
    said(fd_net_log(utc_now(), khz_now(), m, u.call, cls, sec));
}

static void call_done(const char *text)
{
    int m = fd_net_mode(radio.mode);

    if (!text || !text[0])
        return;
    lv_snprintf(u.call, sizeof u.call, "%s", text);
    if (m >= 0 && fd_net_is_dupe(khz_now(), m, u.call) == 1)
        say(tr(STR_FD_DUPE));
    u.want_exch = 1;                    /* the next entry, once this one has closed */
}

static void on_key(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    char t[8];

    switch (k) {
    case K_NODE:
        lv_snprintf(t, sizeof t, "%d", fd_net_node());
        ui_entry_open(tr(STR_FD_NODE_TITLE), UI_ENTRY_DIGITS, fd_net_node() ? t : "", 3, node_done);
        break;
    case K_CHECK:
        ui_entry_open(tr(STR_FD_CALL_TITLE), UI_ENTRY_CALL, "", FD_NET_CALL_MAX, check_done);
        break;
    case K_LOG:
        if (!fd_net_on()) {
            say(tr(STR_FD_SET_NODE));
            break;
        }
        ui_entry_open(tr(STR_FD_CALL_TITLE), UI_ENTRY_CALL, "", FD_NET_CALL_MAX, call_done);
        break;
    case K_STRIKE:
        said(fd_net_strike_last());
        break;
    default:
        break;
    }
}

static void on_return(lv_event_t *e)
{
    (void)e;
    if (u.exit)
        u.exit();
}

static lv_obj_t *clipped(lv_obj_t *parent, int x, int y, int w, const lv_font_t *f, uint32_t colour)
{
    lv_obj_t *l = ui_text(parent, f, colour, "");

    lv_obj_set_pos(l, x, y);
    lv_obj_set_width(l, w);
    lv_label_set_long_mode(l, LV_LABEL_LONG_CLIP);
    return l;
}

static lv_obj_t *key(int y, int h, int k, const char *name, lv_obj_t **val)
{
    lv_obj_t *b = ui_box(u.root, DIG_UI_KEYS_X, y, DIG_UI_KEY_W, h), *l;

    ui_tile_style(b, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(b, ui_c(0x34445C), LV_STATE_PRESSED);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    if (k >= 0)
        lv_obj_add_event_cb(b, on_key, LV_EVENT_CLICKED, (void *)(intptr_t)k);
    else
        lv_obj_add_event_cb(b, on_return, LV_EVENT_CLICKED, 0);
    if (name) {
        l = ui_text(b, &ui_font_bold_16, UI_FG, name);
        lv_obj_align(l, LV_ALIGN_TOP_MID, 0, val ? 1 : 7);
    }
    if (val) {
        *val = ui_text(b, &ui_font_semi_12, UI_CYAN, "");
        lv_obj_align(*val, LV_ALIGN_BOTTOM_MID, 0, -1);
    }
    return b;
}

void fd_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    memset(&u, 0, sizeof u);
    u.root = root;
    u.exit = exit;
    u.info = clipped(root, LIST_X + 4, top + 2, LIST_W - 8, &ui_font_bold_16, UI_FG);
    u.tally = clipped(root, LIST_X + 4, top + 22, LIST_W - 8, &ui_font_semi_12, UI_CYAN);
    for (int i = 0; i < ROWS; i++)
        u.row[i] = clipped(root, LIST_X + 4, top + LIST_Y + i * ROW_H, LIST_W - 8, &ui_font_semi_12, UI_FG);
    u.note = ui_text(root, &ui_font_semi_12, UI_DIM, "");
    lv_label_set_long_mode(u.note, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(u.note, LIST_W - 8);
    lv_obj_set_pos(u.note, LIST_X + 4, top + LIST_Y + ROWS * ROW_H + 4);
    key(top + 4, 40, K_NODE, tr(STR_FD_NODE), &u.node_val);
    key(top + 48, 34, K_CHECK, tr(STR_FD_CHECK), 0);
    key(top + 86, 34, K_LOG, tr(STR_FD_LOG), 0);
    key(top + 124, 34, K_STRIKE, tr(STR_FD_STRIKE), 0);
    ui_return_icon(key(UI_PAGE_RETURN_Y, UI_POPUP_RETURN_H, -1, 0, 0));
    u.built = 1;
    u.dirty = 1;
    udp_bcast_open(FD_NET_PORT);        /* the network while the page is open */
    {   /* the log's memory taken: for the node set before, or kept in the settings */
        int r = fd_net_resume(&io, now_ms());

        if (!r && saved_node())
            r = fd_net_start(saved_node(), &io, now_ms()) ? -6 : saved_node();
        if (r == -6)
            say(HEAP_NO_ROOM);
        else if (!r)
            say(tr(STR_FD_SET_NODE));
        else
            say(tr(STR_FD_RECEIVE_ONLY));
    }
    fd_ui_update();
}

static void draw_rows(void)
{
    char t[96];
    int st;

    for (int i = 0; i < ROWS; i++) {
        if (!fd_net_row(i, t, sizeof t, &st)) {
            lv_label_set_text(u.row[i], i == 0 ? tr(STR_FD_NONE_YET) : "");
            lv_obj_set_style_text_color(u.row[i], ui_c(UI_DIM), 0);
            continue;
        }
        lv_label_set_text(u.row[i], t);
        lv_obj_set_style_text_color(u.row[i], ui_c(st == 1 ? UI_FG : st == 0 ? UI_AMBER : UI_DIM), 0);
    }
}

void fd_ui_update(void)
{
    struct sbx_fdnet_tally s;
    struct udp_bcast_info bi;
    uint32_t now = now_ms(), khz = khz_now();
    char t[120];
    int m = fd_net_mode(radio.mode);

    if (!u.built)
        return;
    fd_net_poll(now);
    if (u.want_exch) {
        u.want_exch = 0;
        ui_entry_open(tr(STR_FD_EXCH_TITLE), UI_ENTRY_CALL, "", 9, exch_done);
    }
    udp_bcast_info(&bi);
    lv_snprintf(t, sizeof t, tr(STR_FD_INFO), fd_net_node(), (unsigned long)(khz / 1000),
                (unsigned long)(khz % 1000), m < 0 ? "--" : fd_net_mode_name(m),
                !bi.open ? tr(STR_FD_NO_NETWORK) : tr(STR_FD_READY));
    lv_label_set_text(u.info, t);
    lv_snprintf(t, sizeof t, "%d", fd_net_node());
    lv_label_set_text(u.node_val, fd_net_node() ? t : "-");
    if (!fd_net_on())
        return;
    fd_net_tally(&s);
    if (u.dirty || s.entries != u.entries_shown) {
        u.dirty = 0;
        u.entries_shown = s.entries;
        lv_snprintf(t, sizeof t, tr(STR_FD_TALLY), (unsigned)s.contacts, (unsigned)s.cw, (unsigned)s.phone,
                    (unsigned)s.digital, (unsigned)s.dupes, (unsigned)s.voided, (unsigned)s.points);
        lv_label_set_text(u.tally, t);
        draw_rows();
    }
}

void fd_ui_closed(void)
{
    if (!u.built)
        return;
    u.built = 0;
    u.root = 0;
    fd_net_stop();                      /* the log's memory given back */
    udp_bcast_close();
}
