/* LOG SEND's SEND screens (docs/LOGGING_DESIGN.md C3): what is sent and to
 * whom, before the first time; the switches with how many contacts wait; the
 * contacts held and why; the signed files that wait, sent again or marked as
 * uploaded by hand; the signing and sending with STOP. The work is
 * logsend_run.c's, in the worker; all this is the gui task's.
 *
 * The switches are all OFF until the operator turns them on: they are in
 * LOGSEND.CFG on the card, which counts only while the radio's own settings
 * have the same tag (settings.h logsend_set), a new one at every change. A
 * card put into another radio, an older copy of it, or a reset, is OFF again.
 * One byte is what the settings have for it: another radio that has a tag of
 * its own takes a strange card's for it once in 255. */
#include "FreeRTOS.h"
#include "task.h"
#include "cert_logic.h"
#include "fat.h"
#include "kit_guard.h"
#include "kit_page.h"
#include "kit_wifi.h"
#include "lib.h"
#include "logsend_in.h"
#include "logsend_job.h"
#include "logsend_rec.h"
#include "logsend_run.h"
#include "logsend_send.h"
#include "popup.h"
#include "sd_paths.h"
#include "settings.h"
#include "theme.h"

static struct {
    struct ls_cfg cfg;
    volatile int on;                    /* the master and LoTW both, for the console */
    int have_cfg;
    enum { AT_NOTHING, AT_LOOK, AT_SIGN, AT_SEND, AT_AGAIN, AT_MARK, AT_LINK, AT_REC, AT_REC_LOOK } at;
    int only_sign;                      /* SIGN TO CARD: nothing is sent after it */
    volatile int stopped;               /* STOP, or given up: until the operator's next touch that starts something */
    char said[4 * LANG_LINE_MAX + 160]; /* how the last SEND ended, until the next */
    int offer;                          /* ... and SET's Root certificates, OFF, may be why: the key to it */
    volatile int link_asked;            /* the console's */
    int said_well;
    int from;                           /* the list's first line */
    int file_from, pick;                /* FILES: its first line, the one touched */
    int asked_mark;                     /* MARK AS SENT touched once: a second does it */
    lv_obj_t *line;                     /* SC_SENDING's, SC_SEND's while it reads */
    int line_phase;
    uint32_t line_done;
} s;

/* ---- the switches ---- */

static uint32_t raw[512 / 4];

static void c_cfg_load(void *arg)
{
    uint32_t dir, cl, size;

    (void)arg;
    if (!sdp_find(SDP_CONFIG, LOGSEND_CFG_FILE, &dir, &cl, &size) && size && size <= sizeof raw &&
        !fat_load(cl, size, (uint8_t *)raw, sizeof raw))
        ls_cfg_parse((const uint8_t *)raw, size, &s.cfg);
}

static void c_cfg_save(void *arg)
{
    uint32_t dir;
    int n = ls_cfg_write(&s.cfg, (uint8_t *)raw, sizeof raw);

    *(int *)arg = n <= 0 || sdp_write_dir(SDP_CONFIG, 0x5D97, 0, &dir) ||
                  fat_done(fat_write(dir, LOGSEND_CFG_FILE, (const uint8_t *)raw, (uint32_t)n, 0x5D97, 0));
}

static void cfg_load(void)
{
    uint8_t set = 0;

    ls_cfg_default(&s.cfg);
    SETTINGS_FIELD(logsend_set, &set);
    if (set) {
        ls_on_card(c_cfg_load, 0);
        if (s.cfg.tag != set)
            ls_cfg_default(&s.cfg);     /* another radio's, or a copy of before */
    }
    s.on = s.cfg.master && s.cfg.on[LSVC_LOTW];
    s.have_cfg = 1;
}

/* no secret, only another than the last: when the touch came decides */
static uint8_t new_tag(void)
{
    uint32_t x = (xTaskGetTickCount() ^ kit_utc() << 12) * 2654435761u;
    uint8_t was = 0, tag = (uint8_t)(x >> 24);

    SETTINGS_FIELD(logsend_set, &was);
    while (!tag || tag == was)
        tag++;
    return tag;
}

static void cfg_save(void)
{
    int bad = 1;

    s.on = s.cfg.master && s.cfg.on[LSVC_LOTW];
    s.cfg.tag = new_tag();
    if (ls_on_card(c_cfg_save, &bad))
        bad = 1;
    if (bad)
        ls_why(T(CARD_ERROR));          /* as shown for now; the next time all OFF, whatever the card says */
    kit_logsend_set(bad ? 0 : s.cfg.tag);
}

int ls_send_on(void)
{
    return s.on;
}

/* ---- going to work ---- */

static struct cert_date today(void)
{
    struct cert_date t = { 0, 0, 0 };
    struct kit_date d;

    if (kit_date(&d) >= KIT_DATE_HELD) {
        t.y = d.y;
        t.m = d.m;
        t.d = d.d;
    }
    return t;
}

/* the operator's touch: a STOP of before is over */
static void begun(void)
{
    s.said[0] = 0;
    s.stopped = 0;
}

/* nothing the worker uses is written while it is at work (one given up may
 * be, at its sums) */
static int start(int what, void (*work)(void))
{
    if (ls_job_busy()) {
        ls_why(ls_busy_why());
        return -1;
    }
    ls_run_with(kit_utc(), today(), s.on);
    ls_rec_with(&s.cfg);
    if (s.stopped)                      /* it came since the last job looked for it: not lost */
        ls_run_stop();
    s.at = what;                        /* before it begins: ls_send_signing() */
    if (ls_work(work)) {
        s.at = AT_NOTHING;
        return -1;
    }
    s.line_phase = -1;
    return 0;
}

int ls_send_signing(void) { return s.at == AT_SIGN || ls_rec_reading(); }

struct ls_cfg *ls_send_cfg(void) { return &s.cfg; }
void ls_send_cfg_save(void) { cfg_save(); }
void ls_send_begun(void) { begun(); }
int ls_send_rec(void (*work)(void), int look) { return start(look ? AT_REC_LOOK : AT_REC, work); }

static void look(void)
{
    if (start(AT_LOOK, ls_run_look))
        s.at = AT_NOTHING;
}

void ls_send_look(void)
{
    begun();
    look();
}

void ls_send_enter(void)
{
    cfg_load();
    begun();
    if (!s.cfg.seen_first) {
        ls_go(SC_SEND_FIRST);
        return;
    }
    look();
    ls_go(SC_SEND);
}

static void on_got_it(lv_event_t *e)
{
    (void)e;
    s.cfg.seen_first = 1;
    begun();
    cfg_save();
    look();
    ls_go(SC_SEND);
}

static void say(const char *t, int well)
{
    lv_snprintf(s.said, sizeof s.said, "%s", t);
    s.said_well = well;
    s.offer = 0;
}

/* why a touch does nothing while the worker is busy */
static const char *wait_why(void)
{
    return ls_job_dead() ? ls_busy_why() : T(S_WAIT);
}

static void on_phrase(const char *text)
{
    if (ls_job_busy()) {                /* the worker's: not written while it is at work */
        say(wait_why(), 0);
        ls_go(SC_SEND);
        return;
    }
    s.stopped = 0;
    ls_run_pass(text);
    if (start(AT_SIGN, ls_run_sign)) {
        ls_run_wipe();
        ls_go(SC_SEND);
        return;
    }
    ls_go(SC_SENDING);
}

static void go_send(void (*work)(void))
{
    if (start(AT_SEND, work))
        ls_go(SC_SEND);
    else
        ls_go(SC_SENDING);
}

/* why nothing can be sent now, whatever waits; 0: it can */
static const char *not_now(void)
{
    struct kit_net net;

    kit_net_get(&net);
    return !s.on ? T(S_OFF) : !net.on || !net.joined ? T(NEED_WIFI) : !kit_utc() ? T(S_NO_TIME) : 0;
}

static void ask_phrase(int only_sign)
{
    char b[80];

    s.only_sign = only_sign;
    lv_snprintf(b, sizeof b, T(S_PHRASE), ls_view()->call);
    ls_ask(b, on_phrase);
}

static void on_send(lv_event_t *e)
{
    const struct ls_view *v = ls_view();

    (void)e;
    begun();
    if (ls_job_busy())
        say(wait_why(), 0);
    else if (!s.on)
        say(T(S_OFF), 0);
    else if (v->state == LSV_NO_LOG && !v->signed_files && !v->due)
        ;                               /* the page says so already */
    else if (v->state != LSV_READY && v->state != LSV_NO_LOG)
        say(T(S_NO_LOOK), 0);
    else if (!v->waiting && !v->due && !v->signed_files)
        say(v->later ? T(S_LATER) : T(NOTHING), 0);
    else if (not_now())
        say(not_now(), 0);
    else if (v->signed_files || !v->waiting) {
        go_send(ls_run_send);
        return;
    } else if (v->test) {
        say(T(S_TEST), 0);
    } else {
        ask_phrase(0);
        return;
    }
    ls_again();
}

/* SIGN TO CARD: no network and no switch, for nothing is sent */
static void on_sign(lv_event_t *e)
{
    const struct ls_view *v = ls_view();

    (void)e;
    begun();
    if (ls_job_busy())
        say(wait_why(), 0);
    else if (v->state == LSV_NO_LOG)
        ;
    else if (v->state != LSV_READY)
        say(T(S_NO_LOOK), 0);
    else if (!v->waiting)
        say(T(NOTHING), 0);
    else if (!kit_utc())
        say(T(S_NO_TIME), 0);
    else {
        ask_phrase(1);
        return;
    }
    ls_again();
}

/* why there is no link, with the module's own number, and what SET's Root
 * certificates has to do with it */
static void link_text(char *b, int size, const struct ls_link *l)
{
    static const uint16_t why[] = {
        0, STR_LOGSEND_L_NET, STR_LOGSEND_L_HOST, STR_LOGSEND_L_REFUSED, STR_LOGSEND_L_LATE, STR_LOGSEND_L_MEM,
        STR_LOGSEND_L_ROOT, STR_LOGSEND_L_FILE, STR_LOGSEND_L_LIST, STR_LOGSEND_L_SIGNER, STR_LOGSEND_L_DATE,
        STR_LOGSEND_L_NAME, STR_LOGSEND_L_REVOKED, STR_LOGSEND_L_TLS,
    };
    int n = (int)strlen(b), root = l->why >= LSL_ROOT && l->why <= LSL_SIGNER;

    if (!l->why || l->why >= sizeof why / sizeof why[0])
        return;
    lv_snprintf(b + n, (uint32_t)(size - n), " ");
    n += n < size - 1;
    lv_snprintf(b + n, (uint32_t)(size - n), T(L_ERR), tr_id(why[l->why]), l->err);
    n = (int)strlen(b);
    if (root && l->roots == LSR_OFF)
        lv_snprintf(b + n, (uint32_t)(size - n), " %s", T(L_ROOTS_OFF));
    if (root && l->roots == LSR_NOT) {
        lv_snprintf(b + n, (uint32_t)(size - n), " ");
        n += n < size - 1;
        lv_snprintf(b + n, (uint32_t)(size - n), T(L_ROOTS_NOT), l->roots_err);
    }
}

void ls_send_link_text(char *b, int size, const struct ls_link *l) { link_text(b, size, l); }

static const char *end_text(const struct ls_end *r)
{
    static char b[3 * LANG_LINE_MAX + 160];
    const char *t;

    switch (r->why) {
    case LSE_SIGNED:
        lv_snprintf(b, sizeof b, T(E_SIGNED), r->signed_);
        return b;
    case LSE_GONE:
        lv_snprintf(b, sizeof b, T(E_GONE), r->file);
        return b;
    case LSE_CHANGED:
        lv_snprintf(b, sizeof b, T(E_CHANGED), r->file);
        return b;
    case LSE_TEST_FILE:
        lv_snprintf(b, sizeof b, T(E_TEST_FILE), r->file);
        return b;
    case LSE_TEST: {
        char dir[40];

        sdp_path(SDP_LOGS, SDP_AT_WRITE, dir, sizeof dir);
        lv_snprintf(b, sizeof b, T(E_TEST), r->signed_, dir, SDP_D_TQ8, r->file);
        return b;
    }
    case LSE_DONE:
        lv_snprintf(b, sizeof b, T(E_DONE), r->taken);
        return b;
    case LSE_REFUSED:
        lv_snprintf(b, sizeof b, T(E_REFUSED), r->words);
        return b;
    case LSE_DOUBT:
        lv_snprintf(b, sizeof b, T(E_DOUBT), r->words);
        return b;
    case LSE_PASS:        t = T(E_PASS); break;
    case LSE_KEY:         t = T(E_KEY); break;
    case LSE_STOPPED:     t = T(E_STOPPED); break;
    case LSE_NO_NET:
    case LSE_NOT_CHECKED:
    case LSE_NO_LINK:
        lv_snprintf(b, sizeof b, "%s", r->why == LSE_NO_NET ? T(E_NO_NET) : r->why == LSE_NO_LINK ? T(E_NO_LINK) : T(E_NOT_CHECKED));
        link_text(b, sizeof b, &r->link);
        return b;
    case LSE_LINK:
        lv_snprintf(b, sizeof b, "%s %s", T(E_LINK), r->link.ours ? T(E_LINK_OURS) : T(E_LINK_OWN));
        return b;
    case LSE_DAY:         t = T(E_DAY); break;
    case LSE_MARKED:      t = T(E_MARKED); break;
    case LSE_ANEW:        t = T(E_ANEW); break;
    case LSE_FULL:        t = T(E_FULL); break;
    case LSE_OFF:         t = T(S_OFF); break;
    default:              t = T(E_CARD); break;
    }
    return t;
}

/* and where the file is that was signed and did not go: it is as good
 * uploaded from a PC */
static void say_end(const struct ls_end *r)
{
    int n, files = ls_view()->signed_files;
    char dir[40];

    say(end_text(r), r->why == LSE_DONE || r->why == LSE_SIGNED || r->why == LSE_MARKED || r->why == LSE_ANEW ||
        r->why == LSE_LINK);
    s.offer = r->link.why >= LSL_ROOT && r->link.why <= LSL_SIGNER && r->link.roots == LSR_OFF;
    if (!r->file[0] || r->why == LSE_GONE || r->why == LSE_CHANGED || r->why == LSE_TEST || r->why == LSE_TEST_FILE)
        return;
    sdp_path(SDP_LOGS, SDP_AT_WRITE, dir, sizeof dir);
    n = (int)strlen(s.said);
    lv_snprintf(s.said + n, sizeof s.said - (unsigned)n, " ");
    n += n < (int)sizeof s.said - 1;
    if (files > 1)
        lv_snprintf(s.said + n, sizeof s.said - (unsigned)n, T(E_WHERE_N), files, dir, SDP_D_TQ8, r->file);
    else
        lv_snprintf(s.said + n, sizeof s.said - (unsigned)n, T(E_WHERE), dir, SDP_D_TQ8, r->file);
}

void ls_send_over(int dropped)
{
    const struct ls_end *r = ls_end();
    int was = s.at;

    s.at = AT_NOTHING;
    if (was == AT_REC || was == AT_REC_LOOK) {
        s.stopped = 0;
        ls_svc_over(was == AT_REC_LOOK, dropped);
        return;
    }
    if (dropped)
        return;
    if (was == AT_LOOK) {
        ls_again();
        return;
    }
    if (was == AT_SIGN && r->why == LSE_SIGNED && !s.only_sign) {
        struct ls_end e = *r;

        if (!s.stopped) {
            go_send(ls_run_send);
            return;
        }
        e.why = LSE_STOPPED;            /* STOP after the last contact was signed: its file stays SIGNED */
        say_end(&e);
    } else if (was != AT_AGAIN || r->why != LSE_NONE) {
        say_end(r);
    }
    s.stopped = 0;                      /* said: the look at the log is a new thing */
    look();                             /* how it stands now */
    ls_go(s.cfg.seen_first ? SC_SEND : SC_SEND_FIRST);      /* (the console's CHECK LINK comes before it) */
}

/* CHECK LINK: no switch needs to be ON, for nothing is sent */
void ls_send_link(void)
{
    struct kit_net net;

    if (!s.have_cfg)
        cfg_load();
    begun();
    kit_net_get(&net);
    if (ls_job_busy())
        say(wait_why(), 0);
    else if (!net.on || !net.joined)
        say(T(L_NEED_WIFI), 0);
    else if (!kit_utc())
        say(T(S_NO_TIME), 0);
    else if (!start(AT_LINK, ls_run_link)) {
        ls_go(SC_SENDING);
        return;
    }
    ls_go(s.cfg.seen_first ? SC_SEND : SC_SEND_FIRST);
}

static void on_link(lv_event_t *e)
{
    (void)e;
    ls_send_link();
}

void ls_send_ask_link(void) { s.link_asked = 1; }
int ls_send_link_asked(void)
{
    int asked = s.link_asked;

    s.link_asked = 0;
    return asked;
}

/* ShackBox's SET > WLAN Set, with the Root certificates row: this app ends */
static void on_wlan(lv_event_t *e)
{
    (void)e;
    if (!ls_job_busy())
        kit_page_wlan_set();
}

void ls_send_stop(void)
{
    s.stopped = 1;
    ls_run_stop();
    if (!ls_job_busy())
        ls_run_wipe();
}

/* ---- the screens ---- */

static void build_first(void)
{
    int y = ls_top() + 24;

    ls_title(T(FIRST_TITLE), 0);
    y = ls_para(4, y, LS_LEFT_W, &ui_font_semi_12, UI_FG, T(FIRST_1));
    y = ls_para(4, y, LS_LEFT_W, &ui_font_semi_10, UI_DIM, T(FIRST_2));
    y = ls_para(4, y, LS_LEFT_W, &ui_font_semi_10, UI_AMBER, T(FIRST_3));
    ls_para(4, y, LS_LEFT_W, &ui_font_semi_12, UI_FG, T(FIRST_4));
    ls_key(LS_KEY_X, ls_top() + 2, LS_KEY_W, LS_KEY_H, T(GOTIT), on_got_it, 0);
    ls_return_key();
}

enum { SW_MASTER, SW_LOTW };

static void on_switch(lv_event_t *e)
{
    s.said[0] = 0;
    if ((int)(intptr_t)lv_event_get_user_data(e) == SW_MASTER)
        s.cfg.master = !s.cfg.master;
    else
        s.cfg.on[LSVC_LOTW] = !s.cfg.on[LSVC_LOTW];
    cfg_save();
    ls_again();
}

static int switch_row(int y, int which, const char *name, int on, const char *more)
{
    lv_obj_t *k = ls_key(2, y, LS_KEY_X - 8, 21, "", on_switch, (void *)(intptr_t)which);

    lv_obj_align(ui_text(k, &ui_font_semi_12, UI_FG, name), LV_ALIGN_LEFT_MID, 4, 0);
    lv_obj_align(ui_text(k, &ui_font_semi_12, on ? UI_FG : UI_DIM, on ? T(ON) : T(OFF)), LV_ALIGN_LEFT_MID, 138, 0);
    lv_obj_align(ui_text(k, &ui_font_semi_10, UI_DIM, more), LV_ALIGN_LEFT_MID, 178, 0);
    return y + 23;
}

static void on_others(lv_event_t *e)
{
    (void)e;
    if (s.at != AT_NOTHING || ls_job_busy()) {
        ls_why(wait_why());
        ls_again();
        return;
    }
    ls_svc_enter();
}

static const char *look_text(int state)
{
    switch (state) {
    case LSV_NO_LOG:  return T(NOTHING);
    case LSV_NO_MEM:  return T(V_NO_MEM);
    case LSV_CARD:    return T(CARD_ERROR);
    case LSV_STOPPED: return T(V_STOPPED);
    default:          return "";
    }
}

static void on_list(lv_event_t *e)
{
    (void)e;
    if (s.at != AT_NOTHING)
        return;                         /* the worker writes the list now */
    s.from = 0;
    ls_go(SC_SEND_LIST);
}

static void on_files(lv_event_t *e)
{
    (void)e;
    if (s.at != AT_NOTHING)
        return;
    s.file_from = s.pick = s.asked_mark = 0;
    ls_go(SC_SEND_FILES);
}

static void build_send(void)
{
    const struct ls_view *v = ls_view();
    char b[LANG_LINE_MAX + 96];
    int y = ls_top() + 22, k = ls_top() + 2, kh = LS_KEY_H, step = LS_KEY_H + LS_KEY_GAP;
    int files = v->files && s.at == AT_NOTHING, offer = s.said[0] && s.offer;

    ls_title(T(SEND_TITLE), 0);
    y = switch_row(y, SW_MASTER, T(MASTER), s.cfg.master, s.cfg.master ? "" : T(ST_MASTER_OFF));
    y = switch_row(y, SW_LOTW, "LoTW", s.cfg.on[LSVC_LOTW], T(ST_LOTW));
    {
        lv_obj_t *k = ls_key(2, y, LS_KEY_X - 8, 21, "", on_others, 0);

        lv_obj_align(ui_text(k, &ui_font_semi_12, UI_FG, T(U_ROW)), LV_ALIGN_LEFT_MID, 4, 0);
        lv_obj_align(ui_text(k, &ui_font_semi_12, UI_FG, ">"), LV_ALIGN_RIGHT_MID, -6, 0);
        y += 25;
    }
    s.line = 0;
    if (s.at == AT_LOOK) {
        s.line = ui_text(ls_root(), &ui_font_semi_12, UI_FG, T(P_LOG));
        lv_obj_set_pos(s.line, 4, y);
        y += 18;
    } else if (v->state != LSV_READY) {
        y = ls_para(4, y, LS_LEFT_W, &ui_font_semi_12, UI_AMBER, look_text(v->state));
    } else {
        lv_snprintf(b, sizeof b, T(COUNTS), v->waiting, v->signed_, v->doubt, v->taken, v->byhand, v->refused, v->held);
        y = ls_para(4, y, LS_LEFT_W, &ui_font_semi_12, UI_FG, b);
        if (v->others) {
            lv_snprintf(b, sizeof b, T(OTHERS), v->call, v->others);
            y = ls_para(4, y, LS_LEFT_W, &ui_font_semi_10, UI_DIM, b);
        }
        if (v->test && !s.said[0])
            y = ls_para(4, y, LS_LEFT_W, &ui_font_semi_10, UI_AMBER, T(S_TEST));
    }
    y = ls_why_line(y, LS_LEFT_W);
    if (s.said[0])
        ls_para(4, y, LS_LEFT_W, &ui_font_semi_12, s.said_well ? UI_FG : UI_AMBER, s.said);
    if (files && offer)                 /* six: closer, so that the last is not under the return key */
        kh = 26, step = 30;
    ls_key(LS_KEY_X, k, LS_KEY_W, kh, T(SEND_KEY), on_send, 0);
    ls_key(LS_KEY_X, k += step, LS_KEY_W, kh, T(VIEW_KEY), on_list, 0);
    ls_key(LS_KEY_X, k += step, LS_KEY_W, kh, T(SIGN_KEY), on_sign, 0);
    ls_key(LS_KEY_X, k += step, LS_KEY_W, kh, T(KEY_LINK), on_link, 0);
    if (files)
        ls_key(LS_KEY_X, k += step, LS_KEY_W, kh, T(FILES_KEY), on_files, 0);
    if (offer)
        ls_key(LS_KEY_X, k += step, LS_KEY_W, kh, T(KEY_WLAN), on_wlan, 0);
    ls_return_key();
}

static const char *held_text(int why)
{
    switch (why) {
    case LSH_TIME_UNCHECKED: return T(H_TIME);
    case LSH_NO_CERT:        return T(H_NOCERT);
    case LSH_RPT:            return T(H_RPT);
    case LSH_INTERNET:       return T(H_NET);
    case LSH_ECHO:           return T(H_ECHO);
    case LSH_IRLP:           return T(H_IRLP);
    case LSH_CERT_ENDED:     return T(H_ENDED);
    case LSH_NO_MODE:        return T(H_MODE);
    case LSH_NO_PLACE:       return T(H_PLACE);
    case LSH_NO_DER:         return T(H_DER);
    case LS_WHY_REFUSED:     return T(H_REFUSED);
    default:                 return T(H_BADADIF);
    }
}

#define LINES 9
static void on_more(lv_event_t *e)
{
    (void)e;
    s.from = s.from + LINES < ls_view()->listed ? s.from + LINES : 0;
    ls_again();
}

static void on_again(lv_event_t *e)
{
    (void)e;
    s.stopped = 0;
    if (start(AT_AGAIN, ls_run_again)) {
        ls_again();
        return;
    }
    s.said[0] = 0;
    ls_go(SC_SEND);
}

/* the held and the refused, the newest first */
static void build_list(void)
{
    const struct ls_view *v = ls_view();
    int y = ls_top() + 24, again = v->refused || v->later;

    ls_title(T(WAIT_TITLE), 0);
    y = ls_why_line(y, LS_LEFT_W);
    if (!v->listed)
        y = ls_para(4, y, LS_LEFT_W, &ui_font_semi_12, UI_DIM, T(LIST_EMPTY));
    for (int i = s.from; i < v->listed && i < s.from + LINES && y < UI_PAGE_RETURN_Y + 20; i++, y += 16) {
        int k = v->listed - 1 - i;

        ls_text(4, y, &ui_font_semi_12, UI_FG, v->list[k].call);
        ls_text(92, y + 1, &ui_font_semi_10, UI_DIM, v->list[k].date);
        ls_text(158, y + 1, &ui_font_semi_10, v->list[k].why == LS_WHY_REFUSED ? UI_AMBER : UI_DIM,
                held_text(v->list[k].why));
    }
    if (again)
        ls_para(4, y + 2, LS_LEFT_W, &ui_font_semi_10, UI_DIM, T(AGAIN_WHAT));
    if (v->listed > LINES)
        ls_key(LS_KEY_X, ls_top() + 2, LS_KEY_W, LS_KEY_H, T(KEY_MORE), on_more, 0);
    if (again)
        ls_key(LS_KEY_X, ls_top() + 2 + LS_KEY_H + LS_KEY_GAP, LS_KEY_W, LS_KEY_H, T(KEY_AGAIN), on_again, 0);
    ls_return_key();
}

/* ---- FILES: those signed and not sent, and those with no answer ---- */

#define FILE_LINES 6
static void on_file(lv_event_t *e)
{
    s.pick = (int)(intptr_t)lv_event_get_user_data(e);
    s.asked_mark = 0;
    ls_again();
}

static void on_more_files(lv_event_t *e)
{
    (void)e;
    s.file_from = s.file_from + FILE_LINES < ls_view()->files ? s.file_from + FILE_LINES : 0;
    s.pick = s.file_from;
    s.asked_mark = 0;
    ls_again();
}

static void on_file_again(lv_event_t *e)
{
    const char *no = not_now();

    (void)e;
    if (s.pick >= ls_view()->files || ls_job_busy())
        return;
    begun();
    if (no) {
        say(no, 0);
        ls_go(SC_SEND);
        return;
    }
    s.only_sign = 0;
    ls_run_pick(ls_view()->file[s.pick].name);
    go_send(ls_run_one);
}

static void on_file_put(void (*work)(void))
{
    s.asked_mark = 0;
    begun();
    ls_run_pick(ls_view()->file[s.pick].name);
    if (start(AT_MARK, work))
        ls_again();
    else
        ls_go(SC_SEND);
}

static void on_file_anew(lv_event_t *e)
{
    (void)e;
    if (s.pick < ls_view()->files && !ls_job_busy())
        on_file_put(ls_run_anew);
}

static void on_mark(lv_event_t *e)
{
    (void)e;
    if (s.pick >= ls_view()->files || ls_job_busy())
        return;
    if (!s.asked_mark) {
        s.asked_mark = 1;
        ls_again();
        return;
    }
    on_file_put(ls_run_mark);
}

static void build_files(void)
{
    const struct ls_view *v = ls_view();
    char b[LANG_LINE_MAX + 64], dir[40];
    int y = ls_top() + 24, k = ls_top() + 2, i;

    ls_title(T(FILES_TITLE), 0);
    for (i = s.file_from; i < v->files && i < s.file_from + FILE_LINES; i++, y += 22) {
        lv_obj_t *o = ls_key(2, y, LS_KEY_X - 8, 20, "", on_file, (void *)(intptr_t)i);

        lv_obj_align(ui_text(o, &ui_font_semi_12, i == s.pick ? UI_AMBER : UI_FG, v->file[i].name), LV_ALIGN_LEFT_MID, 4, 0);
        lv_snprintf(b, sizeof b, T(FILE_N), v->file[i].n);
        lv_obj_align(ui_text(o, &ui_font_semi_10, UI_DIM, b), LV_ALIGN_LEFT_MID, 118, 0);
        lv_obj_align(ui_text(o, &ui_font_semi_10, v->file[i].gone ? UI_AMBER : UI_DIM,
                             v->file[i].gone ? T(FILE_GONE) : v->file[i].sent ? T(FILE_DOUBT) : T(FILE_SIGNED)),
                     LV_ALIGN_LEFT_MID, 212, 0);
    }
    y += 4;
    if (s.asked_mark && s.pick < v->files) {
        lv_snprintf(b, sizeof b, T(MARK_ASK), v->file[s.pick].name, v->file[s.pick].n);
        ls_para(4, y, LS_LEFT_W, &ui_font_semi_12, UI_AMBER, b);
    } else {
        sdp_path(SDP_LOGS, SDP_AT_WRITE, dir, sizeof dir);
        lv_snprintf(b, sizeof b, T(FILES_HOW), dir, SDP_D_TQ8);
        ls_para(4, y, LS_LEFT_W, &ui_font_semi_10, UI_DIM, b);
    }
    if (v->files) {
        int gone = v->file[s.pick].gone;

        ls_key(LS_KEY_X, k, LS_KEY_W, LS_KEY_H, gone ? T(KEY_ANEW) : T(KEY_AGAIN), gone ? on_file_anew : on_file_again, 0);
        ls_key(LS_KEY_X, k += LS_KEY_H + LS_KEY_GAP, LS_KEY_W, LS_KEY_H, s.asked_mark ? T(KEY_MARK_SURE) : T(KEY_MARK),
               on_mark, 0);
    }
    if (v->files > FILE_LINES)
        ls_key(LS_KEY_X, k + LS_KEY_H + LS_KEY_GAP, LS_KEY_W, LS_KEY_H, T(KEY_MORE), on_more_files, 0);
    ls_return_key();
}

static void on_stop(lv_event_t *e)
{
    (void)e;
    ls_send_stop();
}

static void progress(void)
{
    char b[LANG_LINE_MAX + 32];
    uint32_t d, o;
    int p;

    ls_progress(&p, &d, &o);
    if (!s.line || (p == s.line_phase && d == s.line_done))
        return;
    s.line_phase = p;
    s.line_done = d;
    switch (p) {
    case LSP_LOG:
        lv_snprintf(b, sizeof b, "%s %lu %%", T(P_LOG), (unsigned long)(o ? (d > o ? o : d) * 100 / o : 0));
        break;
    case LSP_SIGN:
        lv_snprintf(b, sizeof b, T(P_SIGN), (unsigned long)d, (unsigned long)o);
        break;
    case LSP_SEND:
        lv_snprintf(b, sizeof b, T(P_SEND), (unsigned long)d, (unsigned long)o);
        break;
    case LSP_REC:
        lv_snprintf(b, sizeof b, T(P_REC), (unsigned long)d, (unsigned long)o);
        break;
    default:
        lv_snprintf(b, sizeof b, "%s", p == LSP_OPEN ? T(P_OPEN) : p == LSP_SAVE ? T(P_SAVE) : p == LSP_LINK ? T(P_LINK) : T(P_ANSWER));
        break;
    }
    lv_label_set_text(s.line, b);
}

static void build_sending(void)
{
    int y = ls_top() + 30, sign = s.at == AT_SIGN && s.only_sign, link = s.at == AT_LINK, rec = s.at == AT_REC;

    ls_title(rec ? T(U_SENDING) : link ? T(LINK_TITLE) : sign ? T(SIGNING) : T(SENDING), 0);
    s.line = ui_text(ls_root(), &ui_font_semi_14, UI_FG, "");
    lv_obj_set_pos(s.line, 4, y);
    s.line_phase = -1;
    progress();
    ls_para(4, y + 28, LS_LEFT_W, &ui_font_semi_10, UI_DIM, rec ? T(U_SENDING_HOW) : link ? T(LINK_HOW) : sign ? T(SIGNING_HOW) : T(SENDING_HOW));
    ls_key(LS_KEY_X, ls_top() + 2, LS_KEY_W, LS_KEY_H, T(KEY_STOP), on_stop, 0);
}

void ls_send_build(int sc)
{
    s.line = 0;
    switch (sc) {
    case SC_SEND_FIRST: build_first();   break;
    case SC_SEND_LIST:  build_list();    break;
    case SC_SEND_FILES: build_files();   break;
    case SC_SENDING:    build_sending(); break;
    default:            build_send();    break;
    }
}

void ls_send_update(int sc)
{
    if ((sc == SC_SENDING || sc == SC_SEND) && s.at != AT_NOTHING)
        progress();
}

#if SIM
void ls_send_demo(int kind)
{
    ls_run_demo(kind == 13 || kind == 16);
    ls_cfg_default(&s.cfg);
    s.said[0] = 0;
    s.at = AT_NOTHING;
    s.from = s.file_from = 0;
    s.pick = 2;
    s.asked_mark = kind == 15;
    s.only_sign = kind == 16;
    s.cfg.master = s.cfg.on[LSVC_LOTW] = kind == 11 || kind == 17;
    s.cfg.seen_first = 1;
    if (kind == 11)
        say(end_text(&(struct ls_end){ .why = LSE_REFUSED, .words = "Certificate not known here" }), 0);
    if (kind == 17) {
        struct ls_end e = { .why = LSE_NOT_CHECKED, .link = { LSL_ROOT, 0, LSR_OFF, -453, 0 } };

        memcpy(e.file, ls_view()->file[2].name, sizeof e.file);
        say_end(&e);
    }
    if (kind == 13 || kind == 16)
        s.at = AT_SIGN;
    if (kind == 18) {
        s.at = AT_LINK;
        ls_run_demo(2);
    }
    if (kind == 23 || kind == 24) {
        struct ls_end e = { .why = kind == 23 ? LSE_TEST : LSE_CHANGED, .signed_ = 137, .files = 2 };

        ls_run_demo(kind == 23 ? 3 : 0);
        memcpy(e.file, ls_view()->file[2].name, sizeof e.file);
        if (kind == 23)
            e.file[0] = 'X';
        say_end(&e);
    }
    if (kind >= 19 && kind <= 22) {
        static const struct ls_end e[] = {
            { .why = LSE_LINK, .link = { LSL_OK, 1, LSR_THERE, 0, 0 } },
            { .why = LSE_NO_LINK, .link = { LSL_LIST, 1, LSR_THERE, -468, 0 } },
            { .why = LSE_NO_LINK, .link = { LSL_ROOT, 0, LSR_OFF, -453, 0 } },
            { .why = LSE_NO_LINK, .link = { LSL_ROOT, 0, LSR_NOT, -453, -10322 } },
        };

        say_end(&e[(kind - 19) % 4]);
    }
    ls_go(kind == 10 ? SC_SEND_FIRST : kind == 12 ? SC_SEND_LIST : kind == 13 || kind == 16 || kind == 18 ? SC_SENDING :
          kind == 14 || kind == 15 ? SC_SEND_FILES : SC_SEND);
}
#endif
