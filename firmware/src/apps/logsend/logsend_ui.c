/* LOG SEND: the CERTIFICATES screens. See logsend_ui.h. One page root, a
 * small screen state machine (rebuilt on each change); the list reads the
 * card store, LOAD NEW walks B5.4's steps. The words are ui/lang/en.txt's
 * and ja.txt's (LOGSEND_*). Nothing here keys or tunes; the sending to
 * LoTW is logsend_sendui.c's.
 *
 * Which task does what (logsend_job.h): the screens here, in the gui task;
 * every file on the card in the remote task; the .p12's reader, the sealing
 * and the wait for random numbers in the app's own.
 *
 * The secrets (the two passphrases, the .p12, the half of a passphrase typed
 * once) are in @u alone, and gone on every way out: DONE, the return key,
 * EXIT, MENU, an error, five minutes without a touch, the card taken out,
 * the microphone's key pressed, POWER, "exit" and "restart" of the console
 * (wipe_flow, abandon, logsend_ui_forget); those of the sending are
 * logsend_run.c's, and go the same ways. */
#define LOG_TAG "logsend"
#include "FreeRTOS.h"
#include "task.h"

#include "app_kit.h"
#include "cert_flow.h"
#include "cert_logic.h"
#include "cert_store.h"
#include "cert_web.h"
#include "entry.h"
#include "fat.h"
#include "fat_wipe.h"
#include "kit_guard.h"
#include "kit_page.h"
#include "kit_random.h"
#include "kit_wifi.h"
#include "lib.h"
#include "log.h"
#include "logsend_in.h"
#include "logsend_job.h"
#include "logsend_load.h"
#include "logsend_run.h"
#include "logsend_tq8.h"
#include "logsend_ui.h"
#include "popup.h"
#include "sd_paths.h"
#include "secret_kbd.h"
#include "settings.h"
#include "shackbox_tq8.h"
#include "tcp_stream.h"
#include "theme.h"

#define KEY_X   LS_KEY_X
#define KEY_W   LS_KEY_W
#define KEY_H   LS_KEY_H
#define KEY_GAP LS_KEY_GAP

enum { JOB_NONE, JOB_LOOK, JOB_FIELDS, JOB_SEAL, JOB_SEND };    /* the worker's */

/* a text of the language file with its values in it: whole, however long the
 * translation (the DONE screen's question was cut in Japanese, 2026-12-26) */
#define TEXT_MAX (LANG_LINE_MAX + 64)
#define CARD_FILES_MAX 24               /* the most card files the finder lists */
#define SEAL_CAP       2048             /* the sealed key fits the card slot (cert_store_card CS_ZCAP) */
#define PHRASE_MIN     12               /* a passphrase's least (B5.4 step 6) */
#define PIN_MIN        6

static struct {
    lv_obj_t *root;
    int kept;                           /* the root's first children: the page's title line */
    int top;
    void (*exit)(void);
    int sc;
    volatile int built;
    struct cert_io io;                  /* the remote task's: ls_on_card() */
    int dead_said;                      /* the screen is drawn since the worker was ended by force */
    const char *why, *why_now;          /* ls_why(): for the next screen, and this one's */

    /* the list: a few small files, read whole on entry */
    struct cert_rec recs[CERT_SLOTS];
    int used[CERT_SLOTS];
    int n;
    int list_err;

    int detail_slot;                    /* the certificate SC_DETAIL shows */
    int detail_confirm;                 /* REMOVE tapped once: a second deletes */

    /* the LOAD flow (B5.4 steps 2..6): the one candidate file, its fields and
     * the two passphrases live here; every way out wipes them. */
    struct logsend_load load;
    int look_msg;                       /* a CERT_MSG_* when SC_LOOK found a wrong file */
    uint32_t step_ms;                   /* the last step on: the five minutes run from it, or a touch */
    enum kit_date_src date_src;         /* CONFIRM's date, as drawn */

    /* the card file finder (SC_CARD) */
    struct {
        char name[16];                  /* 8.3 name */
        uint32_t dir;                   /* its directory cluster */
        uint32_t size;
    } files[CARD_FILES_MAX];
    int n_files;
    int picked;                         /* the one loaded (its folder, for DELETE) */

    /* SC_SEAL: the method and the first passphrase while the second is typed */
    int seal_method;                    /* enum LS_SEAL_* */
    char seal_first[LOGSEND_PASS_MAX];  /* the passphrase typed once, awaiting the repeat (SECRET) */
    int pin_warned;                     /* the PIN warning accepted */
    uint8_t sealed[SEAL_CAP];
    int sealed_n;
    uint8_t der[CERT_DER_MAX];          /* the certificate itself, public: Cn.DER */
    int der_n;
    int old_kept;                       /* the one it replaces could not be erased: said on DONE */

    /* the worker (JOB_*) */
    int job, job_r;
    volatile int random_r;              /* KIT_RANDOM_* of the last seal */
    volatile int sums;                  /* it reads the secrets now: they are wiped when it is over */
    volatile int cancel;                /* ... whose result nobody wants any more */

    volatile int card_out;              /* the remote task: the card is gone */
    volatile int forget;                /* another task: everything secret away, now */
} u;

static uint32_t now_ms(void)
{
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

/* ---- small UI helpers (the prop_ui idioms) ---- */

int ls_top(void)
{
    return u.top;
}

lv_obj_t *ls_root(void)
{
    return u.root;
}

lv_obj_t *ls_key(int x, int y, int w, int h, const char *text, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *k = ui_box(u.root, x, y, w, h);
    lv_obj_t *l;

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    if (cb)
        lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, ud);
    if (text[0]) {
        l = ui_text(k, &ui_font_semi_12, UI_FG, text);
        lv_obj_center(l);
    }
    return k;
}

static lv_obj_t *key(int x, int y, int w, int h, const char *text, lv_event_cb_t cb)
{
    return ls_key(x, y, w, h, text, cb, 0);
}

void ls_text(int x, int y, const lv_font_t *f, uint32_t c, const char *t)
{
    lv_obj_set_pos(ui_text(u.root, f, c, t), x, y);
}

static void label(int x, int y, const lv_font_t *f, uint32_t c, const char *t)
{
    lv_obj_t *l = ui_text(u.root, f, c, t);
    lv_obj_set_pos(l, x, y);
}

int ls_para(int x, int y, int w, const lv_font_t *font, uint32_t colour, const char *t)
{
    lv_obj_t *l = ui_text(u.root, font, colour, t);

    lv_obj_set_pos(l, x, y);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(l, w);
    lv_obj_update_layout(l);
    return y + lv_obj_get_height(l) + 3;
}

void ls_title(const char *t, int step)
{
    label(4, u.top + 2, &ui_font_semi_14, UI_FG, t);
    if (step) {
        char b[32];
        lv_obj_t *l;

        lv_snprintf(b, sizeof b, T(STEP), step);
        l = ui_text(u.root, &ui_font_semi_10, UI_DIM, b);
        lv_obj_align(l, LV_ALIGN_TOP_RIGHT, -(LV_HOR_RES - KEY_X + 8), u.top + 5);
    }
}

void ls_why(const char *t)
{
    u.why = t;
}

int ls_why_line(int y, int w)
{
    return u.why_now ? ls_para(4, y, w, &ui_font_semi_12, UI_AMBER, u.why_now) : y;
}

const char *ls_busy_why(void)
{
    return ls_job_dead() ? T(WHY_RESTART) : T(WHY_BUSY);
}

static void return_key(void (*on)(lv_event_t *))
{
    lv_obj_t *k = ui_box(u.root, KEY_X, UI_PAGE_RETURN_Y, KEY_W, UI_POPUP_RETURN_H);
    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, on, LV_EVENT_CLICKED, 0);
    ui_return_icon(k);
}

static void on_return(lv_event_t *e);
void ls_return_key(void)
{
    return_key(on_return);
}

static void go(int sc);
void ls_go(int sc)
{
    go(sc);
}

static void rebuild(void);
static void wipe_flow(void);
static void look_file(void);
static void open_pass(void);

/* the return key / EXIT from screen @sc: where it goes, wiping the load
 * session's secrets whenever it leaves a screen that held the file or a
 * passphrase. Returns the screen to show, or -1 to leave the app. */
static int back_to(int sc)
{
    switch (sc) {
    case SC_LIST:                       return -1;      /* leave the app */
    case SC_WEB:    cert_web_close();   return SC_LOAD;
    case SC_CARD:
    case SC_HELP:                       return SC_LOAD;
    case SC_LOAD:
    case SC_DETAIL:                     return SC_LIST;
    case SC_SEND_LIST:
    case SC_SEND_FILES:                 return SC_SEND;
    case SC_SVC:     ls_send_look();    return SC_SEND;
    case SC_SVC_LOGIN:                  /* what was typed is gone; the worker has none of it while this is there */
        if (!ls_job_busy())
            ls_run_wipe();
        ls_svc_wipe();                  /* fall through */
    case SC_SVC_LIST:                   return SC_SVC_ONE;
    case SC_SVC_ONE:                    return SC_SVC;
    case SC_SENDING: ls_send_stop();    return SC_SENDING;      /* it ends by itself, and says how */
    default:                            wipe_flow(); return SC_LIST;  /* LOOK..WORK: abandon */
    }
}

static void on_return(lv_event_t *e)
{
    int to = back_to(u.sc);

    (void)e;
    if (to < 0) {
        if (u.exit)
            u.exit();
    } else {
        go(to);
    }
}

/* ---- today, for the certificates' dates (C1.5, kit_guard.h) ---- */

/* the date good enough to refuse by, the GPS's; else none (y 0): the
 * design's "dates not checked" */
static struct cert_date today_good(enum kit_date_src *src)
{
    struct kit_date d;
    struct cert_date t = { 0, 0, 0 };
    enum kit_date_src s = kit_date(&d);

    if (s >= KIT_DATE_HELD) {
        t.y = d.y;
        t.m = d.m;
        t.d = d.d;
    }
    if (src)
        *src = s;
    return t;
}

static const char *date_text(char *b, int cap, struct cert_date d)
{
    lv_snprintf(b, (uint32_t)cap, "%04u-%02u-%02u", d.y, d.m, d.d);
    return b;
}

/* ---- the list screen (B5.4 screen 0) ---- */

static void card_list(void *arg)
{
    (void)arg;
    cert_store_tidy(&u.io);             /* a removal the power cut is finished first */
    u.n = logsend_certs(&u.io, u.recs, u.used, 0, &u.list_err);
}

static void read_list(void)
{
    memset(u.used, 0, sizeof u.used);
    u.n = -1;
    ls_on_card(card_list, 0);
}

static const char *row_tail(const struct cert_rec *r, struct cert_date today, char *buf, int cap)
{
    char d[16];

    switch (cert_row_kind(&r->f, today)) {
    case CERT_ROW_DAYS_LEFT: {
        int32_t left = cert_days_to_expiry(&r->f, today);

        if (left < 0)
            lv_snprintf(buf, (uint32_t)cap, T(ROW_ENDED), date_text(d, sizeof d, r->f.valid_to));
        else
            lv_snprintf(buf, (uint32_t)cap, T(ROW_LEFT), (long)left, cert_row_bang(&r->f, today) ? "!" : "");
        break;
    }
    case CERT_ROW_QSO_TO:
        lv_snprintf(buf, (uint32_t)cap, T(ROW_QSOS), date_text(d, sizeof d, r->f.qso_to));
        break;
    default:
        lv_snprintf(buf, (uint32_t)cap, T(ROW_TO), date_text(d, sizeof d, r->f.valid_to));
        break;
    }
    return buf;
}

static void on_load_new(lv_event_t *e)
{
    (void)e;
    go(SC_LOAD);
}

static void on_send(lv_event_t *e)
{
    (void)e;
    ls_send_enter();
}

static void on_row(lv_event_t *e)
{
    int slot = (int)(intptr_t)lv_event_get_user_data(e);

    u.detail_slot = slot;
    u.detail_confirm = 0;
    go(SC_DETAIL);
}

/* a tappable certificate row: the whole strip, the call, the entity and the
 * rest each in a column of its own, the slot in the callback's user data */
static void cert_row(int y, int slot, const char *call, const char *entity, const char *tail)
{
    lv_obj_t *row = ui_box(u.root, 2, y, KEY_X - 8, 18);
    const char *t[3] = { call, entity, tail };
    static const int16_t x[3] = { 4, 116, 210 };

    ui_tile_style(row, UI_TILE_NORMAL);
    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(row, on_row, LV_EVENT_CLICKED, (void *)(intptr_t)slot);
    for (int i = 0; i < 3; i++)
        lv_obj_align(ui_text(row, &ui_font_semi_12, UI_FG, t[i]), LV_ALIGN_LEFT_MID, x[i], 0);
}

static void build_list(void)
{
    struct cert_date today = today_good(0);
    int y = u.top + 24, i;

    label(4, u.top + 2, &ui_font_semi_14, UI_FG, T(LIST_TITLE));

    read_list();
    y = ls_why_line(y, KEY_X - 10);
    if (u.n < 0) {                      /* a card error, or its task did not come round */
        ls_para(4, y, KEY_X - 10, &ui_font_semi_12, UI_AMBER, T(CARD_ERROR));
    } else if (u.n == 0) {
        y = ls_para(4, y + 4, KEY_X - 10, &ui_font_semi_12, UI_DIM, T(LIST_NONE));
        ls_para(4, y, KEY_X - 10, &ui_font_semi_10, UI_DIM, T(LIST_NONE_HOW));
    } else {
        for (i = 0; i < CERT_SLOTS; i++) {
            char entity[48], tail[96];

            if (!u.used[i])
                continue;
            if (u.used[i] == CERT_DAMAGED) {
                lv_snprintf(entity, sizeof entity, "C%d", i);
                cert_row(y, i, entity, "", T(ROW_DAMAGED));
                y += u.why_now ? 18 : 20;
                continue;
            }
            if (u.recs[i].f.issuer_is_arrl)
                row_tail(&u.recs[i], today, tail, sizeof tail);
            else
                lv_snprintf(tail, sizeof tail, "%s", T(ROW_TEST));
            lv_snprintf(entity, sizeof entity, T(ROW_ENTITY), (long)u.recs[i].f.dxcc);
            cert_row(y, i, (const char *)u.recs[i].f.call, entity, tail);
            y += u.why_now ? 18 : 20;
        }
        /* the store full: what to do instead of LOAD NEW (B5.3) */
        ls_para(4, y + 2, KEY_X - 10, &ui_font_semi_10, u.n >= CERT_SLOTS ? UI_AMBER : UI_DIM,
                u.n >= CERT_SLOTS ? T(LIST_FULL) : T(LIST_HINT));
    }
    if (u.n >= 0 && u.n < CERT_SLOTS)
        key(KEY_X, u.top + 2, KEY_W, KEY_H, T(KEY_LOAD_NEW), on_load_new);
    key(KEY_X, u.top + 2 + KEY_H + KEY_GAP, KEY_W, KEY_H, T(SEND_KEY), on_send);
    return_key(on_return);
}

/* ---- one certificate's details, with REMOVE (B5.4 screen 0, B5.5) ---- */

/* "FROM to TO" of two dates, an open end @open */
static void span(char *out, int cap, struct cert_date a, struct cert_date b, const char *open)
{
    char ea[16], eb[16];

    lv_snprintf(out, (uint32_t)cap, T(SPAN), a.y ? date_text(ea, sizeof ea, a) : "--",
                b.y ? date_text(eb, sizeof eb, b) : open);
}

/* a line of two: what it is, and what it says */
static int line(int y, const char *name, const char *value)
{
    label(4, y + 1, &ui_font_semi_10, UI_DIM, name);
    label(96, y, &ui_font_semi_12, UI_FG, value);
    return y + 17;
}

/* the lines of @r both DETAILS and CONFIRM have: the y under them */
static int cert_lines(int y, const struct cert_rec *r)
{
    char b[128];

    lv_snprintf(b, sizeof b, "%ld", (long)r->f.dxcc);
    y = line(y, T(F_ENTITY), b);
    span(b, sizeof b, r->f.qso_from, r->f.qso_to, T(NO_END));
    y = line(y, T(F_QSOS), b);
    span(b, sizeof b, r->f.valid_from, r->f.valid_to, "--");
    y = line(y, T(F_VALID), b);
    y = line(y, T(F_ISSUER), r->f.issuer_is_arrl ? T(ISSUER_ARRL) : T(ISSUER_OTHER));
    if (r->serial[0])
        y = line(y, T(F_SERIAL), r->serial);
    return y;
}

static void card_remove(void *arg)
{
    *(int *)arg = cert_store_remove(&u.io, u.detail_slot);
}

static void on_remove(lv_event_t *e)
{
    int r = -1;

    (void)e;
    if (!u.detail_confirm) {
        u.detail_confirm = 1;
        ls_again();
        return;
    }
    if (ls_on_card(card_remove, &r) || r)
        ls_why(T(WHY_NOT_REMOVED));
    else
        ls_why(T(WHY_REMOVED));
    go(SC_LIST);
}

static void build_detail(void)
{
    const struct cert_rec *r = &u.recs[u.detail_slot];
    struct cert_date today = today_good(0);
    char b[TEXT_MAX], d[16];
    int y = u.top + 24;
    int32_t left;

    if (u.used[u.detail_slot] == CERT_DAMAGED) {        /* nothing to say of it but that; REMOVE */
        lv_snprintf(b, sizeof b, "C%d", u.detail_slot);
        ls_title(b, 0);
        y = ls_para(4, y, KEY_X - 10, &ui_font_semi_12, UI_AMBER, T(DAMAGED));
        goto remove;
    }
    label(4, u.top + 2, &ui_font_semi_14, UI_FG, (const char *)r->f.call);
    y = cert_lines(y, r);
    y = line(y, T(F_LOCATION), r->profile[0] ? r->profile : "--") + 3;
    if (!r->f.issuer_is_arrl)
        y = ls_para(4, y, KEY_X - 10, &ui_font_semi_10, UI_AMBER, T(TEST_CERT));
    /* a renewal note if it is near or past expiry (B5.5) */
    left = cert_days_to_expiry(&r->f, today);
    if (today.y && cert_date_status(&r->f, today) == CERT_DATE_EXPIRED) {
        lv_snprintf(b, sizeof b, T(EXPIRED), date_text(d, sizeof d, r->f.valid_to));
        y = ls_para(4, y, KEY_X - 10, &ui_font_semi_10, UI_AMBER, b);
    } else if (today.y && cert_renewal_level(left) == 2) {
        lv_snprintf(b, sizeof b, T(RENEW), (long)left);
        y = ls_para(4, y, KEY_X - 10, &ui_font_semi_10, UI_AMBER, b);
    }
remove:
    if (u.detail_confirm)
        ls_para(4, y, KEY_X - 10, &ui_font_semi_12, UI_AMBER, T(REMOVE_SURE));
    else
        ls_para(4, y, KEY_X - 10, &ui_font_semi_10, UI_DIM, T(REMOVE_HINT));
    key(KEY_X, u.top + 2, KEY_W, KEY_H, u.detail_confirm ? T(KEY_REMOVE_SURE) : T(KEY_REMOVE), on_remove);
    return_key(on_return);
}

/* ---- LOAD A CERTIFICATE: where is the file? (B5.4 screen 1) ---- */

static void on_web(lv_event_t *e)
{
    (void)e;
    if (ls_web_why_not()) {
        ls_why(ls_web_why_not());
        ls_again();
        return;
    }
    go(SC_WEB);
}

static void on_card(lv_event_t *e)
{
    (void)e;
    go(SC_CARD);
}

static void on_help(lv_event_t *e)
{
    (void)e;
    go(SC_HELP);
}

static void build_load(void)
{
    int y = u.top + 26;

    ls_title(T(LOAD_TITLE), 1);
    key(4, y, 200, KEY_H, T(KEY_CARD), on_card);
    ls_para(212, y + 2, LV_HOR_RES - 218, &ui_font_semi_10, UI_DIM, T(LOAD_CARD));
    y += KEY_H + KEY_GAP;
    ui_tile_style(key(4, y, 200, KEY_H, T(KEY_WEB), on_web), ls_web_why_not() ? UI_TILE_OFF : UI_TILE_NORMAL);
    ls_para(212, y + 2, LV_HOR_RES - 218, &ui_font_semi_10, UI_DIM, ls_web_why_not() ? ls_web_why_not() : T(LOAD_WEB));
    y += KEY_H + KEY_GAP + 4;
    y = ls_why_line(y, LS_ALL_W);
    ls_para(4, y, LS_ALL_W, &ui_font_semi_10, UI_DIM, T(LOAD_NEED));
    key(KEY_X, UI_PAGE_RETURN_Y - KEY_H - KEY_GAP, KEY_W, KEY_H, T(KEY_HELP), on_help);
    return_key(on_return);
}

/* ---- WAITING FOR THE FILE (the web way) ---- */

/* CONTINUE: the file that came joins the card's at LOOK (B5.4) */
static void on_web_go_on(lv_event_t *e)
{
    uint32_t n;

    (void)e;
    if (ls_job_busy()) {
        ls_why(ls_busy_why());
        ls_again();
        return;
    }
    n = cert_web_take(u.load.p12, LOGSEND_P12_MAX);
    if (!n) {
        ls_why(T(WHY_READ));
        go(SC_LOAD);
        return;
    }
    u.load.p12_len = n;
    u.load.from_card = 0;               /* never on the card */
    u.load.card_name[0] = 0;
    look_file();
}

/* ---- HELP: the TQSL steps (B5.2) ---- */

static void build_help(void)
{
    int y = u.top + 26;

    ls_title(T(HELP_TITLE), 0);
    y = ls_para(4, y, LS_ALL_W, &ui_font_semi_10, UI_FG, T(HELP_1));
    y = ls_para(4, y, LS_ALL_W, &ui_font_semi_10, UI_FG, T(HELP_2));
    y = ls_para(4, y, LS_ALL_W, &ui_font_semi_10, UI_FG, T(HELP_3));
    y = ls_para(4, y, LS_ALL_W, &ui_font_semi_10, UI_FG, T(HELP_4));
    y = ls_para(4, y + 3, LS_ALL_W, &ui_font_semi_10, UI_AMBER, T(HELP_KEYS));
    ls_para(4, y, KEY_X - 10, &ui_font_semi_10, UI_DIM, T(HELP_CARD));
    return_key(on_return);
}

/* ---- the LOAD flow (B5.4 steps 2..6): LOOK, CONFIRM, LOCATION, SEAL, DONE,
 *      and the ON THE CARD finder. The candidate file and the two
 *      passphrases are in u.load; wipe_flow() clears them. ---- */

static void wipe_now(void)
{
    logsend_load_reset(&u.load);
    memset(u.seal_first, 0, sizeof u.seal_first);
    memset(u.sealed, 0, sizeof u.sealed);
    u.sealed_n = 0;
    ls_svc_wipe();
}

/* wipe every secret of the load session (both passphrases, the file bytes,
 * the fields, the half-typed seal passphrase) and the web page's file. Called on
 * finishing, abandoning, EXIT, an error, or the 5-minute time-out (B5.7).
 * While the worker reads them (a few seconds at most) they stay until it is
 * over (job_over, or logsend_ui_forget once the page is closed); one that
 * waits for its random numbers has not touched them and will not (random_in). */
static void wipe_flow(void)
{
    u.cancel = 1;                       /* before @sums is looked at: random_in does it the other way */
    ls_send_stop();
    if (!u.sums || !ls_job_busy())
        wipe_now();
    if (!ls_job_busy() && u.job == JOB_NONE)
        u.cancel = 0;                   /* (one whose end the screen has not seen yet is given up too: job_over) */
    u.look_msg = 0;
    u.seal_method = 0;
    u.pin_warned = 0;
    ls_loc_forget();
    cert_web_close();
}

/* 1 while there is anything of a certificate's in RAM */
static int holding(void)
{
    return u.load.p12_len || u.seal_first[0] || logsend_load_has_secret(&u.load) || cert_web_held(0, 0) ||
           ls_run_secret() || ls_svc_secret() || ui_secret_kbd_now();
}

/* the flow given up, for the reason @why */
static void abandon(const char *why)
{
    ui_popup_close_all();               /* a passphrase half typed goes with its popup (entry.c) */
    wipe_flow();
    ls_why(why);
    go(SC_LIST);
}

/* ---- the worker's three pieces of work, and what comes after them ---- */

static void job_look(void)
{
    u.look_msg = logsend_look(u.load.p12, u.load.p12_len, u.load.from_card);
}

static void job_fields(void)
{
    u.job_r = logsend_read_fields(u.load.p12, u.load.p12_len, u.load.file_pass, "", &u.load.rec);
}

/* the seal's random numbers, the first thing it does: the secrets are read
 * only after they came, and not at all when nobody waits any more */
static int random_in(uint8_t *out, int n)
{
    u.random_r = kit_random(out, n);
    if (u.random_r != KIT_RANDOM_OK)
        return -1;
    u.sums = 1;
    if (u.cancel) {
        u.sums = 0;
        return -1;
    }
    return 0;
}

/* the long sums go on only while somebody waits for them */
static int wanted(void *ctx, int done)
{
    (void)ctx, (void)done;
    return !u.cancel;
}

static void job_seal(void)
{
    u.sealed_n = 0;
    u.der_n = 0;
    u.job_r = logsend_seal(u.load.p12, u.load.p12_len, u.load.file_pass, u.load.seal_pass,
                           u.sealed, sizeof u.sealed);
    if (u.job_r > 0) {                  /* what signs a log is in the file too: with no way to it, no key */
        u.der_n = logsend_cert_der(u.load.p12, u.load.p12_len, u.load.file_pass, u.der, sizeof u.der);
        if (u.der_n <= 0)
            u.job_r = u.der_n = 0;
    }
}

static void work(int job)
{
    static void (*const fn[])(void) = { 0, job_look, job_fields, job_seal };

    u.job = job;
    u.cancel = 0;
    u.sums = job != JOB_SEAL;
    go(SC_WORK);
    if (ls_job_start(fn[job])) {        /* can not be: every way here asks first */
        u.sums = 0;
        abandon(ls_busy_why());
    }
}

int ls_work(void (*work_)(void))
{
    if (ls_job_busy()) {
        ls_why(ls_busy_why());
        return -1;
    }
    u.job = JOB_SEND;
    u.cancel = 0;
    u.sums = 0;
    return ls_job_start(work_);
}

static void look_over(void)
{
    if (u.look_msg == CERT_MSG_OK || (u.load.from_card && u.look_msg == CERT_MSG_NO_PASS)) {
        go(SC_PASS);                    /* ask the TQSL password next */
        open_pass();
    } else {
        go(SC_LOOK);                    /* show why it is the wrong file */
    }
}

static void fields_over(void)
{
    if (u.job_r == 0) {
        u.load.have_fields = 1;
        go(SC_CONFIRM);
        return;
    }
    memset(u.load.file_pass, 0, sizeof u.load.file_pass);
    ls_why(u.job_r == SBX_TQ8_NOT_KEYS ? T(WHY_NOT_KEYS) : T(WHY_PASSWORD));
    go(SC_PASS);
}

static const char *random_why(void)
{
    switch (u.random_r) {
    case KIT_RANDOM_NO_MODULE: return T(WHY_RND_MODULE);
    case KIT_RANDOM_LATE:      return T(WHY_RND_LATE);
    case KIT_RANDOM_SAME:      return T(WHY_RND_SAME);
    default:                   return T(WHY_RND_NONE);
    }
}

static void card_add(void *arg)
{
    *(int *)arg = cert_store_add(&u.io, &u.load.rec, u.der, (uint32_t)u.der_n, u.sealed, (uint32_t)u.sealed_n);
}

static void seal_over(void)
{
    int slot = CERT_ADD_IO, n = u.job_r;

    if (n > 0 && n <= SEAL_CAP) {
        u.sealed_n = n;
        if (ls_on_card(card_add, &slot))
            slot = CERT_ADD_IO;
    }
    memset(u.sealed, 0, sizeof u.sealed);
    u.sealed_n = 0;
    if (n > 0 && slot >= 0) {
        u.old_kept = (slot & CERT_ADD_OLD_KEPT) != 0;
        /* the DONE screen reads the public fields (u.load.rec, kept); both
         * passphrases and the file are wiped now that the key is sealed and
         * stored (B5.7) */
        logsend_load_wipe_secrets(&u.load);
        memset(u.load.p12, 0, sizeof u.load.p12);
        u.load.p12_len = 0;
        go(SC_DONE);
        return;
    }
    /* the fields, the file and its password are kept so the operator can
     * try again; the new passphrase is not */
    memset(u.load.seal_pass, 0, sizeof u.load.seal_pass);
    ls_why(n == LOGSEND_SEAL_NORNG ? random_why() : n <= 0 || n > SEAL_CAP ? T(WHY_SEAL) :
           slot == CERT_ADD_FULL ? T(WHY_FULL) : T(WHY_SAVE));
    go(SC_SEAL);
}

/* the gui task: the worker's work is over */
static void job_over(void)
{
    int job = u.job;

    u.job = JOB_NONE;
    u.sums = 0;
    u.step_ms = now_ms();
    if (u.cancel) {                     /* given up meanwhile: what was kept for it goes now */
        u.cancel = 0;
        wipe_now();
        if (job == JOB_SEND)
            ls_send_over(1);
        return;
    }
    if (job == JOB_SEND)
        ls_send_over(0);
    else if (job == JOB_LOOK)
        look_over();
    else if (job == JOB_FIELDS)
        fields_over();
    else if (job == JOB_SEAL)
        seal_over();
}

static void build_work(void)
{
    int y = u.top + 30;

    ls_title(u.job == JOB_SEAL ? T(WORK_SEAL) : T(WORK_READ), 0);
    if (u.job == JOB_SEAL) {
        struct kit_net net;

        y = ls_para(4, y, LS_ALL_W, &ui_font_semi_12, UI_FG, T(WORK_SEAL_HOW));
        kit_net_get(&net);
        if (!net.on)
            ls_para(4, y + 4, KEY_X - 10, &ui_font_semi_10, UI_DIM, T(WIFI_OFF));
    } else {
        ls_para(4, y, LS_ALL_W, &ui_font_semi_12, UI_FG, T(WORK_WAIT));
    }
    return_key(on_return);
}

/* the radio's station call (SET > My Station), for the CONFIRM check */
static void station_call(char *out, int cap)
{
    char c[sizeof ((struct settings *)0)->ft8_call];
    int i;

    SETTINGS_FIELD(ft8_call, &c);
    for (i = 0; i < cap - 1 && i < (int)sizeof c && c[i]; i++)
        out[i] = c[i];
    out[i] = 0;
}

/* the certificates already loaded, as cert_fields for cert_confirm_flags */
static int loaded_fields(struct cert_fields *out)
{
    int i, n = 0;

    for (i = 0; i < CERT_SLOTS; i++)
        if (u.used[i] == CERT_USED)
            out[n++] = u.recs[i].f;
    return n;
}

/* the chosen file is in u.load.p12: look at it, then go on or explain (B5.5) */
static void look_file(void)
{
    work(JOB_LOOK);
}

/* ---- ON THE CARD: pick a .p12 (B5.4 step 1b) ---- */

struct find_ctx { uint32_t dir; };
static void on_found(const char *name, uint32_t size, int is_dir, void *ctx)
{
    struct find_ctx *fc = ctx;
    const char *dot = 0;
    int i;

    if (is_dir || u.n_files >= CARD_FILES_MAX)
        return;
    for (i = 0; name[i]; i++)
        if (name[i] == '.')
            dot = name + i;
    if (!dot)
        return;
    /* the certificate-ish kinds, so a wrong pick can be explained (B5.5) */
    if (strcmp(dot, ".P12") && strcmp(dot, ".TQ6") && strcmp(dot, ".TQ5") &&
        strcmp(dot, ".TQ8") && strcmp(dot, ".TBK") && strcmp(dot, ".PEM") &&
        strcmp(dot, ".CRT") && strcmp(dot, ".CER") && strcmp(dot, ".KEY"))
        return;
    for (i = 0; i < u.n_files; i++)     /* skip a name already seen */
        if (u.files[i].dir == fc->dir && !strcmp(u.files[i].name, name))
            return;
    for (i = 0; i < (int)sizeof u.files[0].name - 1 && name[i]; i++)
        u.files[u.n_files].name[i] = name[i];
    u.files[u.n_files].name[i] = 0;
    u.files[u.n_files].dir = fc->dir;
    u.files[u.n_files].size = size;
    u.n_files++;
}

static void scan_dir(uint32_t dir)
{
    struct find_ctx fc = { dir };
    fat_dir(dir, on_found, &fc);
}

static void find_card_files(void *arg)
{
    uint32_t cl, sz;

    (void)arg;
    u.n_files = 0;
    scan_dir(0);                                        /* the card's top folder */
    if (fat_find_in(0, SDP_NEW_HOME, 1, &cl, &sz) == 0) /* \SHACKBOX */
        scan_dir(cl);
    if (sdp_new_dir(SDP_CONFIG, &cl) == 0)              /* \SHACKBOX\CONFIG */
        scan_dir(cl);
    if (sdp_old_dir(SDP_CONFIG, &cl) == 0)              /* \IC-705 */
        scan_dir(cl);
}

static void card_file(void *arg)
{
    uint32_t cl, sz;
    int i = u.picked, r;

    if ((r = fat_find_in(u.files[i].dir, u.files[i].name, 0, &cl, &sz)) == 0)
        r = sz && sz <= LOGSEND_P12_MAX ? fat_load(cl, sz, u.load.p12, LOGSEND_P12_MAX) : -1;
    u.load.p12_len = r ? 0 : sz;
    *(int *)arg = r;
}

static void on_file(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e), j, r = -1;

    if (i < 0 || i >= u.n_files)
        return;
    if (ls_job_busy()) {                /* one given up is still at its sums */
        ls_why(ls_busy_why());
        ls_again();
        return;
    }
    wipe_flow();
    u.picked = i;
    if (u.files[i].size > LOGSEND_P12_MAX) {
        u.look_msg = CERT_MSG_UNKNOWN;
        go(SC_LOOK);
        return;
    }
    if (ls_on_card(card_file, &r) || r) {
        wipe_now();
        ls_why(T(WHY_READ));
        ls_again();
        return;
    }
    u.load.from_card = 1;
    for (j = 0; j < (int)sizeof u.load.card_name - 1 && u.files[i].name[j]; j++)
        u.load.card_name[j] = u.files[i].name[j];
    u.load.card_name[j] = 0;
    look_file();
}

static void build_card(void)
{
    int i, y = u.top + 24, shown = 0;

    ls_title(T(CARD_TITLE), 1);
    u.n_files = 0;
    if (ls_on_card(find_card_files, 0))
        ls_why_line(y, LS_ALL_W);
    y = ls_why_line(y, LS_ALL_W);
    if (u.n_files == 0) {
        y = ls_para(4, y + 4, LS_ALL_W, &ui_font_semi_12, UI_DIM, T(CARD_NONE));
        ls_para(4, y, LS_ALL_W, &ui_font_semi_10, UI_DIM, T(CARD_NONE_HOW));
    } else {
        for (i = 0; i < u.n_files && y < UI_PAGE_RETURN_Y - 18; i++) {
            char b[32];
            lv_obj_t *row = ui_box(u.root, 2, y, KEY_X - 8, 18);

            ui_tile_style(row, UI_TILE_NORMAL);
            lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_add_event_cb(row, on_file, LV_EVENT_CLICKED, (void *)(intptr_t)i);
            lv_obj_align(ui_text(row, &ui_font_semi_12, UI_FG, u.files[i].name), LV_ALIGN_LEFT_MID, 4, 0);
            lv_snprintf(b, sizeof b, T(CARD_BYTES), (unsigned long)u.files[i].size);
            lv_obj_align(ui_text(row, &ui_font_semi_12, UI_DIM, b), LV_ALIGN_RIGHT_MID, -6, 0);
            y += 20;
            shown++;
        }
        ls_para(4, y + 2, KEY_X - 10, &ui_font_semi_10, UI_DIM, shown < u.n_files ? T(CARD_MORE) : T(CARD_TAP));
    }
    return_key(on_return);
}

/* ---- the file is looked at: a wrong file's message (B5.4 step 2, B5.5) ---- */

static const char *look_text(int msg)
{
    switch (msg) {
    case CERT_MSG_TQ6:        return T(LOOK_TQ6);
    case CERT_MSG_TQ5:        return T(LOOK_TQ5);
    case CERT_MSG_GZIP:       return T(LOOK_GZIP);
    case CERT_MSG_PEM:        return T(LOOK_PEM);
    case CERT_MSG_OLD_FORMAT: return T(LOOK_OLD);
    case CERT_MSG_NO_PASS:    return T(LOOK_NO_PASS);
    default:                  return T(LOOK_UNKNOWN);
    }
}

static void build_look(void)
{
    int y;

    ls_title(T(LOOK_TITLE), 2);
    y = ls_para(4, u.top + 30, LS_ALL_W, &ui_font_semi_12, UI_AMBER, look_text(u.look_msg));
    ls_para(4, y + 4, LS_ALL_W, &ui_font_semi_10, UI_DIM, u.look_msg == CERT_MSG_TQ6 ? T(LOOK_DO_TQ6) : T(LOOK_DO));
    return_key(on_return);              /* back to where-from */
}

/* ---- step 3: the TQSL password (radio-only, masked) ---- */

static void ask(const char *title, void (*done)(const char *text))
{
    ui_secret_kbd_open(title, T(KEY_SHOW), LOGSEND_PASS_MAX - 1, done);
}

void ls_ask(const char *title, void (*done)(const char *text))
{
    ask(title, done);
}

void ls_ask_most(const char *title, int max, void (*done)(const char *text))
{
    ui_secret_kbd_open(title, T(KEY_SHOW), max, done);
}

static void on_pass(const char *text)
{
    int i;

    for (i = 0; i < (int)sizeof u.load.file_pass - 1 && text[i]; i++)
        u.load.file_pass[i] = text[i];
    u.load.file_pass[i] = 0;
    work(JOB_FIELDS);
}

static void open_pass(void)
{
    ask(T(PASS_TITLE), on_pass);
}

static void on_type(lv_event_t *e)
{
    (void)e;
    open_pass();
}

static void build_pass(void)
{
    int y = u.top + 26;

    ls_title(T(PASS_TITLE), 3);
    y = ls_why_line(y, LS_ALL_W);
    y = ls_para(4, y, LS_ALL_W, &ui_font_semi_12, UI_FG, T(PASS_WHAT));
    if (u.look_msg == CERT_MSG_NO_PASS)
        y = ls_para(4, y, LS_ALL_W, &ui_font_semi_10, UI_AMBER, T(PASS_NONE));
    y = ls_para(4, y, LS_ALL_W, &ui_font_semi_10, UI_DIM, T(PASS_ONLY_HERE));
    y = ls_para(4, y, LS_ALL_W, &ui_font_semi_10, UI_DIM, T(HELP_KEYS));
    key(4, y + 6, 160, KEY_H, T(KEY_TYPE), on_type);
    return_key(on_return);
}

/* ---- step 4: is this your certificate? ---- */

/* its warnings now (B5.5) */
static int confirm_flags(struct cert_date *today, char *call, int cap)
{
    struct cert_fields loaded[CERT_SLOTS];

    *today = today_good(&u.date_src);
    station_call(call, cap);
    return cert_confirm_flags(&u.load.rec.f, *today, call, loaded, loaded_fields(loaded));
}

/* an expired one is refused (B5.5), and so is one not valid yet: only a
 * date of the GPS's says so (today_good), so the radio's clock is not the
 * cause, and nothing could be signed with it */
static int refused(int flags)
{
    return cert_confirm_blocked(flags) || (flags & CERT_W_NOT_YET);
}

static void on_confirm_yes(lv_event_t *e)
{
    struct cert_date today;
    char call[16];

    (void)e;
    if (refused(confirm_flags(&today, call, sizeof call))) {    /* the GPS came since it was drawn */
        ls_again();
        return;
    }
    ls_loc_start(u.load.rec.f.dxcc);
    go(SC_LOCATION);
}

static const char *date_from(void)
{
    return u.date_src == KIT_DATE_GPS ? T(DATE_GPS) : T(DATE_HELD);
}

static void build_confirm(void)
{
    const struct cert_fields *c = &u.load.rec.f;
    struct cert_date today;
    char call[16], b[TEXT_MAX], d[16], d2[16];
    int flags, w = KEY_X - 10, y = u.top + 24;

    read_list();                                        /* for the replace/duplicate check */
    flags = confirm_flags(&today, call, sizeof call);
    ls_title(T(CONFIRM_TITLE), 4);
    y = line(y, T(F_CALL), (const char *)c->call);
    y = cert_lines(y, &u.load.rec) + 2;

    /* the warnings (B5.5): the refusals first, then the notes */
    if (flags & CERT_W_EXPIRED) {
        lv_snprintf(b, sizeof b, T(REFUSE_EXPIRED), date_text(d, sizeof d, c->valid_to),
                    date_text(d2, sizeof d2, today), date_from());
        y = ls_para(4, y, w, &ui_font_semi_12, UI_AMBER, b);
    }
    if (flags & CERT_W_NOT_YET) {
        lv_snprintf(b, sizeof b, T(REFUSE_NOT_YET), date_text(d, sizeof d, c->valid_from),
                    date_text(d2, sizeof d2, today), date_from());
        y = ls_para(4, y, w, &ui_font_semi_12, UI_AMBER, b);
    }
    if (flags & CERT_W_NON_ARRL)
        y = ls_para(4, y, w, &ui_font_semi_10, UI_AMBER, T(TEST_CERT));
    if (flags & CERT_W_NO_DATE)
        y = ls_para(4, y, w, &ui_font_semi_10, UI_AMBER, T(NO_DATE));
    if (flags & CERT_W_OTHER_CALL) {
        lv_snprintf(b, sizeof b, T(OTHER_CALL), (const char *)c->call, call[0] ? call : "--", (const char *)c->call);
        y = ls_para(4, y, w, &ui_font_semi_10, UI_AMBER, b);
    }
    if (flags & CERT_W_REPLACE)
        ls_para(4, y, w, &ui_font_semi_10, UI_AMBER, u.n >= CERT_SLOTS ? T(REPLACE_FULL) : T(REPLACE));
    else if (u.n >= CERT_SLOTS)
        ls_para(4, y, w, &ui_font_semi_10, UI_AMBER, T(LIST_FULL));

    if (!refused(flags) && u.n >= 0 && u.n < CERT_SLOTS)
        key(KEY_X, u.top + 2, KEY_W, KEY_H, T(KEY_MINE), on_confirm_yes);
    return_key(on_return);              /* CANCEL */
}

/* ---- step 5: station location (logsend_loc.c) ---- */

static void on_loc_save(lv_event_t *e)
{
    (void)e;
    if (ls_loc_save(u.load.rec.profile, (int)sizeof u.load.rec.profile))
        ls_again();
    else
        go(SC_SEAL);
}

static void build_location(void)
{
    ls_loc_build(on_loc_save);
    return_key(on_return);
}

/* ---- step 6: protect it (passphrase / PIN) and seal ---- */

static void on_seal_2(const char *text);
static void on_seal_1(const char *text)
{
    int pin = u.seal_method == LS_SEAL_PIN, i;

    if ((int)strlen(text) < (pin ? PIN_MIN : PHRASE_MIN)) {
        ls_why(pin ? T(WHY_PIN_SHORT) : T(WHY_PHRASE_SHORT));
        ls_again();
        return;
    }
    for (i = 0; i < (int)sizeof u.seal_first - 1 && text[i]; i++)
        u.seal_first[i] = text[i];
    u.seal_first[i] = 0;
    if (pin)
        ui_entry_open_secret_digits(T(SEAL_AGAIN), LOGSEND_PASS_MAX - 1, on_seal_2);
    else
        ask(T(SEAL_AGAIN), on_seal_2);
}

static void on_seal_2(const char *text)
{
    int i, same = !strcmp(text, u.seal_first);

    memset(u.seal_first, 0, sizeof u.seal_first);
    if (!same) {
        ls_why(T(WHY_NO_MATCH));
        ls_again();
        return;
    }
    for (i = 0; i < (int)sizeof u.load.seal_pass - 1 && text[i]; i++)
        u.load.seal_pass[i] = text[i];
    u.load.seal_pass[i] = 0;
    work(JOB_SEAL);
}

static void on_seal_passphrase(lv_event_t *e)
{
    (void)e;
    u.seal_method = LS_SEAL_PASSPHRASE;
    ask(T(SEAL_NEW), on_seal_1);
}

static void on_seal_pin_key(lv_event_t *e)
{
    (void)e;
    if (!u.pin_warned) {
        u.pin_warned = 1;
        ls_again();
        return;
    }
    u.seal_method = LS_SEAL_PIN;
    ui_entry_open_secret_digits(T(SEAL_NEW_PIN), LOGSEND_PASS_MAX - 1, on_seal_1);
}

static void on_seal_same(lv_event_t *e)
{
    (void)e;
    if ((int)strlen(u.load.file_pass) < PHRASE_MIN) {
        ls_why(T(WHY_FILE_SHORT));
        ls_again();
        return;
    }
    u.seal_method = LS_SEAL_SAME;
    memcpy(u.load.seal_pass, u.load.file_pass, sizeof u.load.seal_pass);
    work(JOB_SEAL);
}

static void build_seal(void)
{
    int y = u.top + 26, w = LV_HOR_RES - 178;
    struct kit_net net;

    ls_title(T(SEAL_TITLE), 6);
    key(4, y, 160, KEY_H, T(KEY_PHRASE), on_seal_passphrase);
    ls_para(172, y + 2, w, &ui_font_semi_10, UI_DIM, T(SEAL_PHRASE));
    y += KEY_H + KEY_GAP;
    key(4, y, 160, KEY_H, u.pin_warned ? T(KEY_PIN_SURE) : T(KEY_PIN), on_seal_pin_key);
    ls_para(172, y + 2, w, &ui_font_semi_10, UI_AMBER, T(SEAL_PIN));
    y += KEY_H + KEY_GAP;
    key(4, y, 160, KEY_H, T(KEY_SAME), on_seal_same);
    ls_para(172, y + 2, w, &ui_font_semi_10, UI_DIM, T(SEAL_SAME));
    y = ls_why_line(y + KEY_H + 6, LS_ALL_W);
    if (u.pin_warned)
        y = ls_para(4, y, LS_ALL_W, &ui_font_semi_10, UI_AMBER, T(SEAL_PIN_WARN));
    else
        y = ls_para(4, y, LS_ALL_W, &ui_font_semi_10, UI_DIM, T(SEAL_ASKED));
    kit_net_get(&net);
    if (!net.on)
        ls_para(4, y, KEY_X - 10, &ui_font_semi_10, UI_DIM, T(WIFI_OFF));
    return_key(on_return);
}

/* ---- DONE ---- */

static void card_delete(void *arg)
{
    *(int *)arg = fat_wipe(u.files[u.picked].dir, u.load.card_name);
}

static void on_done_delete(lv_event_t *e)
{
    int r = -1;

    (void)e;
    /* its own sectors zeros, then deleted (B5.4 step 6) */
    if (ls_on_card(card_delete, &r))
        r = -1;
    wipe_flow();
    ls_why(r ? T(WHY_NOT_DELETED) : T(WHY_DELETED));
    go(SC_LIST);
}

static void on_done_keep(lv_event_t *e)
{
    (void)e;
    wipe_flow();
    go(SC_LIST);
}

static void build_done(void)
{
    char b[TEXT_MAX], d[16];
    int y = u.top + 28;

    ls_title(T(DONE_TITLE), 0);
    lv_snprintf(b, sizeof b, T(DONE_READY), (const char *)u.load.rec.f.call);
    y = ls_para(4, y, LS_ALL_W, &ui_font_semi_12, UI_FG, b);
    lv_snprintf(b, sizeof b, T(DONE_VALID), date_text(d, sizeof d, u.load.rec.f.valid_to), u.load.rec.profile);
    y = ls_para(4, y, LS_ALL_W, &ui_font_semi_10, UI_DIM, b);
    y = ls_para(4, y, LS_ALL_W, &ui_font_semi_10, UI_DIM, T(DONE_LOCKED));
    if (u.old_kept)
        y = ls_para(4, y, LS_ALL_W, &ui_font_semi_10, UI_AMBER, T(DONE_OLD));
    if (u.load.from_card && u.load.card_name[0]) {
        lv_snprintf(b, sizeof b, T(DONE_DELETE), u.load.card_name);
        y = ls_para(4, y + 6, LS_ALL_W, &ui_font_semi_12, UI_FG, b);
        key(4, y + 4, 200, KEY_H, T(KEY_DELETE), on_done_delete);
        key(212, y + 4, 90, KEY_H, T(KEY_KEEP), on_done_keep);
    } else {
        key(4, y + 10, 90, KEY_H, T(KEY_OK), on_done_keep);
    }
    return_key(on_done_keep);
}

/* ---- the screen switch ---- */

static void rebuild(void)
{
    while ((int)lv_obj_get_child_count(u.root) > u.kept)        /* all but the page's own title line */
        lv_obj_delete(lv_obj_get_child(u.root, -1));
    u.why_now = ls_job_dead() ? T(WHY_RESTART) : u.why;     /* (BOOT.BIN could not be loaded after it) */
    u.why = 0;
    u.dead_said = ls_job_dead();
    switch (u.sc) {
    case SC_LIST:     build_list();     break;
    case SC_DETAIL:   build_detail();   break;
    case SC_LOAD:     build_load();     break;
    case SC_WEB:      ls_web_build(on_web_go_on); return_key(on_return); break;
    case SC_HELP:     build_help();     break;
    case SC_CARD:     build_card();     break;
    case SC_LOOK:     build_look();     break;
    case SC_PASS:     build_pass();     break;
    case SC_CONFIRM:  build_confirm();  break;
    case SC_LOCATION: build_location(); break;
    case SC_SEAL:     build_seal();     break;
    case SC_DONE:     build_done();     break;
    case SC_WORK:     build_work();     break;
    case SC_SEND_FIRST: case SC_SEND: case SC_SEND_LIST: case SC_SEND_FILES: case SC_SENDING:
        ls_send_build(u.sc); break;
    case SC_SVC: case SC_SVC_ONE: case SC_SVC_LIST: case SC_SVC_LOGIN:
        ls_svc_build(u.sc); break;
    default:          build_list();     break;
    }
}

void ls_again(void)
{
    rebuild();
}

static void go(int sc)
{
    if (sc == SC_WEB)
        cert_web_open();
    u.sc = sc;
    u.step_ms = now_ms();
    rebuild();
}

/* ---- kit page hooks ---- */

void logsend_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    memset(&u, 0, sizeof u);
    u.root = root;
    u.kept = (int)lv_obj_get_child_count(root);
    u.top = top;
    u.exit = exit;
    cert_store_card_io(&u.io);
    logsend_set_random(random_in);
    logsend_set_go(wanted);
    u.built = 1;
    go(SC_LIST);
}

/* a password's keys, a PIN's or a place's are open */
static int keys_open(void)
{
    return ui_entry_now() || ui_secret_kbd_now();
}

/* what ends the flow from outside its screens: 1 if it did */
static int watch(void)
{
    uint32_t idle, step;

    if (u.forget) {
        abandon(0);
        u.forget = 0;
        return 1;
    }
    if (u.seal_first[0] && !keys_open())
        memset(u.seal_first, 0, sizeof u.seal_first);   /* the repeat's keys closed without ENT */
    if (ls_svc_secret() && !keys_open())
        ls_svc_wipe();
    if (!holding() || u.cancel) {       /* nothing there, or given up already: job_over wipes it */
        u.card_out = 0;
        return 0;
    }
    idle = lv_display_get_inactive_time(0);
    step = now_ms() - u.step_ms;
    if (kit_guard_mic())
        abandon(T(WHY_MIC));
    else if (u.card_out)
        abandon(T(WHY_CARD_OUT));
    else if (u.sc != SC_WORK && u.sc != SC_SENDING && (idle < step ? idle : step) >= LOGSEND_IDLE_MS)
        abandon(T(WHY_LATE));
    else
        return 0;
    return 1;
}

void logsend_ui_update(void)
{
    if (!u.built)
        return;
    if (watch())
        return;
    if (ls_job_over()) {
        job_over();
        return;
    }
    if (ls_job_dead() && !u.dead_said) {
        ls_again();
        return;
    }
    if ((u.sc == SC_LIST || u.sc == SC_SEND) && !ls_job_busy() && !keys_open() && ls_send_link_asked()) {
        ls_send_link();
        return;
    }
    if (u.sc >= SC_SEND_FIRST) {
        ls_send_update(u.sc);
        return;
    }
    if (u.sc == SC_CONFIRM) {                   /* the GPS came, or went: its dates again */
        struct kit_date d;
        enum kit_date_src s = kit_date(&d);

        if ((s >= KIT_DATE_HELD) != (u.date_src >= KIT_DATE_HELD))
            ls_again();
        return;
    }
    if (u.sc == SC_LOAD && ls_web_changed()) {  /* the network came, or went: its key again */
        u.why = u.why_now;
        ls_again();
        return;
    }
    if (u.sc == SC_WEB && !ls_web_update()) {
        cert_web_close();
        go(SC_LOAD);                            /* over: why is said there */
    }
}

void logsend_ui_closed(void)
{
    ui_popup_close_all();               /* the password's keys over the page: closed, and their text wiped */
    wipe_flow();                        /* every secret gone when the app leaves (B5.7) */
    u.built = 0;
}

int logsend_ui_back(void)
{
    int to;

    if (keys_open()) {                  /* EXIT with the keys open: them only, as their return key */
        ui_popup_close_all();
        return 1;
    }
    if (u.sc == SC_LIST)
        return 0;                       /* EXIT leaves the app */
    to = back_to(u.sc);                 /* wipes the flow's secrets where needed */
    go(to < 0 ? SC_LIST : to);
    return 1;
}

/* ---- the other tasks' ---- */

void logsend_ui_card_poll(void)
{
    static uint32_t at;

    ls_card_poll();
    if (u.built && holding() && !u.card_out && now_ms() - at >= 500) {
        at = now_ms();
        if (!kit_guard_card_in())
            u.card_out = 1;
    }
}

int logsend_ui_busy(void)
{
    return ls_job_busy() && !ls_job_dead() && (u.sums || ls_run_secret());
}

/* any task: a password or a key is here, or may be: the console's "md"
 * reads no memory then (remote/debug.c). Whatever the worker is at: its
 * stack is overwritten before it says that it is over */
int remote_secret(void)
{
    return holding() || ls_job_busy();
}

/* the worker has something of a secret, or may have: not a look at the log
 * or a sending (the key went before), nor a seal that waits for its random
 * numbers (it has read none, and will not: random_in) */
static int at_secrets(void)
{
    return ls_job_busy() && (u.job == JOB_SEND ? ls_send_signing() : u.job != JOB_SEAL || u.sums);
}

/* STOP is looked for many times a second in all the long sums, so the worker
 * is over within one signature's time or a file's on the card */
#define FORGET_MS 3000

void logsend_ui_forget(void)
{
#if SIM
    if (u.built)
        abandon(0);
#else
    /* the page is the gui task's: asked, it closes the keys (whose text is
     * wiped with them) and the rest; it comes round every 5 ms */
    if (u.built) {
        u.forget = 1;
        for (int i = 0; i < 60 && u.forget; i++) {
            ls_card_turn();             /* (the gui task may be waiting for the card) */
            vTaskDelay(pdMS_TO_TICKS(5));
        }
    }
#endif
    if (ls_job_busy() || u.job != JOB_NONE)
        u.cancel = 1;
    ls_send_stop();
#if !SIM
    for (uint32_t t0 = now_ms(); at_secrets() && !ls_job_dead() && now_ms() - t0 < FORGET_MS;) {
        ls_card_turn();
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    if (at_secrets()) {                 /* it never runs again: what it had is overwritten here */
        int r = ls_job_kill();

        tcp_stream_close();             /* a request may be on its way in its rings: they are wiped */

        LOGW("the worker did not end in %d ms: ended by force%s", FORGET_MS, r ? ", the card still at work for it" : "");
    }
#endif
    wipe_now();                         /* and whatever the worker kept */
    ls_run_wipe();
    cert_web_close();
}

#if SIM
void logsend_ui_demo(int kind)
{
    static const char good[] = "SBXFAKEP12 made-up certificate, sim only";
    static const char tq6[]  = "SBXTQ6 the ARRL reply, sim only";

    if (!u.built)
        return;
    ui_popup_close_all();               /* dismiss a keyboard left open by a previous demo */
    wipe_flow();
    if (kind == 25 || kind == 26) {     /* DONE, the old one still there; no certificate of the key's in the file */
        strcpy((char *)u.load.rec.f.call, "Q0XYZ");
        strcpy(u.load.rec.profile, "Home");
        u.load.rec.f.valid_to = (struct cert_date){ 2029, 3, 14 };
        u.load.from_card = 1;
        lv_snprintf(u.load.card_name, sizeof u.load.card_name, "%s.%s", (char *)u.load.rec.f.call, "P12");
        u.old_kept = 1;
        if (kind == 26)
            ls_why(T(WHY_NOT_KEYS));
        go(kind == 25 ? SC_DONE : SC_PASS);
        return;
    }
    if (kind >= 30) { ls_svc_demo(kind); return; }
    if (kind >= 10) { ls_send_demo(kind); return; }
    if (kind == 3) { go(SC_LOAD); return; }     /* where from (step 1) */
    if (kind == 6) { go(SC_HELP); return; }     /* the TQSL steps (B5.2) */
    if (kind == 7) { cert_web_sim(0); go(SC_WEB); return; }     /* WAITING FOR THE FILE */
    if (kind == 9) { cert_web_sim(1); go(SC_WEB); return; }     /* ... it came */
    if (kind == 8) { go(SC_CARD); return; }     /* ON THE CARD (the finder) */
    if (kind == 1) {
        memcpy(u.load.p12, tq6, sizeof tq6);
        u.load.p12_len = sizeof tq6 - 1;
        u.load.from_card = 0;
        look_file();                    /* the wrong-file screen */
        return;
    }
    memcpy(u.load.p12, good, sizeof good);
    u.load.p12_len = sizeof good - 1;
    if (kind == 2) {
        u.load.from_card = 1;           /* a card file (its name is set by the real finder) */
        look_file();                    /* -> the password keyboard (step 3) */
        return;
    }
    u.load.from_card = 0;
    strcpy(u.load.file_pass, "Test/1234");
    if (logsend_read_fields(u.load.p12, u.load.p12_len, u.load.file_pass, "", &u.load.rec) != 0)
        return;
    u.load.have_fields = 1;
    if (kind == 4) {                    /* step 5: the station location */
        ls_loc_start(u.load.rec.f.dxcc);
        go(SC_LOCATION);
    } else if (kind == 5) {             /* step 6: protect it */
        strcpy(u.load.rec.profile, "Home");
        go(SC_SEAL);
    } else {
        go(SC_CONFIRM);                 /* step 4 */
    }
}
#endif

int logsend_ui_link(void)
{
    struct kit_net net;

    kit_net_get(&net);
    if (!net.on || !net.joined || !kit_utc())
        return -2;
    if (!u.built || (u.sc != SC_LIST && u.sc != SC_SEND) || ls_job_busy() || keys_open())
        return -1;
    ls_send_ask_link();
    return 0;
}

/* the console's line, in the remote task: the card is its own */
void logsend_ui_status(char *out, int size)
{
    struct cert_io io;
    static struct cert_rec recs[CERT_SLOTS];
    int used[CERT_SLOTS], e = 0, n;

    cert_store_card_io(&io);
    n = logsend_certs(&io, recs, used, 0, &e);
    if (n < 0)
        lv_snprintf(out, (uint32_t)size, "LOG SEND: the card could not be read");
    else
        lv_snprintf(out, (uint32_t)size, "LOG SEND: %d certificate%s loaded; sending to LoTW is %s",
                    n, n == 1 ? "" : "s", ls_send_on() ? "ON" : "OFF");
}
