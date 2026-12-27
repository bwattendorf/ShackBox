/* LOG SEND's screens for QRZ, eQSL, Club Log, HamQTH and Wavelog
 * (docs/cloud/rc1-15-log-uploads.md): the five with their logins; one with its
 * switches, all OFF until the owner touches them; its contacts held, refused
 * or in doubt; its login, typed on the radio only. The work is
 * logsend_rec.c's, in the worker; all this is the gui task's. A login is
 * nowhere here: what is typed goes from the keys into ls_rec_draft(), and the
 * screen says how many characters it has. */
#include <stddef.h>
#include "FreeRTOS.h"
#include "task.h"
#include "kit_page.h"
#include "kit_guard.h"
#include "kit_wifi.h"
#include "lib.h"
#include "logsend_in.h"
#include "logsend_job.h"
#include "logsend_load.h"
#include "logsend_rec.h"
#include "logsend_run.h"
#include "popup.h"
#include "settings.h"
#include "theme.h"
#include "timeset.h"

#define PHRASE_LEAST 12                 /* as a certificate's (logsend_ui.c PHRASE_MIN) */

static struct {
    int svc;                            /* the one its page is for */
    int only;                           /* the SEND at work is that page's alone */
    int job;                            /* the work: DO_* */
    int asked;                          /* FORGET ALL touched once: a second does it */
    int said;                           /* the last SEND's end is shown on SC_SVC */
    int from;                           /* the list's first line */
    int field;                          /* the one whose keys are open */
    char first[LS_PASS_MAX];            /* a new passphrase typed once, awaiting the repeat (SECRET) */
} s;
enum { DO_SEND, DO_AGAIN, DO_SAVE, DO_FORGET };

static const char *name_of(int svc)
{
    static const char *const names[LSVC_N] = { "LoTW", "QRZ", "eQSL", "Club Log", "HamQTH", "Wavelog" };

    return names[svc];
}

static void forget_first(void)
{
    volatile char *p = s.first;

    for (unsigned i = 0; i < sizeof s.first; i++)
        p[i] = 0;
}

int ls_svc_secret(void) { return s.first[0] != 0; }
void ls_svc_wipe(void) { forget_first(); }

/* why the worker can not be asked now; 0: it can */
static const char *busy(void)
{
    return ls_job_busy() ? ls_job_dead() ? ls_busy_why() : T(S_WAIT) : 0;
}

static void say(const char *t)
{
    ls_why(t);
    ls_again();
}

static uint32_t today(void)             /* YYYYMMDD, UTC; 0 the time is not known */
{
    struct timeset_tm t;

    if (!kit_utc())
        return 0;
    timeset_civil(kit_utc(), &t);
    return (uint32_t)(t.year * 10000 + t.month * 100 + t.day);
}

/* a row to touch: its name, its state, and more in small letters */
static int row(int y, const char *name, const char *state, int on, const char *more, lv_event_cb_t cb, int ud)
{
    lv_obj_t *k = ls_key(2, y, LS_KEY_X - 8, 21, "", cb, (void *)(intptr_t)ud);

    lv_obj_align(ui_text(k, &ui_font_semi_12, UI_FG, name), LV_ALIGN_LEFT_MID, 4, 0);
    lv_obj_align(ui_text(k, &ui_font_semi_12, on ? UI_FG : UI_DIM, state), LV_ALIGN_LEFT_MID, 164, 0);
    lv_obj_align(ui_text(k, &ui_font_semi_10, UI_DIM, more), LV_ALIGN_LEFT_MID, 200, 0);
    return y + 23;
}

static void key(int i, const char *text, lv_event_cb_t cb)
{
    ls_key(LS_KEY_X, ls_top() + 2 + i * (LS_KEY_H + LS_KEY_GAP), LS_KEY_W, LS_KEY_H, text, cb, 0);
}

/* ---- going to work ---- */

static void work(int job, void (*fn)(void))
{
    s.job = job;
    if (ls_send_rec(fn, 0))
        ls_again();
    else
        ls_go(SC_SENDING);
}

static void to_one(int svc)
{
    s.svc = svc;
    ls_rec_pick(svc);
    if (!busy())
        ls_send_rec(ls_rec_run_look, 1);
    ls_go(SC_SVC_ONE);
}

void ls_svc_enter(void)
{
    ls_send_begun();
    s.said = s.asked = 0;
    ls_rec_heads();
    ls_go(SC_SVC);
}

void ls_svc_over(int look, int dropped)
{
    if (dropped)
        return;
    if (look) {
        ls_again();
        return;
    }
    if (s.job == DO_SEND && !s.only) {
        s.said = 1;
        ls_go(SC_SVC);
        return;
    }
    if (s.job == DO_FORGET) {
        ls_why(ls_rec_end(s.svc)->why == LRE_SAVED ? T(U_FORGOTTEN) : T(CARD_ERROR));
        ls_go(SC_SVC);
        return;
    }
    if (s.job == DO_SAVE && ls_rec_secret()) {          /* not saved: what was typed is there still */
        ls_go(SC_SVC_LOGIN);
        return;
    }
    s.said = 1;
    to_one(s.svc);
}

/* ---- how it ended ---- */

static const char *end_text(int svc, int *well)
{
    static char b[3 * LANG_LINE_MAX];
    const struct ls_rec_end *e = ls_rec_end(svc);
    const char *t = "";
    int n;

    *well = e->why == LRE_DONE || e->why == LRE_NOTHING || e->why == LRE_SAVED || e->why == LRE_AGAIN;
    b[0] = 0;
    if (e->taken || e->refused || e->why == LRE_DONE)
        lv_snprintf(b, sizeof b, T(U_E_SENT), e->taken, e->refused);
    if (e->left && e->why == LRE_DONE)
        t = T(U_E_LEFT);
    n = (int)strlen(b);
    if (n)
        b[n++] = ' ', b[n] = 0;
    switch (e->why) {
    case LRE_NOTHING:       t = T(U_E_NOTHING); break;
    case LRE_OFF:           t = T(U_E_OFF); break;
    case LRE_NO_LOGIN:      t = T(U_W_LOGIN); break;
    case LRE_NO_KEY:        t = T(U_NEEDS_KEY); break;
    case LRE_STOPPED_THERE: t = T(U_E_BEFORE); break;
    case LRE_LOGIN:         t = T(U_E_LOGIN); break;
    case LRE_REFUSED:       t = T(U_E_REFUSED); break;
    case LRE_DOUBT:         t = T(U_E_DOUBT); break;
    case LRE_LATER:         t = T(U_E_LATER); break;
    case LRE_LINK:          t = e->link.why >= LSL_ROOT ? T(U_E_CHECK) : T(U_E_NET); break;
    case LRE_STOPPED:       t = T(U_E_STOPPED); break;
    case LRE_CARD:          t = T(E_CARD); break;
    case LRE_LOG:           t = T(V_NO_MEM); break;
    case LRE_PASS:          t = T(U_E_PASS); break;
    case LRE_RANDOM:        t = T(WHY_RND_NONE); break;
    case LRE_SAVED:         t = T(U_E_SAVED); break;
    case LRE_OLD_KEPT:      t = T(U_E_OLD_KEPT); break;
    case LRE_AGAIN:         t = T(U_E_AGAIN); break;
    default:                break;
    }
    if (e->why == LRE_LOGIN || e->why == LRE_REFUSED || e->why == LRE_LATER)
        lv_snprintf(b + n, sizeof b - (unsigned)n, "%s %s", t, e->words);
    else
        lv_snprintf(b + n, sizeof b - (unsigned)n, "%s", t);
    if (e->why == LRE_LINK)
        ls_send_link_text(b, sizeof b, &e->link);
    return b;
}

/* ---- the five ---- */

static void on_one(lv_event_t *e)
{
    int svc = (int)(intptr_t)lv_event_get_user_data(e);

    if (busy()) {
        say(busy());
        return;
    }
    s.said = s.asked = 0;
    ls_send_begun();
    to_one(svc);
}

/* why nothing can be sent now, whatever waits; 0: it can */
static const char *not_now(void)
{
    struct kit_net net;

    kit_net_get(&net);
    return busy() ? busy() : !ls_send_cfg()->master ? T(U_MASTER) : !net.on || !net.joined ? T(L_NEED_WIFI) :
           !kit_utc() ? T(S_NO_TIME) : 0;
}

static void on_phrase(const char *text)
{
    if (busy()) {                       /* the worker's: not written while it is at work */
        say(busy());
        return;
    }
    ls_send_begun();
    ls_run_pass(text);
    work(DO_SEND, ls_rec_run_send);
    if (!ls_job_busy())
        ls_run_wipe();                  /* it did not begin */
}

static void ask_send(int only)
{
    uint32_t m = 0;

    s.asked = 0;
    for (int i = LSVC_LOTW + 1; i < LSVC_N; i++)
        if ((!only || i == s.svc) && ls_send_cfg()->on[i])
            m |= 1u << i;
    if (not_now() || !m) {
        say(not_now() ? not_now() : T(U_E_OFF));
        return;
    }
    s.only = only;
    ls_rec_mask(m);
    ls_ask(T(U_PHRASE), on_phrase);
}

static void on_send_all(lv_event_t *e)
{
    (void)e;
    ask_send(0);
}

static void on_forget(lv_event_t *e)
{
    (void)e;
    if (busy()) {
        say(busy());
        return;
    }
    s.said = 0;
    if (!s.asked) {
        s.asked = 1;
        ls_again();
        return;
    }
    s.asked = 0;
    s.svc = LSVC_QRZ;
    ls_rec_pick(s.svc);
    ls_send_begun();
    work(DO_FORGET, ls_rec_run_forget);
}

static void build_all(void)
{
    const struct ls_cfg *c = ls_send_cfg();
    char b[LANG_LINE_MAX + 64];
    int y = ls_top() + 22, below;

    ls_title(T(U_TITLE), 0);
    for (int i = LSVC_LOTW + 1; i < LSVC_N; i++) {
        const char *call = ls_rec_logins()->call[i];

        if (!ls_rec_has_key(i))
            lv_snprintf(b, sizeof b, "%s", T(U_NEEDS_KEY));
        else if (call[0])
            lv_snprintf(b, sizeof b, T(U_LOGIN_FOR), call);
        else
            lv_snprintf(b, sizeof b, "%s", T(U_NO_LOGIN));
        y = row(y, name_of(i), c->on[i] ? T(ON) : T(OFF), c->on[i], b, on_one, i);
    }
    below = y + 1;
    y = ls_why_line(below, LS_LEFT_W);
    if (s.asked) {
        ls_para(4, y, LS_LEFT_W, &ui_font_semi_12, UI_AMBER, T(U_FORGET_ASK));
    } else if (s.said) {
        for (int i = LSVC_LOTW + 1; i < LSVC_N; i++) {
            const struct ls_rec_end *e = ls_rec_end(i);
            int well = e->why == LRE_DONE || e->why == LRE_NOTHING;

            if (e->why == LRE_NONE)
                continue;
            lv_snprintf(b, sizeof b, T(U_S_LINE), name_of(i), e->taken, e->refused, e->left, well ? "" : T(U_S_SEE));
            y = ls_para(4, y, LS_LEFT_W, &ui_font_semi_10, well ? UI_FG : UI_AMBER, b) - 1;
        }
    } else if (c->master || y == below) {       /* (why nothing goes stands there already) */
        ls_para(4, y, LS_LEFT_W, &ui_font_semi_10, c->master ? UI_DIM : UI_AMBER, c->master ? T(U_HOW) : T(U_MASTER));
    }
    key(0, T(SEND_KEY), on_send_all);
    if (ls_rec_logins_state() != 1)
        key(1, s.asked ? T(U_KEY_FORGET_SURE) : T(U_KEY_FORGET), on_forget);
    ls_return_key();
}

/* ---- one of them ---- */

enum { SW_ON, SW_OLD, SW_RELAY };

static void on_switch(lv_event_t *e)
{
    struct ls_cfg *c = ls_send_cfg();
    int which = (int)(intptr_t)lv_event_get_user_data(e);

    s.said = 0;
    if (busy()) {
        say(busy());
        return;
    }
    if (which == SW_ON && !c->on[s.svc]) {
        if (!ls_rec_has_key(s.svc) || !ls_rec_logins()->call[s.svc][0]) {
            say(T(U_W_LOGIN));
            return;
        }
        if (!c->from[s.svc] && !(c->from[s.svc] = today())) {
            say(T(S_NO_TIME));          /* from which day on is not known */
            return;
        }
        c->on[s.svc] = 1;
    } else if (which == SW_ON) {
        c->on[s.svc] = 0;
    } else if (which == SW_RELAY) {
        c->allow_log_only[s.svc] = !c->allow_log_only[s.svc];
    } else if (c->from[s.svc] != 1) {
        c->from[s.svc] = 1;
    } else if (!(c->from[s.svc] = today())) {
        c->from[s.svc] = 1;
        say(T(S_NO_TIME));
        return;
    }
    ls_send_cfg_save();
    to_one(s.svc);                      /* what waits is another number now */
}

static void on_send_one(lv_event_t *e)
{
    (void)e;
    ask_send(1);
}

static void on_list(lv_event_t *e)
{
    (void)e;
    if (busy()) {                       /* the worker writes the list now */
        say(busy());
        return;
    }
    s.from = 0;
    ls_go(SC_SVC_LIST);
}

static void on_again(lv_event_t *e)
{
    (void)e;
    if (busy()) {
        say(busy());
        return;
    }
    ls_send_begun();
    s.only = 1;
    work(DO_AGAIN, ls_rec_run_again);
}

static void on_login(lv_event_t *e)
{
    (void)e;
    if (busy()) {
        say(busy());
        return;
    }
    s.said = 0;
    ls_go(SC_SVC_LOGIN);
}

static const char *look_text(int state)
{
    switch (state) {
    case LSV_NO_LOG:  return T(NOTHING);
    case LSV_NO_MEM:  return T(V_NO_MEM);
    case LSV_CARD:    return T(CARD_ERROR);
    case LSV_STOPPED: return T(V_STOPPED);
    default:          return T(P_LOG);
    }
}

static void build_one(void)
{
    const struct ls_cfg *c = ls_send_cfg();
    const struct ls_rec_view *v = ls_rec_view();
    int y = ls_top() + 22, reading = ls_job_busy(), k = 0, well;
    char b[LANG_LINE_MAX + 96];

    ls_title(name_of(s.svc), 0);
    if (!ls_rec_has_key(s.svc)) {       /* nothing here does anything yet, so nothing is offered */
        y = ls_why_line(y + 4, LS_LEFT_W);
        ls_para(4, y, LS_LEFT_W, &ui_font_semi_12, UI_AMBER, T(U_KEY_FIRST));
        ls_return_key();
        return;
    }
    y = row(y, T(U_SWITCH), c->on[s.svc] ? T(ON) : T(OFF), c->on[s.svc],
            !c->master ? T(ST_MASTER_OFF) : ls_rec_logins()->call[s.svc][0] ? "" : T(U_NO_LOGIN), on_switch, SW_ON);
    if (ls_rec_may_old(s.svc) && c->from[s.svc]) {
        uint32_t d = c->from[s.svc];

        lv_snprintf(b, sizeof b, T(U_OLD_OFF), (unsigned)(d / 10000), (unsigned)(d / 100 % 100), (unsigned)(d % 100));
        y = row(y, T(U_OLD), d == 1 ? T(ON) : T(OFF), d == 1, d == 1 ? T(U_OLD_ON) : b, on_switch, SW_OLD);
    }
    if (ls_rec_may_log_only(s.svc))
        y = row(y, T(U_RELAY), c->allow_log_only[s.svc] ? T(ON) : T(OFF), c->allow_log_only[s.svc], "", on_switch,
                SW_RELAY);
    y = ls_why_line(y + 1, LS_LEFT_W);
    if (reading || v->svc != s.svc) {
        y = ls_para(4, y, LS_LEFT_W, &ui_font_semi_12, UI_FG, T(P_LOG));
    } else if (v->state != LSV_READY) {
        y = ls_para(4, y, LS_LEFT_W, &ui_font_semi_12, UI_AMBER, look_text(v->state));
    } else {
        lv_snprintf(b, sizeof b, T(U_COUNTS), v->waiting, v->older, v->doubt, v->taken, v->refused, v->held);
        y = ls_para(4, y, LS_LEFT_W, &ui_font_semi_12, UI_FG, b);
        if (v->edited) {
            lv_snprintf(b, sizeof b, T(U_EDITED), v->edited);
            y = ls_para(4, y, LS_LEFT_W, &ui_font_semi_10, UI_DIM, b);
        }
    }
    if (s.said) {
        const char *t = end_text(s.svc, &well);

        ls_para(4, y, LS_LEFT_W, strlen(t) > 160 ? &ui_font_semi_10 : &ui_font_semi_12, well ? UI_FG : UI_AMBER, t);
    } else if (!reading && v->svc == s.svc && v->stopped) {
        ls_para(4, y, LS_LEFT_W, &ui_font_semi_12, UI_AMBER, T(U_E_BEFORE));
    } else {
        ls_para(4, y, LS_LEFT_W, &ui_font_semi_10, UI_DIM, T(U_WHAT));
    }
    key(k++, T(SEND_KEY), on_send_one);
    key(k++, T(VIEW_KEY), on_list);
    key(k++, T(U_KEY_LOGIN), on_login);
    if (!reading && v->svc == s.svc && (v->refused || v->doubt || v->stopped))
        key(k, T(KEY_AGAIN), on_again);
    ls_return_key();
}

/* ---- held, refused, in doubt ---- */

static const char *held_text(int why)
{
    switch (why) {
    case LSH_TIME_UNCHECKED: return T(H_TIME);
    case LSH_RPT:            return T(H_RPT);
    case LSH_INTERNET:       return T(H_NET);
    case LSH_ECHO:           return T(H_ECHO);
    case LSH_IRLP:           return T(H_IRLP);
    case LSH_OTHER_CALL:     return T(U_H_CALL);
    case LS_WHY_REFUSED:     return T(U_H_REFUSED);
    case LS_WHY_DOUBT:       return T(FILE_DOUBT);
    default:                 return T(H_BADADIF);
    }
}

#define LINES 9
static void on_more(lv_event_t *e)
{
    (void)e;
    s.from = s.from + LINES < ls_rec_view()->listed ? s.from + LINES : 0;
    ls_again();
}

static void build_held(void)
{
    const struct ls_rec_view *v = ls_rec_view();
    int y = ls_top() + 24;

    ls_title(T(WAIT_TITLE), 0);
    y = ls_why_line(y, LS_LEFT_W);
    if (!v->listed)
        ls_para(4, y, LS_LEFT_W, &ui_font_semi_12, UI_DIM, T(LIST_EMPTY));
    for (int i = s.from; i < v->listed && i < s.from + LINES && y < UI_PAGE_RETURN_Y + 20; i++, y += 16) {
        int k = v->listed - 1 - i;      /* the newest first */

        ls_text(4, y, &ui_font_semi_12, UI_FG, v->list[k].call);
        ls_text(92, y + 1, &ui_font_semi_10, UI_DIM, v->list[k].date);
        ls_text(158, y + 1, &ui_font_semi_10, v->list[k].why >= LS_WHY_REFUSED ? UI_AMBER : UI_DIM,
                held_text(v->list[k].why));
    }
    if (v->listed > LINES)
        key(0, T(KEY_MORE), on_more);
    ls_return_key();
}

/* ---- the login ---- */

static const char *field_name(int svc, int f)
{
    switch (f) {
    case LCF_SERVER:  return T(U_F_SERVER);
    case LCF_USER:    return svc == LSVC_CLUBLOG ? T(U_F_EMAIL) : T(U_F_USER);
    case LCF_PROFILE: return T(U_F_STATION);
    default:          return svc == LSVC_EQSL ? T(U_F_PASSWORD) : svc == LSVC_CLUBLOG ? T(U_F_APPPASS) : T(U_F_KEY);
    }
}

static const char *how_text(int svc)
{
    switch (svc) {
    case LSVC_QRZ:     return T(U_HOW_QRZ);
    case LSVC_EQSL:    return T(U_HOW_EQSL);
    case LSVC_CLUBLOG: return T(U_HOW_CLUBLOG);
    case LSVC_HAMQTH:  return T(U_HOW_HAMQTH);
    default:           return T(U_HOW_WAVELOG);
    }
}

static void on_typed(const char *text)
{
    int size, i;
    char *to = ls_creds_field(ls_rec_draft(), s.field, &size);

    for (i = 0; i < size - 1 && text[i]; i++)
        to[i] = text[i];
    for (; i < size; i++)
        to[i] = 0;
    ls_again();
}

static void on_field(lv_event_t *e)
{
    int size;

    if (busy()) {
        say(busy());
        return;
    }
    s.said = 0;
    s.field = (int)(intptr_t)lv_event_get_user_data(e);
    ls_creds_field(ls_rec_draft(), s.field, &size);
    ls_ask_most(field_name(s.svc, s.field), size - 1, on_typed);
}

static void go_save(const char *text)
{
    if (busy()) {
        say(busy());
        return;
    }
    ls_send_begun();
    ls_run_pass(text);
    s.said = 1;
    work(DO_SAVE, ls_rec_run_save);
    if (!ls_job_busy())
        ls_run_wipe();
}

static void on_second(const char *text)
{
    int same = !strcmp(text, s.first);

    forget_first();
    if (same)
        go_save(text);
    else
        say(T(WHY_NO_MATCH));
}

static void on_first(const char *text)
{
    int i;

    if ((int)strlen(text) < PHRASE_LEAST) {
        say(T(WHY_PHRASE_SHORT));
        return;
    }
    for (i = 0; i < (int)sizeof s.first - 1 && text[i]; i++)
        s.first[i] = text[i];
    s.first[i] = 0;
    ls_ask(T(SEAL_AGAIN), on_second);
}

static void on_save(lv_event_t *e)
{
    static char b[LANG_LINE_MAX + 64];
    char call[sizeof ((struct settings *)0)->ft8_call];
    int f = ls_creds_wrong(s.svc, ls_rec_draft());

    (void)e;
    s.said = 0;
    SETTINGS_FIELD(ft8_call, &call);
    if (busy()) {
        say(busy());
    } else if (f >= 0) {
        lv_snprintf(b, sizeof b, T(U_W_FIELD), field_name(s.svc, f));
        say(b);
    } else if (!call[0]) {
        say(T(U_W_CALL));
    } else if (ls_rec_logins_state() < 0) {
        say(T(CARD_ERROR));
    } else if (ls_rec_logins_state()) {
        ls_ask(T(SEAL_NEW), on_first);  /* the first login: a passphrase for all that come */
    } else {
        ls_ask(T(U_PHRASE), go_save);
    }
}

static void build_login(void)
{
    char b[LANG_LINE_MAX + 64], call[sizeof ((struct settings *)0)->ft8_call + 1];
    int y = ls_top() + 24, size, well;

    lv_snprintf(b, sizeof b, T(U_LOGIN_TITLE), name_of(s.svc));
    ls_title(b, 0);
    for (int f = 0; f < LCF_N; f++) {
        lv_obj_t *k;
        int n;

        if (!ls_creds_asks(s.svc, f))
            continue;
        n = (int)strlen(ls_creds_field(ls_rec_draft(), f, &size));
        k = ls_key(2, y, LS_KEY_X - 8, 24, "", on_field, (void *)(intptr_t)f);
        lv_obj_align(ui_text(k, &ui_font_semi_12, UI_FG, field_name(s.svc, f)), LV_ALIGN_LEFT_MID, 4, 0);
        if (n)
            lv_snprintf(b, sizeof b, T(U_SET), n);
        else
            lv_snprintf(b, sizeof b, "%s", T(U_EMPTY));
        lv_obj_align(ui_text(k, &ui_font_semi_12, n ? UI_FG : UI_DIM, b), LV_ALIGN_LEFT_MID, 164, 0);
        y += 27;
    }
    y = ls_why_line(y + 1, LS_LEFT_W);
    if (s.said) {
        const char *t = end_text(s.svc, &well);

        y = ls_para(4, y, LS_LEFT_W, &ui_font_semi_12, well ? UI_FG : UI_AMBER, t);
    }
    y = ls_para(4, y, LS_LEFT_W, &ui_font_semi_10, UI_FG, how_text(s.svc));
    memset(call, 0, sizeof call);
    settings_read(offsetof(struct settings, ft8_call), call, sizeof call - 1);
    lv_snprintf(b, sizeof b, T(U_HOW_SAFE), call[0] ? call : "--");
    ls_para(4, y, LS_LEFT_W, &ui_font_semi_10, UI_DIM, b);
    key(0, T(KEY_SAVE), on_save);
    ls_return_key();
}

void ls_svc_build(int sc)
{
    switch (sc) {
    case SC_SVC_ONE:   build_one();   break;
    case SC_SVC_LIST:  build_held();  break;
    case SC_SVC_LOGIN: build_login(); break;
    default:           build_all();   break;
    }
}

#if SIM
void ls_svc_demo(int kind)
{
    struct ls_cfg *c = ls_send_cfg();

    ls_rec_demo(kind == 32 || kind == 34 ? 2 : 0);
    memset(&s, 0, sizeof s);
    ls_cfg_default(c);
    c->seen_first = 1;
    s.svc = kind == 34 || kind == 37 ? LSVC_WAVELOG : kind == 36 ? LSVC_CLUBLOG : LSVC_QRZ;
    if (kind != 30) {
        c->master = c->on[LSVC_QRZ] = c->on[LSVC_WAVELOG] = 1;
        c->from[LSVC_QRZ] = 20261226;
        c->from[LSVC_WAVELOG] = 1;
    }
    s.said = kind == 32 || kind == 34;
    s.asked = kind == 38;
    if (kind == 34)
        ls_rec_demo_svc(LSVC_WAVELOG);
    if (kind == 37)
        memcpy(ls_rec_draft()->secret, "made up", 7);
    ls_go(kind == 33 || kind == 34 || kind == 36 ? SC_SVC_ONE : kind == 35 ? SC_SVC_LIST :
          kind == 37 || kind == 39 ? SC_SVC_LOGIN : SC_SVC);
}
#endif
