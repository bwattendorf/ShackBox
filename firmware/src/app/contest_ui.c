/* MENU > DIGITAL > CONTEST: see contest_ui.h */
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "contest.h"
#include "contest_card.h"
#include "contest_lib.h"
#include "contest_ui.h"
#include "dig_ui.h"
#include "entry.h"
#include "gps.h"
#include "heap_room.h"
#include "lang.h"
#include "menu_ui.h"
#include "page_mem.h"
#include "popup.h"
#include "pota.h"                       /* pota_band */
#include "qso_log.h"
#include "qso_time.h"
#include "radio.h"
#include "shackbox_logj.h"
#include "settings.h"
#include "shackbox_contest.h"
#include "stn_offer.h"
#include "stn_touch.h"
#include "theme.h"
#include "timeset.h"

#define RECENT   5                      /* contacts shown */
#define COLS     6                      /* UTC, call, band, mode, exchange, points */
#define ROW_H    17
#define LEFT_W   (DIG_UI_KEYS_X - 8)
#define KEY_H    26                     /* six keys fit above the return icon */
#define KEY_STEP 30
#define KEY_TOP  2                      /* the first key below the top boxes */
#define AGAIN_MS 4000                   /* DEL, NEW: the second press within this */

/* BONUS edits the Field Day bonus claims (shown only in Field Day). The CW
 * keyer messages stay on MENU > DIGITAL > KEYER: sending one from here keys
 * the radio, which the transmit-path audit lets the KEYER page alone do
 * (tools/test_tx_paths.py), so the page's own SEND key is a bench-reviewed
 * laptop change; contest_keyctx (contest.h) already fills the keyer's
 * macros from the log for it. */
enum { K_LOG, K_MODE, K_DEL, K_EXPORT, K_NEW, K_BONUS, K_N };
enum { B_CONTEST, B_MY, B_PWR, B_N };

/* kept while the page is closed (until the radio restarts) */
static struct {
    int mode_pick;                      /* 0 the radio's mode, else contest_mode_pick's */
} st;

static struct {
    lv_obj_t *root, *key[K_N], *box[B_N], *box_lbl[B_N], *radio_lbl, *clock, *count, *count_what, *score,
             *points, *rate, *head[COLS], *recent[RECENT][COLS], *note;
    void (*exit)(void);
    int built, ready, no_room;
    uint32_t seq_shown;
    int32_t second_shown;
    int state_seen, new_seen;
    char note_text[96];
    char pend_call[CONTEST_CALL_MAX + 1];       /* the call waiting for its exchange */
    char pend_exch[CONTEST_TYPED_MAX + 1];
    char bonus_edit[96];                        /* the bonus editor's buffer (the keyboard edits it) */
    TickType_t del_at, new_at;          /* the first press, 0 none */
    struct contest_export x;            /* the export: where it is */
    int xrun, xparts, xwhich;           /* running; parts handed over; the last one's file */
    char xname[2][16];                  /* Cabrillo's, ADIF's */
    char my_call[CONTEST_CALL_MAX + 1];
} u;

/* ------------------------------------------------------------ helpers */

static struct contest_book *bk(void)
{
    return u.ready ? contest_card_book() : 0;
}

static const struct contest_preset *preset(void)
{
    struct contest_book *b = bk();

    return contest_preset(b ? b->set.preset : CONTEST_FD);
}

/* the UTC now, through the logbook's one time rule (qso_time.c): date
 * YYYYMMDD, time HHMMSS, 0 if not known. The contest page still logs only
 * with a current GPS time (source 'G'), as it did before. */
static int utc_now(uint32_t *date, uint32_t *time)
{
    char src;

    return qso_time_now(date, time, &src) && src == 'G';
}

/* the mode a contact made now is logged in, "" none */
static const char *cur_mode(void)
{
    return st.mode_pick ? contest_mode_pick(st.mode_pick) : contest_radio_mode(radio.mode);
}

static void say(const char *t)
{
    lv_snprintf(u.note_text, sizeof u.note_text, "%s", t);
    if (u.built)
        lv_label_set_text(u.note, u.note_text);
}

static void my_call(void)
{
    struct settings s;

    settings_get(&s);
    contest_norm(s.ft8_call, u.my_call, sizeof u.my_call);
}

/* the setup line written: 0, or -1 (the card's queue full) */
static int write_setup(struct contest_book *b)
{
    char line[CONTEST_LINE_MAX];
    uint32_t d = 0, t = 0;
    int n;

    my_call();
    memcpy(b->set.my_call, u.my_call, sizeof b->set.my_call);
    n = contest_line_setup(line, sizeof line, &b->set);
    if (!utc_now(&d, &t))
        d = t = 0;
    return n > 0 ? contest_card_line(line, n, d, t) : -1;
}

/* ------------------------------------------------------------ typing */

/* what the title says as @call and @exch are typed */
static void live(const char *call, const char *exch, char *note, int size, uint32_t *colour)
{
    const struct contest_preset *p = preset();
    const char *mode = cur_mode();
    char rcvd[CONTEST_RCVD_MAX + 1];
    int chk, r;

    stn_offer_call(call);               /* who it is, offered: never put into the exchange */
    if (!call[0])
        return;
    if (!contest_call_ok(call)) {
        if (strlen(call) >= 3) {
            lv_snprintf(note, size, "%s", tr(STR_CONTEST_LIVE_CALL));
            *colour = UI_AMBER;
        }
        return;
    }
    contest_rcvd_fill(p, mode, exch, rcvd, sizeof rcvd);
    chk = exch[0] ? contest_exch_check(p, rcvd, 0) : CONTEST_EX_EMPTY;
    r = mode[0] ? sbx_contest_check_in(contest_lib_work(), call, radio.hz, mode, chk == CONTEST_EX_OK ? rcvd : 0) : 0;
    if (r > 0 && (r & 1)) {
        lv_snprintf(note, size, tr(STR_CONTEST_LIVE_DUPE), pota_band(radio.hz), mode);
        *colour = UI_RED;
    } else if (chk == CONTEST_EX_BAD || chk == CONTEST_EX_LONG) {
        lv_snprintf(note, size, "%s", tr(STR_CONTEST_LIVE_EXCH));
        *colour = UI_AMBER;
    } else if (r > 0 && (r & 4)) {
        lv_snprintf(note, size, "%s", tr(STR_CONTEST_LIVE_MULT));
        *colour = UI_GREEN;
    } else {
        lv_snprintf(note, size, "%s", chk == CONTEST_EX_OK ? tr(STR_CONTEST_LIVE_OK) : tr(STR_CONTEST_LIVE_NEW));
        *colour = UI_GREEN;
    }
}

static void watch_line(const char *text, char *note, int size, uint32_t *colour)
{
    char call[CONTEST_CALL_MAX + 1], exch[CONTEST_TYPED_MAX + 1];

    if (contest_split(text, call, sizeof call, exch, sizeof exch))
        live(call, exch, note, size, colour);
}

static void watch_exch(const char *text, char *note, int size, uint32_t *colour)
{
    char exch[CONTEST_TYPED_MAX + 1];

    contest_norm(text, exch, sizeof exch);
    live(u.pend_call, exch, note, size, colour);
}

static void exch_done(const char *text);

/* the second keyboard: the exchange of u.pend_call */
static void ask_exch(void)
{
    char title[40];

    lv_snprintf(title, sizeof title, "%s", tr_id(preset()->rcvd_hint));
    ui_entry_open(title, UI_ENTRY_CALL, u.pend_exch, CONTEST_RCVD_MAX, exch_done);
    ui_entry_web_enter_ok();        /* its ENT sends nothing (entry.h) */
    ui_entry_watch(watch_exch);
}

/* @call with received exchange @rcvd (checked) logged now */
static void log_now(const char *call, const char *rcvd)
{
    struct contest_book *b = bk();
    const struct contest_preset *p = preset();
    const char *mode = cur_mode();
    struct contest_qso q;
    char line[CONTEST_LINE_MAX], t[96];
    int n, r;

    if (!b)
        return;
    memset(&q, 0, sizeof q);
    if (!utc_now(&q.date, &q.time)) {
        say(tr(STR_CONTEST_NO_UTC));
        return;
    }
    if (!mode[0]) {
        say(tr(STR_CONTEST_NO_MODE));
        return;
    }
    if (b->n >= CONTEST_N) {
        say(tr(STR_CONTEST_LOG_FULL));
        return;
    }
    if (p->my_kind != CONTEST_MY_NONE && !b->set.my_exch[0]) {
        say(tr(STR_CONTEST_SET_MY_FIRST));
        return;
    }
    lv_snprintf(q.call, sizeof q.call, "%s", call);
    lv_snprintf(q.mode, sizeof q.mode, "%s", mode);
    lv_snprintf(q.rcvd, sizeof q.rcvd, "%s", rcvd);
    q.hz = radio.hz;
    contest_sent(b, mode, contest_next_serial(b), q.sent, sizeof q.sent);
    n = contest_line_qso(line, sizeof line, &q);
    if (n <= 0 || contest_qso_ok(&q)) {
        say(tr(STR_CONTEST_NOT_A_CALL));
        return;
    }
    if (contest_card_line(line, n, q.date, q.time)) {
        say(tr(STR_CONTEST_CARD_BEHIND));
        return;
    }
    {   /* hand the same contact to the one whole-radio logbook (the contest
         * exchange goes in the report fields; the entry has no CONTEST_ID) */
        struct sbx_logj_entry e;
        int id;

        memset(&e, 0, sizeof e);
        e.call = q.call;
        e.date = q.date;
        e.time = q.time;
        e.freq_hz = q.hz;
        e.mode = q.mode;
        e.rst_sent = q.sent;
        e.rst_rcvd = q.rcvd;
        e.station_callsign = u.my_call[0] ? u.my_call : 0;
        e.tsrc = 'G';                   /* utc_now gave a current GPS time */
        id = qso_save(&e);
        if (id > 0)
            q.log_id = (uint32_t)id;
    }
    contest_book_add(b, &q);
    r = contest_lib_add(b, b->n - 1);
    if (r >= 0 && (r & 1))
        lv_snprintf(t, sizeof t, tr(STR_CONTEST_LOGGED_DUPE), q.call);
    else if (r >= 0 && (r & 2))
        lv_snprintf(t, sizeof t, tr(STR_CONTEST_LOGGED_BAD), q.call);
    else
        lv_snprintf(t, sizeof t, tr(STR_CONTEST_LOGGED), q.call, (unsigned)(r > 0 ? r >> 8 : 0));
    say(t);
    u.seq_shown = 0;
}

/* @rcvd typed for u.pend_call: logged, or asked again */
static void try_log(const char *exch)
{
    const struct contest_preset *p = preset();
    char rcvd[CONTEST_RCVD_MAX + 1], t[96];

    contest_rcvd_fill(p, cur_mode(), exch, rcvd, sizeof rcvd);
    if (contest_exch_check(p, rcvd, 0) == CONTEST_EX_OK) {
        log_now(u.pend_call, rcvd);
        return;
    }
    lv_snprintf(u.pend_exch, sizeof u.pend_exch, "%s", exch);
    if (exch[0]) {
        lv_snprintf(t, sizeof t, tr(STR_CONTEST_BAD_EXCH), tr_id(p->rcvd_hint));
        say(t);
    }
    ask_exch();
}

static void exch_done(const char *text)
{
    char exch[CONTEST_TYPED_MAX + 1];

    if (!text || !text[0] || !bk())
        return;                         /* ENT on nothing: not logged */
    contest_norm(text, exch, sizeof exch);
    try_log(exch);
}

static void line_done(const char *text)
{
    char exch[CONTEST_TYPED_MAX + 1];

    if (!text || !bk())
        return;
    if (!contest_split(text, u.pend_call, sizeof u.pend_call, exch, sizeof exch))
        return;                         /* nothing typed */
    if (!contest_call_ok(u.pend_call)) {
        say(tr(STR_CONTEST_NOT_A_CALL));
        return;
    }
    try_log(exch);
}

static void my_done(const char *text)
{
    struct contest_book *b = bk();
    const struct contest_preset *p = preset();
    struct contest_setup was;
    char t[96];

    if (!b || !text || !text[0])
        return;
    was = b->set;
    if (!contest_my_ok(p, text, b->set.my_exch, sizeof b->set.my_exch)) {
        b->set = was;
        lv_snprintf(t, sizeof t, tr(STR_CONTEST_MY_BAD), tr_id(p->rcvd_hint));
        say(t);
        return;
    }
    if (write_setup(b)) {
        b->set = was;
        say(tr(STR_CONTEST_CARD_BEHIND));
        return;
    }
    contest_lib_load(b);
    say("");
    u.seq_shown = 0;
}

/* ------------------------------------------------------------ keys */

static int again(TickType_t *at)
{
    TickType_t now = xTaskGetTickCount();

    if (*at && now - *at < pdMS_TO_TICKS(AGAIN_MS)) {
        *at = 0;
        return 1;
    }
    *at = now ? now : 1;
    return 0;
}

static void on_del(void)
{
    struct contest_book *b = bk();
    struct contest_qso *q;
    char line[CONTEST_LINE_MAX], t[96];
    int n;

    if (!b || !b->n) {
        say(tr(STR_CONTEST_NOTHING));
        return;
    }
    q = &b->q[b->n - 1];
    if (!again(&u.del_at)) {
        lv_snprintf(t, sizeof t, tr(STR_CONTEST_DEL_AGAIN), q->call);
        say(t);
        return;
    }
    n = contest_line_del(line, sizeof line, q);
    if (n <= 0 || contest_card_line(line, n, q->date, q->time)) {
        say(tr(STR_CONTEST_CARD_BEHIND));
        return;
    }
    if (q->log_id)
        qso_del(q->log_id, 0);          /* mark the logbook's copy deleted too */
    lv_snprintf(t, sizeof t, tr(STR_CONTEST_DELETED), q->call);
    sbx_contest_remove_in(contest_lib_work(), (uint32_t)(b->n - 1));
    contest_book_remove(b, b->n - 1);
    say(t);
}

static void on_new(void)
{
    struct contest_card_status s;
    struct contest_book *b;

    contest_card_status(&s);
    if (s.state != CC_READY && s.state != CC_TOOBIG)
        return;
    if (!again(&u.new_at)) {
        say(tr(STR_CONTEST_NEW_AGAIN));
        return;
    }
    if (contest_card_new()) {
        say(tr(STR_CONTEST_CARD_BEHIND));
        return;
    }
    if ((b = bk())) {                   /* the same contest and setup, no contacts */
        b->n = 0;
        contest_lib_load(b);
    }
    u.new_seen = 1;
    u.xrun = 0;
    say(tr(STR_CONTEST_NEW_WAIT));
}

static void on_export(void)
{
    struct contest_book *b = bk();

    if (!b || !b->n) {
        say(tr(STR_CONTEST_NOTHING));
        return;
    }
    if (u.xrun)
        return;
    my_call();
    if (contest_export_name(u.xname[0], sizeof u.xname[0], b, "LOG") ||
        contest_export_name(u.xname[1], sizeof u.xname[1], b, "ADI"))
        return;
    contest_export_start(&u.x);
    u.xrun = 1;
    u.xparts = 0;
    say(u.my_call[0] ? tr(STR_CONTEST_EXPORTING) : tr(STR_CONTEST_EXPORT_NO_CALL));
}

/* the bonus claims that changed from @old written to the journal (only the
 * changed ones, so the card's small queue is not flooded): 0, -1 the card
 * is behind */
static int write_bonus(struct contest_book *b, const uint16_t *old)
{
    char line[CONTEST_LINE_MAX];
    uint32_t d = 0, t = 0;

    if (!utc_now(&d, &t))
        d = t = 0;
    for (int k = 0; k < CONTEST_BONUS_N; k++) {
        uint32_t now = 0, was = old ? old[k] : 0;   /* old == 0: write every claim (a new log) */
        int n;

        contest_bonus_get(b, k, &now);
        if (now == was)
            continue;
        n = contest_line_bonus(line, sizeof line, k, now);
        if (n <= 0 || contest_card_line(line, n, d, t))
            return -1;
    }
    return 0;
}

static void bonus_done(const char *text)
{
    struct contest_book *b = bk();
    uint16_t old[CONTEST_BONUS_N];
    char t[96];
    int bad = 0, set;

    if (!b || !text)
        return;
    memcpy(old, b->bonus, sizeof old);
    set = contest_bonus_parse(b, text, &bad);
    if (write_bonus(b, old)) {
        memcpy(b->bonus, old, sizeof old);      /* not kept on the card: back to what was */
        say(tr(STR_CONTEST_CARD_BEHIND));
        return;
    }
    contest_lib_load(b);
    if (bad)
        lv_snprintf(t, sizeof t, tr(STR_CONTEST_BONUS_BAD), (unsigned)set, bad);
    else
        lv_snprintf(t, sizeof t, tr(STR_CONTEST_BONUS_SET), (unsigned)set,
                    (unsigned)sbx_fd_bonus_total_in(contest_lib_work()));
    say(t);
    u.seq_shown = 0;
}

static void on_bonus(void)
{
    struct contest_book *b = bk();

    if (!b) {
        say(u.no_room ? HEAP_NO_ROOM : tr(STR_CONTEST_READING));
        return;
    }
    if (b->set.preset != CONTEST_FD) {
        say(tr(STR_CONTEST_BONUS_FD));
        return;
    }
    contest_bonus_text(b, u.bonus_edit, sizeof u.bonus_edit);
    ui_entry_open(tr(STR_CONTEST_BONUS_TITLE), UI_ENTRY_CALL, u.bonus_edit, (int)sizeof u.bonus_edit - 1, bonus_done);
    ui_entry_web_enter_ok();            /* its ENT sends nothing (entry.h) */
}

static void on_key(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);

    if (u.no_room) {
        say(HEAP_NO_ROOM);
        return;
    }
    if (k != K_DEL)
        u.del_at = 0;
    if (k != K_NEW)
        u.new_at = 0;
    switch (k) {
    case K_LOG:
        if (!bk()) {
            say(tr(STR_CONTEST_READING));
            return;
        }
        u.pend_exch[0] = 0;
        ui_entry_open(tr(STR_CONTEST_CALL_TITLE), UI_ENTRY_CALL, "", CONTEST_TYPED_MAX, line_done);
        ui_entry_web_enter_ok();        /* its ENT sends nothing (entry.h) */
        ui_entry_watch(watch_line);
        break;
    case K_MODE:
        st.mode_pick = (st.mode_pick + 1) % CONTEST_MODES;
        break;
    case K_DEL:
        on_del();
        break;
    case K_EXPORT:
        on_export();
        break;
    case K_NEW:
        on_new();
        break;
    case K_BONUS:
        on_bonus();
        break;
    }
    u.seq_shown = 0;
}

static void on_box(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    struct contest_book *b = bk();
    struct contest_setup was;
    const struct contest_preset *p;
    char title[40];

    if (!b) {
        say(u.no_room ? HEAP_NO_ROOM : tr(STR_CONTEST_READING));
        return;
    }
    u.del_at = u.new_at = 0;
    was = b->set;
    if (k == B_PWR) {
        if (b->set.preset != CONTEST_FD)
            return;
        b->set.power = (b->set.power + 1) % CONTEST_PWRS;
    } else if (b->n) {
        say(tr(STR_CONTEST_MY_LOCKED));
        return;
    } else if (k == B_CONTEST) {
        struct settings s;

        b->set.preset = (b->set.preset + 1) % CONTEST_PRESETS;
        b->set.my_exch[0] = 0;
        p = contest_preset(b->set.preset);
        settings_get(&s);               /* the grid square: the one FT8 sends */
        if (p->my_kind == SBX_K_GRID && contest_my_ok(p, s.ft8_grid, title, sizeof title))
            lv_snprintf(b->set.my_exch, sizeof b->set.my_exch, "%s", title);
    } else {
        p = contest_preset(b->set.preset);
        if (p->my_kind == CONTEST_MY_NONE) {
            say(tr(STR_CONTEST_MY_NONE));
            return;
        }
        lv_snprintf(title, sizeof title, tr(STR_CONTEST_MY_TITLE), tr_id(p->rcvd_hint));
        ui_entry_open(title, UI_ENTRY_CALL, b->set.my_exch, CONTEST_SENT_MAX, my_done);
        ui_entry_web_enter_ok();        /* its ENT sends nothing (entry.h) */
        return;
    }
    if (write_setup(b)) {
        b->set = was;
        say(tr(STR_CONTEST_CARD_BEHIND));
        return;
    }
    contest_lib_load(b);
    say("");
    u.seq_shown = 0;
}

/* a contact in the list touched: its station */
static int pick_recent(intptr_t r, struct stn_open *o)
{
    struct contest_book *b = bk();

    if (!b || r >= b->n)
        return 0;
    lv_snprintf(o->q.call, sizeof o->q.call, "%s", b->q[b->n - 1 - (int)r].call);
    return 1;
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
    lv_obj_set_style_bg_color(k, ui_c(0x34445C), LV_STATE_PRESSED);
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


/* the engine's log from the heap with the book (contest_lib.h): 0, or -1
 * no room or refused (the book given back too: the page has neither) */
static int engine_open(void)
{
    uint32_t n = contest_lib_size();
    void *m;

    if (contest_lib_work())
        return 0;
    m = page_mem_take(n, "contest engine");
    if (!m || contest_lib_attach(m, n)) {
        vPortFree(m);
        contest_card_close();
        return -1;
    }
    return 0;
}

void contest_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    static const uint16_t names[K_N] = { STR_CONTEST_LOG, STR_CONTEST_MODE, STR_CONTEST_DEL, STR_CONTEST_EXPORT,
                                         STR_CONTEST_NEW, STR_CONTEST_BONUS };
    const int bx[B_N] = { 6, 150, 268 }, bw[B_N] = { 138, 112, LEFT_W - 268 };
    int y;

    memset(&u, 0, sizeof u);
    u.root = root;
    u.exit = exit;
    u.second_shown = -1;
    u.state_seen = -1;
    for (int k = 0; k < K_N; k++) {
        lv_obj_t *l;

        u.key[k] = box(DIG_UI_KEYS_X, top + KEY_TOP + k * KEY_STEP, DIG_UI_KEY_W, KEY_H, on_key, (void *)(intptr_t)k);
        l = ui_text(u.key[k], &ui_font_semi_14, UI_FG, tr_id(names[k]));
        lv_obj_center(l);
    }
    ui_return_icon(box(LV_HOR_RES - 6 - UI_POPUP_RETURN_W + 30, LV_VER_RES - 23 - UI_POPUP_RETURN_H - 6,
                       UI_POPUP_RETURN_W - 30, UI_POPUP_RETURN_H, on_return, 0));
    y = top + 4;
    for (int k = 0; k < B_N; k++) {
        u.box[k] = box(bx[k], y, bw[k], 28, on_box, (void *)(intptr_t)k);
        u.box_lbl[k] = ui_text(u.box[k], &ui_font_semi_14, UI_FG, "");
        lv_obj_align(u.box_lbl[k], LV_ALIGN_LEFT_MID, 6, 0);
    }
    y += 34;
    u.radio_lbl = text(root, 6, y, 230, &ui_font_semi_14, UI_GREEN);
    u.clock = text(root, 236, y + 2, LEFT_W - 236, &ui_font_semi_12, UI_DIM);
    lv_obj_set_style_text_align(u.clock, LV_TEXT_ALIGN_RIGHT, 0);
    y += 20;
    u.count = text(root, 6, y, 70, &ui_font_bold_28, UI_AMBER);
    lv_obj_set_style_text_align(u.count, LV_TEXT_ALIGN_RIGHT, 0);
    u.count_what = text(root, 80, y + 12, 44, &ui_font_semi_12, UI_DIM);
    u.score = text(root, 126, y, 150, &ui_font_bold_18, UI_FG);
    u.points = text(root, 126, y + 22, 150, &ui_font_semi_12, UI_DIM);
    u.rate = text(root, 280, y + 2, LEFT_W - 280, &ui_font_semi_12, UI_FG);
    lv_label_set_long_mode(u.rate, LV_LABEL_LONG_WRAP);
    y += 42;
    {
        /* a column each (the font is not monospaced); the heading's words
         * one to a column */
        static const int16_t cx[COLS] = { 6, 52, 154, 196, 248, 362 }, cw[COLS] = { 44, 100, 40, 50, 112, 34 };
        const char *h = tr(STR_CONTEST_HEAD);
        char word[16];

        for (int c = 0; c < COLS; c++) {
            int n = 0;

            while (*h == ' ')
                h++;
            while (*h && *h != ' ' && n < (int)sizeof word - 1)
                word[n++] = *h++;
            word[n] = 0;
            u.head[c] = text(root, cx[c], y, cw[c], &ui_font_semi_12, UI_DIM);
            lv_label_set_text(u.head[c], word);
            for (int i = 0; i < RECENT; i++) {
                u.recent[i][c] = text(root, cx[c], y + 16 + i * ROW_H, cw[c], &ui_font_semi_14, UI_FG);
                stn_touch(u.recent[i][c], STN_TAP, pick_recent, i);
            }
            if (c == COLS - 1) {
                lv_obj_set_style_text_align(u.head[c], LV_TEXT_ALIGN_RIGHT, 0);
                for (int i = 0; i < RECENT; i++)
                    lv_obj_set_style_text_align(u.recent[i][c], LV_TEXT_ALIGN_RIGHT, 0);
            }
        }
    }
    y += 16;
    u.note = text(root, 6, LV_VER_RES - 46, DIG_UI_KEYS_X - 12, &ui_font_semi_12, UI_AMBER);
    lv_label_set_long_mode(u.note, LV_LABEL_LONG_WRAP);
    u.built = 1;
    if (contest_card_open() || engine_open()) {      /* no room: a note, the keys do nothing */
        u.no_room = 1;
        lv_snprintf(u.note_text, sizeof u.note_text, "%s", HEAP_NO_ROOM);
    } else {
        lv_snprintf(u.note_text, sizeof u.note_text, "%s", tr(STR_CONTEST_READING));
    }
    lv_label_set_text(u.note, u.note_text);
    contest_ui_update();
}

void contest_ui_closed(void)
{
    u.built = 0;
    u.ready = 0;
    u.root = 0;
    u.xrun = 0;                         /* an export not finished: left as far as it got */
    contest_card_close();               /* the book back to the heap */
    vPortFree(contest_lib_detach());    /* and the engine's log */
}

/* ------------------------------------------------------------ the export */

/* the next part of the export into the card's place for it */
static void export_step(void)
{
    struct contest_card_status s;
    struct contest_book *b = bk();
    char *out, t[96], dir[32];
    int n, which = 0, first = 0;

    if (!u.xrun || !b)
        return;
    if (!(out = contest_card_export_space()))
        return;                         /* the last part still being written */
    contest_card_status(&s);            /* (after: its answer is in) */
    if (u.xparts && s.export_error) {
        lv_snprintf(t, sizeof t, tr(STR_CONTEST_EXPORT_FAILED), u.xname[u.xwhich]);
        say(t);
        u.xrun = 0;
        return;
    }
    if (u.x.stage == CONTEST_X_DONE) {  /* the last part written */
        contest_card_dir(dir, sizeof dir);
        lv_snprintf(t, sizeof t, tr(STR_CONTEST_EXPORTED), dir, u.xname[0], u.xname[1]);
        say(t);
        u.xrun = 0;
        return;
    }
    n = contest_export_next(&u.x, b, u.my_call, out, CONTEST_CHUNK, &which, &first);
    u.xwhich = which;
    if (n < 0 || (n > 0 && contest_card_export_put(u.xname[which], n, first))) {
        lv_snprintf(t, sizeof t, tr(STR_CONTEST_EXPORT_FAILED), u.xname[which]);
        say(t);
        u.xrun = 0;
        return;
    }
    u.xparts++;
}

/* ------------------------------------------------------------ drawing */

static const uint16_t pwr_name[CONTEST_PWRS] = { STR_CONTEST_PWR_QRP_NATURAL, STR_CONTEST_PWR_QRP,
                                                 STR_CONTEST_PWR_LOW, STR_CONTEST_PWR_HIGH };

static void draw(const struct contest_book *b, uint32_t date, uint32_t time)
{
    const struct contest_preset *p = contest_preset(b->set.preset);
    const char *mode = cur_mode();
    uint32_t per10, per60, pts = sbx_contest_points_in(contest_lib_work());
    char t[96];
    int shown = 0;

    lv_label_set_text(u.box_lbl[B_CONTEST], tr_id(p->name));
    if (p->my_kind == CONTEST_MY_NONE)
        lv_snprintf(t, sizeof t, "%s", tr(STR_CONTEST_MY_AUTO));
    else if (b->set.my_exch[0])
        lv_snprintf(t, sizeof t, tr(STR_CONTEST_MY), b->set.my_exch);
    else
        lv_snprintf(t, sizeof t, "%s", tr(STR_CONTEST_MY_UNSET));
    lv_label_set_text(u.box_lbl[B_MY], t);
    if (b->set.preset == CONTEST_FD) {
        lv_obj_clear_flag(u.box[B_PWR], LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(u.box_lbl[B_PWR], tr_id(pwr_name[b->set.power]));
        lv_obj_clear_flag(u.key[K_BONUS], LV_OBJ_FLAG_HIDDEN);      /* bonus points: Field Day only */
    } else {
        lv_obj_add_flag(u.box[B_PWR], LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(u.key[K_BONUS], LV_OBJ_FLAG_HIDDEN);
    }
    /* the radio: where a contact made now is logged */
    lv_snprintf(t, sizeof t, "%s  %s  %u.%03u.%02u%s", pota_band(radio.hz)[0] ? pota_band(radio.hz) : "--",
                mode[0] ? mode : "--", (unsigned)(radio.hz / 1000000), (unsigned)(radio.hz / 1000 % 1000),
                (unsigned)(radio.hz / 10 % 100), st.mode_pick ? tr(STR_CONTEST_MODE_SET) : "");
    lv_label_set_text(u.radio_lbl, t);
    lv_snprintf(t, sizeof t, "%d", b->n);
    lv_label_set_text(u.count, t);
    lv_label_set_text(u.count_what, tr(STR_CONTEST_QSOS));
    lv_snprintf(t, sizeof t, tr(STR_CONTEST_SCORE), (unsigned)contest_lib_score(b));
    lv_label_set_text(u.score, t);
    if (b->set.preset == CONTEST_FD)
        lv_snprintf(t, sizeof t, tr(STR_CONTEST_POINTS_FD), (unsigned)pts, (unsigned)sbx_fd_power_mult_in(contest_lib_work()));
    else if (p->rules.mult_field >= 0)
        lv_snprintf(t, sizeof t, tr(STR_CONTEST_POINTS_MULT), (unsigned)pts, (unsigned)sbx_contest_mults_in(contest_lib_work()));
    else
        lv_snprintf(t, sizeof t, tr(STR_CONTEST_POINTS), (unsigned)pts);
    lv_label_set_text(u.points, t);
    per10 = per60 = 0;
    if (date)
        contest_rates(b, contest_seconds(date, time), &per10, &per60);
    lv_snprintf(t, sizeof t, tr(STR_CONTEST_RATE), (unsigned)per10, (unsigned)per60);
    lv_label_set_text(u.rate, t);
    for (int i = b->n - 1; i >= 0 && shown < RECENT; i--, shown++) {
        const struct contest_qso *q = &b->q[i];
        int o = sbx_contest_outcome_in(contest_lib_work(), (uint32_t)i);
        char pts_t[8];

        if (o >= 0 && (o & 1))
            lv_snprintf(pts_t, sizeof pts_t, "%s", tr(STR_CONTEST_ROW_DUPE));
        else if (o >= 0 && (o & 2))
            lv_snprintf(pts_t, sizeof pts_t, "%s", tr(STR_CONTEST_ROW_BAD));
        else
            lv_snprintf(pts_t, sizeof pts_t, "%d", o > 0 ? o >> 8 : 0);
        lv_snprintf(t, sizeof t, "%02u:%02u", (unsigned)(q->time / 10000), (unsigned)(q->time / 100 % 100));
        lv_label_set_text(u.recent[shown][0], t);
        lv_label_set_text(u.recent[shown][1], q->call);
        lv_label_set_text(u.recent[shown][2], pota_band(q->hz));
        lv_label_set_text(u.recent[shown][3], q->mode);
        lv_label_set_text(u.recent[shown][4], q->rcvd);
        lv_label_set_text(u.recent[shown][5], pts_t);
    }
    for (; shown < RECENT; shown++)
        for (int c = 0; c < COLS; c++)
            lv_label_set_text(u.recent[shown][c], "");
}

/* what the card's state says, once each time it changes */
static void card_news(const struct contest_card_status *s)
{
    char t[96], name[16];

    if (s->state != u.state_seen) {
        u.state_seen = s->state;
        if (s->state == CC_READY && !u.ready) {
            struct contest_book *b = contest_card_book();

            u.ready = 1;
            contest_lib_load(b);
            if (s->no_card)
                lv_snprintf(t, sizeof t, "%s", tr(STR_CONTEST_NO_CARD));
            else if (s->load.lines || s->load.bad || s->load.cut)
                lv_snprintf(t, sizeof t, tr(STR_CONTEST_READ_N), b->n, s->load.bad + s->load.cut);
            else
                t[0] = 0;                   /* a new log: nothing to say */
            say(t);
        } else if (s->state == CC_NOMEM) {
            u.no_room = 1;
            say(HEAP_NO_ROOM);
        } else if (s->state == CC_TOOBIG) {
            say(s->bad_read ? tr(STR_CONTEST_NOT_READ) : tr(STR_CONTEST_TOO_BIG));
        }
    }
    if (u.new_seen && s->new_state == 2) {
        struct contest_book *b = bk();

        u.new_seen = 0;
        if (!b) {                       /* was too big: now an empty log */
            u.ready = 1;
            b = contest_card_book();
            if (b)
                contest_lib_load(b);
        }
        if (b) {
            write_setup(b);             /* the new log's first line */
            write_bonus(b, 0);          /* and its bonus claims (the setup carries over) */
        }
        if (s->new_k > 0 && !contest_old_name(name, sizeof name, s->new_k))
            lv_snprintf(t, sizeof t, tr(STR_CONTEST_NEW_DONE), name);
        else
            lv_snprintf(t, sizeof t, "%s", tr(STR_CONTEST_NEW_EMPTY));
        say(t);
    } else if (u.new_seen && s->new_state < 0) {
        u.new_seen = 0;
        say(tr(STR_CONTEST_NEW_FAILED));
    }
}

void contest_ui_update(void)
{
    struct contest_card_status s;
    struct contest_book *b;
    uint32_t date = 0, time = 0;
    int32_t second;
    char t[64];

    if (!u.built)
        return;
    stn_offer_poll();
    contest_card_status(&s);
    card_news(&s);
    export_step();
    if (!utc_now(&date, &time))
        date = time = 0;
    second = date ? (int32_t)time : -2;
    if (s.seq == u.seq_shown && second == u.second_shown)
        return;
    u.seq_shown = s.seq;
    u.second_shown = second;
    if (date)
        lv_snprintf(t, sizeof t, "%04u-%02u-%02u %02u:%02u:%02u UTC", (unsigned)(date / 10000),
                    (unsigned)(date / 100 % 100), (unsigned)(date % 100), (unsigned)(time / 10000),
                    (unsigned)(time / 100 % 100), (unsigned)(time % 100));
    else
        lv_snprintf(t, sizeof t, "%s", tr(STR_CONTEST_NO_GPS));
    lv_label_set_text(u.clock, t);
    if ((b = bk()))
        draw(b, date, time);
    if (s.pend > 0 && s.error) {        /* the card failing: say so until it writes */
        lv_snprintf(t, sizeof t, tr(STR_CONTEST_WAITING), s.pend);
        lv_label_set_text(u.note, t);
    } else {
        lv_label_set_text(u.note, u.note_text);
    }
}
