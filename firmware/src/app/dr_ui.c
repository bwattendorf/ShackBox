/* MENU > DV > DR: see dr_ui.h */
#include <stdint.h>
#include "FreeRTOS.h"
#include "task.h"
#include "call_log.h"
#include "cp_tune.h"
#include "cs_ui.h"
#include "dr.h"
#include "duplex.h"
#include "dv_cs.h"
#include "rpt_file.h"
#include "dr_ui.h"
#include "entry.h"
#include "gps.h"
#include "hs_air.h"
#include "lib.h"
#include "menu_ui.h"
#include "page_mem.h"
#include "popup.h"
#include "radio.h"
#include "settings.h"
#include "shackbox_dstar.h"
#include "theme.h"
#include "tx_guard.h"
#include "txfreq.h"
#include "lang.h"

#define LBL_X  10
#define ROWS   5                        /* list rows in sight */
#define ROW_H  20

enum { T_CQ, T_GW, T_CALL, T_LINK, T_UNLINK, T_ECHO, T_INFO, T_N };
static const uint16_t to_names[T_N] = { STR_DR_CQ, STR_DR_GW_CQ, STR_DR_CALL, STR_DR_LINK, STR_DR_UNLINK,
                                        STR_DR_ECHO, STR_DR_INFO };

static struct {
    lv_obj_t *root, *from, *row[ROWS], *route, *heard, *tx, *info;
    void (*exit)(void);
    uint8_t *view, *order;              /* RPT_N each, lent while open: the DV repeaters shown */
    uint32_t *km;                       /* RPT_N: each one's distance (rpt_near) */
    int n;                              /* in view[] */
    int sel;                            /* 0 DIRECT, 1.. view[sel - 1] */
    int first;
    int state_shown;
    int dirty;
    uint32_t seq_shown;
    int typing;                         /* T_CALL or T_LINK while the entry is open */
    const char *tx_shown;
} d;

static void on_return(lv_event_t *e)
{
    (void)e;
    if (d.exit)
        d.exit();
}

static lv_obj_t *key(int x, int y, int w, int h, lv_event_cb_t cb, intptr_t id, const char *name)
{
    lv_obj_t *k = ui_box(d.root, x, y, w, h);

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(0x34445C), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, (void *)id);
    if (name)
        lv_obj_center(ui_text(k, &ui_font_semi_12, UI_FG, name));
    return k;
}

static lv_obj_t *label(int x, int y, const lv_font_t *font, uint32_t colour, const char *t)
{
    lv_obj_t *l = ui_text(d.root, font, colour, t);

    lv_obj_set_pos(l, x, y);
    return l;
}

/* the three fields as saved (MENU > DV > CS), 8 characters each */
static void saved(char ur[9], char r1[9], char r2[9])
{
    char u[9], a[9], b[9];

    cs_saved(DV_CS_UR, u);
    cs_saved(DV_CS_R1, a);
    cs_saved(DV_CS_R2, b);
    dr_fields(u, a, b, ur, r1, r2);
}

/* a route from the library into MENU > DV > CS's fields; DIRECT as not set */
static void keep(const char ur[9], const char r1[9], const char r2[9])
{
    cs_save(DV_CS_UR, ur);
    cs_save(DV_CS_R1, dr_direct(r1) ? "" : r1);
    cs_save(DV_CS_R2, dr_direct(r1) ? "" : r2);
    d.dirty = 1;
}

static void mhz(char *t, int size, uint32_t hz)
{
    format(t, size, "%lu.%04lu", (unsigned long)(hz / 1000000), (unsigned long)(hz / 100 % 10000));
}

/* ------------------------------------------------------------ FROM */

/* the list's entry shown at @k (0..n-1), 0 if none */
static const struct rpt *rp(int k)
{
    int n;
    const struct rpt *list = rpt_file_list(&n);

    return d.view && list && k >= 0 && k < d.n && d.view[k] < n ? &list[d.view[k]] : 0;
}

/* the DV repeaters of RPT.CSV into view[]: nearest first with a GPS fix */
static void make_view(void)
{
    int n;
    const struct rpt *list = rpt_file_list(&n);

    d.n = 0;
    if (!d.view || !list)
        return;
    if (gps.fix)
        rpt_near(list, n, gps.lat_e6, gps.lon_e6, d.order, d.km);
    else
        for (int i = 0; i < n; i++)
            d.order[i] = (uint8_t)i, d.km[i] = 0xFFFFFFFFu;
    for (int i = 0; i < n; i++)
        if (list[d.order[i]].mode == RADIO_DV && list[d.order[i]].call[0])
            d.view[d.n++] = d.order[i];
}

static void use(void)
{
    char ur[9], r1[9], r2[9], call[9], t[64], f[16];
    const struct rpt *r;
    struct dr_access a;
    int m, left;

    if (d.sel == 0) {                   /* DIRECT: the VFO's, or by hand the channel's */
        if ((left = cp_tune_stay()) != 0) {
            menu_ui_note(left == -2 ? tr(STR_CP_TRANSMITTING) : tr(STR_CP_PICK_BUSY));
            return;                     /* on its way off or on to one: its route would go over this one */
        }
        dr_access_get(&a);
        if (a.set && a.offset_hz)
            duplex_clear();             /* the last repeater's shift, set below */
        dr_access_clear();
        keep("CQCQCQ  ", "DIRECT  ", "DIRECT  ");
        menu_ui_note(tr(STR_DR_FROM_DIRECT));
        return;
    }
    if (!(r = rp(d.sel - 1)))
        return;
    if (!dr_split(r->call, call, &m) || !sbx_dstar_route(SBX_DSTAR_LOCAL, call, m, 0, 0, ur, r1, r2)) {
        menu_ui_note(tr(STR_DR_NOT_A_ROUTE));
        return;
    }
    if (!radio_can_tune(r->hz) || !radio_mode_ok(RADIO_DV, r->hz)) {
        format(t, sizeof t, tr(STR_DR_CANNOT_TUNE), r->call);
        menu_ui_note(t);
        return;
    }
    if ((left = cp_tune_leave(r->hz, RADIO_DV)) != 0) {     /* off a code plug channel first: this route wins */
        menu_ui_note(left == -2 ? tr(STR_CP_TRANSMITTING) : tr(STR_CP_PICK_BUSY));
        return;                         /* not off it: nothing of this one saved */
    }
    dr_access_set(r1, r->hz, (int32_t)r->duplex * (int32_t)r->offset_hz);
    keep(ur, r1, r2);
    radio_request(r->hz, RADIO_DV);     /* receive: as DV MEMORY's */
    /* its input, for the PTT: its own offset on its own frequency, the
       band's saved one left alone */
    txfreq_set_split(0);
    if (!r->duplex || !r->offset_hz || duplex_once(r->hz, r->offset_hz))
        duplex_clear();                 /* simplex; or an offset out of range: dr_tx_block refuses */
    else
        duplex_set(r->duplex < 0 ? DUP_MINUS : DUP_PLUS);
    mhz(f, sizeof f, r->hz);
    format(t, sizeof t, tr(STR_DR_FROM_RPT), r1, f);
    menu_ui_note(t);
}

static void on_row(lv_event_t *e)
{
    int i = d.first + (int)(intptr_t)lv_event_get_user_data(e);

    if (i > d.n)
        return;
    if (i == d.sel)
        use();                          /* a second touch takes it */
    d.sel = i;
    d.dirty = 1;
}

static void on_use(lv_event_t *e)
{
    (void)e;
    use();
}

void dr_ui_dial(int steps)
{
    if (!d.root)
        return;
    d.sel += steps;
    if (d.sel < 0)
        d.sel = 0;
    if (d.sel > d.n)
        d.sel = d.n;
    if (d.sel < d.first)
        d.first = d.sel;
    if (d.sel >= d.first + ROWS)
        d.first = d.sel - ROWS + 1;
    d.dirty = 1;
}

/* ------------------------------------------------------------ TO */

/* the access repeater now (R1 saved), into @call and @m; 0 simplex */
static int access(char call[9], int *m)
{
    char ur[9], r1[9], r2[9];

    saved(ur, r1, r2);
    return dr_split(r1, call, m);
}

static void route(int kind, const char *arg, int arg_module)
{
    char ur[9], r1[9], r2[9], call[9];
    int m;

    if (!access(call, &m)) {
        menu_ui_note(tr(STR_DR_NEEDS_REPEATER));
        return;
    }
    if (!sbx_dstar_route(kind, call, m, arg, arg_module, ur, r1, r2)) {
        menu_ui_note(tr(STR_DR_NOT_A_ROUTE));
        return;
    }
    keep(ur, r1, r2);
    menu_ui_note(tr(STR_DR_TO_SET));
}

/* the newest D-STAR caller in the RX HISTORY into @call (9 bytes); 0 none */
static int last_heard(char call[9], struct call_entry *e)
{
    int n = call_log_count();

    for (int i = 0; i < n; i++)
        if (call_log_get(i, e) && e->mode == CALL_DSTAR && e->text[CALL_T_SRC][0]) {
            format(call, 9, "%s", e->text[CALL_T_SRC]);
            return 1;
        }
    return 0;
}

static void typed(const char *text)
{
    char name[9];
    int m, kind = d.typing;

    d.typing = -1;
    if (!d.root || !text)
        return;
    if (kind == T_LINK) {
        if (!dr_reflector(text, name, &m)) {
            menu_ui_note(tr(STR_DR_NOT_A_REFLECTOR));
            return;
        }
        route(SBX_DSTAR_LINK, name, m);
        return;
    }
    if (!text[0])
        return;
    {
        char call[9], ur[9];
        int i = 0;

        if (!access(call, &m)) {        /* simplex: UR alone, as stock's */
            for (; i < 8 && text[i]; i++)
                ur[i] = (char)(text[i] >= 'a' && text[i] <= 'z' ? text[i] - 32 : text[i]);
            for (; i < 8; i++)
                ur[i] = ' ';
            ur[8] = 0;
            keep(ur, "DIRECT  ", "DIRECT  ");
            menu_ui_note(tr(STR_DR_TO_SET));
            return;
        }
        route(SBX_DSTAR_CALLSIGN, text, 0);
    }
}

static void on_to(lv_event_t *e)
{
    static struct call_entry h;         /* the GUI task's: off its stack */
    int t = (int)(intptr_t)lv_event_get_user_data(e);
    char call[9];
    int m;

    switch (t) {
    case T_CQ:
        if (!access(call, &m)) {
            keep("CQCQCQ  ", "DIRECT  ", "DIRECT  ");
            menu_ui_note(tr(STR_DR_TO_SET));
        } else {
            route(SBX_DSTAR_LOCAL, 0, 0);
        }
        break;
    case T_GW:                          /* to the repeater picked in the list */
        if (!rp(d.sel - 1) || !dr_split(rp(d.sel - 1)->call, call, &m)) {
            menu_ui_note(tr(STR_DR_PICK_FAR));
            break;
        }
        route(SBX_DSTAR_GATEWAY, call, m);
        break;
    case T_CALL:
        call[0] = 0;
        last_heard(call, &h);
        d.typing = T_CALL;
        ui_entry_open(tr(STR_DR_TYPE_CALL), UI_ENTRY_CALL, call, 8, typed);
        break;
    case T_LINK:
        d.typing = T_LINK;
        ui_entry_open(tr(STR_DR_TYPE_REFLECTOR), UI_ENTRY_CALL, "", 8, typed);
        break;
    default:
        route(SBX_DSTAR_COMMAND, 0, t == T_UNLINK ? 'U' : t == T_ECHO ? 'E' : 'I');
        break;
    }
}

/* ------------------------------------------------------------ transmit's words */

static const uint16_t tx_texts[] = { STR_DR_TX_NOT_CHOSEN, STR_DR_TX_DUPLEX, STR_DR_TX_OFF_FREQ,
                                      STR_DR_TX_SHIFT, STR_DR_TX_NO_HEADER };

const char *dr_ui_tx_text(int why)
{
    return why >= DR_TX_NOT_CHOSEN && why <= DR_TX_NO_HEADER ? tr_id(tx_texts[why - 1]) : 0;
}

int dr_ui_is_tx_text(const char *s)
{
    for (int i = DR_TX_NOT_CHOSEN; s && i <= DR_TX_NO_HEADER; i++)
        if (s == dr_ui_tx_text(i))
            return 1;
    return 0;
}

const char *dr_ui_tx_missing(uint32_t hz, int src)
{
    struct settings s;
    char ur[9], r1[9], r2[9];
    uint8_t h[41];
    uint32_t tx = 0;
    int why;

    if (hs_air_own_header(src))
        return 0;                       /* the hotspot: its own RPT1/RPT2, not this route (hs_air.h) */
    settings_get(&s);
    dr_fields(s.dv_ur, s.dv_r1, s.dv_r2, ur, r1, r2);
    radio_tx_freq(src, &tx, 0);         /* always set; a shift refused is radio.c's own check */
    why = dr_tx_block(r1, hz, tx);
    /* a repeater route the library will not make a header of would go
       as simplex CQ (modes/dstar.c): refused instead */
    if (why == DR_TX_OK && !dr_direct(r1) && !sbx_dstar_header(s.my_call, s.my_note, ur, r1, r2, h))
        why = DR_TX_NO_HEADER;
    return dr_ui_tx_text(why);
}

/* ------------------------------------------------------------ the page */

void dr_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    int y = top + 4;

    memset(&d, 0, sizeof d);
    d.root = root;
    d.exit = exit;
    d.typing = -1;
    d.state_shown = -1;
    d.dirty = 1;

    d.from = label(LBL_X, y, &ui_font_semi_14, UI_FG, "");
    y += 20;
    for (int i = 0; i < ROWS; i++, y += ROW_H) {
        lv_obj_t *r = ui_box(d.root, LBL_X, y, LV_HOR_RES - 2 * LBL_X, ROW_H - 1);

        lv_obj_set_style_bg_opa(r, LV_OPA_TRANSP, 0);
        lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(r, on_row, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        d.row[i] = ui_text(r, &ui_font_semi_12, UI_FG, "");
        lv_obj_set_pos(d.row[i], 4, 2);
    }
    y += 2;
    key(LBL_X, y, 56, 26, on_use, 0, tr(STR_DR_USE));
    label(LBL_X + 64, y + 6, &ui_font_semi_12, UI_DIM, tr(STR_DR_TO));
    for (int i = 0; i < T_N; i++)
        key(LBL_X + 92 + i * 54, y, 50, 26, on_to, i, tr_id(to_names[i]));
    y += 30;
    d.route = label(LBL_X, y, &ui_font_semi_14, UI_FG, "");
    y += 20;
    d.heard = label(LBL_X, y, &ui_font_semi_12, UI_FG, "");
    y += 17;
    d.tx = label(LBL_X, y, &ui_font_semi_12, UI_AMBER, "");
    d.info = label(LBL_X, y + 16, &ui_font_semi_12, UI_DIM, "");

    ui_return_icon(key(LV_HOR_RES - 10 - UI_POPUP_RETURN_W, LV_VER_RES - 23 - UI_POPUP_RETURN_H - 6,
                       UI_POPUP_RETURN_W, UI_POPUP_RETURN_H, on_return, 0, 0));

    d.view = page_mem_take((1 + 1 + 4) * RPT_N, "DR list");
    if (d.view) {
        d.km = (uint32_t *)(void *)d.view;          /* aligned first */
        d.order = d.view + 4 * RPT_N;
        d.view = d.order + RPT_N;
        rpt_file_request();             /* RPT.CSV read again: it may have changed */
    } else {
        lv_label_set_text(d.info, tr(STR_DR_NO_HEAP));
    }
    dr_ui_update();
}

static void show_rows(void)
{
    char t[80], f[16];

    for (int i = 0; i < ROWS; i++) {
        int k = d.first + i;

        if (k == 0) {
            format(t, sizeof t, "%s %s", d.sel == 0 ? ">" : " ", tr(STR_DR_DIRECT_ROW));
        } else if (k - 1 < d.n) {
            const struct rpt *r = rp(k - 1);
            unsigned long off = r->offset_hz / 1000;
            char km[16];

            mhz(f, sizeof f, r->hz);
            if (d.km[d.view[k - 1]] != 0xFFFFFFFFu)
                format(km, sizeof km, "%lu km", (unsigned long)d.km[d.view[k - 1]]);
            else
                km[0] = 0;
            format(t, sizeof t, "%s %16s %s %s %s%lu.%03lu  %s", d.sel == k ? ">" : " ", r->name, r->call, f,
                   r->duplex < 0 ? "-" : r->duplex > 0 ? "+" : " ", off / 1000, off % 1000, km);
        } else {
            t[0] = 0;
        }
        lv_label_set_text(d.row[i], t);
        lv_obj_set_style_text_color(d.row[i], ui_c(d.sel == k ? UI_AMBER : UI_FG), 0);
    }
}

void dr_ui_update(void)
{
    static struct call_entry h;         /* the GUI task's: off its stack */
    char ur[9], r1[9], r2[9], t[96], call[9];
    int st;

    if (!d.root)
        return;
    st = rpt_file_state();
    if (st != d.state_shown && d.view) {
        d.state_shown = st;
        d.n = 0;
        if (st == RPT_F_OK) {
            make_view();
            format(t, sizeof t, d.n ? tr(STR_DR_READ) : tr(STR_DR_NONE_DV), d.n, rpt_file_count()->bad);
        } else {
            format(t, sizeof t, "%s", st == RPT_F_READING ? tr(STR_DR_READING) : st == RPT_F_NOFILE ? tr(STR_DR_NO_FILE)
                                      : tr(STR_DR_NOT_READ));
        }
        if (d.sel > d.n)
            d.sel = 0;
        lv_label_set_text(d.info, t);
        d.dirty = 1;
    }
    if (d.dirty) {
        d.dirty = 0;
        show_rows();
        saved(ur, r1, r2);
        format(t, sizeof t, tr(STR_DR_FROM_NOW), dr_direct(r1) ? tr(STR_DR_DIRECT_ROW) : r1);
        lv_label_set_text(d.from, t);
        format(t, sizeof t, "UR %s   R1 %s   R2 %s", ur, r1, r2);
        lv_label_set_text(d.route, t);
    }
    if (call_log_seq() != d.seq_shown) {
        d.seq_shown = call_log_seq();
        if (last_heard(call, &h))
            format(t, sizeof t, tr(STR_DR_HEARD), call, h.text[CALL_T_RPT1][0] ? h.text[CALL_T_RPT1] : "DIRECT");
        else
            format(t, sizeof t, "%s", tr(STR_DR_HEARD_NONE));
        lv_label_set_text(d.heard, t);
    }
    {   /* what the PTT would meet: tx_guard's switch first, then the route */
        const char *why;
        uint32_t tx = 0;

        radio_tx_freq(TXG_SRC_MIC, &tx, 0);
        saved(ur, r1, r2);
        why = !tx_guard_enabled() ? tr(STR_DR_TX_OFF) : dr_ui_tx_text(dr_tx_block(r1, radio.hz, tx));
        if (!why)
            why = tr(STR_DR_TX_PTT);
        if (why != d.tx_shown)
            lv_label_set_text(d.tx, why);
        d.tx_shown = why;
    }
}

void dr_ui_closed(void)
{
    if (d.km)
        vPortFree(d.km);                /* the block's start */
    d.km = 0;
    d.view = d.order = 0;
    d.root = 0;
}
