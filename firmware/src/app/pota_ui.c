/* MENU > DIGITAL > POTA: see pota_ui.h */
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "dig_cfg.h"
#include "dig_ui.h"
#include "entry.h"
#include "gps.h"
#include "heap_room.h"
#include "lang.h"
#include "menu_ui.h"
#include "needed.h"
#include "needed_who.h"
#include "popup.h"
#include "pota.h"
#include "pota_card.h"
#include "pota_spot.h"
#include "pota_ui.h"
#include "qso_log.h"
#include "qso_needed.h"
#include "qso_time.h"
#include "radio.h"
#include "shackbox_logj.h"
#include "settings.h"
#include "stn_offer.h"
#include "stn_touch.h"
#include "theme.h"
#include "timeset.h"

#define ROWS     8                      /* spots on the screen at once */
#define RECENT   4                      /* contacts shown */
#define ROW_H    18
#define LEFT_W   (DIG_UI_KEYS_X - 8)
#define KEY_H    32
#define KEY_STEP 36

enum { K_PROG, K_SIDE, K_LOG, K_SPOT, K_MORE, K_N };

/* kept while the page is closed, and in the settings file (app/dig_cfg.h,
 * bytes 680..715): read again when the page opens, so a restart keeps the
 * program, the side and our park and summit */
static struct {
    int prog;                           /* POTA_PROG_POTA, _SOTA */
    int hunter;                         /* 0 the activator's side */
    char ref[2][POTA_REF_MAX + 1];      /* our reference, POTA's and SOTA's */
} st = { POTA_PROG_POTA, 0, { "", "" } };

static struct {
    lv_obj_t *root, *key[K_N], *key_lbl[K_N], *side_lbl, *ref_lbl, *ref_box, *ref_text, *clock, *count, *count_what,
             *recent[RECENT], *park, *head, *row[ROWS], *cell[ROWS][5], *note;
    void (*exit)(void);
    struct pota_qso recent_q[RECENT];   /* the contacts in recent[], call "" none */
    int built, first, sel;              /* sel: the picked spot (its index in spots), -1 none */
    uint32_t seq_shown, date_loaded;
    int32_t second_shown;
    int spots_n, spots_bad, spots_state;
    struct pota_spot sel_spot;          /* the picked one, as it was picked */
    int no_room;                        /* pota_card_open refused: the page does nothing */
    char note_text[80];
    char card_note[64];                 /* the card's last note shown */
    int dupe;                           /* the contact being written is a dupe */
    char their[POTA_REF_MAX + 1];       /* POTA park to park: the next contact's parks of theirs */
} u;

static void st_load(void)
{
    struct dig_cfg d;

    dig_cfg_load(&d);
    st.prog = d.pota.prog;
    st.hunter = d.pota.hunter;
    memcpy(st.ref, d.pota.ref, sizeof st.ref);
}

/* the program, the side and the references into the settings (saved a
 * few seconds later) */
static void st_save(void)
{
    struct dig_cfg d;

    dig_cfg_load(&d);
    d.pota.prog = st.prog;
    d.pota.hunter = st.hunter;
    memcpy(d.pota.ref, st.ref, sizeof d.pota.ref);
    dig_cfg_store(&d);
}

static int prog_i(void)
{
    return st.prog == POTA_PROG_SOTA;
}

/* the UTC now, through the logbook's one time rule (qso_time.c): date
 * YYYYMMDD, time HHMMSS, 0 if not known. The POTA page still logs only with
 * a current GPS time (source 'G'), as it did before. */
static int utc_now(uint32_t *date, uint32_t *time)
{
    char src;

    return qso_time_now(date, time, &src) && src == 'G';
}

static int64_t unix_now(void)
{
    uint32_t d, t;
    char iso[24];

    if (!utc_now(&d, &t))
        return 0;
    lv_snprintf(iso, sizeof iso, "%04d-%02d-%02dT%02d:%02d:%02d", (int)(d / 10000), (int)(d / 100 % 100),
                (int)(d % 100), (int)(t / 10000), (int)(t / 100 % 100), (int)(t % 100));
    return pota_spot_time(iso, 19);
}

static void say(const char *t)
{
    lv_snprintf(u.note_text, sizeof u.note_text, "%s", t);
    if (u.built)
        lv_label_set_text(u.note, u.note_text);
}

/* the radio's mode as a log's mode name, "" for one not logged here */
static const char *mode_name(int m)
{
    switch (m) {
    case RADIO_LSB: case RADIO_USB: return "SSB";
    case RADIO_CW: case RADIO_CWR:  return "CW";
    case RADIO_RTTY: case RADIO_RTTYR: return "RTTY";
    case RADIO_AM:                  return "AM";
    case RADIO_FM: case RADIO_WFM:  return "FM";
    case RADIO_DV:                  return "DSTAR";
    case RADIO_DMR:                 return "DMR";
    case RADIO_YSF:                 return "C4FM";
    case RADIO_M17:                 return "M17";
    default:                        return "";
    }
}

/* @text one reference of @prog, or for POTA up to two parks joined by
 * "/" (the call keyboard's) or ",", into @out ("US-1234,US-5678"): 1, or
 * 0 not that (@out "") */
static int refs_valid(int prog, const char *text, char *out)
{
    char t[POTA_REF_MAX + 1], one[POTA_REF_MAX + 1], refs[POTA_CARD_PARKS][POTA_REF_MAX + 1];
    int n, k = 0;

    out[0] = 0;
    if (prog != POTA_PROG_POTA)
        return pota_ref_valid(prog, text, out);
    lv_snprintf(t, sizeof t, "%s", text);
    for (char *c = t; *c; c++)
        if (*c == '/')
            *c = ',';
    if ((n = pota_card_split(t, refs, POTA_CARD_PARKS)) < 1)
        return 0;
    for (int i = 0; i < n; i++) {
        if (!pota_ref_valid(prog, refs[i], one) || k + (int)strlen(one) + (i > 0) > POTA_REF_MAX)
            return out[0] = 0, 0;
        k += lv_snprintf(out + k, POTA_REF_MAX + 1 - k, "%s%s", i ? "," : "", one);
    }
    return 1;
}

static const struct pota_spot *picked(void)
{
    return u.sel >= 0 && u.sel < u.spots_n ? &u.sel_spot : 0;
}

/* ------------------------------------------------------------ logging */

static void log_done(const char *text)
{
    struct pota_qso q;
    struct settings s;
    const struct pota_spot *sp = st.hunter ? picked() : 0;
    const char *m;
    int r, dupe;

    memset(&q, 0, sizeof q);
    settings_get(&s);
    pota_card_station(s.ft8_call);
    if (!text || !text[0])
        return;
    if (st.hunter && !sp) {
        say(tr(STR_POTA_SPOT_GONE));
        return;
    }
    if (!utc_now(&q.date, &q.time)) {
        say(tr(STR_POTA_NO_UTC_NOT_LOGGED));
        return;
    }
    lv_snprintf(q.call, sizeof q.call, "%s", text);
    q.hz = radio.hz;
    m = mode_name(radio.mode);
    /* a data mode the spot names (FT8 on USB), the radio still on it */
    if (sp && sp->mode[0] && radio.mode == RADIO_USB && q.hz + 3000 > sp->hz && q.hz < sp->hz + 3000 &&
        strcmp(sp->mode, "SSB") && strcmp(sp->mode, "USB"))
        m = sp->mode;
    if (!m[0]) {
        say(tr(STR_POTA_MODE_NOT_LOGGED));
        return;
    }
    lv_snprintf(q.mode, sizeof q.mode, "%s", m);
    if (!strcmp(m, "CW") || !strcmp(m, "RTTY")) {
        strcpy(q.rst_sent, "599");
        strcpy(q.rst_rcvd, "599");
    } else if (!strcmp(m, "SSB") || !strcmp(m, "FM") || !strcmp(m, "AM")) {
        strcpy(q.rst_sent, "59");
        strcpy(q.rst_rcvd, "59");
    }
    if (st.hunter) {
        q.their_prog = (uint8_t)st.prog;
        lv_snprintf(q.their_ref, sizeof q.their_ref, "%s", sp->ref);
    } else {
        q.my_prog = (uint8_t)st.prog;
        lv_snprintf(q.my_ref, sizeof q.my_ref, "%s", st.ref[prog_i()]);
        if (st.prog == POTA_PROG_POTA && u.their[0]) {     /* park to park */
            q.their_prog = POTA_PROG_POTA;
            memcpy(q.their_ref, u.their, sizeof q.their_ref);
        }
    }
    dupe = st.hunter ? 0 : pota_card_dupe(st.prog, &q);
    if (dupe == POTA_CARD_SELF) {
        say(tr(STR_POTA_OWN_CALL));
        return;
    }
    r = pota_card_log(&q, s.ft8_call);
    if (!r) {   /* the same contact into the one whole-radio logbook, with the references */
        struct sbx_logj_entry e;

        memset(&e, 0, sizeof e);
        e.call = q.call;
        e.date = q.date;
        e.time = q.time;
        e.freq_hz = q.hz;
        e.mode = q.mode;
        e.rst_sent = q.rst_sent;
        e.rst_rcvd = q.rst_rcvd;
        if (q.my_ref[0]) {
            if (q.my_prog == POTA_PROG_SOTA)
                e.my_sota = q.my_ref;
            else
                e.my_park = q.my_ref;
        }
        if (q.their_ref[0]) {
            if (q.their_prog == POTA_PROG_SOTA)
                e.their_sota = q.their_ref;
            else
                e.their_park = q.their_ref;
        }
        e.station_callsign = s.ft8_call[0] ? s.ft8_call : 0;
        e.tsrc = 'G';                   /* utc_now gave a current GPS time */
        (void)qso_save(&e);             /* POTA keeps its own files and rules; this is the unified copy */
    }
    if (!r && q.their_ref[0] && !st.hunter)
        u.their[0] = 0;                 /* park to park: for that contact only */
    if (r == -2)
        say(tr(STR_POTA_NOT_A_CALL_SIGN));
    else if (r)
        say(tr(STR_POTA_LOG_FULL_OR_CARD));
    else if (dupe)
        say(st.prog == POTA_PROG_SOTA ? tr(STR_POTA_DUPE_THIS_STATION) : tr(STR_POTA_DUPE_BAND_AND_MODE));
    else
        say(tr(STR_POTA_LOGGED_WRITING));
    u.dupe = !r && dupe;
    u.card_note[0] = 0;                 /* the card's answer to this one shown */
    u.seq_shown = 0;
}

/* the call being typed: the station's name and state offered beside it */
static void watch_call(const char *text, char *note, int size, uint32_t *colour)
{
    (void)note;
    (void)size;
    (void)colour;
    stn_offer_call(text);
}

static void on_log(void)
{
    const struct pota_spot *sp = picked();

    if (!st.hunter && !st.ref[prog_i()][0]) {
        say(st.prog == POTA_PROG_SOTA ? tr(STR_POTA_TYPE_SUMMIT_FIRST) : tr(STR_POTA_TYPE_PARK_FIRST));
        return;
    }
    if (st.hunter && !sp) {
        say(tr(STR_POTA_TOUCH_THE_SPOT));
        return;
    }
    ui_entry_open(tr(STR_POTA_THEIR_CALL), UI_ENTRY_CALL, sp ? sp->call : "", POTA_CALL_MAX, log_done);
    ui_entry_web_enter_ok();        /* its ENT sends nothing (entry.h) */
    ui_entry_watch(watch_call);
}

static void ref_done(const char *text)
{
    char t[POTA_REF_MAX + 1];

    if (!text)
        return;
    if (!text[0]) {
        st.ref[prog_i()][0] = 0;
        say(tr(STR_POTA_REFERENCE_CLEARED));
    } else if (refs_valid(st.prog, text, t)) {
        memcpy(st.ref[prog_i()], t, sizeof t);
        say("");
    } else if (st.prog == POTA_PROG_POTA && strchr(text, '/')) {
        say(tr(STR_POTA_TWO_PARKS_AT_MOST));
    } else {
        say(st.prog == POTA_PROG_SOTA ? tr(STR_POTA_NOT_A_SUMMIT_REF) : tr(STR_POTA_NOT_A_PARK_REF));
    }
    st_save();
    if (st.prog == POTA_PROG_POTA)
        pota_card_park_ask(st.ref[0]);
    u.seq_shown = 0;
}

/* P2P's entry: their parks for the next contact */
static void their_done(const char *text)
{
    char t[POTA_REF_MAX + 1], d[80];

    if (!text)
        return;
    if (!text[0]) {
        u.their[0] = 0;
        say(tr(STR_POTA_P2P_CLEARED));
    } else if (refs_valid(POTA_PROG_POTA, text, t)) {
        memcpy(u.their, t, sizeof t);
        lv_snprintf(d, sizeof d, tr(STR_POTA_P2P_NEXT), u.their);
        say(d);
    } else {
        say(strchr(text, '/') ? tr(STR_POTA_TWO_PARKS_AT_MOST) : tr(STR_POTA_NOT_A_PARK_REF));
    }
    u.seq_shown = 0;
}

static void on_spot(void)
{
    struct pota_selfspot s;
    const char *m = mode_name(radio.mode);

    memset(&s, 0, sizeof s);
    if (!st.ref[prog_i()][0]) {
        say(tr(STR_POTA_TYPE_REF_FIRST));
        return;
    }
    if (!utc_now(&s.date, &s.time)) {
        say(tr(STR_POTA_NO_UTC_NOT_QUEUED));
        return;
    }
    s.prog = (uint8_t)st.prog;
    memcpy(s.ref, st.ref[prog_i()], sizeof s.ref);
    s.hz = radio.hz;
    lv_snprintf(s.mode, sizeof s.mode, "%s", m);
    if (pota_card_queue(&s))
        say(tr(STR_POTA_NOT_QUEUED));
    else
        say(tr(STR_POTA_QUEUED_WIFI_NOT_BUILT));
}

/* ------------------------------------------------------------ keys */

static void show_side(void);

static void on_key(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);

    if (u.no_room) {
        say(HEAP_NO_ROOM);
        return;
    }
    switch (k) {
    case K_PROG:
        st.prog = st.prog == POTA_PROG_POTA ? POTA_PROG_SOTA : POTA_PROG_POTA;
        u.sel = -1;
        u.first = 0;
        if (st.prog == POTA_PROG_POTA)
            pota_card_park_ask(st.ref[0]);
        if (st.hunter) {
            pota_card_spots_ask(st.prog);
            u.spots_state = POTA_SPOTS_READING;
        }
        say("");
        st_save();
        break;
    case K_SIDE:
        st.hunter = !st.hunter;
        u.sel = -1;
        u.first = 0;
        if (st.hunter) {
            pota_card_spots_ask(st.prog);
            u.spots_state = POTA_SPOTS_READING;
        }
        say("");
        st_save();
        break;
    case K_LOG:
        on_log();
        break;
    case K_SPOT:
        if (st.hunter) {
            pota_card_spots_ask(st.prog);
            u.spots_state = POTA_SPOTS_READING;
        } else {
            on_spot();
        }
        break;
    case K_MORE:
        if (!st.hunter) {               /* the activator's P2P */
            ui_entry_open(tr(STR_POTA_THEIR_PARK), UI_ENTRY_CALL, u.their, POTA_REF_MAX, their_done);
            ui_entry_web_enter_ok();
            return;
        }
        u.first = u.first + ROWS < u.spots_n ? u.first + ROWS : 0;
        break;
    }
    show_side();
    u.seq_shown = 0;
}

static void on_ref(lv_event_t *e)
{
    (void)e;
    if (u.no_room) {
        say(HEAP_NO_ROOM);
        return;
    }
    ui_entry_open(st.prog == POTA_PROG_SOTA ? tr(STR_POTA_MY_SUMMIT) : tr(STR_POTA_MY_PARK), UI_ENTRY_CALL, st.ref[prog_i()],
                  POTA_REF_MAX, ref_done);
    ui_entry_web_enter_ok();        /* its ENT sends nothing (entry.h) */
}

static void on_row(lv_event_t *e)
{
    int i = u.first + (int)(intptr_t)lv_event_get_user_data(e);
    char t[64];

    if (!pota_card_spot(i, &u.sel_spot))
        return;
    u.sel = i;
    if (pota_tune_to(&u.sel_spot) == 0) {
        lv_snprintf(t, sizeof t, tr(STR_POTA_RECEIVER_TUNED_TO), u.sel_spot.call);
        say(t);
    } else {
        say(tr(STR_POTA_OUTSIDE_THE_RANGE));
    }
    u.seq_shown = 0;
}

/* a spot held (a touch tunes to it): its station */
static int pick_spot(intptr_t r, struct stn_open *o)
{
    struct pota_spot s;

    if (!pota_card_spot(u.first + (int)r, &s))
        return 0;
    lv_snprintf(o->q.call, sizeof o->q.call, "%s", s.call);
    return 1;
}

/* a contact of ours touched: its station */
static int pick_recent(intptr_t r, struct stn_open *o)
{
    lv_snprintf(o->q.call, sizeof o->q.call, "%s", u.recent_q[r].call);
    return o->q.call[0] != 0;
}

static void on_return(lv_event_t *e)
{
    (void)e;
    if (u.exit)
        u.exit();
}

static lv_obj_t *box(int x, int y, int w, int h, lv_event_cb_t cb, void *data)
{
    lv_obj_t *k = ui_box(u.root, x, y, w, h);

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, data);
    return k;
}

static lv_obj_t *text(lv_obj_t *parent, int x, int y, int w, const lv_font_t *f, uint32_t colour)
{
    lv_obj_t *l = ui_text(parent, f, colour, "");

    lv_obj_set_pos(l, x, y);
    lv_obj_set_width(l, w);
    lv_label_set_long_mode(l, LV_LABEL_LONG_CLIP);
    return l;
}

static void hide(lv_obj_t *o, int hidden)
{
    if (hidden)
        lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
}

static const int col_x[5] = { 4, 98, 186, 280, 330 }, col_w[5] = { 92, 86, 92, 48, 50 };
static const uint16_t col_head[5] = { STR_POTA_CALL, STR_POTA_REF, STR_POTA_MHZ, STR_POTA_MODE, STR_POTA_AGE };

static void show_side(void)
{
    int h = st.hunter;

    lv_label_set_text(u.key_lbl[K_PROG], st.prog == POTA_PROG_SOTA ? tr(STR_POTA_SOTA) : tr(STR_POTA_POTA));
    lv_label_set_text(u.key_lbl[K_SIDE], h ? tr(STR_POTA_HUNTER) : tr(STR_POTA_ACTIVATE));
    lv_label_set_text(u.key_lbl[K_SPOT], h ? tr(STR_POTA_READ) : tr(STR_POTA_SPOT));
    lv_label_set_text(u.key_lbl[K_MORE], h ? tr(STR_POTA_MORE) : tr(STR_POTA_P2P));
    hide(u.key[K_MORE], !h && st.prog != POTA_PROG_POTA);
    lv_label_set_text(u.side_lbl, h ? (st.prog == POTA_PROG_SOTA ? tr(STR_POTA_HUNTER_SOTA_SPOTS)
                                                                 : tr(STR_POTA_HUNTER_POTA_SPOTS))
                                    : tr(STR_POTA_ACTIVATOR));
    hide(u.ref_lbl, h);
    hide(u.ref_box, h);
    hide(u.count, h);
    hide(u.count_what, h);
    for (int i = 0; i < RECENT; i++)
        hide(u.recent[i], h);
    hide(u.park, h || st.prog != POTA_PROG_POTA);
    hide(u.head, !h);
    for (int i = 0; i < ROWS; i++)
        hide(u.row[i], !h);
    lv_label_set_text(u.ref_lbl, st.prog == POTA_PROG_SOTA ? tr(STR_POTA_MY_SUMMIT) : tr(STR_POTA_MY_PARK));
}

void pota_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    static const uint16_t names[K_N] = { STR_POTA_POTA, STR_POTA_ACTIVATE, STR_POTA_LOG, STR_POTA_SPOT, STR_POTA_MORE };
    int y;

    st_load();                          /* as last saved */
    memset(&u, 0, sizeof u);
    pota_card_note(u.card_note, sizeof u.card_note);  /* old news */
    u.root = root;
    u.exit = exit;
    u.sel = -1;
    u.second_shown = -1;
    for (int k = 0; k < K_N; k++) {
        u.key[k] = box(DIG_UI_KEYS_X, top + 4 + k * KEY_STEP, DIG_UI_KEY_W, KEY_H, on_key, (void *)(intptr_t)k);
        u.key_lbl[k] = ui_text(u.key[k], &ui_font_semi_14, UI_FG, tr_id(names[k]));
        lv_obj_center(u.key_lbl[k]);
    }
    ui_return_icon(box(LV_HOR_RES - 6 - UI_POPUP_RETURN_W + 30, LV_VER_RES - 23 - UI_POPUP_RETURN_H - 6,
                       UI_POPUP_RETURN_W - 30, UI_POPUP_RETURN_H, on_return, 0));

    u.side_lbl = text(root, 6, top + 4, 250, &ui_font_semi_12, UI_DIM);
    u.clock = text(root, 256, top + 4, LEFT_W - 256, &ui_font_semi_12, UI_DIM);
    lv_obj_set_style_text_align(u.clock, LV_TEXT_ALIGN_RIGHT, 0);
    /* the activator's side */
    y = top + 24;
    u.ref_lbl = text(root, 6, y + 9, 80, &ui_font_semi_12, UI_DIM);
    u.ref_box = box(84, y, 190, 32, on_ref, 0);
    u.ref_text = ui_text(u.ref_box, &ui_font_bold_18, UI_FG, "");
    lv_obj_align(u.ref_text, LV_ALIGN_LEFT_MID, 8, 0);
    y += 40;
    u.count = text(root, 6, y, 130, &ui_font_bold_28, UI_AMBER);
    u.count_what = text(root, 140, y, LEFT_W - 140, &ui_font_semi_12, UI_FG);
    lv_label_set_long_mode(u.count_what, LV_LABEL_LONG_WRAP);
    y += 40;
    for (int i = 0; i < RECENT; i++) {
        u.recent[i] = text(root, 6, y + i * 17, LEFT_W, &ui_font_semi_14, UI_FG);
        stn_touch(u.recent[i], STN_TAP, pick_recent, i);
    }
    u.park = text(root, 6, y + RECENT * 17 + 1, LEFT_W, &ui_font_semi_12, UI_DIM);  /* park names, P2P */
    /* the hunter's side */
    y = top + 22;
    u.head = ui_box(root, 4, y, LEFT_W - 4, 14);
    for (int c = 0; c < 5; c++)
        lv_label_set_text(text(u.head, col_x[c], 0, col_w[c], &ui_font_semi_12, UI_DIM), tr_id(col_head[c]));
    y += 16;
    for (int i = 0; i < ROWS; i++) {
        u.row[i] = box(4, y + i * (ROW_H + 2), LEFT_W - 4, ROW_H, on_row, (void *)(intptr_t)i);
        stn_touch(u.row[i], STN_HOLD, pick_spot, i);
        lv_obj_set_style_radius(u.row[i], 3, 0);
        for (int c = 0; c < 5; c++)
            u.cell[i][c] = text(u.row[i], col_x[c], 1, col_w[c], &ui_font_semi_12, UI_FG);
    }
    u.note = text(root, 6, LV_VER_RES - 46, DIG_UI_KEYS_X - 12, &ui_font_semi_12, UI_AMBER);
    u.built = 1;
    if (pota_card_open()) {             /* no room: a note, the keys do nothing */
        u.no_room = 1;
        lv_snprintf(u.note_text, sizeof u.note_text, "%s", HEAP_NO_ROOM);
    }
    show_side();
    lv_label_set_text(u.note, u.note_text);
    if (st.hunter && !u.no_room) {
        pota_card_spots_ask(st.prog);
        u.spots_state = POTA_SPOTS_READING;
    }
    if (!u.no_room && st.ref[0][0])
        pota_card_park_ask(st.ref[0]);  /* the names of our parks */
    pota_ui_update();
}

void pota_ui_closed(void)
{
    u.built = 0;
    u.root = 0;
    pota_card_close();                  /* the lists back to the heap */
}

/* ------------------------------------------------------------ drawing */

/* the park line: P2P's parks waiting, then each park of ours with its
 * name from PARKS.CSV (and its count, for a two-fer), or why not */
static void draw_parks(const char (*parks)[POTA_REF_MAX + 1], int n_parks, const int *counts)
{
    char t[160], path[32];
    int k = 0, err = 0, st_ = POTA_PARK_NONE;

    t[0] = 0;
    if (u.their[0])
        k += lv_snprintf(t + k, sizeof t - k, tr(STR_POTA_PARK_LINE_P2P), u.their);
    if (u.their[0] && k < (int)sizeof t - 3)
        k += lv_snprintf(t + k, sizeof t - k, "  ");
    for (int i = 0; i < n_parks && k < (int)sizeof t - 1; i++) {
        struct pota_park_name p;

        st_ = pota_card_park(i, &p, &err);
        k += lv_snprintf(t + k, sizeof t - k, "%s%s", i ? ";  " : "", parks[i]);
        if (n_parks > 1)
            k += lv_snprintf(t + k, sizeof t - k, " (%d)", counts[i]);
        if (st_ == POTA_PARK_DONE && p.found && !strcmp(p.ref, parks[i]))
            k += lv_snprintf(t + k, sizeof t - k, " %s%s%s", p.name, p.location[0] ? ", " : "", p.location);
        else if (st_ == POTA_PARK_DONE && !strcmp(p.ref, parks[i]))
            k += lv_snprintf(t + k, sizeof t - k, " ") + lv_snprintf(t + k + 1, sizeof t - k - 1, tr(STR_POTA_PARK_NOT_LISTED), POTA_PARKS_FILE);
    }
    if (k < (int)sizeof t - 3 && n_parks && st_ != POTA_PARK_DONE && st_ != POTA_PARK_LOOKING) {
        k += lv_snprintf(t + k, sizeof t - k, "  ");
        sdp_path(SDP_POTA, SDP_AT_WRITE, path, sizeof path);
        if (st_ == POTA_PARK_NOFILE)
            lv_snprintf(t + k, sizeof t - k, tr(STR_POTA_PARK_NO_FILE), path, POTA_PARKS_FILE);
        else if (st_ == POTA_PARK_BAD)
            lv_snprintf(t + k, sizeof t - k, tr(STR_POTA_PARK_BAD_FILE), POTA_PARKS_FILE, err);
        else if (st_ == POTA_PARK_NOMEM)
            lv_snprintf(t + k, sizeof t - k, "%s", HEAP_NO_ROOM);
    }
    lv_label_set_text(u.park, t);
}

static void draw_activator(uint32_t date)
{
    char t[80], parks[POTA_CARD_PARKS][POTA_REF_MAX + 1], last_call[POTA_CALL_MAX + 1] = "";
    const char *ref = st.ref[prog_i()], *first = ref;
    int need = st.prog == POTA_PROG_SOTA ? SOTA_NEED : POTA_NEED, n = 0, shown = 0, n_parks = 1;
    int counts[POTA_CARD_PARKS] = { 0 };
    uint32_t last_time = 0;

    lv_label_set_text(u.ref_text, ref[0] ? ref : tr(STR_POTA_TOUCH_TO_TYPE));
    lv_obj_set_style_text_color(u.ref_text, ui_c(ref[0] ? UI_FG : UI_DIM), 0);
    if (st.prog == POTA_PROG_POTA) {    /* a two-fer: the park with fewer counts */
        n_parks = pota_card_split(ref, parks, POTA_CARD_PARKS);
        if (n_parks < 0)
            n_parks = 0;
        for (int i = 0; i < n_parks && date; i++)
            counts[i] = pota_card_count(st.prog, parks[i], date);
        n = n_parks ? counts[0] : 0;
        if (n_parks > 1 && counts[1] < n)
            n = counts[1];
        first = n_parks ? parks[0] : "";
        draw_parks(parks, n_parks, counts);
    } else if (ref[0] && date) {
        n = pota_card_count(st.prog, ref, date);
    }
    lv_snprintf(t, sizeof t, "%d / %d", n, need);
    lv_label_set_text(u.count, t);
    lv_obj_set_style_text_color(u.count, ui_c(n >= need ? UI_GREEN : UI_AMBER), 0);
    if (!date)
        lv_snprintf(t, sizeof t, "%s", tr(STR_POTA_NO_UTC_DAY_COUNT));
    else if (!ref[0])
        lv_snprintf(t, sizeof t, "%s", st.prog == POTA_PROG_SOTA ? tr(STR_POTA_TYPE_SUMMIT_TO_START)
                                                       : tr(STR_POTA_TYPE_PARK_TO_START));
    else if (n >= need)
        lv_snprintf(t, sizeof t, "%s", st.prog == POTA_PROG_SOTA ? tr(STR_POTA_COUNT_SUMMIT_DONE)
                                                       : tr(STR_POTA_COUNT_PARK_DONE));
    else
        lv_snprintf(t, sizeof t, st.prog == POTA_PROG_SOTA ? tr(STR_POTA_COUNT_SUMMIT_MORE)
                                                 : tr(STR_POTA_COUNT_PARK_MORE), need - n);
    lv_label_set_text(u.count_what, t);
    /* the newest contacts from this reference */
    for (int i = 0; shown < RECENT && i < POTA_LOG_N; i++) {
        struct pota_qso q;

        if (!pota_card_recent(i, &q))
            break;
        /* a contact's row of our first park; once for its parks of theirs */
        if (q.my_prog != st.prog || strcmp(q.my_ref, first) || (q.time == last_time && !strcmp(q.call, last_call)))
            continue;
        last_time = q.time;
        memcpy(last_call, q.call, sizeof last_call);
        lv_snprintf(t, sizeof t, "%02d:%02d  %-10s %-5s %s%s%s", (int)(q.time / 10000), (int)(q.time / 100 % 100),
                    q.call, pota_band(q.hz), q.mode, q.their_ref[0] ? "  P2P " : "", q.their_ref);
        u.recent_q[shown] = q;
        lv_label_set_text(u.recent[shown++], t);
    }
    while (shown < RECENT) {
        u.recent_q[shown].call[0] = 0;
        lv_label_set_text(u.recent[shown++], "");
    }
}

static void draw_hunter(int64_t now)
{
    char t[32];

    for (int r = 0; r < ROWS; r++) {
        int i = u.first + r;
        struct pota_spot spot, *s = &spot;

        if (!pota_card_spot(i, s)) {
            hide(u.row[r], 1);
            continue;
        }
        hide(u.row[r], 0);
        ui_tile_style(u.row[r], i == u.sel ? UI_TILE_CYAN : UI_TILE_NORMAL);
        lv_obj_set_style_radius(u.row[r], 3, 0);
        {                                 /* a NEEDED mark before the spot's call (needed.h) */
            char mk[8], us[3], disp[POTA_CALL_MAX + 9];
            struct needed_extra nx;
            memset(&nx, 0, sizeof nx);
            needed_who(&nx, s->call, us);
            if (st.prog == POTA_PROG_SOTA)
                nx.summit = s->ref;
            else
                nx.park = s->ref;
            if (s->state[0]) {              /* the park's, and it is there */
                nx.state = s->state;
                nx.state_sure = 1;
            }
            needed_mark(s->call, qso_needed_band(s->hz), s->mode[0] ? s->mode : "SSB",
                        NULL, NEEDED_PATH_DIRECT, &nx, mk, sizeof mk);
            lv_snprintf(disp, sizeof disp, "%s%s", mk, s->call);
            lv_label_set_text(u.cell[r][0], disp);
        }
        lv_label_set_text(u.cell[r][1], s->ref);
        lv_snprintf(t, sizeof t, "%u.%03u.%u", (unsigned)(s->hz / 1000000), (unsigned)(s->hz / 1000 % 1000),
                    (unsigned)(s->hz / 100 % 10));
        lv_label_set_text(u.cell[r][2], t);
        lv_label_set_text(u.cell[r][3], s->mode);
        pota_spot_age(t, sizeof t, s, now);
        lv_label_set_text(u.cell[r][4], t);
    }
    hide(u.key[K_MORE], u.spots_n <= ROWS);
}

static const char *spots_text(int st_)
{
    static char t[64];
    char path[32];

    switch (st_) {
    case POTA_SPOTS_READING: return tr(STR_POTA_READING_SPOT_LIST);
    case POTA_SPOTS_NOCARD:  return tr(STR_POTA_NO_SD_CARD);
    case POTA_SPOTS_NOFILE:  /* where a list is looked for first (an older card's \IC-705\POTA after) */
        sdp_path(SDP_POTA, SDP_AT_WRITE, path, sizeof path);
        lv_snprintf(t, sizeof t, tr(STR_POTA_NO_SPOT_FILE), path,
                    st.prog == POTA_PROG_SOTA ? SDP_SOTASPOT : SDP_POTASPOT);
        return t;
    case POTA_SPOTS_NOMEM:   return HEAP_NO_ROOM;
    default:                 return "";
    }
}

void pota_ui_update(void)
{
    uint32_t date = 0, time = 0, seq = pota_card_seq();
    int32_t second;
    char t[80];

    if (!u.built)
        return;
    stn_offer_poll();
    if (!utc_now(&date, &time))
        date = time = 0;
    second = date ? (int32_t)time : -2;
    if (date && date != u.date_loaded) {        /* a new UTC day, or the first: its contacts */
        u.date_loaded = date;
        pota_card_load(date);
    }
    if (seq == u.seq_shown && second == u.second_shown)
        return;
    if (seq != u.seq_shown) {
        int was = u.spots_state;

        u.spots_state = pota_card_spots(&u.spots_n, &u.spots_bad);
        if (u.sel >= u.spots_n)
            u.sel = -1;
        if (u.first >= u.spots_n)
            u.first = 0;
        pota_card_note(t, sizeof t);
        if (t[0] && strcmp(t, u.card_note)) {   /* new from the card: written, or why not */
            char d[96];

            lv_snprintf(u.card_note, sizeof u.card_note, "%s", t);
            lv_snprintf(d, sizeof d, u.dupe ? tr(STR_POTA_DUPE_NOT_COUNTED) : "%s", t);
            u.dupe = 0;
            say(d);
        }
        if (st.hunter && u.spots_state != was && u.spots_state != POTA_SPOTS_OK)
            say(spots_text(u.spots_state));
        else if (st.hunter && u.spots_state != was && u.spots_state == POTA_SPOTS_OK) {
            const char *bad = u.spots_bad ? tr(STR_POTA_FILE_DAMAGED) : "";

            if (u.spots_n)
                lv_snprintf(t, sizeof t, tr(STR_POTA_N_SPOTS), u.spots_n, bad);
            else
                lv_snprintf(t, sizeof t, tr(STR_POTA_NO_SPOTS_IN_LIST), bad);
            say(t);
        }
    }
    u.seq_shown = seq;
    u.second_shown = second;
    if (date)
        lv_snprintf(t, sizeof t, "%04d-%02d-%02d %02d:%02d UTC", (int)(date / 10000), (int)(date / 100 % 100),
                    (int)(date % 100), (int)(time / 10000), (int)(time / 100 % 100));
    else
        lv_snprintf(t, sizeof t, "%s", tr(STR_POTA_NO_UTC_GPS));
    lv_label_set_text(u.clock, t);
    if (st.hunter)
        draw_hunter(unix_now());
    else
        draw_activator(date);
}
