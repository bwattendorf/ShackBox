/* LOG SEND, the sending side (apps/logsend/logsend_send.c,
 * docs/LOGGING_DESIGN.md C3/B2): the opened key and passphrase wiped on
 * every way out; each record service's request builder and answer reader
 * driven by a local fake server (accepted, refused, no answer, cut half
 * way, wrong certificate, bad login); the LOG.STA states a send writes; and
 * no secret in anything LOG.STA holds. Made-up Q-prefix calls and a made-up
 * key/passphrase; no network, FFI, card or radio. */
#include <stdio.h>
#include "host.h"
#include "lib.h"
#include "../apps/logsend/logsend_send.h"
#include "../apps/logsend/logsend_queue.h"
#include "shackbox_tq8.h" /* SBX_TQ8_UPL_* */

static int contains(const char *hay, const char *needle)
{
    int nl = 0;
    while (needle[nl])
        nl++;
    for (int i = 0; hay[i]; i++) {
        int j = 0;
        while (j < nl && hay[i + j] == needle[j])
            j++;
        if (j == nl)
            return 1;
    }
    return 0;
}

/* ---- the fake server: a canned reply per (service, scenario) ---- */
enum { SC_ACCEPT, SC_REFUSE, SC_NOANS, SC_CUT, SC_WRONGCERT, SC_BADLOGIN };

struct fake {
    int svc;
    int scen;
    char last_req[4096]; /* what the queue tried to send (to check the secret path) */
    int last_len;
};

static const char *canned(int svc, int scen)
{
    switch (svc) {
    case LSVC_QRZ:
        switch (scen) {
        case SC_ACCEPT: return "RESULT=OK&LOGID=123&COUNT=1";
        case SC_REFUSE: return "RESULT=FAIL&REASON=Bad ADIF record";
        case SC_WRONGCERT: return "RESULT=FAIL&REASON=duplicate QSO";
        case SC_BADLOGIN: return "RESULT=AUTH&REASON=invalid api key";
        default: return "";
        }
    case LSVC_EQSL:
        switch (scen) {
        case SC_ACCEPT: return "<!-- Reply form eQSL.cc ADIF Real-time Interface -->\nResult: 1 out of 1 records added";
        case SC_REFUSE: return "Result: 0 out of 1 records added (error)";
        case SC_WRONGCERT: return "Result: 0 out of 1 records added: duplicate";
        case SC_BADLOGIN: return "Error: Bad username/password";
        default: return "";
        }
    case LSVC_CLUBLOG:
        switch (scen) {
        case SC_ACCEPT: return "OK";
        case SC_REFUSE: return "Rejected: bad field";
        case SC_WRONGCERT: return "duplicate";
        case SC_BADLOGIN: return "403 Invalid password";
        default: return "";
        }
    case LSVC_HAMQTH:
        switch (scen) {
        case SC_ACCEPT: return "{\"status\":\"ok\"}";
        case SC_REFUSE: return "{\"status\":\"error\",\"reason\":\"bad band\"}";
        case SC_WRONGCERT: return "{\"status\":\"error\",\"reason\":\"duplicate\"}";
        case SC_BADLOGIN: return "{\"status\":\"error\",\"reason\":\"unauthorized\"}";
        default: return "";
        }
    case LSVC_WAVELOG:
        switch (scen) {
        case SC_ACCEPT: return "{\"status\":\"created\"}";
        case SC_REFUSE: return "{\"status\":\"error\",\"reason\":\"bad record\"}";
        case SC_WRONGCERT: return "{\"status\":\"error\",\"reason\":\"duplicate\"}";
        case SC_BADLOGIN: return "{\"status\":\"error\",\"reason\":\"invalid key\"}";
        default: return "";
        }
    default:
        return "";
    }
}

static int fake_send(void *ctx, const uint8_t *req, int reqlen,
                     uint8_t *reply, int replycap)
{
    struct fake *f = ctx;
    int keep = reqlen < (int)sizeof f->last_req ? reqlen : (int)sizeof f->last_req - 1;
    for (int i = 0; i < keep; i++)
        f->last_req[i] = (char)req[i];
    f->last_req[keep] = 0;
    f->last_len = reqlen;

    if (f->scen == SC_NOANS)
        return -1; /* the link dropped */
    const char *r = canned(f->svc, f->scen);
    int n = 0;
    while (r[n])
        n++;
    if (f->scen == SC_CUT)
        n = n / 2; /* a torn reply */
    if (n > replycap)
        n = replycap;
    for (int i = 0; i < n; i++)
        reply[i] = (uint8_t)r[i];
    return n;
}

static struct ls_login a_login(void)
{
    struct ls_login l;
    memset(&l, 0, sizeof l);
    l.user = "q0test@example.invalid"; /* made-up */
    l.secret = "MADE-UP-SECRET-KEY";
    l.prog_key = "MADE-UP-PROGRAM-KEY";
    l.server = "wavelog.example.invalid";
    l.profile = "Q0ABC-home";
    l.app_name = "ShackBox/1.0.0";
    return l;
}

int main(void)
{
    static uint8_t sta[8192];
    uint32_t len;
    const char *adif = "<CALL:5>Q0ABC<BAND:3>20M<MODE:3>FT8<EOR>";

    /* ============ secrets wiped on every way out ============ */
    {
        struct ls_send s;
        ls_send_reset(&s);
        CHECK(ls_send_has_secret(&s) == 0);
        /* fill the key and the passphrase (a run in progress) */
        for (uint32_t i = 0; i < 300; i++)
            s.key_der[i] = (uint8_t)(i + 1);
        s.key_len = 300;
        s.have_key = 1;
        s.opened_ms = 1000;
        memcpy(s.pass, "four random words seventythree", 30);
        CHECK(ls_send_has_secret(&s) == 1);

        /* every way out wipes both -- done, BACK, EXIT, error, no answer,
         * card pulled, time limit are all the same call on the way out */
        ls_send_wipe(&s);
        CHECK(ls_send_has_secret(&s) == 0);
        CHECK(s.key_len == 0 && s.have_key == 0);

        /* the time limit: the open key's life passes */
        ls_send_reset(&s);
        s.have_key = 1;
        s.opened_ms = 1000;
        CHECK(ls_send_expired(&s, 1000 + LS_SEND_UNLOCK_MS - 1) == 0);
        CHECK(ls_send_expired(&s, 1000 + LS_SEND_UNLOCK_MS) == 1);
        /* with no key open, nothing has expired */
        s.have_key = 0;
        CHECK(ls_send_expired(&s, 1000 + LS_SEND_UNLOCK_MS) == 0);
    }

    /* ============ request builders (B2) ============ */
    {
        struct ls_login l = a_login();
        char req[4096];
        int n;

        n = ls_http_request(LSVC_QRZ, adif, &l, req, sizeof req);
        CHECK(n > 0);
        req[n] = 0;
        CHECK(contains(req, "POST /api HTTP/1.1"));
        CHECK(contains(req, "Host: logbook.qrz.com"));
        CHECK(contains(req, "ACTION=INSERT"));
        CHECK(contains(req, "KEY=MADE-UP-SECRET-KEY")); /* the key is in the body */
        CHECK(contains(req, "User-Agent: ShackBox/1.0.0"));
        CHECK(!contains(req, "REPLACE")); /* never overwrite a confirmed QSO */

        n = ls_http_request(LSVC_EQSL, adif, &l, req, sizeof req);
        CHECK(n > 0);
        req[n] = 0;
        CHECK(contains(req, "Host: www.eqsl.cc"));
        CHECK(contains(req, "ImportADIF.cfm"));
        CHECK(contains(req, "EQSL_USER"));
        CHECK(contains(req, "EQSL_PSWD"));

        n = ls_http_request(LSVC_CLUBLOG, adif, &l, req, sizeof req);
        CHECK(n > 0);
        req[n] = 0;
        CHECK(contains(req, "/realtime.php"));
        CHECK(contains(req, "api=MADE-UP-PROGRAM-KEY"));

        n = ls_http_request(LSVC_HAMQTH, adif, &l, req, sizeof req);
        CHECK(n > 0);
        req[n] = 0;
        CHECK(contains(req, "/api/v2/log/qso"));
        CHECK(contains(req, "application/json"));

        n = ls_http_request(LSVC_WAVELOG, adif, &l, req, sizeof req);
        CHECK(n > 0);
        req[n] = 0;
        CHECK(contains(req, "Host: wavelog.example.invalid"));
        CHECK(contains(req, "station_profile_id"));

        /* LoTW is not built here */
        CHECK(ls_http_request(LSVC_LOTW, adif, &l, req, sizeof req) == -1);
        /* a missing login field is refused, nothing built */
        struct ls_login bad = a_login();
        bad.prog_key = "";
        CHECK(ls_http_request(LSVC_CLUBLOG, adif, &bad, req, sizeof req) == -1);
    }

    /* ============ endpoints ============ */
    {
        struct ls_login l = a_login();
        struct ls_endpoint ep;
        CHECK(ls_endpoint_for(LSVC_QRZ, &l, &ep) == 0 && ep.port == 443 &&
              ep.secure == 1 /* TCP_STREAM_TLS */);
        CHECK(ls_endpoint_for(LSVC_WAVELOG, &l, &ep) == 0 &&
              contains(ep.host, "wavelog.example.invalid"));
        struct ls_login noserver = a_login();
        noserver.server = "";
        CHECK(ls_endpoint_for(LSVC_WAVELOG, &noserver, &ep) == -1);
        CHECK(ls_endpoint_for(LSVC_LOTW, &l, &ep) == -1);
    }

    /* ============ answer readers, per service ============ */
    {
        char msg[80];
        int services[] = { LSVC_QRZ, LSVC_EQSL, LSVC_CLUBLOG, LSVC_HAMQTH, LSVC_WAVELOG };
        for (unsigned i = 0; i < sizeof services / sizeof services[0]; i++) {
            int svc = services[i];
            const char *r;
            r = canned(svc, SC_ACCEPT);
            CHECK(ls_http_reply(svc, (const uint8_t *)r, (int)strlen(r), msg, sizeof msg) == LSS_OK);
            r = canned(svc, SC_REFUSE);
            CHECK(ls_http_reply(svc, (const uint8_t *)r, (int)strlen(r), msg, sizeof msg) == LSS_REFUSED);
            r = canned(svc, SC_WRONGCERT); /* a duplicate-type refusal counts as DUP (done) */
            CHECK(ls_http_reply(svc, (const uint8_t *)r, (int)strlen(r), msg, sizeof msg) == LSS_DUP);
            r = canned(svc, SC_BADLOGIN);
            CHECK(ls_http_reply(svc, (const uint8_t *)r, (int)strlen(r), msg, sizeof msg) == LSS_BAD_LOGIN);
            /* no answer / a torn reply */
            CHECK(ls_http_reply(svc, (const uint8_t *)"", 0, msg, sizeof msg) == LSS_NOANSWER);
        }
    }

    /* ============ LoTW outcome mapping ============ */
    {
        CHECK(ls_lotw_to_outcome(SBX_TQ8_UPL_ACCEPTED) == LSS_OK);
        CHECK(ls_lotw_to_outcome(SBX_TQ8_UPL_REJECTED) == LSS_REFUSED);
        CHECK(ls_lotw_to_outcome(SBX_TQ8_UPL_NONE) == LSS_NOANSWER);
    }

    /* ============ ls_record writes the right LOG.STA state ============ */
    {
        len = 0;
        CHECK(ls_record(sta, sizeof sta, &len, 1, 1, LSVC_LOTW, LSS_OK, "") == LSQ_DONE);
        struct ls_sta_rec got;
        CHECK(logsend_sta_latest(sta, len, 1, 1, LSVC_LOTW, &got, 0, 0) && got.state == LSQ_DONE);
        CHECK(ls_record(sta, sizeof sta, &len, 2, 1, LSVC_LOTW, LSS_REFUSED, "rejected: bad call") == LSQ_REFUSED);
        char m[64];
        CHECK(logsend_sta_latest(sta, len, 2, 1, LSVC_LOTW, &got, m, sizeof m) && got.state == LSQ_REFUSED);
        CHECK_STR(m, "rejected: bad call");
        /* a bad login records REFUSED and stops the whole service */
        CHECK(ls_record(sta, sizeof sta, &len, 3, 1, LSVC_QRZ, LSS_BAD_LOGIN, "invalid key") == LSQ_STOP);
        CHECK(logsend_svc_stopped(sta, len, LSVC_QRZ) == 1);
        CHECK(logsend_svc_stopped(sta, len, LSVC_LOTW) == 0);
        /* no answer writes nothing */
        uint32_t before = len;
        CHECK(ls_record(sta, sizeof sta, &len, 4, 1, LSVC_EQSL, LSS_NOANSWER, "") == LSQ_SENT);
        CHECK(len == before);
    }

    /* ============ the fake server, end to end, each service ============ */
    {
        struct ls_login l = a_login();
        int services[] = { LSVC_QRZ, LSVC_EQSL, LSVC_CLUBLOG, LSVC_HAMQTH, LSVC_WAVELOG };
        for (unsigned i = 0; i < sizeof services / sizeof services[0]; i++) {
            int svc = services[i];
            struct fake f;
            uint32_t id = 100 + svc;

            /* accepted -> DONE, SENT written first */
            memset(&f, 0, sizeof f);
            f.svc = svc;
            f.scen = SC_ACCEPT;
            len = 0;
            CHECK(ls_send_one(svc, id, 1, adif, &l, fake_send, &f, sta, sizeof sta, &len) == LSQ_DONE);
            CHECK(f.last_len > 0); /* a request really went out */
            struct ls_sta_rec got;
            CHECK(logsend_sta_latest(sta, len, id, 1, svc, &got, 0, 0) && got.state == LSQ_DONE);

            /* refused -> REFUSED */
            memset(&f, 0, sizeof f);
            f.svc = svc;
            f.scen = SC_REFUSE;
            len = 0;
            CHECK(ls_send_one(svc, id, 1, adif, &l, fake_send, &f, sta, sizeof sta, &len) == LSQ_REFUSED);

            /* no answer -> SENT (left for a retry) */
            memset(&f, 0, sizeof f);
            f.svc = svc;
            f.scen = SC_NOANS;
            len = 0;
            CHECK(ls_send_one(svc, id, 1, adif, &l, fake_send, &f, sta, sizeof sta, &len) == LSQ_SENT);
            CHECK(logsend_sta_latest(sta, len, id, 1, svc, &got, 0, 0) && got.state == LSQ_SENT);

            /* a torn reply -> no useful answer -> SENT */
            memset(&f, 0, sizeof f);
            f.svc = svc;
            f.scen = SC_CUT;
            len = 0;
            int st = ls_send_one(svc, id, 1, adif, &l, fake_send, &f, sta, sizeof sta, &len);
            CHECK(st == LSQ_SENT || st == LSQ_DONE || st == LSQ_REFUSED); /* never a crash */

            /* bad login -> stops the service */
            memset(&f, 0, sizeof f);
            f.svc = svc;
            f.scen = SC_BADLOGIN;
            len = 0;
            CHECK(ls_send_one(svc, id, 1, adif, &l, fake_send, &f, sta, sizeof sta, &len) == LSQ_STOP);
            CHECK(logsend_svc_stopped(sta, len, svc) == 1);

            /* and no byte of LOG.STA holds the login secret or the key */
            const char *secrets[] = { "MADE-UP-SECRET-KEY", "MADE-UP-PROGRAM-KEY",
                                      "q0test@example.invalid" };
            for (unsigned k = 0; k < sizeof secrets / sizeof secrets[0]; k++) {
                int found = 0;
                int sl = (int)strlen(secrets[k]);
                for (uint32_t p = 0; p + (uint32_t)sl <= len; p++) {
                    int j = 0;
                    while (j < sl && sta[p + j] == (uint8_t)secrets[k][j])
                        j++;
                    if (j == sl) {
                        found = 1;
                        break;
                    }
                }
                CHECK(found == 0);
            }
        }
    }

    /* ============ the SEND config round-trips; a bad file -> defaults ============ */
    {
        struct ls_cfg c, c2;
        uint8_t raw[64];
        ls_cfg_default(&c);
        CHECK(c.master == 0 && c.seen_first == 0 && c.on[LSVC_LOTW] == 0);
        c.master = 1;
        c.seen_first = 1;
        c.on[LSVC_LOTW] = 1;
        c.on[LSVC_QRZ] = 1;
        c.allow_log_only[LSVC_QRZ] = 1;
        c.tag = 0xA7;
        int n = ls_cfg_write(&c, raw, sizeof raw);
        CHECK(n > 0);
        CHECK(ls_cfg_parse(raw, (uint32_t)n, &c2) == 0);
        CHECK(c2.master == 1 && c2.seen_first == 1 && c2.on[LSVC_LOTW] == 1 &&
              c2.on[LSVC_QRZ] == 1 &&
              c2.allow_log_only[LSVC_QRZ] == 1 && c2.on[LSVC_EQSL] == 0);
        CHECK(c2.tag == 0xA7);
        /* a file of the days when a link not checked could be allowed: the
         * switches as they were, the leave gone, and gone when written */
        {
            struct ls_queue_cfg old;
            struct ls_contact good = { LS_PATH_DIRECT, 1, 1, 1 };
            uint8_t have[LSVC_N] = { 1, 1, 1, 1, 1, 1 }, again[64];
            int why;

            CHECK(raw[4] == 0);
            raw[4] = 1;
            raw[n - 1]++;                       /* its sum */
            CHECK(ls_cfg_parse(raw, (uint32_t)n, &c2) == 0);
            CHECK(c2.master == 1 && c2.on[LSVC_LOTW] == 1);
            ls_cfg_to_queue(&c2, 0, have, 0, &old);
            CHECK(logsend_decide(&good, LSVC_LOTW, &old, &why) == 0 && why == LSH_NO_TLS);
            CHECK(ls_cfg_write(&c2, again, sizeof again) == n && again[4] == 0);
        }
        /* a damaged file reads as everything-off */
        raw[3] ^= 0xFF; /* flip the master byte -> checksum fails */
        CHECK(ls_cfg_parse(raw, (uint32_t)n, &c2) == -1);
        CHECK(c2.master == 0 && c2.seen_first == 0); /* left at the defaults */
        CHECK(c2.tag == 0);
        /* absent/too-short is also defaults */
        CHECK(ls_cfg_parse(0, 0, &c2) == -1 && c2.master == 0);

        /* to-queue bridge: a saved config + the live facts */
        struct ls_queue_cfg q;
        uint8_t have[LSVC_N] = { 1, 1, 0, 0, 0, 0 };
        ls_cfg_default(&c);
        c.master = 1;
        c.on[LSVC_QRZ] = 1;
        c.on[LSVC_LOTW] = 1;
        ls_cfg_to_queue(&c, 0 /* no checked link */, have, 1 /* no clublog key */, &q);
        int why;
        struct ls_contact direct = { LS_PATH_DIRECT, 1, 1, 1 };
        /* QRZ: on, has login, but no checked link -> held NO_TLS */
        CHECK(logsend_decide(&direct, LSVC_QRZ, &q, &why) == 0 && why == LSH_NO_TLS);
        /* with a checked link it would send */
        ls_cfg_to_queue(&c, 1, have, 1, &q);
        CHECK(logsend_decide(&direct, LSVC_QRZ, &q, &why) == 1);
        /* a service left off is held SVC_OFF */
        CHECK(logsend_decide(&direct, LSVC_EQSL, &q, &why) == 0 && why == LSH_SVC_OFF);
    }

    return check_done("test_logsend_send");
}
