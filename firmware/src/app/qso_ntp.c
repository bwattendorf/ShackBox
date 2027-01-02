/* Network time (SNTP): see qso_ntp.h. */
#define LOG_TAG "ntp"
#include "qso_ntp.h"
#include "shackbox_sntp.h"
#include "FreeRTOS.h"
#include "task.h"
#include "gps.h"
#include "lib.h"
#include "log.h"
#include "ontime.h"
#include "settings.h"
#include "timeset.h"
#include "udp_ntp.h"
#include "wifi.h"

_Static_assert(QSO_NTP_FRESH_MS == ONTIME_NET_MS, "fresh is one thing");
_Static_assert(UDP_NTP_LEN == SBX_SNTP_PACKET_LEN, "one datagram");
_Static_assert(UDP_NTP_HOST == QSO_NTP_SERVER_MAX, "a server's name fits");
_Static_assert(sizeof ((struct settings *)0)->ntp_host == QSO_NTP_SERVER_MAX - 1, "a name of 62 letters");

/* ---- the pure policy and packet logic (driven by the test and the poll) ---- */

int qso_ntp_due(const struct qso_ntp_state *s, uint32_t now_ms)
{
    if (!s || !s->cfg.on || !s->cfg.server[0])
        return 0;                       /* off, or no server: never a built-in one */
    if (s->stopped)
        return 0;
    if (!s->asked)
        return 1;
    return now_ms - s->sent_ms >= (s->wait_ms ? s->wait_ms : QSO_NTP_ASK_MS);
}

int qso_ntp_build(struct qso_ntp_state *s, uint32_t now_unix, uint32_t now_ms, uint8_t *out,
                  uint32_t cap)
{
    uint64_t tx;
    int n;

    if (!s || !s->cfg.on || !s->cfg.server[0])
        return -1;                      /* with SNTP off, or no server, no packet is built */
    /* (on its way the Wi-Fi task puts random bits in the transmit time's
     * place: udp_ntp.h; these are for a module that gave none) */
    tx = sbx_sntp_from_unix((int64_t)now_unix, now_ms * 2654435761u);
    n = sbx_sntp_request(out, cap, tx);
    if (n != SBX_SNTP_PACKET_LEN)
        return -1;
    s->sent_tx = tx;
    s->sent_ms = now_ms;
    s->asked = 1;
    s->wait_ms = 0;
    return n;
}

/* an NTP time as Unix ms */
static int64_t ms_of(uint64_t ntp)
{
    return sbx_sntp_to_unix(ntp) * 1000 + (int64_t)(((ntp & 0xFFFFFFFFu) * 1000u) >> 32);
}

/* a 16.16 count of seconds as ms, up */
static uint32_t short_ms(uint32_t v)
{
    return (uint32_t)(((uint64_t)v * 1000u + 0xFFFFu) >> 16);
}

int qso_ntp_reply(struct qso_ntp_state *s, const uint8_t *buf, uint32_t len, uint32_t now_ms,
                  int64_t gps_unix)
{
    struct sbx_sntp_reply reply;
    int64_t skew, came, gone, there, trip;
    uint32_t dist;
    int r;

    if (!s)
        return SBX_SNTP_NULL;
    if (sbx_sntp_parse(buf, len, &reply) != 0)
        return SBX_SNTP_NULL;
    if ((r = sbx_sntp_check(&reply, s->sent_tx)) != SBX_SNTP_OK)
        return r;                       /* bogus, kiss of death, unsynced ...: nothing held */
    if (gps_unix) {                     /* a sanity bound when GPS is up */
        skew = sbx_sntp_gps_skew_s(&reply, gps_unix);
        if (skew < -86400 || skew > 86400)
            return SBX_SNTP_BOGUS;      /* more than a day off GPS: do not trust it */
    }
    came = ms_of(reply.receive);
    gone = ms_of(reply.transmit);
    if (gone <= 0)
        return SBX_SNTP_BOGUS;
    /* the round trip less the time the server had it (a ms may be lost at
     * each end: the ticks are whole) */
    there = gone - came;
    trip = (int64_t)(now_ms - s->sent_ms) - there;
    if (there < 0 || trip < -2)
        return SBX_SNTP_BOGUS;          /* longer there than we waited */
    if (trip < 0)
        trip = 0;
    dist = short_ms(reply.root_delay) / 2 + 1 + short_ms(reply.root_dispersion);
    if (dist > QSO_NTP_DIST_MS)
        return SBX_SNTP_UNSYNC;
    s->have = 1;
    s->unix_ms = gone + trip / 2;
    s->unix_s = (uint32_t)(s->unix_ms / 1000);
    s->at_ms = now_ms;
    s->err_ms = (uint32_t)((trip + 1) / 2) + dist + ONTIME_STEP_MS;
    return 0;
}

static uint32_t hourly(const struct qso_ntp_state *s)
{
    return QSO_NTP_ASK_MS << s->slow;
}

void qso_ntp_took(struct qso_ntp_state *s, int slots)
{
    s->why = QSO_NTP_WHY_NONE;
    s->fails = 0;
    if (slots)
        s->again = 0;
    if (!slots && !s->slow && s->again < QSO_NTP_AGAIN_N) {
        s->again++;
        s->wait_ms = QSO_NTP_AGAIN_MS;
    } else {
        s->again = 0;
        s->wait_ms = hourly(s);
    }
}

void qso_ntp_failed(struct qso_ntp_state *s, int why, int kiss)
{
    s->why = (uint8_t)why;
    if (kiss == SBX_SNTP_KISS_DENY || kiss == SBX_SNTP_KISS_RSTR) {
        s->stopped = 1;
        s->why = QSO_NTP_WHY_REFUSED;
        return;
    }
    if (kiss == SBX_SNTP_KISS_RATE && s->slow < QSO_NTP_SLOW_MAX)
        s->slow++;
    s->wait_ms = hourly(s);
    if (kiss < 0 && !s->slow && s->fails < 7)
        s->wait_ms = QSO_NTP_RETRY_MS << s->fails;
    if (s->fails < 255)
        s->fails++;
}

uint32_t qso_ntp_time(const struct qso_ntp_state *s, uint32_t now_ms)
{
    if (!s || !s->have || now_ms - s->at_ms >= QSO_NTP_FRESH_MS)
        return 0;
    return (uint32_t)((s->unix_ms + (now_ms - s->at_ms)) / 1000);   /* carried on by the tick */
}

/* ---- the radio ---- */

static struct qso_ntp_state live;       /* off, no server; the remote task's */
static volatile uint8_t last_why;       /* live.why, for the page */
static char refused[QSO_NTP_SERVER_MAX]; /* the server that said DENY or RSTR */
static char slowed[QSO_NTP_SERVER_MAX]; /* ... RATE */
static uint8_t slowed_by;
static uint8_t waiting, begun;
/* whatever was switched meanwhile (QSO_NTP_GAP_MS, QSO_NTP_HOUR_N) */
static uint32_t ask_at, hour_at;
static uint8_t hour_n;

uint32_t qso_net_time(uint32_t now_ms)
{
    uint32_t u, age;

    (void)now_ms;
    return ontime_net(&u, &age) ? u : 0;
}

static void saved_cfg(struct qso_ntp_cfg *c)
{
    struct { char host[63]; uint8_t on; } k;

    _Static_assert(offsetof(struct settings, ntp_on) == offsetof(struct settings, ntp_host) + 63 && sizeof k == 64,
                   "the two fields in one read");
    settings_read(offsetof(struct settings, ntp_host), &k, sizeof k);
    memset(c, 0, sizeof *c);
    memcpy(c->server, k.host, sizeof k.host);   /* its last byte stays 0 */
    c->on = k.on == NTP_SAVED_ON;
}

/* 1 a question may go out now, and is counted */
static int may_ask(uint32_t now)
{
    if (hour_n && now - ask_at < QSO_NTP_GAP_MS)
        return 0;
    if (hour_n && now - hour_at >= QSO_NTP_ASK_MS)
        hour_n = 0;
    if (hour_n >= QSO_NTP_HOUR_N)
        return 0;
    if (!hour_n)
        hour_at = now;
    hour_n++;
    ask_at = now;
    return 1;
}

/* the owner changed something: what was asked is not waited for, and the time
 * of a server that is OFF or no longer the one chosen goes */
static void follow(const struct qso_ntp_cfg *c)
{
    if (waiting)
        udp_ntp_cancel();
    waiting = 0;
    ontime_net_clear();
    memset(&live, 0, sizeof live);
    live.cfg = *c;
    live.stopped = c->server[0] && !strcmp(c->server, refused);
    live.slow = c->server[0] && !strcmp(c->server, slowed) ? slowed_by : 0;
    if (live.stopped)
        live.why = QSO_NTP_WHY_REFUSED;
}

static void answer(const struct udp_ntp_result *u, uint32_t now)
{
    struct sbx_sntp_reply reply;
    int r, kiss = -1;

    live.sent_tx = 0;
    for (int i = 0; i < 8; i++)
        live.sent_tx = live.sent_tx << 8 | u->tx[i];
    live.sent_ms = u->sent_ms;
    r = qso_ntp_reply(&live, u->pkt, sizeof u->pkt, u->at_ms, timeset_unix(&gps, now));
    if (r == 0 && ontime_net_give(live.unix_ms, live.err_ms, live.at_ms) == ONTIME_EARLY)
        r = SBX_SNTP_BOGUS;             /* a date that can not be */
    if (r == 0) {
        LOGI("%s: answered, within %u ms", live.cfg.server, (unsigned)live.err_ms);
        qso_ntp_took(&live, live.err_ms <= ONTIME_SLOT_ERR_MS);
        return;
    }
    live.have = 0;
    if (r == SBX_SNTP_KOD && !sbx_sntp_parse(u->pkt, sizeof u->pkt, &reply))
        kiss = sbx_sntp_kiss(&reply, 0);
    LOGW("%s: an answer not to be used (%d%s)", live.cfg.server, r,
         kiss == SBX_SNTP_KISS_RATE ? ", RATE: asked less often" : kiss == SBX_SNTP_KISS_DENY ? ", DENY: not asked again"
         : kiss == SBX_SNTP_KISS_RSTR ? ", RSTR: not asked again" : "");
    qso_ntp_failed(&live, QSO_NTP_WHY_BAD, kiss);
    if (live.stopped)
        memcpy(refused, live.cfg.server, sizeof refused);
    if (kiss == SBX_SNTP_KISS_RATE) {
        memcpy(slowed, live.cfg.server, sizeof slowed);
        slowed_by = live.slow;
    }
}

static void step(uint32_t now)
{
    uint8_t pkt[UDP_NTP_LEN];
    struct udp_ntp_result u;
    struct qso_ntp_cfg c;

    saved_cfg(&c);
    if (!begun) {                       /* the first time: one that came along from a card app stays */
        uint32_t t, age;

        begun = 1;
        if (c.on && c.server[0]) {
            live.cfg = c;
            if (ontime_net(&t, &age)) {
                live.asked = 1;
                live.sent_ms = now - age * 1000u;
            }
        } else {
            follow(&c);
        }
    } else if (c.on != live.cfg.on || strcmp(c.server, live.cfg.server)) {
        follow(&c);
    }
    if (!live.cfg.on || !live.cfg.server[0])
        return;
    if (waiting) {
        enum udp_ntp_state st = udp_ntp_take(&u);

        if (st == UDP_NTP_BUSY)
            return;
        waiting = 0;
        if (st == UDP_NTP_ANSWER)
            answer(&u, now);
        else
            qso_ntp_failed(&live, st == UDP_NTP_NO_NAME ? QSO_NTP_WHY_NO_NAME
                                  : st == UDP_NTP_NO_NET ? QSO_NTP_WHY_NO_WIFI : QSO_NTP_WHY_NO_ANSWER, -1);
        return;
    }
    if (!wifi_address(0)) {
        if (live.why == QSO_NTP_WHY_NONE && !live.asked)
            live.why = QSO_NTP_WHY_NO_WIFI;
        if (live.fails)                 /* joined again: soon (may_ask's gap stays) */
            live.fails = 0, live.wait_ms = live.slow ? live.wait_ms : QSO_NTP_RETRY_MS;
        return;
    }
    if (live.why == QSO_NTP_WHY_NO_WIFI && !live.asked)
        live.why = QSO_NTP_WHY_NONE;
    if (!qso_ntp_due(&live, now) || !may_ask(now))
        return;
    if (qso_ntp_build(&live, timeset_unix(&gps, now), now, pkt, sizeof pkt) == SBX_SNTP_PACKET_LEN &&
        !udp_ntp_ask(live.cfg.server, pkt))
        waiting = 1;
}

void qso_ntp_poll(void)
{
    static uint32_t last;
    uint32_t now = (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;

    if (!settings_ready() || (begun && now - last < 200))
        return;
    last = now;
    step(now);
    last_why = live.why;
}

/* ---- the page's ---- */

void qso_ntp_status(struct qso_ntp_status *s)
{
    struct qso_ntp_cfg c;
    uint32_t u;

    saved_cfg(&c);
    memset(s, 0, sizeof *s);
    s->on = c.on;
    memcpy(s->server, c.server, sizeof s->server);
    s->why = last_why;
    s->have = c.on && ontime_net(&u, &s->age_s);
    s->slots = s->have && ontime_net_slots();
}

static int put(struct settings *s, void *arg)
{
    const struct qso_ntp_cfg *c = arg;

    s->ntp_on = c->on ? NTP_SAVED_ON : 0;
    memcpy(s->ntp_host, c->server, sizeof s->ntp_host);
    return 1;
}

/* @from as a host's name, in small letters: letters, digits, '-' and '.' */
static int name_of(char *to, const char *from)
{
    int n = 0;

    for (; *from; from++) {
        char c = *from >= 'A' && *from <= 'Z' ? (char)(*from + 32) : *from;

        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '.') || n >= QSO_NTP_SERVER_MAX - 2)
            return -1;
        to[n++] = c;
    }
    to[n] = 0;
    return n ? 0 : -1;
}

int qso_ntp_set(int on, const char *server)
{
    struct qso_ntp_cfg c, n;

    saved_cfg(&c);
    c.on = on;
    if (server) {
        memset(&n, 0, sizeof n);
        if (name_of(n.server, server))
            return -1;
        memcpy(c.server, n.server, sizeof c.server);
    }
    settings_update(put, &c);
    return 0;
}

const char *qso_ntp_listed(int i)
{
    static const char *const names[] = { "time.nist.gov", "time.cloudflare.com", "ntp.se", "ntp.nict.jp" };

    return i >= 0 && i < (int)(sizeof names / sizeof names[0]) ? names[i] : 0;
}
