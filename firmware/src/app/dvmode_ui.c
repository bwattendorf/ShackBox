/* SET > DV Modes' pages: see dvmode_ui.h */
#include <stdint.h>
#include "FreeRTOS.h"
#include "task.h"
#include "dvmode_ui.h"
#include "dv_filter.h"
#include "dmr.h"
#include "ysf.h"
#include "p25.h"
#include "nxdn.h"
#include "m17.h"
#include "lib.h"
#include "popup.h"
#include "radio.h"
#include "settings.h"
#include "theme.h"
#include "lang.h"
#include "entry.h"
#include "dv_tx.h"
#include "dv_tx_cmd.h"
#include "cp_tune.h"
#include "menu_ui.h"

#define LBL_X   10
#define ANY_X   104
#define DOWN_X  160
#define VAL_X   204
#define UP_X    292
#define USE_X   336
#define ROW_H   34
#define KEY_H   28
#define LINE_H  17
#define INFO_W  368                     /* the lines clear of the return key */
#define MAX_F   3                       /* filter rows a page */
#define UPDATE_MS 250
#define TX_KEYS   3                     /* transmit fields a page, at most */
#define TX_KEY_W  118

static const uint16_t field_name[DVF_F_N] = {
    [DVF_F_DMR_CC] = STR_DVM_COLOUR_CODE, [DVF_F_DMR_TS] = STR_DVM_TIME_SLOT, [DVF_F_DMR_TG] = STR_DVM_TALK_GROUP,
    [DVF_F_YSF_DGID] = STR_DVM_DG_ID, [DVF_F_P25_NAC] = STR_DVM_NAC, [DVF_F_NXDN_RAN] = STR_DVM_RAN,
    [DVF_F_M17_CAN] = STR_DVM_CAN,
};
static const uint16_t field_short[DVF_F_N] = {
    [DVF_F_DMR_CC] = STR_DVM_CC, [DVF_F_DMR_TS] = STR_DVM_TS, [DVF_F_DMR_TG] = STR_DVM_TG,
    [DVF_F_YSF_DGID] = STR_DVM_DG_ID, [DVF_F_P25_NAC] = STR_DVM_NAC, [DVF_F_NXDN_RAN] = STR_DVM_RAN,
    [DVF_F_M17_CAN] = STR_DVM_CAN,
};

static const struct {
    const char *name;
    int nf, field[MAX_F];
    const char *tx;                     /* what PTT sends (the mode's TX_* in modes/): fixed for now */
    const char *not_yet;                /* what the receiver does not do yet */
} modes[DVMODE_N] = {
    [DVMODE_DMR] = { "DMR", 3, { DVF_F_DMR_CC, DVF_F_DMR_TS, DVF_F_DMR_TG },
                     "TG 91, CC 1 (fixed), DMR ID", "" },
    [DVMODE_YSF] = { "YSF (C4FM)", 1, { DVF_F_YSF_DGID },
                     "to ALL (fixed), call sign", "VW (full rate) voice: not played yet; DN played" },
    [DVMODE_P25] = { "P25", 1, { DVF_F_P25_NAC },
                     "NAC 293, TG 1 (fixed), P25 ID", "Talk group filter: not yet; encrypted calls muted" },
    [DVMODE_NXDN] = { "NXDN", 1, { DVF_F_NXDN_RAN },
                      "RAN 1, group 1 (fixed), NXDN ID", "NXDN48 / NXDN96: the radio's mode; unit filter: not yet" },
    [DVMODE_M17] = { "M17", 1, { DVF_F_M17_CAN },
                     "CAN 0, to ALL (fixed), call sign", "Destination filter: not yet; packets not shown" },
};

static struct {
    lv_obj_t *root;
    int mode;
    int pick, pick_shown;               /* the row the MAIN dial steps; the one shown */
    lv_obj_t *val_box[MAX_F], *val[MAX_F], *any[MAX_F], *now, *heard, *stats;
    void (*exit)(void);
    TickType_t note_until, info_at;     /* a note on the Now line until; the lines' last time */
    int shown[MAX_F];
    /* the transmit settings (modes/dv_tx.h): a key each, and the lock's line */
    int tx_n, tx_field[TX_KEYS], tx_editing;
    lv_obj_t *tx_val[TX_KEYS], *tx_line;
    /* DMR's RX group list (dv_filter.h): its key, and what it shows
     * (count, and whether the talk group is set: idle with ANY) */
    lv_obj_t *grp, *grp_val;
    int grp_shown;
    /* DMR's repeater line: the counts last seen and when they last moved */
    lv_obj_t *rpt;
    uint32_t rpt_n, direct_n;
    TickType_t rpt_at, direct_at;
    int rpt_heard, direct_heard;
} d;
#define RPT_HOLD_MS 3000                /* heard this long after its last sync */

static const uint16_t tx_name[DVTX_F_N] = {
    [DVTX_F_DMR_TG] = STR_DVTX_F_TG, [DVTX_F_DMR_CONTACT] = STR_DVTX_F_CONTACT, [DVTX_F_DMR_CC] = STR_DVTX_F_CC,
    [DVTX_F_YSF_DGID] = STR_DVTX_F_DGID, [DVTX_F_YSF_DST] = STR_DVTX_F_TO,
    [DVTX_F_P25_NAC] = STR_DVTX_F_NAC, [DVTX_F_P25_TG] = STR_DVTX_F_TG,
    [DVTX_F_NXDN_RAN] = STR_DVTX_F_RAN, [DVTX_F_NXDN_GRP] = STR_DVTX_F_GROUP,
    [DVTX_F_M17_CAN] = STR_DVTX_F_CAN, [DVTX_F_M17_DST] = STR_DVTX_F_TO,
};
/* this page's dv_tx mode (the pages' order is dv_tx's) */
static int tx_mode(void)
{
    return d.mode;
}

const char *dvmode_ui_name(int mode)
{
    return mode >= 0 && mode < DVMODE_N ? modes[mode].name : "";
}

void dvmode_ui_summary(int mode, char *t, int size)
{
    int n = 0, any = 1;

    if (size <= 0)
        return;
    t[0] = 0;
    if (mode < 0 || mode >= DVMODE_N)
        return;
    for (int i = 0; i < modes[mode].nf; i++) {
        int f = modes[mode].field[i], v = dvf_get(&dv_filter, f);
        char s[16];

        if (v == dvf_any(f))
            continue;
        any = 0;
        dvf_text(f, v, s, sizeof s);
        n += format(t + n, size - n, "%s%s %s", n ? ", " : "", tr_id(field_short[f]), s);
        if (n >= size)
            break;
    }
    if (any)
        format(t, size, tr(STR_DVM_ALL_CALLS));
    else if (mode == DVMODE_DMR && dv_filter.dmr_tg && dvf_group_count(&dv_filter) && n < size)
        format(t + n, size - n, " +%d", dvf_group_count(&dv_filter));    /* the RX group list's */
}

void dvmode_ui_load(const struct settings *s)
{
    dvf_load(&dv_filter, s);
}

static void save(void)
{
    struct settings s;

    settings_get(&s);
    dvf_store(&dv_filter, &s);
    settings_set(&s);
}

/* not while a code plug channel is being set or left: its filters, or the
 * VFO's, would go over a change made now (cp_tune.h). Said */
static int not_now(void)
{
    int r = cp_tune_stay();

    if (r) {
        menu_ui_note(r == -2 ? tr(STR_CP_TRANSMITTING) : tr(STR_CP_PICK_BUSY));
        dvmode_ui_update();
    }
    return r;
}

static int field_of(int row)
{
    return modes[d.mode].field[row];
}

static void on_return(lv_event_t *e)
{
    (void)e;
    if (d.exit)
        d.exit();
}

enum { K_ANY, K_DOWN, K_UP, K_USE, K_VAL, K_TX0, K_GRP = K_TX0 + TX_KEYS };

static void show_tx(void);

/* the entry's ENT for the transmit field being edited: kept if it may be */
static void tx_done(const char *text)
{
    struct settings s;
    struct dv_tx_cfg c;
    int f = d.tx_editing, bad;
    uint32_t v = 0;
    char t[96];

    if (!d.root || dv_tx_field_mode(f) != tx_mode())
        return;
    settings_get(&s);
    dv_tx_load(&c, &s);
    if (dv_tx_field_text(f))
        bad = dv_tx_set_text(&c, f, text);
    else if (f == DVTX_F_DMR_CONTACT && !text[0])
        bad = dv_tx_set(&c, f, 0);      /* none: the group call */
    else
        bad = dv_tx_parse(f, text, &v) || dv_tx_set(&c, f, v);
    if (bad) {
        format(t, sizeof t, tr(STR_DVTX_REFUSED), tr_id(tx_name[f]), text);
    } else if ((bad = cp_tune_stay()) != 0) {   /* a code plug channel being set or left: its codes would go over it */
        format(t, sizeof t, "%s", bad == -2 ? tr(STR_CP_TRANSMITTING) : tr(STR_CP_PICK_BUSY));
    } else {
        dv_tx_store(&c, &s);
        settings_set(&s);
        radio_cp_hand = 1;              /* on a code plug channel: its own until the next pick */
        format(t, sizeof t, "%s", dv_tx_locked(tx_mode()) ? tr(STR_DVTX_SAVED_LOCKED) : tr(STR_DVTX_SAVED));
    }
    lv_label_set_text(d.now, t);
    d.note_until = xTaskGetTickCount() + pdMS_TO_TICKS(3000);
    show_tx();
}

/* a transmit field's key: its entry, the value now in it */
static void tx_open(int i)
{
    struct settings s;
    struct dv_tx_cfg c;
    char t[16], title[64], range[32];
    int f;

    if (i < 0 || i >= d.tx_n)
        return;
    f = d.tx_field[i];
    d.tx_editing = f;
    settings_get(&s);
    dv_tx_load(&c, &s);
    dv_tx_text(&c, f, t, sizeof t);
    if (f == DVTX_F_DMR_CONTACT && !c.dmr_contact)
        t[0] = 0;
    switch (f) {
    case DVTX_F_DMR_TG:      format(range, sizeof range, "1..%lu", (unsigned long)DV_TX_DMR_ID_MAX); break;
    case DVTX_F_DMR_CONTACT: format(range, sizeof range, "-, 1..%lu", (unsigned long)DV_TX_DMR_ID_MAX); break;
    case DVTX_F_DMR_CC:      format(range, sizeof range, "0..%d", DV_TX_DMR_CC_MAX); break;
    case DVTX_F_YSF_DGID:    format(range, sizeof range, "0..%d", DV_TX_YSF_DGID_MAX); break;
    case DVTX_F_P25_NAC:     format(range, sizeof range, "000..FFF"); break;
    case DVTX_F_P25_TG:      format(range, sizeof range, "1..%d", DV_TX_P25_TG_MAX); break;
    case DVTX_F_NXDN_RAN:    format(range, sizeof range, "0..%d", DV_TX_NXDN_RAN_MAX); break;
    case DVTX_F_NXDN_GRP:    format(range, sizeof range, "1..%d", DV_TX_NXDN_GRP_MAX); break;
    case DVTX_F_M17_CAN:     format(range, sizeof range, "0..%d", DV_TX_M17_CAN_MAX); break;
    default:                 format(range, sizeof range, "%s", tr(STR_DVTX_RANGE_ALL)); break;
    }
    format(title, sizeof title, tr(STR_DVTX_ENTRY), modes[d.mode].name, tr_id(tx_name[f]), range);
    ui_entry_open(title, dv_tx_field_text(f) || f == DVTX_F_P25_NAC ? UI_ENTRY_CALL : UI_ENTRY_DIGITS, t,
                  f == DVTX_F_YSF_DST ? DV_TX_YSF_DST_LEN : f == DVTX_F_M17_DST ? DV_TX_M17_DST_LEN
                  : f == DVTX_F_P25_NAC ? 3 : 8, tx_done);
    ui_entry_web_enter_ok();        /* its ENT sends nothing (entry.h) */
}

/* DMR's RX group list: the entry's ENT. Receive side only: it decides
 * which group calls play, nothing more */
static void grp_done(const char *text)
{
    char t[96], list[32];

    if (!d.root || d.mode != DVMODE_DMR || not_now())
        return;
    if (dvf_group_parse(&dv_filter, text)) {
        format(t, sizeof t, tr(STR_DVM_GROUP_REFUSED), text);
    } else {
        save();
        dvf_group_text(&dv_filter, list, sizeof list);
        format(t, sizeof t, dv_filter.dmr_tg ? tr(STR_DVM_GROUP_SAVED) : tr(STR_DVM_GROUP_SAVED_ANY), list);
    }
    lv_label_set_text(d.now, t);
    d.note_until = xTaskGetTickCount() + pdMS_TO_TICKS(3000);
    dvmode_ui_update();
}

static void grp_open(void)
{
    char t[32];

    dvf_group_text(&dv_filter, t, sizeof t);
    if (!dvf_group_count(&dv_filter))
        t[0] = 0;
    ui_entry_open(tr(STR_DVM_GROUP_ENTRY), UI_ENTRY_CALL, t, UI_ENTRY_MAX, grp_done);
    ui_entry_web_enter_ok();            /* its ENT sends nothing (entry.h) */
}

/* a row's key: the row in the user data's high bits, the key in the low */
static void on_key(lv_event_t *e)
{
    int id = (int)(intptr_t)lv_event_get_user_data(e), row = id >> 4, k = id & 15, f;

    if (d.root && id == K_GRP) {
        grp_open();                     /* DMR's RX group list */
        return;
    }
    if (d.root && id >= K_TX0 && id < K_TX0 + TX_KEYS) {
        tx_open(id - K_TX0);            /* a transmit setting */
        return;
    }
    if (!d.root || row < 0 || row >= modes[d.mode].nf)
        return;
    f = field_of(row);
    d.pick = row;
    if (k != K_VAL && not_now())
        return;
    switch (k) {
    case K_ANY:
        dvf_set(&dv_filter, f, dvf_any(f));
        break;
    case K_DOWN:
    case K_UP:
        dvf_set(&dv_filter, f, dvf_step(f, dvf_get(&dv_filter, f), k == K_UP ? 1 : -1));
        break;
    case K_USE:
        if (!dvf_use_heard(&dv_filter, f, &dv_heard[d.mode])) {
            lv_label_set_text(d.now, f == DVF_F_DMR_TG ? tr(STR_DVM_USE_HEARD_NO_GROUP)
                                                      : tr(STR_DVM_USE_HEARD_NOTHING_HEARD));
            d.note_until = xTaskGetTickCount() + pdMS_TO_TICKS(2000);
            return;
        }
        break;
    default:                            /* the value: the MAIN dial's from now */
        dvmode_ui_update();
        return;
    }
    save();
    dvmode_ui_update();
}

static lv_obj_t *key(int x, int y, int w, int id, const char *name)
{
    lv_obj_t *k = ui_box(d.root, x, y, w, KEY_H);

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, on_key, LV_EVENT_CLICKED, (void *)(intptr_t)id);
    if (name)
        lv_obj_center(ui_text(k, &ui_font_semi_14, UI_FG, name));
    return k;
}

static lv_obj_t *line(int y, uint32_t colour)
{
    lv_obj_t *l = ui_text(d.root, &ui_font_semi_12, colour, "");

    lv_label_set_long_mode(l, LV_LABEL_LONG_CLIP);
    lv_obj_set_width(l, INFO_W);
    lv_obj_set_pos(l, LBL_X, y);
    return l;
}

static void show_info(void);

void dvmode_ui_build(lv_obj_t *root, int top, int mode, void (*exit)(void))
{
    int y = top + 6;
    lv_obj_t *l;
    char t[96];

    d.root = root;
    d.exit = exit;
    d.mode = mode >= 0 && mode < DVMODE_N ? mode : 0;
    d.pick = 0;
    d.pick_shown = -1;
    d.note_until = xTaskGetTickCount();
    for (int r = 0; r < MAX_F; r++) {
        d.shown[r] = -2;
        d.val[r] = d.val_box[r] = d.any[r] = 0;
    }

    for (int r = 0; r < modes[d.mode].nf; r++, y += ROW_H) {
        int f = field_of(r);

        lv_obj_set_pos(ui_text(root, &ui_font_semi_14, UI_DIM, tr_id(field_name[f])), LBL_X, y + 6);
        d.any[r] = key(ANY_X, y, 52, r << 4 | K_ANY, f == DVF_F_DMR_TS ? tr(STR_DVM_BOTH)
                                                   : f == DVF_F_YSF_DGID ? tr(STR_DVM_ALL) : tr(STR_DVM_ANY));
        key(DOWN_X, y, 40, r << 4 | K_DOWN, "-");
        d.val_box[r] = key(VAL_X, y, 84, r << 4 | K_VAL, 0);
        d.val[r] = ui_text(d.val_box[r], &ui_font_bold_16, UI_FG, "");
        lv_obj_center(d.val[r]);
        key(UP_X, y, 40, r << 4 | K_UP, "+");
        key(USE_X, y, 96, r << 4 | K_USE, tr(STR_DVM_USE_HEARD));
    }
    y += 2;
    d.tx_n = 0;
    d.tx_line = 0;
    for (int f = 0; f < DVTX_F_N && d.tx_n < TX_KEYS; f++) {    /* the transmit settings: a key each */
        lv_obj_t *k;

        if (dv_tx_field_mode(f) != tx_mode())
            continue;
        k = key(LBL_X + d.tx_n * (TX_KEY_W + 6), y, TX_KEY_W, K_TX0 + d.tx_n, 0);
        d.tx_val[d.tx_n] = ui_text(k, &ui_font_semi_14, UI_FG, "");
        lv_obj_center(d.tx_val[d.tx_n]);
        d.tx_field[d.tx_n++] = f;
    }
    d.grp = d.grp_val = 0;
    d.grp_shown = -1;
    if (d.mode == DVMODE_DMR) {         /* the RX group list, after the transmit keys */
        int x = LBL_X + d.tx_n * (TX_KEY_W + 6);

        d.grp = key(x, y, LV_HOR_RES - LBL_X - x, K_GRP, 0);
        d.grp_val = ui_text(d.grp, &ui_font_semi_14, UI_FG, "");
        lv_obj_center(d.grp_val);
    }
    y += KEY_H + 2;
    d.tx_line = line(y, UI_FAINT);
    lv_obj_set_width(d.tx_line, LV_HOR_RES - 2 * LBL_X);
    (void)t;
    y += LINE_H;
    l = line(y, UI_FAINT);
    lv_obj_set_width(l, LV_HOR_RES - 2 * LBL_X);
    lv_label_set_text(l, modes[d.mode].not_yet);
    d.rpt = d.mode == DVMODE_DMR ? l : 0;       /* DMR: its repeater line in that place */
    d.rpt_n = dmr_stats.rpt_bursts;
    d.direct_n = dmr_stats.direct_bursts;
    d.rpt_heard = d.direct_heard = 0;
    y += LINE_H + 4;
    d.now = line(y, UI_FG);
    d.heard = line(y + LINE_H + 2, UI_CYAN);
    d.stats = line(y + 2 * (LINE_H + 2), UI_DIM);

    l = ui_box(root, LV_HOR_RES - 10 - UI_POPUP_RETURN_W, LV_VER_RES - 23 - UI_POPUP_RETURN_H - 6,
               UI_POPUP_RETURN_W, UI_POPUP_RETURN_H);
    ui_tile_style(l, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(l, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(l, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(l, on_return, LV_EVENT_CLICKED, 0);
    ui_return_icon(l);
    d.info_at = xTaskGetTickCount();
    show_info();
    dvmode_ui_update();
}

void dvmode_ui_closed(void)
{
    d.root = 0;
}

void dvmode_ui_dial(int steps)
{
    int f;

    if (!d.root || d.pick < 0 || d.pick >= modes[d.mode].nf || !steps || not_now())
        return;
    f = field_of(d.pick);
    dvf_set(&dv_filter, f, dvf_step(f, dvf_get(&dv_filter, f), steps));
    save();
    dvmode_ui_update();
}

/* the radio in this page's mode */
static int receiving(void)
{
    int m = radio.mode;

    switch (d.mode) {
    case DVMODE_DMR:  return m == RADIO_DMR;
    case DVMODE_YSF:  return m == RADIO_YSF;
    case DVMODE_P25:  return m == RADIO_P25;
    case DVMODE_NXDN: return m == RADIO_NXDN48 || m == RADIO_NXDN96;
    default:          return m == RADIO_M17;
    }
}

/* an ID heard: "1234567 > TG 3100", "" none */
static void ids_text(const struct dv_heard *h, char *t, int size)
{
    if (!h->ids)
        t[0] = 0;
    else if (h->src)
        format(t, size, ", %lu > %s %lu", (unsigned long)h->src, h->group ? tr(STR_DVM_TG) : tr(STR_DVM_ID),
               (unsigned long)h->dst);
    else
        format(t, size, ", > %s %lu", h->group ? tr(STR_DVM_TG) : tr(STR_DVM_ID), (unsigned long)h->dst);
}

/* the transmit keys' values (the saved choice) and the lock's line (what a
   PTT sends now) */
static void show_tx(void)
{
    struct settings s;
    struct dv_tx_cfg saved, now;
    char t[112], v[16], sends[80];

    if (!d.root || !d.tx_line)
        return;
    settings_get(&s);
    dv_tx_load(&saved, &s);
    for (int i = 0; i < d.tx_n; i++) {
        dv_tx_text(&saved, d.tx_field[i], v, sizeof v);
        format(t, sizeof t, "%s %s", tr_id(tx_name[d.tx_field[i]]), v);
        lv_label_set_text(d.tx_val[i], t);
    }
    dv_tx_effective(tx_mode(), &s, &now);
    dv_tx_line(&now, tx_mode(), sends, sizeof sends);
    format(t, sizeof t, dv_tx_locked(tx_mode()) ? tr(STR_DVTX_LOCKED) : tr(STR_DVTX_UNLOCKED), sends);
    lv_label_set_text(d.tx_line, t);
    lv_obj_set_style_text_color(d.tx_line, ui_c(dv_tx_locked(tx_mode()) ? UI_FAINT : UI_AMBER), 0);
}

/* DMR: is a repeater on the air here, and as this radio is set? From what
 * is received alone: nothing is sent to ask */
static void show_repeater(void)
{
    static const uint16_t use[] = { STR_DVM_RPT_UNKNOWN, STR_DVM_RPT_FREE, STR_DVM_RPT_USED };
    TickType_t t0 = xTaskGetTickCount();
    struct settings s;
    struct dv_tx_cfg c;
    char t[112];

    if (dmr_stats.rpt_bursts != d.rpt_n) {
        d.rpt_n = dmr_stats.rpt_bursts;
        d.rpt_at = t0;
        d.rpt_heard = 1;
    } else if (t0 - d.rpt_at >= pdMS_TO_TICKS(RPT_HOLD_MS)) {
        d.rpt_heard = 0;
    }
    if (dmr_stats.direct_bursts != d.direct_n) {
        d.direct_n = dmr_stats.direct_bursts;
        d.direct_at = t0;
        d.direct_heard = 1;
    } else if (t0 - d.direct_at >= pdMS_TO_TICKS(RPT_HOLD_MS)) {
        d.direct_heard = 0;
    }
    settings_get(&s);
    dv_tx_effective(DVTX_DMR, &s, &c);
    if (d.rpt_heard && dmr_stats.rpt_cc1 && dmr_stats.rpt_cc1 != c.dmr_cc + 1)
        format(t, sizeof t, tr(STR_DVM_RPT_OTHER_CC), dmr_stats.rpt_cc1 - 1, c.dmr_cc);
    else if (d.rpt_heard && dmr_stats.rpt_cc1)
        format(t, sizeof t, tr(STR_DVM_RPT_ON_AIR), dmr_stats.rpt_cc1 - 1,
               tr_id(use[dmr_stats.rpt_use[0] % 3]), tr_id(use[dmr_stats.rpt_use[1] % 3]));
    else if (d.rpt_heard)
        format(t, sizeof t, "%s", tr(STR_DVM_RPT_WEAK));
    else if (d.direct_heard)
        format(t, sizeof t, "%s", tr(STR_DVM_RPT_DIRECT));
    else
        format(t, sizeof t, "%s", tr(STR_DVM_RPT_NONE));
    lv_label_set_text(d.rpt, t);
}

static void show_info(void)
{
    const struct dv_heard *h = &dv_heard[d.mode];
    char t[112], code[16], ids[48];
    int m = radio.mode;

    if ((int32_t)(xTaskGetTickCount() - d.note_until) >= 0) {
        format(t, sizeof t, tr(STR_DVM_NOW_CALLS_PLAYED_HELD), receiving()
               ? (d.mode == DVMODE_NXDN ? (m == RADIO_NXDN96 ? tr(STR_DVM_RECEIVING_NXDN96) : tr(STR_DVM_RECEIVING_NXDN48))
                  : tr(STR_DVM_RECEIVING_THIS_MODE)) : tr(STR_DVM_THE_RADIO_IS_IN),
               (unsigned long)h->passed, (unsigned long)h->blocked);
        lv_label_set_text(d.now, t);
    }

    if (h->code < 0) {
        format(code, sizeof code, tr(STR_DVM_NOTHING_YET));
    } else {
        int f = modes[d.mode].field[0];

        if (f == DVF_F_P25_NAC)
            format(code, sizeof code, tr(STR_DVM_NAC_2), h->code);
        else
            format(code, sizeof code, "%s %d", tr_id(field_short[f]), h->code);
    }
    switch (d.mode) {
    case DVMODE_DMR:
        ids_text(h, ids, sizeof ids);
        if (h->ts)
            format(t, sizeof t, tr(STR_DVM_HEARD_TS), code, h->ts, ids);
        else
            format(t, sizeof t, tr(STR_DVM_HEARD), code, ids);
        break;
    case DVMODE_P25:
    case DVMODE_NXDN:
        ids_text(h, ids, sizeof ids);
        format(t, sizeof t, tr(STR_DVM_HEARD), code, ids);
        break;
    default:                            /* YSF, M17: callsigns */
        if (h->src_call[0] || h->dst_call[0])
            format(t, sizeof t, tr(STR_DVM_HEARD_2), code, h->src_call[0] ? h->src_call : "?",
                   h->dst_call[0] ? h->dst_call : "?");
        else
            format(t, sizeof t, tr(STR_DVM_HEARD_3), code);
        break;
    }
    lv_label_set_text(d.heard, t);

    switch (d.mode) {
    case DVMODE_DMR:                    /* the counts: the console's "link"; the line would be cut off here */
        show_repeater();
        t[0] = 0;
        break;
    case DVMODE_YSF:
        format(t, sizeof t, tr(STR_DVM_SYNCS_FICH_BAD_OF),
               (unsigned long)ysf_stats.syncs, (unsigned long)ysf_stats.fich_bad,
               (unsigned long)ysf_stats.fichs, (unsigned long)ysf_stats.voice_bad,
               (unsigned long)ysf_stats.voice);
        break;
    case DVMODE_P25:
        format(t, sizeof t, tr(STR_DVM_SYNCS_UNITS_LDUS_LC),
               (unsigned long)p25_stats.syncs, (unsigned long)p25_stats.units,
               (unsigned long)p25_stats.ldus, (unsigned long)p25_stats.lc_bad,
               (unsigned long)p25_stats.lost);
        break;
    case DVMODE_NXDN:
        format(t, sizeof t, tr(STR_DVM_FRAMES_LICH_BAD_SACCH),
               (unsigned long)nxdn_stats.frames, (unsigned long)nxdn_stats.lich_bad,
               (unsigned long)nxdn_stats.sacchs, (unsigned long)nxdn_stats.facchs,
               (unsigned long)nxdn_stats.lost);
        break;
    default:
        format(t, sizeof t, tr(STR_DVM_SYNCS_LSFS_STREAM_FRAMES),
               (unsigned long)m17_stats.syncs, (unsigned long)m17_stats.lsfs,
               (unsigned long)m17_stats.stream_bad, (unsigned long)m17_stats.streams);
        break;
    }
    lv_label_set_text(d.stats, t);
    show_tx();
}

void dvmode_ui_update(void)
{
    char t[16];

    if (!d.root)
        return;
    for (int r = 0; r < modes[d.mode].nf; r++) {
        int f = field_of(r), v = dvf_get(&dv_filter, f);

        if (v != d.shown[r]) {
            d.shown[r] = v;
            dvf_text(f, v, t, sizeof t);
            lv_label_set_text(d.val[r], t);
            lv_obj_set_style_text_color(d.val[r], ui_c(v == dvf_any(f) ? UI_DIM : UI_FG), 0);
            lv_obj_set_style_bg_color(d.any[r], ui_c(v == dvf_any(f) ? UI_SELECT : UI_UNSEL), 0);
        }
    }
    if (d.grp_val) {                    /* DMR's RX group list: its count, faint while TG is ANY */
        int n = dvf_group_count(&dv_filter), shown = n << 1 | (dv_filter.dmr_tg != 0);

        if (shown != d.grp_shown) {
            d.grp_shown = shown;
            if (n)
                format(t, sizeof t, tr(STR_DVM_GROUP_KEY), n);
            else
                format(t, sizeof t, "%s", tr(STR_DVM_GROUP_NONE));
            lv_label_set_text(d.grp_val, t);
            lv_obj_set_style_text_color(d.grp_val, ui_c(n && dv_filter.dmr_tg ? UI_FG : UI_DIM), 0);
        }
    }
    if (d.pick != d.pick_shown) {       /* the value the MAIN dial steps: amber */
        for (int r = 0; r < modes[d.mode].nf; r++)
            ui_tile_style(d.val_box[r], r == d.pick ? UI_TILE_AMBER : UI_TILE_NORMAL);
        d.pick_shown = d.pick;
    }
    if (xTaskGetTickCount() - d.info_at >= pdMS_TO_TICKS(UPDATE_MS)) {
        d.info_at = xTaskGetTickCount();
        show_info();
    }
}
