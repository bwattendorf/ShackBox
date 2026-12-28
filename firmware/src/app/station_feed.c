/* The station page's lists: see station_feed.h */
#include "FreeRTOS.h"
#include "task.h"
#include "bbs_json.h"
#include "call_alert.h"
#include "call_alert_ui.h"
#include "call_ui.h"
#include "contest_card.h"
#include "contest_lib.h"
#include "dig_rx.h"
#include "ft8_rx.h"
#include "ft8_slot.h"
#include "ft8_view.h"
#include "heap_room.h"
#include "lib.h"
#include "needed.h"
#include "others_ui.h"
#include "needed_who.h"
#include "pota_card.h"
#include "qso_log.h"
#include "qso_needed.h"
#include "qso_time.h"
#include "radio.h"
#include "lang.h"
#include "pota.h"
#include "station_feed.h"
#include "timeset.h"
#include "utc_clock.h"

#define EVERY_MS 900
#define KEEP_MS  15000
#define TEXT_N   600                    /* the text modes' newest characters */
#define LINE_N   512                    /* a contact's strings */

/* lent: two of these, one shown, one being made */
struct lent {
    char json[2][STATION_JSON_MAX];
    char text[2048];
    uint8_t line[LINE_N];
};
static struct lent *m;                  /* the GUI task's to set, under the critical section */
static volatile int shown = -1, shown_n;
static volatile uint32_t asked_ms;
static volatile int asked, no_room;
static uint32_t made_ms;

static uint32_t now_ms(void)
{
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

static void key(struct bbs_jw *w, const char *k)
{
    bbs_jw_raw(w, w->n && w->out[w->n - 1] != '{' ? ",\"" : "\"");
    bbs_jw_raw(w, k);
    bbs_jw_raw(w, "\":");
}

static void str(struct bbs_jw *w, const char *k, const char *v)
{
    if (!v || !*v)
        return;
    key(w, k);
    bbs_jw_str(w, v, -1);
}

static void num(struct bbs_jw *w, const char *k, long v)
{
    key(w, k);
    bbs_jw_num(w, v);
}

/* the NEEDED mark of @call, without the blank after it */
static void mark(struct bbs_jw *w, const char *call, const char *band, const char *mode)
{
    struct needed_extra x;
    char mk[8], st[3];
    int n;

    if (!call[0] || !band || !needed_is_on())
        return;
    memset(&x, 0, sizeof x);
    needed_who(&x, call, st);
    needed_mark(call, band, mode, 0, NEEDED_PATH_DIRECT, &x, mk, sizeof mk);
    n = (int)strlen(mk);
    if (n && mk[n - 1] == ' ')
        mk[n - 1] = 0;
    str(w, "need", mk);
}

static void one_call(struct bbs_jw *w, const struct call_web *c)
{
    bbs_jw_raw(w, "{");
    str(w, "from", c->from);
    str(w, "name", c->name);
    str(w, "to", c->to);
    str(w, "place", c->place);
    str(w, "extra", c->extra);
    str(w, "mode", c->mode);
    str(w, "need", c->need);
    num(w, "hz", (long)c->hz);
    if (c->age_s >= 0)
        num(w, "age", c->age_s);
    num(w, "len", c->len_s);
    num(w, "on", c->on);
    num(w, "net", c->net);
    bbs_jw_raw(w, "}");
}

static void voice(struct bbs_jw *w)
{
    struct call_web c;
    struct ca_state st;

    if (call_ui_web(-1, &c)) {
        key(w, "call");
        one_call(w, &c);
    }
    key(w, "calls");
    bbs_jw_raw(w, "[");
    for (int i = 0, n = 0; i < 12 && call_ui_web(i, &c); i++) {
        if (n++)
            bbs_jw_raw(w, ",");
        one_call(w, &c);
    }
    bbs_jw_raw(w, "]");
    call_alert_list(&st);
    key(w, "toyou");
    bbs_jw_raw(w, "[");
    for (int i = 0; i < st.n; i++) {
        const struct ca_entry *e = &st.e[i];

        bbs_jw_raw(w, i ? ",{" : "{");
        str(w, "from", e->from);
        if (e->src)
            num(w, "id", (long)e->src);
        str(w, "mode", call_ui_mode_name(e->mode));
        num(w, "hz", (long)e->hz);
        num(w, "age", (long)(now_ms() / 1000 - e->at_s));
        num(w, "seen", e->seen);
        bbs_jw_raw(w, "}");
    }
    bbs_jw_raw(w, "]");
}

static void decodes(struct bbs_jw *w)
{
    static const char *const names[] = { [DIG_CW] = "CW", [DIG_RTTY] = "RTTY", [DIG_PSK] = "PSK", [DIG_NAVTEX] = "NAVTEX" };
    uint32_t seq = ft8_rx_seq();
    struct dig_rx_status s;
    struct ft8_line l;
    int n = 0;

    key(w, "dec");
    bbs_jw_raw(w, "[");
    for (uint32_t i = seq; i > 0 && seq - i < 20; i--) {
        char call[16];
        const char *mode;

        if (ft8_rx_line(i - 1, &l))
            break;
        mode = l.mode == FT8_M_FT4 ? "FT4" : l.mode == FT8_M_JT65 ? "JT65" : "FT8";
        bbs_jw_raw(w, n++ ? ",{" : "{");
        str(w, "t", l.text);
        str(w, "mode", mode);
        num(w, "snr", l.snr_db);
        num(w, "slot", (long)l.slot_s);
        if (l.dial_hz)
            num(w, "dial", (long)l.dial_hz);
        if (!ft8_sender(l.text, call, sizeof call)) {
            str(w, "call", call);
            mark(w, call, l.dial_hz ? qso_needed_band(l.dial_hz + l.hz) : 0, mode);
        }
        bbs_jw_raw(w, "}");
    }
    bbs_jw_raw(w, "]");
    dig_rx_status(&s);
    if (s.mode > 0 && s.mode < (int)(sizeof names / sizeof names[0]) && names[s.mode]) {
        int len;

        m->text[0] = 0;
        (void)dig_rx_text(m->text, sizeof m->text, 0);
        len = (int)strlen(m->text);
        key(w, "text");
        bbs_jw_raw(w, "{");
        str(w, "mode", names[s.mode]);
        if (s.wpm)
            num(w, "wpm", s.wpm);
        str(w, "t", m->text + (len > TEXT_N ? len - TEXT_N : 0));
        bbs_jw_raw(w, "}");
    }
}

static void contacts(struct bbs_jw *w)
{
    struct sbx_logj_entry e;
    struct pota_spot s;
    int n = 0, bad = 0;
    int64_t now = utc_clock_unix();

    key(w, "log");
    bbs_jw_raw(w, "[");
    for (int i = 0; i < 12 && qso_recent(i, &e, m->line, sizeof m->line); i++) {
        if (e.deleted)
            continue;
        bbs_jw_raw(w, n++ ? ",{" : "{");
        str(w, "call", e.call);
        str(w, "mode", e.submode && *e.submode ? e.submode : e.mode);
        num(w, "hz", (long)e.freq_hz);
        num(w, "date", (long)e.date);
        num(w, "time", (long)e.time);
        str(w, "name", e.name);
        str(w, "park", e.their_park);
        num(w, "conf", e.conf);
        bbs_jw_raw(w, "}");
    }
    bbs_jw_raw(w, "]");
    if (!pota_card_is_open() || pota_card_spots(&n, &bad) != POTA_SPOTS_OK)
        return;
    key(w, "spots");
    bbs_jw_raw(w, "[");
    for (int i = 0; i < n && i < 16 && pota_card_spot(i, &s); i++) {
        bbs_jw_raw(w, i ? ",{" : "{");
        str(w, "call", s.call);
        str(w, "ref", s.ref);
        str(w, "mode", s.mode);
        num(w, "hz", (long)s.hz);
        if (s.t && now > s.t)
            num(w, "age", (long)(now - s.t));
        mark(w, s.call, qso_needed_band(s.hz), s.mode[0] ? s.mode : "SSB");
        bbs_jw_raw(w, "}");
    }
    bbs_jw_raw(w, "]");
}

/* the contest, while MENU > DIGITAL > CONTEST is open on the radio (its
 * book and the engine's log are in memory only then) */
static void contest(struct bbs_jw *w)
{
    static const char *const groups[] = { "CW", "PH", "DG" };
    const struct contest_book *b = contest_card_book();
    const struct contest_preset *p;
    uint32_t per10 = 0, per60 = 0, date = 0, time = 0;
    char src;
    struct { const char *band; uint16_t n[3]; } on[16];
    int bands = 0, comma = 0;

    if (!b || !contest_lib_work() || !(p = contest_preset(b->set.preset)))
        return;
    key(w, "contest");
    bbs_jw_raw(w, "{");
    str(w, "name", tr_id(p->name));
    num(w, "fd", b->set.preset == CONTEST_FD);
    str(w, "my", b->set.my_exch);
    str(w, "call", b->set.my_call);
    num(w, "n", b->n);
    num(w, "score", (long)contest_lib_score(b));
    num(w, "pts", (long)sbx_contest_points_in(contest_lib_work()));
    if (b->set.preset == CONTEST_FD)
        num(w, "x", (long)sbx_fd_power_mult_in(contest_lib_work()));
    else if (p->rules.mult_field >= 0)
        num(w, "mult", (long)sbx_contest_mults_in(contest_lib_work()));
    if (qso_time_now(&date, &time, &src)) {
        contest_rates(b, contest_seconds(date, time), &per10, &per60);
        num(w, "r10", (long)per10);
        num(w, "r60", (long)per60);
    }
    for (int i = 0; i < b->n; i++) {
        const char *band = pota_band(b->q[i].hz);
        int g = contest_group(b->q[i].mode), k = 0;

        while (k < bands && strcmp(on[k].band, band))
            k++;
        if (!band[0] || g < 0 || g > 2 || (k == bands && bands == (int)(sizeof on / sizeof on[0])))
            continue;
        if (k == bands) {
            memset(&on[k], 0, sizeof on[k]);
            on[bands++].band = band;
        }
        on[k].n[g]++;
    }
    key(w, "bands");
    bbs_jw_raw(w, "[");
    for (int k = 0; k < bands; k++) {
        bbs_jw_raw(w, k ? ",{" : "{");
        str(w, "b", on[k].band);
        for (int g = 0; g < 3; g++)
            num(w, groups[g], on[k].n[g]);
        bbs_jw_raw(w, "}");
    }
    bbs_jw_raw(w, "]");
    key(w, "last");
    bbs_jw_raw(w, "[");
    for (int i = b->n - 1; i >= 0 && i >= b->n - 10; i--) {
        const struct contest_qso *q = &b->q[i];

        bbs_jw_raw(w, comma++ ? ",{" : "{");
        str(w, "call", q->call);
        str(w, "mode", q->mode);
        str(w, "rcvd", q->rcvd);
        num(w, "hz", (long)q->hz);
        num(w, "time", (long)q->time);
        bbs_jw_raw(w, "}");
    }
    bbs_jw_raw(w, "]}");
}

/* The whole of it. Too long with everything (it is not, but for a card full
 * of long names): the voice alone, then nothing */
static int make(char *out, int size)
{
    struct bbs_jw w;
    int n = -1;

    for (int parts = 3; n < 0 && parts > 0; parts--) {
        bbs_jw_init(&w, out, size);
        bbs_jw_raw(&w, "{");
        num(&w, "v", 1);
        str(&w, "ver", app_name);
        num(&w, "dv", RADIO_MODE_DV(radio.mode) || RADIO_MODE_FDV(radio.mode));
        num(&w, "marks", needed_is_on() && needed_is_indexed());
        voice(&w);
        if (parts > 1)
            decodes(&w);
        if (parts > 2) {
            contest(&w);
            contacts(&w);
        }
        bbs_jw_raw(&w, "}");
        n = bbs_jw_end(&w);
    }
    return n;
}

void station_feed_poll(void)
{
    uint32_t now = now_ms();
    int to, n;

    if (m && now - asked_ms > KEEP_MS) {
        struct lent *old = m;

        taskENTER_CRITICAL();
        m = 0;
        shown = -1;
        asked = 0;
        taskEXIT_CRITICAL();
        vPortFree(old);
        return;
    }
    if (!asked || now - asked_ms > KEEP_MS || (m && now - made_ms < EVERY_MS))
        return;
    if (!m) {
        no_room = !heap_room(sizeof *m) || !(m = pvPortMalloc(sizeof *m));
        if (no_room) {
            asked = 0;
            return;
        }
    }
    made_ms = now;
    to = shown == 0;
    n = make(m->json[to], STATION_JSON_MAX);
    taskENTER_CRITICAL();
    if (n > 0) {
        shown = to;
        shown_n = n;
    }
    taskEXIT_CRITICAL();
}

int station_feed_get(char *out, int size)
{
    int n = 0;

    asked_ms = now_ms();
    asked = 1;
    taskENTER_CRITICAL();
    if (m && shown >= 0 && shown_n < size) {
        n = shown_n;
        memcpy(out, m->json[shown], (unsigned)n);
    }
    taskEXIT_CRITICAL();
    return n ? n : no_room ? -1 : 0;
}
