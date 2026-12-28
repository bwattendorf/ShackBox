/* The station page's LOOK UP, online: see lookup_net.h */
#define LOG_TAG "lookup"
#include "FreeRTOS.h"
#include "task.h"
#include "errors.h"
#include "fat.h"
#include "gps.h"
#include "heap_room.h"
#include "lib.h"
#include "log.h"
#include "lookup_cfg.h"
#include "lookup_net.h"
#include "lookup_view.h"
#include "net_get.h"
#include "remote.h"
#include "sd_paths.h"
#include "settings.h"
#include "shackbox_lookup.h"
#include "stn_card.h"
#include "stn_text.h"
#include "timeset.h"
#include "wifi.h"
#include "wifi_roots.h"

#define DATE      0x5B87                /* 2025-12-07: as cfg_file.c */
#define ANSWER    8192                  /* a callbook's answer is 1 to 4 KB */
#define PATH_MAX_ 480                   /* the longest login, every character as %XX */
#define KEY_MAX   65                    /* the library's session keys: 64 characters */
#define HAMQTH_S  3300                  /* a HamQTH session is an hour: a new one a little before */

_Static_assert(SBX_LOOKUP_QRZ == 0 && SBX_LOOKUP_HAMQTH == 1 && LOOKUP_LOGINS == 2, "in the order they are asked");

/* the question and how it stands, under the critical section */
static struct {
    char call[STN_CALL];                /* the home call asked about, "" none */
    int why;                            /* STN_WHY_* */
    char words[64];                     /* the service's own words for it, "" none */
} q;

/* the remote task's own */
struct job {
    struct net_get g;
    char call[STN_CALL];
    int svc, login, again;              /* a login under way; one was made again for this call */
    int next;                           /* no request is out: j->svc is looked at, at the next turn */
    int worst;                          /* the service before this one: STN_WHY_*, -1 none */
    char path[PATH_MAX_];
    uint8_t buf[ANSWER];
};
static struct job *j;
static void *rules;                     /* the library's: pacing, the day's count; kept once made */
static struct {
    char key[KEY_MAX];                  /* the session, "" none */
    uint32_t made;                      /* Unix seconds */
    uint32_t of;                        /* the login it was made with, as a CRC */
    uint32_t refused;                   /* a login the service refused, as a CRC: not sent again; 0 none */
    uint8_t part;                       /* QRZ said: part of the record only, without a subscription */
} ses[LOOKUP_LOGINS];
/* a login typed on the radio, on its way to the card: written by the GUI task
 * while @state is not BUSY, by the remote task while it is */
static struct {
    volatile int state;                 /* LOOKUP_PUT_* */
    int svc, pass, write, have;
    char value[LOOKUP_PASS_MAX + 1];
} put = { .state = LOOKUP_PUT_OK };
static uint32_t looked_ms;              /* the row looked at, while nothing is asked */
static uint32_t asked_n, sent_n, saved_n;

static uint32_t now_ms(void)
{
    return (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;
}

static int row_on(void)
{
    uint8_t b;

    SETTINGS_FIELD(lookup_on, &b);
    return lookup_on_of(b);
}

/* ------------------------------------------------- asked, and answered */

static void home_call(const char *call, char *out)
{
    char t[STN_CALL];

    out[0] = 0;
    if (!stn_norm(call, t))
        stn_base(t, out);
}

int lookup_net_ask(const char *call)
{
    char t[STN_CALL];
    int r = -1;

    home_call(call, t);
    taskENTER_CRITICAL();
    if (!q.call[0] || q.why != STN_WHY_ASKING) {
        memcpy(q.call, t, sizeof q.call);
        q.why = t[0] ? STN_WHY_ASKING : STN_WHY_NO_CALL;
        q.words[0] = 0;
        r = 0;
    }
    taskEXIT_CRITICAL();
    return r;
}

int lookup_net_said(const char *call)
{
    char t[STN_CALL];
    int r;

    home_call(call, t);
    taskENTER_CRITICAL();
    r = q.call[0] && !strcmp(q.call, t) ? q.why : -1;
    taskEXIT_CRITICAL();
    return r;
}

void lookup_net_words(char *out, int size)
{
    taskENTER_CRITICAL();
    format(out, size, "%s", q.words);
    taskEXIT_CRITICAL();
}

int lookup_net_busy(void)
{
    int r;

    taskENTER_CRITICAL();
    r = q.call[0] && q.why == STN_WHY_ASKING;
    taskEXIT_CRITICAL();
    return r;
}

static void say_words(const char *w)
{
    taskENTER_CRITICAL();
    format(q.words, sizeof q.words, "%s", w);
    taskEXIT_CRITICAL();
}

/* ------------------------------------------------------------- the card */

/* file @f whole, on the heap, @spare bytes more: it, and its size into @n;
 * 0 none, too long (@max) or not read */
static uint8_t *load(int f, uint32_t max, uint32_t *n)
{
    uint32_t dir, cluster, size, room;
    uint8_t *t;

    *n = 0;
    if ((!ic705_dir && card_open()) || !ic705_dir || sdp_file_dir(f, &dir) ||
        fat_find_in(dir, sdp_file_name(f), 0, &cluster, &size) || !size || size > max)
        return 0;
    room = (size + 511) / 512 * 512;
    if (!heap_room(room) || !(t = pvPortMalloc(room)))
        return 0;
    if (fat_load(cluster, size, t, room)) {
        net_get_wipe(t, room);
        vPortFree(t);
        return 0;
    }
    *n = size;
    return t;
}

/* @svc's login from LOOKUP.TXT: 1, 0 none. @l: the caller's, to be wiped */
static int login_of(int svc, struct lookup_login *l)
{
    uint32_t n;
    uint8_t *t = load(SDF_LOOKUP_TXT, LOOKUP_CFG_FILE_MAX, &n);
    int r;

    memset(l, 0, sizeof *l);
    if (!t)
        return 0;
    r = lookup_cfg_login((const char *)t, (int)n, svc, l);
    net_get_wipe(t, (n + 511) / 512 * 512);
    vPortFree(t);
    if (r) {                            /* never in the log, whoever would write it (log.h) */
        log_secret(LOG_SECRET_LOOKUP + svc, l->pass);
    }
    return r;
}

/* the login, told from another one: never 0. It is not the login */
static uint32_t mark_of(const struct lookup_login *l)
{
    uint32_t c = crc32((const uint8_t *)l, sizeof *l);

    return c ? c : 1;
}

/* the answer into LOOKUP.BIN: 0, or -1. The file is read, one record
 * changed (the call's own, a free one, or the oldest) and written whole */
static int save(const struct sbx_lookup_rec *r)
{
    uint32_t n, dir;
    uint8_t *old = load(SDF_LOOKUP, LOOKUP_FILE_MAX, &n), *t;
    int slot, e = -1;

    if (heap_room(LOOKUP_FILE_MAX) && (t = pvPortMalloc(LOOKUP_FILE_MAX))) {
        memset(t, 0, LOOKUP_FILE_MAX);
        n -= n % SBX_LOOKUP_CACHE_LEN;
        if (old)
            memcpy(t, old, n);
        slot = sbx_lookup_cache_slot(t, n, LOOKUP_SLOTS, r->source, r->call);
        if (slot >= 0 && slot < LOOKUP_SLOTS &&
            sbx_lookup_cache_pack(r, t + slot * SBX_LOOKUP_CACHE_LEN, SBX_LOOKUP_CACHE_LEN) >= 0) {
            if (n < (uint32_t)(slot + 1) * SBX_LOOKUP_CACHE_LEN)
                n = (uint32_t)(slot + 1) * SBX_LOOKUP_CACHE_LEN;
            if (!sdp_file_dir(SDF_LOOKUP, &dir))
                e = fat_done(fat_write(dir, sdp_file_name(SDF_LOOKUP), t, n, DATE, 0));
        }
        vPortFree(t);
    }
    if (old)
        vPortFree(old);
    if (e)
        LOGW("%s: not written (%d)", LOOKUPS_FILE, e);
    return e ? -1 : 0;
}

/* @svc's saved answer for @call: 1, 0 none */
static int saved_for(int svc, const char *call, struct sbx_lookup_rec *r)
{
    uint32_t n;
    uint8_t *t = load(SDF_LOOKUP, LOOKUP_FILE_MAX, &n);
    int found = t && !sbx_lookup_cache_find(t, n, svc, call, r);

    if (t)
        vPortFree(t);
    return found;
}

/* -------------------------------------------------------------- one job */

static void forget_sessions(void)
{
    net_get_wipe(ses, sizeof ses);
    for (int k = 0; k < LOOKUP_LOGINS; k++)
        log_secret(LOG_SECRET_LOOKUP + k, 0);
}

static void job_end(int why)
{
    if (j) {
        net_get_stop(&j->g);
        net_get_wipe(j, sizeof *j);
        vPortFree(j);
        j = 0;
    }
    taskENTER_CRITICAL();
    q.why = why;
    taskEXIT_CRITICAL();
}

/* this service has no answer for us: the other one's turn is next (never
 * called from here: no function of a job comes back to itself) */
static void not_here(int why)
{
    if (j->worst != STN_WHY_REFUSED && (why != STN_WHY_NO_ACCOUNT || j->worst < 0))
        j->worst = why;                 /* a refused login is always said */
    j->svc++;
    j->next = 1;
}

/* the request in j->path on its way */
static void ask_now(uint32_t utc)
{
    int r = net_get_start(&j->g, sbx_lookup_host(j->svc), j->path, sbx_lookup_user_agent(), j->buf, sizeof j->buf, utc,
                          now_ms());

    net_get_wipe(j->path, sizeof j->path);
    if (r != NG_BUSY)
        not_here(STN_WHY_ANSWER);
}

static void ask_call(uint32_t utc)
{
    j->login = 0;
    if (sbx_lookup_call_path(j->svc, ses[j->svc].key, j->call, j->path, sizeof j->path) <= 0) {
        not_here(STN_WHY_NOT_LISTED);   /* not a call the library asks about */
        return;
    }
    ask_now(utc);
}

/* the login on its way, or the service passed over */
static void ask_login(uint32_t utc)
{
    struct lookup_login l;
    uint32_t mark;
    int n;

    net_get_wipe(ses[j->svc].key, sizeof ses[j->svc].key);
    if (!login_of(j->svc, &l)) {
        net_get_wipe(&l, sizeof l);
        not_here(STN_WHY_NO_ACCOUNT);
        return;
    }
    mark = mark_of(&l);
    n = sbx_lookup_login_path(j->svc, l.user, l.pass, j->path, sizeof j->path);
    net_get_wipe(&l, sizeof l);
    if (n <= 0) {                       /* a character the service has no place for */
        net_get_wipe(j->path, sizeof j->path);
        not_here(STN_WHY_NO_ACCOUNT);
        return;
    }
    ses[j->svc].of = mark;
    j->login = 1;
    ask_now(utc);
}

/* j->svc asked, or passed over; past the last one the job is over */
static void service_turn(void)
{
    struct sbx_lookup_rec had;
    struct lookup_login l;
    uint32_t wait = 0, utc = timeset_unix(&gps, now_ms()), mark;
    int have, d, was;

    j->next = 0;
    if (j->svc >= LOOKUP_LOGINS) {
        job_end(j->worst);
        return;
    }
    if (!wifi_address(0)) {
        job_end(STN_WHY_NO_WIFI);
        return;
    }
    if (!utc) {                         /* a certificate's dates can not be checked */
        job_end(STN_WHY_NO_CLOCK);
        return;
    }
    have = login_of(j->svc, &l);
    mark = mark_of(&l);
    net_get_wipe(&l, sizeof l);
    if (!have) {
        not_here(STN_WHY_NO_ACCOUNT);
        return;
    }
    if (ses[j->svc].refused == mark) {
        not_here(STN_WHY_REFUSED);      /* LOOKUP.TXT as it was: not sent again */
        return;
    }
    if (ses[j->svc].of != mark)         /* another login than the session's */
        net_get_wipe(&ses[j->svc], sizeof ses[j->svc]);
    was = saved_for(j->svc, j->call, &had);
    sbx_lookup_configure_in(rules, j->svc, 1, 1);
    /* the operator's own touch on this one station stands for "heard": the
     * library looks up no list and nothing by itself (docs/IDEAS.md, "for a
     * heard station or a typed call") */
    sbx_lookup_heard_call_in(rules, j->call, utc);
    d = sbx_lookup_check_in(rules, j->svc, j->call, 0, utc, 1, was ? &had : 0, &wait);
    if (d == SBX_LOOKUP_FRESH) {
        job_end(STN_WHY_FRESH);
        return;
    }
    if (d != SBX_LOOKUP_GO) {
        not_here(d == SBX_LOOKUP_DAILY_CAP ? STN_WHY_DAILY : d == SBX_LOOKUP_WAIT ? STN_WHY_WAIT : STN_WHY_NOT_LISTED);
        return;
    }
    j->again = 0;
    if (!ses[j->svc].key[0] || (j->svc == SBX_LOOKUP_HAMQTH && utc - ses[j->svc].made >= HAMQTH_S))
        ask_login(utc);
    else
        ask_call(utc);
}

static int link_why(int r)
{
    switch (r) {
    case NG_NO_WIFI:     return STN_WHY_NO_WIFI;
    case NG_NOT_CHECKED: return wifi_roots_wanted() ? STN_WHY_NOT_CHECKED : STN_WHY_NO_TLS;
    case NG_LINK_BUSY:   return STN_WHY_BUSY;
    case NG_NO_MEM:      return STN_WHY_NO_MEM;
    case NG_NO_HOST:
    case NG_REFUSED:
    case NG_TIMEOUT:
    case NG_LOST:        return STN_WHY_NO_LINK;
    default:             return STN_WHY_ANSWER;
    }
}

static int has_word(const char *t, const char *w)
{
    unsigned n = strlen(w);

    for (; *t; t++) {
        unsigned k = 0;

        while (k < n && (t[k] >= 'A' && t[k] <= 'Z' ? t[k] + 32 : t[k]) == w[k])
            k++;
        if (k == n)
            return 1;
    }
    return 0;
}

static void login_answer(const uint8_t *body, uint32_t len, uint32_t utc)
{
    char msg[64];
    int e = sbx_lookup_parse_session(j->svc, body, len, ses[j->svc].key, KEY_MAX, msg, sizeof msg);

    if (e) {
        net_get_wipe(ses[j->svc].key, KEY_MAX);
        if (msg[0])
            say_words(msg);
        if (e == SBX_LOOKUP_E_BAD_LOGIN) {
            ses[j->svc].refused = ses[j->svc].of;
            LOGW("%s refused the login", sbx_lookup_name(j->svc));
        }
        not_here(e == SBX_LOOKUP_E_BAD_LOGIN ? STN_WHY_REFUSED : STN_WHY_ANSWER);
        return;
    }
    ses[j->svc].made = utc;
    ses[j->svc].part = (uint8_t)has_word(msg, "subscri");
    ask_call(utc);
}

static void call_answer(const uint8_t *body, uint32_t len, uint32_t utc)
{
    struct sbx_lookup_rec r;
    char msg[64] = "";
    int e = sbx_lookup_parse_call(j->svc, body, len, utc, &r), why;

    if (e == SBX_LOOKUP_E_SESSION && !j->again) {
        j->again = 1;                   /* the session is over: one new login, then this call again */
        ask_login(utc);
        return;
    }
    if (e) {
        if (e == SBX_LOOKUP_E_SERVICE) {
            char key[KEY_MAX];

            (void)sbx_lookup_parse_session(j->svc, body, len, key, KEY_MAX, msg, sizeof msg);
            net_get_wipe(key, sizeof key);
            say_words(msg);
        }
        if (e == SBX_LOOKUP_E_SESSION)
            net_get_wipe(ses[j->svc].key, KEY_MAX);
        not_here(e == SBX_LOOKUP_E_NOT_FOUND ? STN_WHY_NOT_LISTED : e == SBX_LOOKUP_E_BAD_LOGIN ? STN_WHY_REFUSED
                                                                                               : STN_WHY_ANSWER);
        return;
    }
    /* the answer is for the call that was asked: a service may give a
     * station's newer call, and the card is looked at by the asked one */
    format(r.call, sizeof r.call, "%s", j->call);
    r.source = j->svc;
    why = save(&r) ? STN_WHY_NOT_SAVED : ses[j->svc].part && !r.has_pos && !r.grid[0] ? STN_WHY_NO_SUBSCRIPTION
                                                                                      : STN_WHY_SAVED;
    if (why != STN_WHY_NOT_SAVED) {
        saved_n++;
        stn_forget();                   /* the pages look at the card again */
    }
    LOGI("%s: an answer%s", sbx_lookup_name(j->svc), why == STN_WHY_NOT_SAVED ? ", not saved" : " saved");
    job_end(why);
}

static void job_step(void)
{
    uint32_t len, utc = timeset_unix(&gps, now_ms());
    const uint8_t *body;
    int r, sent;

    if (j->next) {
        service_turn();
        return;
    }
    r = net_get_step(&j->g, now_ms());

    if (r == NG_BUSY)
        return;
    sent = r == NG_OK || r == NG_CUT || r == NG_HTTP || r == NG_BAD_ANSWER || j->g.sent > 0;
    if (sent) {                         /* what never went counts for nothing */
        sent_n++;
        sbx_lookup_sent_in(rules, j->svc, utc);
        sbx_lookup_done_in(rules, j->svc, r == NG_OK || r == NG_CUT || (r == NG_HTTP && j->g.http < 500), utc);
    }
    if (r != NG_OK) {
        LOGW("%s: no answer (%d, HTTP %d)", sbx_lookup_name(j->svc), r, j->g.http);
        not_here(link_why(r));
        return;
    }
    body = net_get_body(&j->g, &len);
    if (j->login)
        login_answer(body, len, utc);
    else
        call_answer(body, len, utc);
    if (j && j->g.r != NG_BUSY)         /* (nothing more is on its way: an answer is not kept) */
        net_get_wipe(j->buf, sizeof j->buf);
}

static void job_start(void)
{
    if (!row_on()) {
        job_end(STN_WHY_OFF);
        return;
    }
    if (!rules && heap_room(sbx_lookup_work_size()) && (rules = pvPortMalloc(sbx_lookup_work_size())) &&
        sbx_lookup_work_init(rules, sbx_lookup_work_size())) {
        vPortFree(rules);
        rules = 0;
    }
    if (!rules || !heap_room(sizeof *j) || !(j = pvPortMalloc(sizeof *j))) {
        job_end(STN_WHY_NO_MEM);
        return;
    }
    memset(j, 0, sizeof *j);
    taskENTER_CRITICAL();
    memcpy(j->call, q.call, sizeof j->call);
    taskEXIT_CRITICAL();
    j->worst = -1;
    j->next = 1;
    asked_n++;
}

/* ------------------------------------------------- a login typed here */

int lookup_net_put(int svc, int pass, const char *value)
{
    if (put.state == LOOKUP_PUT_BUSY || strlen(value) > LOOKUP_PASS_MAX)
        return -1;
    put.svc = svc;
    put.pass = pass;
    put.write = 1;
    format(put.value, sizeof put.value, "%s", value);
    __asm__ volatile("" ::: "memory");  /* the state last: it hands the rest over */
    put.state = LOOKUP_PUT_BUSY;
    return 0;
}

void lookup_net_look(void)
{
    if (put.state == LOOKUP_PUT_BUSY)
        return;
    put.write = 0;
    __asm__ volatile("" ::: "memory");
    put.state = LOOKUP_PUT_BUSY;
}

int lookup_net_logins(int *have)
{
    int s = put.state;

    *have = put.have;
    return s;
}

static void put_step(void)
{
    uint32_t dir, c, size = 0;
    int r = LOOKUP_PUT_FAILED, n = -1, at = E_NOCARD;
    char *t = 0;

    if ((ic705_dir || !card_open()) && ic705_dir && !(at = sdp_file_dir(SDF_LOOKUP_TXT, &dir)))
        at = fat_find_in(dir, sdp_file_name(SDF_LOOKUP_TXT), 0, &c, &size);
    /* a file that is there but cannot be read, or is too long to be ours, is
       never written over */
    if ((!at || at == E_NOFILE) && size <= LOOKUP_CFG_FILE_MAX && heap_room(LOOKUP_CFG_FILE_MAX) &&
        (t = pvPortMalloc(LOOKUP_CFG_FILE_MAX))) {
        memset(t, 0, LOOKUP_CFG_FILE_MAX);
        if (at == E_NOFILE)
            size = 0;
        if (!size || !fat_load(c, size, (uint8_t *)t, LOOKUP_CFG_FILE_MAX))
            n = (int)size;
        if (n >= 0 && put.write) {
            n = lookup_cfg_put(t, n, LOOKUP_CFG_FILE_MAX, put.svc, put.pass, put.value);
            if (n > 0 && fat_done(fat_write(dir, sdp_file_name(SDF_LOOKUP_TXT), (const uint8_t *)t, (uint32_t)n, DATE, 0)))
                n = -1;
        }
        if (n >= 0) {
            put.have = lookup_cfg_have(t, n);
            r = LOOKUP_PUT_OK;
        }
        net_get_wipe(t, LOOKUP_CFG_FILE_MAX);
        vPortFree(t);
    }
    net_get_wipe(put.value, sizeof put.value);
    if (put.write) {
        LOGI("%s: a login typed on the radio %s", LOOKUP_TXT_FILE, r == LOOKUP_PUT_OK ? "saved" : "NOT saved");
        if (!j)
            forget_sessions();          /* the next look-up logs in with it */
    }
    __asm__ volatile("" ::: "memory");
    put.state = r;
}

void lookup_net_poll(void)
{
    if (put.state == LOOKUP_PUT_BUSY)
        put_step();
    if (j) {
        if (row_on()) {
            job_step();
        } else {
            job_end(STN_WHY_OFF);
            forget_sessions();
        }
        return;
    }
    if (lookup_net_busy()) {
        job_start();
        return;
    }
    if (now_ms() - looked_ms >= 1000) { /* turned OFF: nothing of a login stays */
        looked_ms = now_ms();
        if ((ses[0].of || ses[1].of) && !row_on())
            forget_sessions();
    }
}

void lookup_net_report(void)
{
    char words[64];
    int why, have[LOOKUP_LOGINS];

    for (int k = 0; k < LOOKUP_LOGINS; k++) {
        struct lookup_login l;

        have[k] = login_of(k, &l);
        net_get_wipe(&l, sizeof l);
    }
    taskENTER_CRITICAL();
    why = q.call[0] ? q.why : -1;
    memcpy(words, q.words, sizeof words);
    taskEXIT_CRITICAL();
    say("lookup: %s (SET > Function > Call Lookup); %s: QRZ login %s, HamQTH login %s; %lu asked, %lu requests, %lu "
        "saved in %s\n", row_on() ? "ON" : "OFF", LOOKUP_TXT_FILE, have[0] ? "there" : "none", have[1] ? "there" : "none",
        (unsigned long)asked_n, (unsigned long)sent_n, (unsigned long)saved_n, LOOKUPS_FILE);
    if (why >= 0)
        say("lookup: the last: %s%s%s\n", stn_why_text(why), words[0] ? " / " : "", words);
}
