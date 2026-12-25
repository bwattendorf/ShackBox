/* MENU > DIGITAL > PACKET: see packet_ui.h. Receive only. */
#include <string.h>
#include "packet_rx.h"
#include "packet_ui.h"
#include "entry.h"
#include "lang.h"
#include "kit_page.h"
#include "kit_radio.h"
#include "popup.h"
#include "str_id.h"
#include "theme.h"

#define KEYS_X   416
#define KEY_W    60
#define KEY_H    30
#define KEY_GAP  4
#define LIST_X   4
#define LIST_W   (KEYS_X - LIST_X - 6)
#define ROW_H    18
#define ROWS     9
#define PATH     KIT_DISC_12K5          /* the flat 12.5 kHz discriminator */

enum { VIEW_MON, VIEW_LINKS };

static struct {
    lv_obj_t *root, *status, *note;
    lv_obj_t *row[ROWS];
    lv_obj_t *k_mon, *k_links, *k_baud, *k_flt, *k_clr;
    void (*exit)(void);
    int built, view, scroll;
    int listening, tuned;
    uint32_t was_hz;
    int was_mode;
    uint32_t seq_shown;
    int view_shown, baud_shown, drawn_view, drawn_scroll;
} u;

static struct kit_rx rx_now(void)
{
    struct kit_rx r;
    kit_rx_get(KIT_RX_MAIN, &r);
    return r;
}

/* tune the main receiver to the flat discriminator so the modem can hear
 * (receive only); remember where to put it back */
static void tune_here(void)
{
    struct kit_rx r = rx_now();

    if (!u.tuned) {
        u.was_hz = r.hz;
        u.was_mode = r.mode;
        u.tuned = 1;
    }
    if (kit_rx_can(KIT_RX_MAIN, r.hz, PATH))
        kit_rx_tune(KIT_RX_MAIN, r.hz, PATH);
}

static void on_return(lv_event_t *e)
{
    (void)e;
    if (u.exit)
        u.exit();
}

static void set_view(int v)
{
    u.view = v;
    u.scroll = 0;
}

static void on_mon(lv_event_t *e)
{
    (void)e;
    set_view(VIEW_MON);
}

static void on_links(lv_event_t *e)
{
    (void)e;
    set_view(VIEW_LINKS);
}

static void on_baud(lv_event_t *e)
{
    struct pkt_rx_status s;
    (void)e;
    pkt_rx_status(&s);
    pkt_rx_baud(s.baud == PKT_BAUD_1200 ? PKT_BAUD_9600 : PKT_BAUD_1200);
    if (s.baud == PKT_BAUD_1200)        /* becoming 9600 */
        kit_note(tr(STR_PKT_9600_NOTE));
}

static void on_clear(lv_event_t *e)
{
    (void)e;
    pkt_rx_clear();
    u.scroll = 0;
}

static void filter_typed(const char *t)
{
    pkt_rx_set_filter(t);
    u.scroll = 0;
}

static void on_filter(lv_event_t *e)
{
    (void)e;
    ui_entry_open(tr(STR_PKT_FILTER_TITLE), UI_ENTRY_CALL, "", PKT_CALL - 1, filter_typed);
}

static lv_obj_t *key(lv_obj_t *root, int y, const char *text, lv_event_cb_t cb)
{
    lv_obj_t *box = ui_box(root, KEYS_X, y, KEY_W, KEY_H);
    lv_obj_t *lbl;

    ui_tile_style(box, UI_TILE_NORMAL);
    lv_obj_add_flag(box, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(box, cb, LV_EVENT_CLICKED, 0);
    lbl = ui_text(box, &ui_font_bold_16, UI_FG, text);
    lv_obj_center(lbl);
    return box;
}

void packet_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    lv_obj_t *key_ret;
    int y = top + 2;

    memset(&u, 0, sizeof u);
    u.root = root;
    u.exit = exit;
    u.view = VIEW_MON;

    u.status = ui_text(root, &ui_font_semi_12, UI_DIM, "");
    lv_obj_set_pos(u.status, LIST_X, y);
    u.note = ui_text(root, &ui_font_semi_12, UI_DIM, tr(STR_PKT_LEGAL));
    lv_obj_set_pos(u.note, LIST_X, top + 2 + ROW_H + ROWS * ROW_H + 2);

    for (int i = 0; i < ROWS; i++) {
        u.row[i] = ui_text(root, &ui_font_semi_14, UI_FG, "");
        lv_obj_set_pos(u.row[i], LIST_X, top + 2 + ROW_H + i * ROW_H);
        lv_obj_set_width(u.row[i], LIST_W);
    }

    u.k_mon = key(root, top + 2, tr(STR_PKT_MON), on_mon);
    u.k_links = key(root, top + 2 + (KEY_H + KEY_GAP), tr(STR_PKT_LINKS), on_links);
    u.k_baud = key(root, top + 2 + 2 * (KEY_H + KEY_GAP), "", on_baud);
    u.k_flt = key(root, top + 2 + 3 * (KEY_H + KEY_GAP), tr(STR_PKT_FILTER), on_filter);
    u.k_clr = key(root, top + 2 + 4 * (KEY_H + KEY_GAP), tr(STR_PKT_CLEAR), on_clear);

    key_ret = ui_box(root, KEYS_X, UI_PAGE_RETURN_Y, KEY_W, UI_POPUP_RETURN_H);
    ui_tile_style(key_ret, UI_TILE_NORMAL);
    lv_obj_add_flag(key_ret, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(key_ret, on_return, LV_EVENT_CLICKED, 0);
    ui_return_icon(key_ret);

    u.built = 1;
    u.listening = pkt_rx_want(1) == 0;
    if (u.listening)
        tune_here();
    u.seq_shown = ~0u;
    u.baud_shown = -1;                  /* force the BAUD label and the view on the first update */
    u.view_shown = -1;
}

/* the mnemonic tag for a frame's type and carrier (ASCII, protocol terms) */
static const char *tag_of(const struct pkt_line *l)
{
    if (l->kind == PKT_K_9600)
        return "9k6";
    switch (l->ftype) {
    case PKT_FT_SABM: return "SABM";
    case PKT_FT_SABME: return "SABME";
    case PKT_FT_DISC: return "DISC";
    case PKT_FT_DM: return "DM";
    case PKT_FT_UA: return "UA";
    case PKT_FT_FRMR: return "FRMR";
    case PKT_FT_RR: return "RR";
    case PKT_FT_RNR: return "RNR";
    case PKT_FT_REJ: return "REJ";
    case PKT_FT_SREJ: return "SREJ";
    case PKT_FT_XID: return "XID";
    case PKT_FT_TEST: return "TEST";
    case PKT_FT_I: return "I";
    default: return "";                 /* UI / unknown: no tag */
    }
}

static const char *carrier_of(const struct pkt_line *l)
{
    if (l->kind == PKT_K_FX25)
        return "FX ";
    if (l->kind == PKT_K_IL2P)
        return "IL ";
    return "";
}

static void draw_mon(void)
{
    int total = pkt_rx_count();
    int top = u.scroll;
    struct pkt_line l;
    char t[PKT_TEXT + 24];

    if (top > total - 1)
        top = total - 1;
    if (top < 0)
        top = 0;
    u.scroll = top;
    for (int i = 0; i < ROWS; i++) {
        if (i == 0 && total == 0) {
            lv_label_set_text(u.row[0], tr(STR_PKT_NONE_YET));
            lv_obj_set_style_text_color(u.row[0], ui_c(UI_DIM), 0);
            continue;
        }
        if (top + i >= total) {
            lv_label_set_text(u.row[i], "");
            continue;
        }
        if (pkt_rx_get(top + i, &l)) {
            lv_label_set_text(u.row[i], "");
            continue;
        }
        if (tag_of(&l)[0])
            lv_snprintf(t, sizeof t, "%s[%s] %s", carrier_of(&l), tag_of(&l), l.text);
        else
            lv_snprintf(t, sizeof t, "%s%s", carrier_of(&l), l.text);
        lv_label_set_text(u.row[i], t);
        lv_obj_set_style_text_color(u.row[i],
            ui_c(l.kind == PKT_K_FX25 || l.kind == PKT_K_IL2P ? UI_GREEN : UI_FG), 0);
    }
}

static const char *state_word(int st)
{
    switch (st) {
    case PKT_S_LINKING: return tr(STR_PKT_ST_LINKING);
    case PKT_S_UP: return tr(STR_PKT_ST_UP);
    case PKT_S_CLOSING: return tr(STR_PKT_ST_CLOSING);
    case PKT_S_DOWN: return tr(STR_PKT_ST_DOWN);
    default: return "";
    }
}

static void draw_links(void)
{
    int total = pkt_rx_sess_count();
    int top = u.scroll;
    struct pkt_sess s;
    char t[80];

    if (top > total - 1)
        top = total - 1;
    if (top < 0)
        top = 0;
    u.scroll = top;
    for (int i = 0; i < ROWS; i++) {
        if (i == 0 && total == 0) {
            lv_label_set_text(u.row[0], tr(STR_PKT_NO_LINKS));
            lv_obj_set_style_text_color(u.row[0], ui_c(UI_DIM), 0);
            continue;
        }
        if (top + i >= total || pkt_rx_sess_get(top + i, &s)) {
            lv_label_set_text(u.row[i], "");
            continue;
        }
        lv_snprintf(t, sizeof t, "%s <-> %s  %s  %u", s.a, s.b, state_word(s.state), (unsigned)s.frames);
        lv_label_set_text(u.row[i], t);
        lv_obj_set_style_text_color(u.row[i],
            ui_c(s.state == PKT_S_UP ? UI_GREEN : s.state == PKT_S_DOWN ? UI_DIM : UI_AMBER), 0);
    }
}

void packet_ui_update(void)
{
    struct pkt_rx_status s;
    char t[96];
    int baud1200;

    if (!u.built)
        return;
    pkt_rx_poll();                      /* age the links */
    pkt_rx_status(&s);
    baud1200 = s.baud == PKT_BAUD_1200;

    if (u.baud_shown != s.baud) {
        lv_label_set_text(lv_obj_get_child(u.k_baud, 0), baud1200 ? tr(STR_PKT_1200) : tr(STR_PKT_9600));
        u.baud_shown = s.baud;
    }
    if (u.view_shown != u.view) {
        ui_tile_style(u.k_mon, u.view == VIEW_MON ? UI_TILE_CYAN : UI_TILE_NORMAL);
        ui_tile_style(u.k_links, u.view == VIEW_LINKS ? UI_TILE_CYAN : UI_TILE_NORMAL);
        u.view_shown = u.view;
    }

    /* redraw when the model, the view or the scroll changed */
    if (s.seq != u.seq_shown || u.view != u.drawn_view || u.scroll != u.drawn_scroll) {
        if (u.view == VIEW_LINKS)
            draw_links();
        else
            draw_mon();
        u.seq_shown = s.seq;
        u.drawn_view = u.view;
        u.drawn_scroll = u.scroll;
    }

    lv_snprintf(t, sizeof t, tr(STR_PKT_STATUS), baud1200 ? "1200" : "9600",
                (unsigned long)s.frames, u.view == VIEW_LINKS ? "LINKS" : "MON");
    lv_label_set_text(u.status, t);
}

void packet_ui_closed(void)
{
    if (u.listening) {
        pkt_rx_want(0);                 /* the listener let go (keying allowed again) */
        u.listening = 0;
    }
    u.built = 0;
}

void packet_ui_multi(int steps)
{
    u.scroll += steps;
    if (u.scroll < 0)
        u.scroll = 0;
}

int packet_ui_back(void)
{
    return 0;                           /* no sub-view of its own: EXIT leaves */
}

const char *packet_ui_page_name(void)
{
    return u.view == VIEW_LINKS ? "PACKET LINKS" : "PACKET";
}
