/* MENU > FIELD > POTA: see pota_ui.h */
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "battery_est.h"
#include "dig_cfg.h"
#include "dig_ui.h"
#include "entry.h"
#include "gps.h"
#include "heap_room.h"
#include "lang.h"
#include "menu_ui.h"
#include "needed.h"
#include "needed_who.h"
#include "ontime_ui.h"
#include "popup.h"
#include "pota.h"
#include "pota_card.h"
#include "pota_spot.h"
#include "pota_ui.h"
#include "qso_log.h"
#include "rptdir.h"
#include "qso_needed.h"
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
/* the field view's big keys, two rows of three */
enum { B_LOG, B_P2P, B_SPOT, B_NEAR, B_HUNT, B_BACK, B_N };

/* kept while the page is closed, and in the settings file (app/dig_cfg.h,
 * bytes 680..715): read again when the page opens, so a restart keeps the
 * program, the side and our park and summit */
static struct {
    int prog;                           /* POTA_PROG_POTA, _SOTA, _WWFF */
    int hunter;                         /* 0 the activator's side */
    char ref[3][POTA_REF_MAX + 1];      /* our reference, POTA's, SOTA's and WWFF's */
    int big;                            /* the field view: big keys (kept until restart) */
} st = { POTA_PROG_POTA, 0, { "", "", "" }, 0 };

static struct {
    lv_obj_t *root, *key[K_N], *key_lbl[K_N], *side_lbl, *ref_lbl, *ref_box, *ref_text, *clock, *count, *count_what,
             *recent[RECENT], *park, *head, *head_l[5], *row[ROWS], *cell[ROWS][5], *note, *near_box, *big_box;
    struct {                            /* the field view (st.big) */
        lv_obj_t *root, *ref, *count, *where, *clock, *freq, *batt, *note, *key[B_N], *key_l[B_N];
    } b;
    int near_big;                       /* they were asked for from the field view: back to it */
    int near;                           /* the nearest places are on the list */
    int near_state, near_n, near_pct;
    uint32_t big_hz;                    /* as the field view shows them */
    int big_mode;
    char near_name[PARK_NEAR_NAME + 1]; /* the place picked from the list, "" typed */
    void (*exit)(void);
    struct pota_qso recent_q[RECENT];   /* the contacts in recent[], call "" none */
    int built, first, sel;              /* sel: the picked spot (its index in spots), -1 none */
    uint32_t seq_shown, date_loaded;
    int32_t second_shown;
    uint8_t clock_date, clock_pc;       /* the clock's line begins with the date; is the PC's time or the network's, said so */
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
    return st.prog == POTA_PROG_SOTA ? 1 : st.prog == POTA_PROG_WWFF ? 2 : 0;
}

/* Unix seconds as a log's date YYYYMMDD and time HHMMSS */
static void civil(uint32_t unix_s, uint32_t *date, uint32_t *time)
{
    struct timeset_tm tm;

    timeset_civil(unix_s, &tm);
    *date = (uint32_t)(tm.year * 10000 + tm.month * 100 + tm.day);
    *time = (uint32_t)(tm.hh * 10000 + tm.mm * 100 + tm.ss);
}

/* the UTC now by the one rule for what must be on time (rtos/ontime.h): a
 * current GPS time as before; without it the network's or a PC's time given
 * over the USB cable, while it is fresh. Date YYYYMMDD, time HHMMSS; whose it
 * is (ONTIME_GPS, ONTIME_NET, ONTIME_PC), 0 if not known. *@pc_min (may be 0):
 * the age of the last two, minutes */
static int utc_now(uint32_t *date, uint32_t *time, unsigned *pc_min)
{
    struct ontime o;

    if (ontime_get(&o) == ONTIME_NONE || o.unix_ms <= 0)
        return 0;
    civil((uint32_t)(o.unix_ms / 1000), date, time);
    if (pc_min)
        *pc_min = (unsigned)(o.age_s / 60);
    return (int)o.src;
}

static int64_t unix_now(void)
{
    uint32_t d, t;
    char iso[24];

    if (!utc_now(&d, &t, 0))
        return 0;
    lv_snprintf(iso, sizeof iso, "%04d-%02d-%02dT%02d:%02d:%02d", (int)(d / 10000), (int)(d / 100 % 100),
                (int)(d % 100), (int)(t / 10000), (int)(t / 100 % 100), (int)(t % 100));
    return pota_spot_time(iso, 19);
}

static void say(const char *t)
{
    lv_snprintf(u.note_text, sizeof u.note_text, "%s", t);
    if (u.built) {
        lv_label_set_text(u.note, u.note_text);
        lv_label_set_text(u.b.note, u.note_text);
    }
}

/* no UTC: @plain ("No UTC time from the GPS yet: not logged"); when the PC
 * gave a time that is too old by now (rtos/ontime.h), that after it */
static void say_no_utc(const char *plain)
{
    char old[48], t[sizeof u.note_text];

    if (!ontime_old_words(old, sizeof old)) {
        say(plain);
        return;
    }
    lv_snprintf(t, sizeof t, "%s; %s", plain, old);
    say(t);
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
    int r, dupe, whose;

    memset(&q, 0, sizeof q);
    settings_get(&s);
    pota_card_station(s.ft8_call);
    if (!text || !text[0])
        return;
    if (st.hunter && !sp) {
        say(tr(STR_POTA_SPOT_GONE));
        return;
    }
    whose = utc_now(&q.date, &q.time, 0);
    if (!whose) {
        say_no_utc(tr(STR_POTA_NO_UTC_NOT_LOGGED));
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
        if (st.prog != POTA_PROG_SOTA && u.their[0]) {     /* park to park */
            q.their_prog = (uint8_t)st.prog;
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
            else if (q.my_prog == POTA_PROG_WWFF)
                e.my_wwff = q.my_ref;
            else
                e.my_park = q.my_ref;
        }
        if (q.their_ref[0]) {
            if (q.their_prog == POTA_PROG_SOTA)
                e.their_sota = q.their_ref;
            else if (q.their_prog == POTA_PROG_WWFF)
                e.their_wwff = q.their_ref;
            else
                e.their_park = q.their_ref;
        }
        e.station_callsign = s.ft8_call[0] ? s.ft8_call : 0;
        /* utc_now gave a current GPS time, the network's, or the PC's: that
         * one as a held time, "check time" (qso_time.h) */
        e.tsrc = whose == ONTIME_GPS ? 'G' : whose == ONTIME_NET ? 'N' : 'H';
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
    u.near_name[0] = 0;
    if (!text[0]) {
        st.ref[prog_i()][0] = 0;
        say(tr(STR_POTA_REFERENCE_CLEARED));
    } else if (refs_valid(st.prog, text, t)) {
        memcpy(st.ref[prog_i()], t, sizeof t);
        say("");
    } else if (st.prog == POTA_PROG_POTA && strchr(text, '/')) {
        say(tr(STR_POTA_TWO_PARKS_AT_MOST));
    } else {
        say(st.prog == POTA_PROG_SOTA ? tr(STR_POTA_NOT_A_SUMMIT_REF) :
            st.prog == POTA_PROG_WWFF ? tr(STR_POTA_NOT_A_WWFF_REF) : tr(STR_POTA_NOT_A_PARK_REF));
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
    } else if (refs_valid(st.prog, text, t)) {
        memcpy(u.their, t, sizeof t);
        lv_snprintf(d, sizeof d, tr(STR_POTA_P2P_NEXT), u.their);
        say(d);
    } else {
        say(st.prog == POTA_PROG_WWFF ? tr(STR_POTA_NOT_A_WWFF_REF) :
            strchr(text, '/') ? tr(STR_POTA_TWO_PARKS_AT_MOST) : tr(STR_POTA_NOT_A_PARK_REF));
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
    if (!utc_now(&s.date, &s.time, 0)) {
        say_no_utc(tr(STR_POTA_NO_UTC_NOT_QUEUED));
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

/* the nearest places asked for, from the GPS's position */
static void ask_near(void)
{
    if (!gps.fix) {
        say(tr(STR_POTA_NEAR_NO_GPS));
        return;
    }
    u.near_big = st.big;                /* the list is on the normal view; a pick goes back */
    st.big = 0;
    u.near = 1;
    u.first = 0;
    pota_card_near_ask(st.prog, gps.lat_e6, gps.lon_e6);
    u.near_state = POTA_NEAR_LOOKING;
    say("");
}

static void their_open(void)
{
    ui_entry_open(tr(STR_POTA_THEIR_PARK), UI_ENTRY_CALL, u.their, POTA_REF_MAX, their_done);
    ui_entry_web_enter_ok();
}

static void on_near(lv_event_t *e)
{
    (void)e;
    if (u.no_room) {
        say(HEAP_NO_ROOM);
        return;
    }
    if (u.near)                         /* touched again: the list closed */
        u.near = 0, st.big = u.near_big, say("");
    else
        ask_near();
    show_side();
    u.seq_shown = 0;
}

static void on_big(lv_event_t *e)
{
    (void)e;
    st.big = 1;
    u.near = 0;
    show_side();
    u.seq_shown = 0;
}

/* the field view's keys: the normal view's own, bigger */
static void on_big_key(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);

    if (u.no_room && k != B_BACK) {
        say(HEAP_NO_ROOM);
        return;
    }
    switch (k) {
    case B_LOG:
        on_log();
        return;
    case B_P2P:
        if (st.prog != POTA_PROG_SOTA)
            their_open();
        return;
    case B_SPOT:
        on_spot();
        return;
    case B_NEAR:
        ask_near();
        break;
    case B_HUNT:                        /* the spots, on the normal view */
        if (st.prog == POTA_PROG_WWFF)
            return;
        st.big = 0;
        st.hunter = 1;
        u.sel = -1;
        u.first = 0;
        pota_card_spots_ask(st.prog);
        u.spots_state = POTA_SPOTS_READING;
        say("");
        st_save();
        break;
    default:
        st.big = 0;
        break;
    }
    show_side();
    u.seq_shown = 0;
}

static void on_key(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);

    if (u.near && (k == K_PROG || k == K_SIDE))
        u.near = 0;                     /* another list: this one is over */
    if (u.no_room) {
        say(HEAP_NO_ROOM);
        return;
    }
    switch (k) {
    case K_PROG:
        st.prog = st.prog == POTA_PROG_POTA ? POTA_PROG_SOTA : st.prog == POTA_PROG_SOTA ? POTA_PROG_WWFF
                                                                                       : POTA_PROG_POTA;
        if (st.prog == POTA_PROG_WWFF)
            st.hunter = 0;              /* it has no spot list here: DX CLUSTER marks its spots */
        u.their[0] = 0;
        u.near_name[0] = 0;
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
            their_open();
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

    if (u.near) {                       /* a place: our reference now */
        struct park_near_row p;

        if (!pota_card_near_row(i, &p))
            return;
        memcpy(st.ref[prog_i()], p.ref, sizeof p.ref);
        memcpy(u.near_name, p.name, sizeof p.name);
        u.near = 0;
        st.hunter = 0;
        st_save();
        if (st.prog == POTA_PROG_POTA)
            pota_card_park_ask(st.ref[0]);
        st.big = u.near_big;
        say("");
        show_side();
        u.seq_shown = 0;
        return;
    }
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

    if (u.near || !pota_card_spot(u.first + (int)r, &s))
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
static const int near_x[5] = { 4, 98, 98, 284, 346 }, near_w[5] = { 92, 180, 1, 60, 34 };
static const uint16_t col_head[5] = { STR_POTA_CALL, STR_POTA_REF, STR_POTA_MHZ, STR_POTA_MODE, STR_POTA_AGE };

static void show_side(void)
{
    int h = st.hunter, list = h || u.near, big = st.big && !h && !u.near;

    lv_label_set_text(u.key_lbl[K_PROG], st.prog == POTA_PROG_SOTA ? tr(STR_POTA_SOTA) :
                                         st.prog == POTA_PROG_WWFF ? "WWFF" : tr(STR_POTA_POTA));
    lv_label_set_text(u.key_lbl[K_SIDE], h ? tr(STR_POTA_HUNTER) : tr(STR_POTA_ACTIVATE));
    lv_label_set_text(u.key_lbl[K_SPOT], h ? tr(STR_POTA_READ) : tr(STR_POTA_SPOT));
    lv_label_set_text(u.key_lbl[K_MORE], h ? tr(STR_POTA_MORE) : tr(STR_POTA_P2P));
    hide(u.key[K_SIDE], st.prog == POTA_PROG_WWFF);
    hide(u.key[K_MORE], u.near || (!h && st.prog == POTA_PROG_SOTA));
    lv_label_set_text(u.side_lbl, u.near ? tr(STR_POTA_NEAR_PICK) :
                                  h ? (st.prog == POTA_PROG_SOTA ? tr(STR_POTA_HUNTER_SOTA_SPOTS)
                                                                 : tr(STR_POTA_HUNTER_POTA_SPOTS))
                                    : tr(STR_POTA_ACTIVATOR));
    hide(u.ref_lbl, list);
    hide(u.ref_box, list);
    hide(u.count, list);
    hide(u.count_what, list);
    hide(u.near_box, list);
    hide(u.big_box, list);
    for (int i = 0; i < RECENT; i++)
        hide(u.recent[i], list);
    hide(u.park, list);
    hide(u.head, !list);
    for (int i = 0; i < ROWS; i++)
        hide(u.row[i], !list);
    for (int c = 0; c < 5; c++) {       /* the spots' columns, or the places' */
        const int *x = u.near ? near_x : col_x, *w = u.near ? near_w : col_w;

        lv_label_set_text(u.head_l[c], !u.near || !c ? tr_id(col_head[u.near ? 1 : c]) : "");
        for (int i = 0; i < ROWS; i++) {
            lv_obj_set_x(u.cell[i][c], x[c]);
            lv_obj_set_width(u.cell[i][c], w[c]);
        }
    }
    lv_label_set_text(u.ref_lbl, st.prog == POTA_PROG_SOTA ? tr(STR_POTA_MY_SUMMIT) : tr(STR_POTA_MY_PARK));
    hide(u.b.root, !big);
    u.big_hz = 0;                       /* drawn afresh */
}

static lv_obj_t *big_text(int x, int y, int w, const lv_font_t *f, uint32_t colour, int right)
{
    lv_obj_t *l = text(u.b.root, x, y, w, f, colour);

    if (right)
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_RIGHT, 0);
    return l;
}

/* the field view, over the whole page: what matters, and keys for a
 * gloved finger */
static void build_big(int top)
{
    static const uint16_t names[B_N] = { STR_POTA_LOG, STR_POTA_P2P, STR_POTA_SPOT, STR_POTA_NEAREST,
                                         STR_POTA_HUNTER, STR_NONE };
    int w = LV_HOR_RES, h = LV_VER_RES - 23 - top, kh = 56, y0 = h - 2 * (kh + 5);

    u.b.root = ui_box(u.root, 0, top, w, h);
    lv_obj_set_style_bg_color(u.b.root, ui_c(UI_BG0), 0);
    lv_obj_set_style_bg_opa(u.b.root, LV_OPA_COVER, 0);
    lv_obj_add_flag(u.b.root, LV_OBJ_FLAG_CLICKABLE);   /* nothing under it is touched */
    u.b.ref = big_text(8, 2, 300, &ui_font_bold_28, UI_FG, 0);
    u.b.count = big_text(w - 158, 2, 150, &ui_font_bold_28, UI_AMBER, 1);
    u.b.where = big_text(8, 36, 330, &ui_font_semi_14, UI_DIM, 0);
    u.b.clock = big_text(w - 138, 36, 130, &ui_font_semi_14, UI_DIM, 1);
    u.b.freq = big_text(8, 54, 330, &ui_font_bold_28, UI_CYAN, 0);
    u.b.batt = big_text(w - 138, 64, 130, &ui_font_semi_14, UI_DIM, 1);
    u.b.note = big_text(8, y0 - 17, w - 16, &ui_font_semi_12, UI_AMBER, 0);
    for (int k = 0; k < B_N; k++) {
        lv_obj_t *b = ui_box(u.b.root, 5 + k % 3 * 158, y0 + k / 3 * (kh + 5), 153, kh);

        ui_tile_style(b, UI_TILE_NORMAL);
        lv_obj_set_style_bg_color(b, ui_c(UI_PRESSED), LV_STATE_PRESSED);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(b, on_big_key, LV_EVENT_CLICKED, (void *)(intptr_t)k);
        u.b.key[k] = b;
        if (k == B_BACK) {
            ui_return_icon(b);
        } else {
            u.b.key_l[k] = ui_text(b, &ui_font_bold_18, UI_FG, tr_id(names[k]));
            lv_obj_center(u.b.key_l[k]);
        }
    }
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
    u.near_box = box(282, y - 40, LEFT_W - 282, 32, on_near, 0);
    lv_obj_center(ui_text(u.near_box, &ui_font_semi_14, UI_FG, tr(STR_POTA_NEAREST)));
    u.big_box = box(LEFT_W - 72, y, 72, 32, on_big, 0);
    lv_obj_center(ui_text(u.big_box, &ui_font_semi_14, UI_FG, tr(STR_POTA_BIG)));
    u.count = text(root, 6, y, 120, &ui_font_bold_28, UI_AMBER);
    u.count_what = text(root, 126, y, LEFT_W - 72 - 126 - 4, &ui_font_semi_12, UI_FG);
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
        u.head_l[c] = text(u.head, col_x[c], 0, col_w[c], &ui_font_semi_12, UI_DIM);
    y += 16;
    for (int i = 0; i < ROWS; i++) {
        u.row[i] = box(4, y + i * (ROW_H + 2), LEFT_W - 4, ROW_H, on_row, (void *)(intptr_t)i);
        stn_touch(u.row[i], STN_HOLD, pick_spot, i);
        lv_obj_set_style_radius(u.row[i], 3, 0);
        for (int c = 0; c < 5; c++)
            u.cell[i][c] = text(u.row[i], col_x[c], 1, col_w[c], &ui_font_semi_12, UI_FG);
    }
    u.note = text(root, 6, LV_VER_RES - 46, DIG_UI_KEYS_X - 12, &ui_font_semi_12, UI_AMBER);
    build_big(top);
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

/* WWFF's and SOTA's line there: the name of the place picked, P2P's */
static void draw_place(void)
{
    char t[96];

    lv_snprintf(t, sizeof t, u.their[0] ? tr(STR_POTA_PARK_LINE_P2P) : "%s", u.their);
    if (!u.their[0])
        lv_snprintf(t, sizeof t, "%s", u.near_name);
    lv_label_set_text(u.park, t);
}

static void draw_activator(uint32_t date)
{
    char t[80], parks[POTA_CARD_PARKS][POTA_REF_MAX + 1], last_call[POTA_CALL_MAX + 1] = "";
    const char *ref = st.ref[prog_i()], *first = ref;
    int need = st.prog == POTA_PROG_SOTA ? SOTA_NEED : st.prog == POTA_PROG_WWFF ? WWFF_NEED : POTA_NEED, n = 0, shown = 0, n_parks = 1;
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
    if (st.prog != POTA_PROG_POTA)
        draw_place();
    lv_snprintf(t, sizeof t, "%d / %d", n, need);
    lv_label_set_text(u.count, t);
    lv_obj_set_style_text_color(u.count, ui_c(n >= need ? UI_GREEN : UI_AMBER), 0);
    if (!date) {
        if (!ontime_old_words(t, sizeof t))     /* the PC's time too old by now: that */
            lv_snprintf(t, sizeof t, "%s", tr(STR_POTA_NO_UTC_DAY_COUNT));
    } else if (!ref[0])
        lv_snprintf(t, sizeof t, "%s", st.prog == POTA_PROG_SOTA ? tr(STR_POTA_TYPE_SUMMIT_TO_START)
                                                       : tr(STR_POTA_TYPE_PARK_TO_START));
    else if (n >= need)
        lv_snprintf(t, sizeof t, "%s", st.prog == POTA_PROG_SOTA ? tr(STR_POTA_COUNT_SUMMIT_DONE)
                                                       : tr(STR_POTA_COUNT_PARK_DONE));
    else if (st.prog == POTA_PROG_WWFF)
        lv_snprintf(t, sizeof t, tr(STR_POTA_COUNT_WWFF_MORE), need - n);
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

/* the field view: the reference, the count, the frequency, the clock and
 * the time left on the battery */
static void draw_big(void)
{
    const char *ref = st.ref[prog_i()], *m = mode_name(radio.mode);
    struct battery_est e;
    char t[64];

    u.big_hz = radio.hz;
    u.big_mode = radio.mode;
    lv_label_set_text(u.b.ref, ref[0] ? ref : tr_id(st.prog == POTA_PROG_SOTA ? STR_POTA_TYPE_SUMMIT_TO_START
                                                                          : STR_POTA_TYPE_PARK_TO_START));
    lv_obj_set_style_text_font(u.b.ref, ref[0] ? &ui_font_bold_28 : &ui_font_bold_18, 0);
    lv_label_set_text(u.b.count, lv_label_get_text(u.count));
    lv_obj_set_style_text_color(u.b.count, lv_obj_get_style_text_color(u.count, 0), 0);
    lv_label_set_text(u.b.where, lv_label_get_text(u.park));
    /* the time without its date; the PC's with its words, in the smaller letters to fit */
    lv_label_set_text(u.b.clock, lv_label_get_text(u.clock) +
                                 (u.clock_date && strlen(lv_label_get_text(u.clock)) == 20 ? 11 : 0));
    lv_obj_set_style_text_font(u.b.clock, u.clock_pc ? &ui_font_semi_12 : &ui_font_semi_14, 0);
    lv_obj_set_style_text_color(u.b.clock, ui_c(u.clock_pc ? UI_AMBER : UI_DIM), 0);
    lv_snprintf(t, sizeof t, "%u.%03u.%02u  %s", (unsigned)(radio.hz / 1000000), (unsigned)(radio.hz / 1000 % 1000),
                (unsigned)(radio.hz / 10 % 100), m);
    lv_label_set_text(u.b.freq, t);
    battery_est_read(&e, (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS);
    t[0] = 0;
    if (e.kind == BATTERY_EST_MINUTES && e.minutes >= 60)
        lv_snprintf(t, sizeof t, tr(STR_BATT_LEFT_HM), e.minutes / 60, e.minutes % 60);
    else if (e.kind == BATTERY_EST_MINUTES)
        lv_snprintf(t, sizeof t, tr(STR_BATT_LEFT_M), e.minutes);
    lv_label_set_text(u.b.batt, t);
    lv_label_set_text(u.b.note, u.note_text);
    lv_obj_set_style_text_color(u.b.key_l[B_P2P], ui_c(st.prog == POTA_PROG_SOTA ? UI_FAINT : UI_FG), 0);
    lv_obj_set_style_text_color(u.b.key_l[B_HUNT], ui_c(st.prog == POTA_PROG_WWFF ? UI_FAINT : UI_FG), 0);
}

/* the nearest places on the list's rows, or how far the reading is */
static void draw_near(void)
{
    static const char *const points[8] = { "N", "NE", "E", "SE", "S", "SW", "W", "NW" };
    const char *file = pota_card_near_file(st.prog);
    char t[96], path[32];

    for (int r = 0; r < ROWS; r++) {
        struct park_near_row p;

        if (!pota_card_near_row(r, &p)) {
            hide(u.row[r], 1);
            continue;
        }
        hide(u.row[r], 0);
        ui_tile_style(u.row[r], UI_TILE_NORMAL);
        lv_obj_set_style_radius(u.row[r], 3, 0);
        lv_label_set_text(u.cell[r][0], p.ref);
        lv_label_set_text(u.cell[r][1], p.name);
        lv_label_set_text(u.cell[r][2], "");
        rptdir_dist_text(t, sizeof t, p.m);
        lv_label_set_text(u.cell[r][3], t);
        lv_label_set_text(u.cell[r][4], points[p.point & 7]);
    }
    t[0] = 0;
    sdp_path(SDP_POTA, SDP_AT_WRITE, path, sizeof path);
    if (u.near_state == POTA_NEAR_LOOKING)
        lv_snprintf(t, sizeof t, tr(STR_POTA_NEAR_READING), file, u.near_pct);
    else if (u.near_state == POTA_NEAR_NOFILE)
        lv_snprintf(t, sizeof t, tr(STR_POTA_NO_SPOT_FILE), path, file);
    else if (u.near_state == POTA_NEAR_NOCARD)
        lv_snprintf(t, sizeof t, "%s", tr(STR_POTA_NO_SD_CARD));
    else if (u.near_state == POTA_NEAR_NOMEM)
        lv_snprintf(t, sizeof t, "%s", HEAP_NO_ROOM);
    else if (u.near_state == POTA_NEAR_BAD || !u.near_n)
        lv_snprintf(t, sizeof t, tr(STR_POTA_NEAR_BAD), file);
    say(t);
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
    unsigned pc_min = 0;
    int whose;
    char t[80];

    if (!u.built)
        return;
    stn_offer_poll();
    whose = utc_now(&date, &time, &pc_min);
    if (!whose)
        date = time = 0;
    second = date ? (int32_t)time : ontime_old_words(t, sizeof t) ? -3 : -2;   /* no time: drawn anew when why changes */
    if (date && date != u.date_loaded) {        /* a new UTC day, or the first: its contacts */
        u.date_loaded = date;
        pota_card_load(date);
    }
    if (seq == u.seq_shown && second == u.second_shown &&
        (!st.big || st.hunter || u.near || (radio.hz == u.big_hz && radio.mode == u.big_mode)))
        return;
    if (u.near)
        u.near_state = pota_card_near(&u.near_n, &u.near_pct);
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
    u.clock_pc = date && (whose == ONTIME_PC || whose == ONTIME_NET);
    u.clock_date = date && !u.clock_pc;
    if (u.clock_pc) {                   /* not the GPS's time: said, with its age, where the date is */
        char pc[32];

        if (whose == ONTIME_NET)
            ntp_words(pc, sizeof pc, 1, pc_min);
        else
            lv_snprintf(pc, sizeof pc, tr(STR_MENU_CLOCK_PC_SHORT), pc_min);
        lv_snprintf(t, sizeof t, "%02d:%02d UTC, %s", (int)(time / 10000), (int)(time / 100 % 100), pc);
    } else if (date)
        lv_snprintf(t, sizeof t, "%04d-%02d-%02d %02d:%02d UTC", (int)(date / 10000), (int)(date / 100 % 100),
                    (int)(date % 100), (int)(time / 10000), (int)(time / 100 % 100));
    else
        lv_snprintf(t, sizeof t, "%s", tr(STR_POTA_NO_UTC_GPS));
    lv_label_set_text(u.clock, t);
    lv_obj_set_style_text_color(u.clock, ui_c(u.clock_pc ? UI_AMBER : UI_DIM), 0);
    if (u.near) {
        draw_near();
    } else if (st.hunter) {
        draw_hunter(unix_now());
    } else {
        draw_activator(date);
        if (st.big)
            draw_big();
    }
}
