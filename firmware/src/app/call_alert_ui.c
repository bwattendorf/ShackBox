/* Call alert on the screen: see call_alert_ui.h */
#define LOG_TAG "alert"
#include "FreeRTOS.h"
#include "task.h"
#include "call_alert.h"
#include "call_alert_ui.h"
#include "dials.h"
#include "../modes/dv_call.h"
#include "keys.h"
#include "lang.h"
#include "lib.h"
#include "log.h"
#include "menu_ui.h"
#include "morse_play.h"
#include "popup.h"
#include "radio.h"
#include "remote.h"
#include "settings.h"
#include "softkeys.h"
#include "stn_card.h"
#include "stn_guard.h"
#include "stn_touch.h"
#include "theme.h"
#include "tx_guard.h"
#include "utc_clock.h"
#include "voc_cmd.h"

#define NOTE_MS   15000                 /* the note stays this long */
#define WAIT_MS   1500                  /* a call whose caller is not known yet: this long, then without */
#define PAGE_MS   5000                  /* dv_call_paged()'s again from one caller: still the same */
#define CLEAR_MS  3000                  /* CLEAR: a second touch within this */

static struct ca_state st;
static int tell, beep;                  /* st.e[0] still to be shown, to be heard */

static struct {
    lv_obj_t *box, *who, *what;
    struct ca_entry e;                  /* who it is about: the list may move on under it */
    TickType_t at;
    uint32_t seq;                       /* the look-up's answer comes later: drawn again */
} note;
static lv_obj_t *mark;

static struct {
    lv_obj_t *root, *keys, *none;
    struct { lv_obj_t *box, *when, *mode, *who, *name, *times; } row[CA_N];
    TickType_t clear_at, drawn;
    uint32_t seq;
    int open, close;                    /* asked for */
} pg;

static uint32_t now_ms(void)
{
    return (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;
}

static int sending(void)
{
    return radio_tx.on || radio_want_tx > 0;
}

static uint8_t set_now(void)
{
    uint8_t v;

    SETTINGS_FIELD(call_alert, &v);
    return v;
}

const char *call_alert_set_name(int saved)
{
    switch (ca_set_of(saved)) {
    case CA_SET_ON:    return tr(STR_MENU_ON);
    case CA_SET_QUIET: return tr(STR_CALLTO_NO_BEEP);
    default:           return tr(STR_MENU_OFF);
    }
}

/* ------------------------------------------------------------ the calls */

static const char *mode_name(int mode)
{
    switch (mode) {
    case CALL_DSTAR:  return "D-STAR";
    case CALL_DMR:    return "DMR";
    case CALL_YSF:    return "YSF";
    case CALL_P25:    return "P25";
    case CALL_M17:    return "M17";
    case CALL_NXDN48: return "NXDN-N";
    case CALL_NXDN96: return "NXDN";
    default:          return "?";
    }
}

static void own_ids(struct ca_own *o)
{
    char dv[sizeof ((struct settings *)0)->my_call], my[sizeof ((struct settings *)0)->ft8_call];
    uint16_t nxdn;

    memset(o, 0, sizeof *o);
    SETTINGS_FIELD(my_call, &dv);
    SETTINGS_FIELD(ft8_call, &my);
    _Static_assert(sizeof dv < sizeof o->call[0] && sizeof my <= sizeof o->call[1], "a call and its end");
    memcpy(o->call[0], dv, sizeof dv);
    memcpy(o->call[1], my, sizeof my);
    o->call[1][sizeof o->call[1] - 1] = 0;
    SETTINGS_FIELD(dmr_id, &o->dmr);
    SETTINGS_FIELD(p25_id, &o->p25);
    SETTINGS_FIELD(nxdn_id, &nxdn);
    o->nxdn = nxdn;
}

static void heard(const struct ca_call *c, uint32_t hz)
{
    uint8_t set = set_now();
    struct ca_own me;
    uint32_t seq = st.seq;
    int r;

    if (ca_set_of(set) == CA_SET_OFF)
        return;
    own_ids(&me);
    r = ca_heard(&st, c, &me, ca_set_of(set) == CA_SET_QUIET, now_ms());
    if (st.seq != seq) {                /* the newest entry: this call's */
        st.e[0].hz = hz;
        st.e[0].at_s = now_ms() / 1000;
        st.e[0].minute = (int16_t)utc_clock_local_minutes();
    }
    if (!r)
        return;
    tell = 1;
    beep |= r & CA_BEEP;
    LOGI("%s: a call to us%s%s", mode_name(c->mode), c->net ? " (network)" : "",
         c->flags & CALL_CRYPT ? " (encrypted)" : "");
}

void call_alert_rx(const struct call *c, uint32_t hz)
{
    struct ca_call k;

    if (!c->have_ids && !c->text[CALL_T_DST][0])
        return;
    /* the destination may come before the caller: wait a little for him */
    if (c->active && !(c->have_ids ? c->src != 0 : c->text[CALL_T_SRC][0]) && now_ms() - c->start_ms < WAIT_MS)
        return;
    memset(&k, 0, sizeof k);
    k.mode = (uint8_t)c->mode;
    k.flags = (uint8_t)c->flags;
    k.have_ids = (uint8_t)c->have_ids;
    k.net = (uint8_t)c->net;
    k.src = c->src;
    k.dst = c->dst;
    k.from = c->text[CALL_T_SRC];
    k.to = c->text[CALL_T_DST];
    k.id = c->start_ms;
    heard(&k, hz);
}

/* what the call display is not told of (dv_call.h) */
static void pages(uint32_t hz)
{
    static uint32_t src, at, id;
    struct dv_page p;
    struct ca_call k;

    while (dv_call_paged(&p)) {
        if (p.src != src || now_ms() - at >= PAGE_MS)
            id = now_ms();
        src = p.src;
        at = now_ms();
        memset(&k, 0, sizeof k);
        k.mode = p.mode;
        k.flags = p.flags;
        k.have_ids = 1;
        k.src = p.src;
        k.dst = p.dst;
        k.from = k.to = "";
        k.id = id;
        heard(&k, hz);
    }
}

/* ------------------------------------------------------------ who it is */

static void question(const struct ca_entry *e, struct stn_q *q)
{
    lv_memzero(q, sizeof *q);
    if (e->src) {
        q->id = e->src;
        q->id_kind = e->mode == CALL_P25 ? STN_ID_P25 : e->mode == CALL_DMR ? STN_ID_DMR : STN_ID_NXDN;
    } else {
        lv_snprintf(q->call, sizeof q->call, "%s", e->from);
    }
}

/* the caller's sign, else his ID, into @who; his name into @name: from the
 * one station look-up (the ID's file, the code plug: a little later) */
static void names_of(const struct ca_entry *e, char *who, int size, char *name, int nsize)
{
    static struct stn_info i;           /* the GUI task's: off its stack */
    struct stn_q q;

    name[0] = 0;
    question(e, &q);
    if (!q.id && !q.call[0]) {
        lv_snprintf(who, size, "%s", tr(STR_CALLTO_SOMEBODY));
        return;
    }
    (void)stn_ask(&q, STN_ASK_LIST, &i);
    if (e->src && i.call[0])
        lv_snprintf(who, size, "%s", i.call);
    else if (e->src)
        lv_snprintf(who, size, "ID %lu", (unsigned long)e->src);
    else
        lv_snprintf(who, size, "%s", e->from);
    lv_snprintf(name, nsize, "%s", i.name);
}

/* "14:05", or how long ago while there is no clock */
static void when_of(const struct ca_entry *e, char *t, int size)
{
    uint32_t a = (now_ms() / 1000 - e->at_s) / 60;

    if (e->minute >= 0)
        lv_snprintf(t, size, "%02d:%02d", e->minute / 60, e->minute % 60);
    else if (!a)
        lv_snprintf(t, size, "%s", tr(STR_CALL_NOW));
    else if (a < 60)
        lv_snprintf(t, size, "%lum", (unsigned long)a);
    else
        lv_snprintf(t, size, "%luh%02lu", (unsigned long)(a / 60), (unsigned long)(a % 60));
}

/* entry @i of the list; -1 the note's */
static int pick(intptr_t i, struct stn_open *o)
{
    const struct ca_entry *e = i < 0 ? &note.e : &st.e[i];

    if (i >= st.n)
        return 0;
    question(e, &o->q);
    if (!o->q.id && !o->q.call[0])
        return 0;
    o->h.have = 1;
    o->h.ago_s = now_ms() / 1000 - e->at_s;
    o->h.hz = e->hz;
    lv_snprintf(o->h.mode, sizeof o->h.mode, "%s", mode_name(e->mode));
    lv_snprintf(o->h.text, sizeof o->h.text, "%s", tr(STR_CALLTO_YOU));
    return 1;
}

static void set(lv_obj_t *l, const char *t)
{
    if (lv_strcmp(lv_label_get_text(l), t))
        lv_label_set_text(l, t);
}

static lv_obj_t *cut(lv_obj_t *parent, const lv_font_t *f, uint32_t colour, int x, int y, int w)
{
    lv_obj_t *l = ui_text(parent, f, colour, "");

    lv_obj_set_pos(l, x, y);
    lv_obj_set_size(l, w, lv_font_get_line_height(f));
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    return l;
}

/* ------------------------------------------------------------ the note */

static int note_gone;                   /* touched: deleted by the next update, not under its own handler */

static void on_note(lv_event_t *e)
{
    (void)e;
    if (stn_pick_open(pick, -1)) {
        for (int i = 0; i < st.n; i++)
            if (st.e[i].id == note.e.id && st.e[i].src == note.e.src && st.e[i].mode == note.e.mode)
                ca_seen(&st, i);
    } else {
        pg.open = 1;                    /* nobody to look up: the list */
    }
    note_gone = 1;
}

static void note_draw(void)
{
    char who[24], name[48], when[12], t[96];

    names_of(&note.e, who, sizeof who, name, sizeof name);
    lv_snprintf(t, sizeof t, tr(STR_CALLTO_IS_CALLING), who);
    set(note.who, t);
    when_of(&note.e, when, sizeof when);
    lv_snprintf(t, sizeof t, "%s  %s%s%s%s", mode_name(note.e.mode), when,
                note.e.flags & CALL_CRYPT ? "  ENC" : "", name[0] ? "  " : "", name);
    set(note.what, t);
}

static void note_open(void)
{
    if (!note.box) {
        note.box = ui_box(lv_layer_top(), 40, 27, LV_HOR_RES - 80, 46);
        ui_panel_style(note.box, 8, UI_PANEL, UI_PANEL_HI, UI_AMBER);
        lv_obj_add_flag(note.box, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(note.box, on_note, LV_EVENT_CLICKED, 0);
        note.who = cut(note.box, &ui_font_bold_16, UI_FG, 12, 4, LV_HOR_RES - 104);
        note.what = cut(note.box, &ui_font_semi_14, UI_AMBER, 12, 24, LV_HOR_RES - 104);
    }
    note_gone = 0;
    note.e = st.e[0];
    note.at = xTaskGetTickCount();
    lv_obj_move_foreground(note.box);
    note_draw();
}

static void note_close(void)
{
    if (note.box)
        lv_obj_delete(note.box);
    note.box = 0;
    note_gone = 0;
}

/* the speaker only. In a digital voice mode the voice's own line, the note
 * over the voice; else as the start-up greeting (morse_play.h) */
static void sound(void)
{
    struct morse_tone t;

    if (RADIO_MODE_DV(radio.mode)) {
        voc_alert_beep();
        return;
    }
    lv_memzero(&t, sizeof t);
    t.wpm = 20;
    t.weight = 50;
    t.pitch = 1000;
    t.volume = 4;
    t.rise_ms = 5;
    (void)morse_play_greet("I", &t);
}

/* ------------------------------------------------------------ the mark */

static void on_mark(lv_event_t *e)
{
    (void)e;
    call_alert_open();
}

static void mark_show(int on)
{
    if (!on) {
        if (mark)
            lv_obj_delete(mark);
        mark = 0;
        return;
    }
    if (mark)
        return;
    mark = ui_box(lv_layer_top(), 166, 3, 33, 16);     /* between VOX and the GPS (ui/status_bar.c) */
    lv_obj_set_style_bg_opa(mark, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(mark, ui_c(UI_AMBER), 0);
    lv_obj_set_style_radius(mark, 3, 0);
    lv_obj_add_flag(mark, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(mark, 8);
    lv_obj_add_event_cb(mark, on_mark, LV_EVENT_CLICKED, 0);
    lv_obj_center(ui_text(mark, &ui_font_semi_12, UI_BG0, tr(STR_CALLTO_MARK)));
}

/* ------------------------------------------------------------ the list */

static void on_row(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);

    if (stn_pick_open(pick, i))
        ca_seen(&st, i);
}

static int next_set(struct settings *s, void *arg)
{
    (void)arg;
    s->call_alert = ca_set_next(s->call_alert);
    return 1;
}

static void on_key(int i)
{
    if (i == 0) {
        settings_update(next_set, 0);
    } else if (i == 3 && st.n) {
        if (pg.clear_at && xTaskGetTickCount() - pg.clear_at < pdMS_TO_TICKS(CLEAR_MS)) {
            ca_clear(&st);
            pg.clear_at = 0;
        } else {
            pg.clear_at = xTaskGetTickCount() | 1;
        }
    } else if (i == 5) {
        pg.close = 1;
    }
}

static void list_close(void)
{
    if (pg.root)
        lv_obj_delete(pg.root);
    pg.root = 0;
    pg.close = 0;
}

static void list_build(void)
{
    lv_obj_t *body, *bar, *l;

    list_close();
    pg.root = ui_box(lv_layer_top(), 0, 0, LV_HOR_RES, LV_VER_RES);
    body = ui_box(pg.root, 0, 23, LV_HOR_RES, LV_VER_RES - 23);
    lv_obj_set_style_bg_opa(body, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(body, ui_c(UI_BG0), 0);
    lv_obj_add_flag(body, LV_OBJ_FLAG_CLICKABLE);       /* touches stop here */
    bar = ui_box(pg.root, 0, 23, LV_HOR_RES, 22);
    ui_panel_style(bar, 0, UI_PANEL, UI_PANEL_HI, UI_EDGE);
    lv_obj_center(ui_text(bar, &ui_font_bold_16, UI_FG, tr(STR_CALLTO_TITLE)));
    for (int r = 0; r < CA_N; r++) {
        lv_obj_t *b = pg.row[r].box = ui_box(pg.root, 0, 50 + r * 30, LV_HOR_RES, 28);

        lv_obj_set_style_bg_color(b, ui_c(UI_PRESSED), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_STATE_PRESSED);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(b, on_row, LV_EVENT_CLICKED, (void *)(intptr_t)r);
        pg.row[r].when = cut(b, &ui_font_semi_14, UI_DIM, 10, 6, 52);
        pg.row[r].mode = cut(b, &ui_font_semi_14, UI_CYAN, 66, 6, 60);
        pg.row[r].who = cut(b, &ui_font_bold_16, UI_FG, 130, 4, 124);
        pg.row[r].name = cut(b, &ui_font_semi_14, UI_FG, 260, 6, 160);
        pg.row[r].times = cut(b, &ui_font_semi_14, UI_DIM, 428, 6, 46);
    }
    pg.none = l = ui_text(pg.root, &ui_font_semi_14, UI_DIM, "");
    lv_obj_set_width(l, LV_HOR_RES - 40);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_pos(l, 20, 60);
    pg.keys = ui_softkeys_create(pg.root, 6, on_key);
    for (int i = 1; i < 5; i++)
        if (i != 3) {
            ui_softkeys_set(pg.keys, i, "", 0, false);
            ui_softkeys_enable(pg.keys, i, false);
        }
    ui_softkeys_return(pg.keys, 5);
    pg.clear_at = 0;
    pg.seq = st.seq - 1;
}

/* 1 if any mode knows who we are */
static int any_own(void)
{
    struct ca_own o;

    own_ids(&o);
    return o.call[0][0] || o.call[1][0] || o.dmr || o.p25 || o.nxdn;
}

static void list_draw(void)
{
    char a[48], b[48];
    int armed = pg.clear_at && xTaskGetTickCount() - pg.clear_at < pdMS_TO_TICKS(CLEAR_MS);

    ui_softkeys_set(pg.keys, 0, tr(STR_CALLTO_ALERT_KEY), call_alert_set_name(set_now()), false);
    ui_softkeys_set(pg.keys, 3, armed ? tr(STR_CALL_CLEAR_2) : tr(STR_CALL_CLEAR), 0, armed);
    if (pg.seq == st.seq && xTaskGetTickCount() - pg.drawn < pdMS_TO_TICKS(500))
        return;
    pg.seq = st.seq;
    pg.drawn = xTaskGetTickCount();
    set(pg.none, st.n ? "" : any_own() ? tr(STR_CALLTO_NONE) : tr(STR_CALLTO_NOT_SET));
    for (int r = 0; r < CA_N; r++) {
        const struct ca_entry *e = &st.e[r];

        if (r >= st.n) {
            lv_obj_add_flag(pg.row[r].box, LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        lv_obj_remove_flag(pg.row[r].box, LV_OBJ_FLAG_HIDDEN);
        when_of(e, a, sizeof a);
        set(pg.row[r].when, a);
        set(pg.row[r].mode, mode_name(e->mode));
        names_of(e, a, sizeof a, b, sizeof b);
        set(pg.row[r].who, a);
        lv_obj_set_style_text_color(pg.row[r].who, ui_c(e->seen ? UI_FG : UI_AMBER), 0);
        set(pg.row[r].name, b);
        lv_snprintf(a, sizeof a, "%s%s%d", e->flags & CALL_CRYPT ? "ENC " : "", "x", e->times);
        set(pg.row[r].times, a);
    }
}

/* 1: another page was opened over the list (the MENU key, FUNCTION's pages):
 * the list goes, or it would take EXIT and the dial from under it */
static int covered(void)
{
    lv_obj_t *top = lv_layer_top();
    int n = (int)lv_obj_get_child_count(top);

    if (ui_popup_is_open())             /* the station page: back to the list after it */
        return 0;
    for (int i = lv_obj_get_index(pg.root) + 1; i < n; i++) {
        lv_obj_t *o = lv_obj_get_child(top, i);

        if (!lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN) && lv_obj_get_width(o) >= LV_HOR_RES / 2 &&
            lv_obj_get_height(o) >= LV_VER_RES / 2)
            return 1;
    }
    return 0;
}

void call_alert_open(void)
{
    pg.open = 1;
}

int call_alert_input(const struct input_event *e)
{
    if (!pg.root || ui_popup_is_open())
        return 0;                       /* the station page over it: EXIT is its */
    if (e->type == INPUT_KEY && e->id == KEY_EXIT) {
        if (e->value)
            pg.close = 1;
        return 1;
    }
    return e->type == INPUT_DIAL && e->id == DIAL_MAIN; /* it lies over the frequency: not tuned unseen */
}

/* ------------------------------------------------------------ every turn */

void call_alert_update(uint32_t hz)
{
    pages(hz);
    if (radio_tx.on && !TXG_SRC_AUTOMATIC(tx_guard_keyed_src()))        /* the operator himself talks: an answer to him is no news */
        ca_i_sent(&st, now_ms());
    if (tell && !sending()) {           /* while sending both wait */
        if (st.n)
            note_open();
        if (beep)
            sound();
        tell = beep = 0;
    }
    if (note.box) {
        if (note_gone || xTaskGetTickCount() - note.at >= pdMS_TO_TICKS(NOTE_MS))
            note_close();
        else if (note.seq != xTaskGetTickCount() / pdMS_TO_TICKS(500)) {
            note.seq = xTaskGetTickCount() / pdMS_TO_TICKS(500);
            if (st.n && st.e[0].id == note.e.id && st.e[0].mode == note.e.mode)
                note.e = st.e[0];       /* its caller decoded late */
            note_draw();
        }
        if (note.box && lv_obj_get_index(note.box) != (int32_t)lv_obj_get_child_count(lv_layer_top()) - 1)
            lv_obj_move_foreground(note.box);   /* a page opened since: the note is over that one too */
    }
    if (pg.open) {
        pg.open = 0;
        if (stn_sending()) {            /* as the station page: a sender's STOP stays in sight */
            menu_ui_note(tr(STR_CALLTO_NOT_SENDING));
        } else {
            if (ui_popup_is_open())
                ui_popup_close_all();
            note_close();
            list_build();
        }
    }
    if (pg.root && (pg.close || sending() || covered())) {
        ca_seen(&st, -1);               /* looked at */
        list_close();
    }
    if (pg.root)
        list_draw();
    mark_show(ca_unseen(&st) && !pg.root);
}

void call_alert_say(void)
{
    say("call alert %s; to us: %d callers, %d not seen\n",
        ca_set_of(set_now()) == CA_SET_OFF ? "off" : ca_set_of(set_now()) == CA_SET_QUIET ? "no beep" : "on", st.n,
        ca_unseen(&st));
    for (int i = 0; i < st.n; i++) {
        const struct ca_entry *e = &st.e[i];

        if (e->src)
            say("  %s from %lu", mode_name(e->mode), (unsigned long)e->src);
        else
            say("  %s from %s", mode_name(e->mode), e->from[0] ? e->from : "?");
        say(", %lu s ago, x%d%s\n", (unsigned long)(now_ms() / 1000 - e->at_s), e->times,
            e->flags & CALL_CRYPT ? ", encrypted" : "");
    }
}

void call_alert_list(struct ca_state *out)
{
    *out = st;
}
