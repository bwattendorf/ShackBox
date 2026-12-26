/* The one-touch entry card: see qso_entry.h. Opens a popup filled from the
 * radio or the page that called it; SAVE hands the record to qso_save. It
 * reads the radio's state and the clock; it keys and tunes nothing. The pure
 * logic (the maps, the record, the dupe) is in qso_entry_logic.c. */
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "call_log.h"
#include "duplex.h"
#include "entry.h"
#include "lang.h"
#include "nt.h"
#include "popup.h"
#include "qso_entry.h"
#include "qso_log.h"
#include "qso_needed.h"
#include "qso_time.h"
#include "radio.h"
#include "remote.h"
#include "settings.h"
#include "theme.h"

#define PX   4
#define PY   25
#define PW   (LV_HOR_RES - 2 * PX)
#define PH   (LV_VER_RES - PY - 3)
#define LX   12                          /* the left column of fields */
#define EDGE 12
#define KEY_W 96                         /* the right column of keys */
#define KEY_X (PW - EDGE - KEY_W)
#define KEY_H 40
#define FLD_W (KEY_X - LX - 10)          /* the fields keep clear of the keys */
#define TICK_MS 300

/* which field a text entry is editing (k.editing) */
enum { ED_NONE, ED_CALL, ED_RST_S, ED_RST_R, ED_GRID, ED_STATE, ED_NAME, ED_PWR,
       ED_COUNTY, ED_IOTA, ED_SIG, ED_SIG_INFO, ED_PARK, ED_SOTA, ED_COMMENT,
       ED_TIME, ED_DATE };

static struct {
    lv_obj_t *card;
    lv_obj_t *call, *dupe, *info, *rst_s, *rst_r, *grid, *state, *name;
    lv_obj_t *needed, *path_l;
    lv_obj_t *more;                      /* the MORE card, when open */
    lv_timer_t *tick;
    struct qso_draft d;
    uint32_t date, time;                 /* the time to save with */
    char tsrc;                           /* 'G' 'N' 'H' 'M' */
    int open;
    int editing;
    uint32_t seq;                        /* the state last drawn at: a redraw when it moves */
} k;

/* ---- helpers ---- */

/* a decimal number from digits (no stdlib on the radio); stops at the first
 * non-digit, so a short field is fine */
static uint32_t dec(const char *s)
{
    uint32_t v = 0;

    for (; *s >= '0' && *s <= '9'; s++)
        v = v * 10u + (uint32_t)(*s - '0');
    return v;
}

static void set(lv_obj_t *l, const char *t)
{
    if (l && strcmp(lv_label_get_text(l), t))
        lv_label_set_text(l, t);
}

/* the ADIF mode class 0 CW / 1 PHONE / 2 IMAGE / 3 DATA for the draft */
static int draft_class(void)
{
    const char *m, *s;

    qso_mode_adif(k.d.mode, &m, &s);
    return qso_class_of(m, s[0] ? s : 0);
}

/* is the draft a dupe of a recent contact? reads qso_recent (no card wait) */
static int draft_dupe(void)
{
    struct qso_recent_key rk[QSO_RECENT_N];
    struct sbx_logj_entry e;
    uint8_t line[QSO_LINE_MAX];
    char calls[QSO_RECENT_N][16];
    int n = 0, band, cls;

    if (!k.d.call[0] || !k.date)
        return 0;
    band = qso_band_id(k.d.hz);
    cls = draft_class();
    for (int i = 0; i < QSO_RECENT_N && n < QSO_RECENT_N; i++) {
        if (!qso_recent(i, &e, line, sizeof line))
            break;
        if (e.deleted || !e.call)
            continue;
        lv_snprintf(calls[n], sizeof calls[n], "%s", e.call);
        rk[n].call = calls[n];
        rk[n].band = qso_band_id(e.freq_hz);
        rk[n].cls = qso_class_of(e.mode, e.submode);
        rk[n].day = e.date;
        n++;
    }
    return qso_is_dupe(k.d.call, band, cls, k.date, rk, n);
}

/* ---- drawing ---- */

static void draw(void)
{
    char t[160];
    const char *m, *s;
    int dupe;

    if (!k.open)
        return;
    set(k.call, k.d.call[0] ? k.d.call : "-");
    qso_mode_adif(k.d.mode, &m, &s);

    /* the band/frequency/mode and the time with its source */
    {
        unsigned mhz = (unsigned)(k.d.hz / 1000000);
        unsigned khz = (unsigned)(k.d.hz / 1000 % 1000);
        unsigned hz = (unsigned)(k.d.hz % 1000);
        char ts[32];

        if (k.tsrc == 'M' && !k.time && !k.date)
            lv_snprintf(ts, sizeof ts, "%s", tr(STR_QSO_SET_TIME));
        else
            lv_snprintf(ts, sizeof ts, "%02u:%02u:%02u UTC (%c)",
                     (unsigned)(k.time / 10000 % 100), (unsigned)(k.time / 100 % 100),
                     (unsigned)(k.time % 100), k.tsrc);
        lv_snprintf(t, sizeof t, "%u.%03u.%03u  %s%s%s   %s", mhz, khz, hz, m,
                 s[0] ? " " : "", s, ts);
        set(k.info, t);
    }

    /* reports and grid (STATE, NAME and the rest are on the MORE card) */
    lv_snprintf(t, sizeof t, "S[%s]", k.d.rst_sent[0] ? k.d.rst_sent : "-");
    set(k.rst_s, t);
    lv_snprintf(t, sizeof t, "R[%s]", k.d.rst_rcvd[0] ? k.d.rst_rcvd : "-");
    set(k.rst_r, t);
    lv_snprintf(t, sizeof t, "%s[%s]", tr(STR_QSO_GRID), k.d.grid[0] ? k.d.grid : "-");
    set(k.grid, t);
    set(k.state, "");
    set(k.name, "");

    /* the needed line (cloud/b4-log-needed fills it; empty until then) */
    {
        struct sbx_logj_entry e;
        char nl[96];
        struct settings cfg;

        settings_get(&cfg);
        qso_draft_to_entry(&k.d, k.date, k.time, k.tsrc,
                           cfg.ft8_call[0] ? cfg.ft8_call : 0, &e);
        if (qso_needed_line(&e, nl, sizeof nl) > 0 && nl[0])
            set(k.needed, nl);
        else
            set(k.needed, "");
    }

    /* PATH and power */
    {
        static const uint16_t pn[QSO_PATH_N] = { STR_QSO_PATH_DIRECT, STR_QSO_PATH_RPT,
                                                 STR_QSO_PATH_INET, STR_QSO_PATH_SAT };
        const char *pname = tr_id(pn[k.d.path < QSO_PATH_N ? k.d.path : 0]);

        if (k.d.path == QSO_PATH_SAT && k.d.sat_name[0])
            lv_snprintf(t, sizeof t, "%s: %s %s   %s %s %s", tr(STR_QSO_PATH), pname, k.d.sat_name,
                     tr(STR_QSO_PWR), k.d.pwr[0] ? k.d.pwr : "-", tr(STR_QSO_W));
        else
            lv_snprintf(t, sizeof t, "%s: %s   %s %s %s", tr(STR_QSO_PATH), pname,
                     tr(STR_QSO_PWR), k.d.pwr[0] ? k.d.pwr : "-", tr(STR_QSO_W));
        set(k.path_l, t);
    }

    dupe = draft_dupe();
    if (dupe) {
        lv_snprintf(t, sizeof t, "%s %08lu", tr(STR_QSO_DUPE), (unsigned long)k.date);
        set(k.dupe, t);
    } else {
        set(k.dupe, "");
    }
}

/* ---- the text-field editor (one popup, dispatched by k.editing) ---- */

static void on_more(lv_event_t *e);

static void edit_done(const char *text)
{
    char *dst = 0;
    int cap = 0;

    switch (k.editing) {
    case ED_CALL:     dst = k.d.call;     cap = sizeof k.d.call;     break;
    case ED_RST_S:    dst = k.d.rst_sent; cap = sizeof k.d.rst_sent; break;
    case ED_RST_R:    dst = k.d.rst_rcvd; cap = sizeof k.d.rst_rcvd; break;
    case ED_GRID:     dst = k.d.grid;     cap = sizeof k.d.grid;     break;
    case ED_STATE:    dst = k.d.state;    cap = sizeof k.d.state;    k.d.state_guess = 0; break;
    case ED_NAME:     dst = k.d.name;     cap = sizeof k.d.name;     break;
    case ED_PWR:      dst = k.d.pwr;      cap = sizeof k.d.pwr;      break;
    case ED_COUNTY:   dst = k.d.county;   cap = sizeof k.d.county;   break;
    case ED_IOTA:     dst = k.d.iota;     cap = sizeof k.d.iota;     break;
    case ED_SIG:      dst = k.d.sig;      cap = sizeof k.d.sig;      break;
    case ED_SIG_INFO: dst = k.d.sig_info; cap = sizeof k.d.sig_info; break;
    case ED_PARK:     dst = k.d.their_park; cap = sizeof k.d.their_park; break;
    case ED_SOTA:     dst = k.d.their_sota; cap = sizeof k.d.their_sota; break;
    case ED_COMMENT:  dst = k.d.comment;  cap = sizeof k.d.comment;  break;
    case ED_TIME:
        if (text[0]) {
            k.time = dec(text) % 1000000u;
            k.tsrc = 'M';
            if (!k.date) {
                k.editing = ED_DATE;
                ui_entry_open(tr(STR_QSO_UTC_DATE), UI_ENTRY_DIGITS, "", 8, edit_done);
                ui_entry_web_enter_ok();
                return;
            }
        }
        k.editing = ED_NONE;
        draw();
        return;
    case ED_DATE:
        if (text[0])
            k.date = dec(text);
        k.editing = ED_NONE;
        draw();
        return;
    default:
        k.editing = ED_NONE;
        return;
    }
    if (dst) {
        lv_snprintf(dst, cap, "%s", text);
        if (k.editing == ED_CALL || k.editing == ED_GRID)
            for (char *p = dst; *p; p++)
                if (*p >= 'a' && *p <= 'z')
                    *p -= 'a' - 'A';
    }
    k.editing = ED_NONE;
    if (k.more) {                        /* rebuild the MORE card with the new value */
        ui_popup_close();
        on_more(0);
    }
    draw();
}

static void edit_open(int field, const char *title, enum ui_entry_kind kind, const char *cur, int max)
{
    k.editing = field;
    ui_entry_open(title, kind, cur, max, edit_done);
    ui_entry_web_enter_ok();             /* a log field sends nothing on the air */
}

/* ---- the field taps on the main card ---- */

static void tap_call(lv_event_t *e)  { (void)e; edit_open(ED_CALL, tr(STR_QSO_CALL), UI_ENTRY_CALL, k.d.call, 15); }
static void tap_rst_s(lv_event_t *e) { (void)e; edit_open(ED_RST_S, tr(STR_QSO_RST_S), UI_ENTRY_CALL, k.d.rst_sent, 7); }
static void tap_rst_r(lv_event_t *e) { (void)e; edit_open(ED_RST_R, tr(STR_QSO_RST_R), UI_ENTRY_CALL, k.d.rst_rcvd, 7); }
static void tap_grid(lv_event_t *e)  { (void)e; edit_open(ED_GRID, tr(STR_QSO_GRID), UI_ENTRY_CALL, k.d.grid, 8); }
static void tap_state(lv_event_t *e) { (void)e; edit_open(ED_STATE, tr(STR_QSO_ST), UI_ENTRY_CALL, k.d.state, 7); }
static void tap_name(lv_event_t *e)  { (void)e; edit_open(ED_NAME, tr(STR_QSO_NAME), UI_ENTRY_CALL, k.d.name, 18); }

static void tap_time(lv_event_t *e)
{
    (void)e;
    edit_open(ED_TIME, tr(STR_QSO_UTC_TIME), UI_ENTRY_DIGITS, "", 6);
}

/* ---- the keys ---- */

static void on_path(lv_event_t *e)
{
    (void)e;
    k.d.path = (k.d.path + 1) % QSO_PATH_N;
    if (k.d.path == QSO_PATH_SAT && !k.d.sat_name[0])
        lv_snprintf(k.d.sat_name, sizeof k.d.sat_name, "%s", "?");
    draw();
}

static void on_save(lv_event_t *e)
{
    struct sbx_logj_entry rec;
    struct settings cfg;
    int id;

    (void)e;
    if (!k.d.call[0]) {
        edit_open(ED_CALL, tr(STR_QSO_CALL), UI_ENTRY_CALL, k.d.call, 15);
        return;
    }
    settings_get(&cfg);
    qso_draft_to_entry(&k.d, k.date, k.time, k.tsrc,
                       cfg.ft8_call[0] ? cfg.ft8_call : 0, &rec);
    id = qso_save(&rec);
    if (id > 0)
        say("qso: saved id=%d call=\"%s\"\n", id, k.d.call);
    else
        say("qso: not saved (logbook busy)\n");
    qso_entry_close();
}

/* the MORE card: the less-used fields, each a tappable box */

static void more_closed(void) { k.more = 0; if (k.open) draw(); }

static lv_obj_t *field_box(lv_obj_t *parent, int x, int y, int w, const char *label,
                           const char *value, lv_event_cb_t cb)
{
    lv_obj_t *b = ui_box(parent, x, y, w, 30), *l;
    char t[64];

    ui_tile_style(b, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(b, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, 0);
    lv_snprintf(t, sizeof t, "%s %s", label, value[0] ? value : "-");
    l = ui_text(b, &ui_font_semi_14, UI_FG, t);
    lv_obj_align(l, LV_ALIGN_LEFT_MID, 8, 0);
    return b;
}

static void tap_county(lv_event_t *e)   { (void)e; edit_open(ED_COUNTY, tr(STR_QSO_COUNTY), UI_ENTRY_CALL, k.d.county, 22); }
static void tap_iota(lv_event_t *e)     { (void)e; edit_open(ED_IOTA, "IOTA", UI_ENTRY_CALL, k.d.iota, 8); }
static void tap_sig(lv_event_t *e)      { (void)e; edit_open(ED_SIG, "SIG", UI_ENTRY_CALL, k.d.sig, 10); }
static void tap_sig_info(lv_event_t *e) { (void)e; edit_open(ED_SIG_INFO, "SIG INFO", UI_ENTRY_CALL, k.d.sig_info, 18); }
static void tap_park(lv_event_t *e)     { (void)e; edit_open(ED_PARK, tr(STR_QSO_PARK), UI_ENTRY_CALL, k.d.their_park, 14); }
static void tap_sota(lv_event_t *e)     { (void)e; edit_open(ED_SOTA, "SOTA", UI_ENTRY_CALL, k.d.their_sota, 10); }
static void tap_comment(lv_event_t *e)  { (void)e; edit_open(ED_COMMENT, tr(STR_QSO_COMMENT), UI_ENTRY_CALL, k.d.comment, 46); }

static void on_more(lv_event_t *e)
{
    lv_obj_t *card;
    int y = 40, w, h2;

    (void)e;
    card = ui_popup_push(PX + 20, PY + 6, PW - 40, PH - 12, tr(STR_QSO_MORE), more_closed);
    k.more = card;
    w = PW - 40 - 2 * LX;
    h2 = (w - 8) / 2;
    field_box(card, LX, y, w, tr(STR_QSO_NAME), k.d.name, tap_name); y += 31;
    field_box(card, LX, y, h2, tr(STR_QSO_ST), k.d.state, tap_state);
    field_box(card, LX + h2 + 8, y, h2, tr(STR_QSO_COUNTY), k.d.county, tap_county); y += 31;
    field_box(card, LX, y, h2, "IOTA", k.d.iota, tap_iota);
    field_box(card, LX + h2 + 8, y, h2, "SOTA", k.d.their_sota, tap_sota); y += 31;
    field_box(card, LX, y, h2, "SIG", k.d.sig, tap_sig);
    field_box(card, LX + h2 + 8, y, h2, "SIG INFO", k.d.sig_info, tap_sig_info); y += 31;
    field_box(card, LX, y, w, tr(STR_QSO_PARK), k.d.their_park, tap_park); y += 31;
    /* the last row keeps clear of the return key at the card's bottom right */
    field_box(card, LX, y, w - UI_POPUP_RETURN_W - 6, tr(STR_QSO_COMMENT), k.d.comment, tap_comment);
}

/* ---- tick: the needed line and the dupe follow the radio and the clock ---- */

static void on_tick(lv_timer_t *t)
{
    (void)t;
    if (!k.open)
        return;
    if (k.tsrc != 'M') {                 /* keep the shown time current */
        uint32_t d, tm;
        char src;

        if (qso_time_now(&d, &tm, &src)) {
            k.date = d;
            k.time = tm;
            k.tsrc = src;
        }
    }
    draw();
}

static void closed(void)
{
    if (k.tick)
        lv_timer_delete(k.tick);
    k.tick = 0;
    k.open = 0;
    k.more = 0;
}

/* ---- a field label + a clickable value box on the main card ---- */

static lv_obj_t *row_box(lv_obj_t *card, int x, int y, int w, const char *init, lv_event_cb_t cb)
{
    lv_obj_t *b = ui_box(card, x, y, w, 30), *l;

    ui_tile_style(b, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(b, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, 0);
    l = ui_text(b, &ui_font_semi_14, UI_FG, init);
    lv_obj_align(l, LV_ALIGN_LEFT_MID, 8, 0);
    return l;
}

static void key(lv_obj_t *card, int y, const char *t, lv_event_cb_t cb)
{
    lv_obj_t *b = ui_box(card, KEY_X, y, KEY_W, KEY_H), *l;

    ui_tile_style(b, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(b, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, 0);
    l = ui_text(b, &ui_font_bold_16, UI_FG, t);
    lv_obj_center(l);
}

void qso_draft_init(struct qso_draft *d)
{
    int rpt, inet;

    memset(d, 0, sizeof *d);
    d->mode = radio.mode;
    d->hz = radio.hz;
    qso_draft_defaults(d);
    rpt = duplex_dir_at(radio.mode, radio.hz, 0) != DUP_SIMPLEX;
    inet = nt_is_on();
    d->path = qso_path_from_flags(rpt, inet, 0);   /* SAT: set by the SAT app or by hand */
}

void qso_offer(const struct qso_draft *d)
{
    lv_obj_t *card;
    int y;
    char src;

    if (k.open)
        return;
    memset(&k, 0, sizeof k);
    k.d = *d;
    if (!qso_time_now(&k.date, &k.time, &src))
        src = 'M';
    k.tsrc = src;

    card = ui_popup_push(PX, PY, PW, PH, tr(STR_QSO_TITLE), closed);
    k.card = card;
    y = 32;
    /* CALL: a label and a wide value box */
    {
        lv_obj_t *cl = ui_text(card, &ui_font_semi_14, UI_DIM, tr(STR_QSO_CALL));

        lv_obj_set_pos(cl, LX, y + 6);
        k.call = row_box(card, LX + 48, y, 150, "-", tap_call);
        k.dupe = ui_text(card, &ui_font_bold_16, UI_AMBER, "");
        lv_obj_set_pos(k.dupe, LX + 206, y + 6);
    }
    y += 38;
    /* band/freq/mode + time (tappable: type the time when there is none) */
    k.info = row_box(card, LX, y, FLD_W, "", tap_time);
    y += 36;
    /* reports and grid; STATE, NAME and the rest are on MORE */
    k.rst_s = row_box(card, LX, y, 96, "", tap_rst_s);
    k.rst_r = row_box(card, LX + 104, y, 96, "", tap_rst_r);
    k.grid = row_box(card, LX + 208, y, FLD_W - 208, "", tap_grid);
    k.state = 0;
    k.name = 0;
    y += 36;
    /* the needed line */
    k.needed = ui_text(card, &ui_font_semi_14, UI_GREEN, "");
    lv_obj_set_pos(k.needed, LX, y + 4);
    lv_obj_set_width(k.needed, FLD_W);
    lv_label_set_long_mode(k.needed, LV_LABEL_LONG_DOT);
    y += 30;
    /* PATH and power */
    k.path_l = ui_text(card, &ui_font_semi_14, UI_DIM, "");
    lv_obj_set_pos(k.path_l, LX, y + 4);
    lv_obj_set_width(k.path_l, FLD_W);

    /* the keys down the right */
    key(card, 32, tr(STR_QSO_SAVE), on_save);
    key(card, 32 + KEY_H + 8, tr(STR_QSO_PATH), on_path);
    key(card, 32 + 2 * (KEY_H + 8), tr(STR_QSO_MORE), on_more);

    k.open = 1;
    k.editing = ED_NONE;
    k.tick = lv_timer_create(on_tick, TICK_MS, 0);
    draw();
}

void qso_offer_from_radio(void)
{
    struct qso_draft d;

    qso_draft_init(&d);
    if (RADIO_MODE_DV(radio.mode)) {
        struct call_entry ce;

        if (call_log_count() > 0 && call_log_get(0, &ce) && ce.text[CALL_T_SRC][0])
            lv_snprintf(d.call, sizeof d.call, "%s", ce.text[CALL_T_SRC]);
    }
    qso_offer(&d);
}

/* asked from the remote task, taken by the GUI task: 0 none, 1 open, 2 close */
static struct qso_draft ask_d;
static volatile int ask_what;

int qso_entry_ask(const struct qso_draft *d)
{
    if (ask_what)
        return 0;
    if (d)
        ask_d = *d;
    __asm__ volatile("" ::: "memory");
    ask_what = d ? 1 : 2;
    return 1;
}

void qso_entry_poll(void)
{
    int what = ask_what;

    if (!what)
        return;
    if (what == 1)
        qso_offer(&ask_d);
    else
        qso_entry_close();
    __asm__ volatile("" ::: "memory");
    ask_what = 0;
}

int qso_entry_is_open(void) { return k.open; }

void qso_entry_close(void)
{
    while (k.open && ui_popup_is_open())
        ui_popup_close();
}

void qso_entry_say(void)
{
    const char *m, *s;
    static const char *const pn[QSO_PATH_N] = { "Direct", "Repeater", "Internet", "Satellite" };

    say("qso: open=\"%d\"\n", k.open);
    if (!k.open)
        return;
    qso_mode_adif(k.d.mode, &m, &s);
    say("qso: call=\"%s\"\n", k.d.call);
    say("qso: hz=\"%lu\" mode=\"%s\" submode=\"%s\"\n", (unsigned long)k.d.hz, m, s);
    say("qso: time=\"%08lu %06lu\" src=\"%c\"\n", (unsigned long)k.date, (unsigned long)k.time, k.tsrc);
    say("qso: rst=\"%s/%s\" grid=\"%s\" state=\"%s%s\"\n", k.d.rst_sent, k.d.rst_rcvd, k.d.grid,
        k.d.state, k.d.state[0] && k.d.state_guess ? "?" : "");
    say("qso: path=\"%s\" sat=\"%s\" pwr=\"%s\" dupe=\"%d\"\n",
        pn[k.d.path < QSO_PATH_N ? k.d.path : 0], k.d.sat_name, k.d.pwr, draft_dupe());
    say("qso: more=\"%d\"\n", k.more ? 1 : 0);
}
