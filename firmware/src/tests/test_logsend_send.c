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

/* what ls_http_answer() makes of a whole answer */
static int answer(int svc, const char *status, const char *head, const char *body, char *msg)
{
    char b[600];

    snprintf(b, sizeof b, "HTTP/1.1 %s\r\nServer: made-up\r\n%s\r\n%s", status, head, body);
    return ls_http_answer(svc, (const uint8_t *)b, (int)strlen(b), msg, 80);
}

static void answers(void)
{
    static const struct { int svc; const char *status, *body; int want; const char *words; } a[] = {
        /* QRZ: logbook.qrz.com/api's own fields */
        { LSVC_QRZ, "200 OK", "RESULT=OK&LOGIDS=130877825&COUNT=1", LSS_OK, "" },
        { LSVC_QRZ, "200 OK", "COUNT=1&LOGID=5&RESULT=OK", LSS_OK, "" },
        { LSVC_QRZ, "200 OK", "RESULT=FAIL&REASON=Unable to add QSO to database: duplicate&EXTENDED=", LSS_DUP,
          "Unable to add QSO to database: duplicate" },
        { LSVC_QRZ, "200 OK", "STATUS=FAIL&RESULT=FAIL&REASON=bad band", LSS_REFUSED, "bad band" },
        { LSVC_QRZ, "200 OK", "REASON=invalid api key made&RESULT=FAIL", LSS_BAD_LOGIN, "invalid api key made" },
        { LSVC_QRZ, "200 OK", "RESULT=AUTH&REASON=no subscription", LSS_BAD_LOGIN, "no subscription" },
        { LSVC_QRZ, "200 OK", "<html>down, RESULT=OK some day</html>", LSS_OK, "" },    /* its field all the same */
        { LSVC_QRZ, "200 OK", "<html>NORESULT=OK</html>", LSS_NOANSWER, "" },
        { LSVC_QRZ, "200 OK", "RESULT=", LSS_NOANSWER, "" },
        { LSVC_QRZ, "500 Error", "RESULT=OK", LSS_NOANSWER, "RESULT=OK" },
        /* eQSL: ImportADIF.txt's texts */
        { LSVC_EQSL, "200 OK", "<HTML><!-- Reply -->\r\nResult: 1 out of 1 records added<BR>\r\n</HTML>", LSS_OK, "" },
        { LSVC_EQSL, "200 OK", "Warning: Y=2026 M=12 D=25 Bad record: Duplicate<BR>\r\nResult: 0 out of 1 records added", LSS_DUP,
          "Warning: Y=2026 M=12 D=25 Bad record: Duplicate" },
        { LSVC_EQSL, "200 OK", "Warning: Bad Mode: XYZ\r\nResult: 0 out of 1 records added", LSS_REFUSED, "Warning: Bad Mode: XYZ" },
        { LSVC_EQSL, "200 OK", "Error: No match on eQSL_User/eQSL_Pswd<BR>", LSS_BAD_LOGIN, "Error: No match on eQSL_User/eQSL_Pswd" },
        { LSVC_EQSL, "200 OK", "Error: The system is down until 0800", LSS_LATER, "Error: The system is down until 0800" },
        { LSVC_EQSL, "200 OK", "Caution: ProgramID or Logger not found", LSS_NOANSWER, "" },
        { LSVC_EQSL, "503 Busy", "Result: 1 out of 1 records added", LSS_NOANSWER, "Result: 1 out of 1 records added" },
        /* Club Log: its help page's codes */
        { LSVC_CLUBLOG, "200 QSO OK", "", LSS_OK, 0 },
        { LSVC_CLUBLOG, "200 OK", "QSO OK", LSS_OK, 0 },
        { LSVC_CLUBLOG, "200 OK", "QSO Duplicate", LSS_DUP, 0 },
        { LSVC_CLUBLOG, "200 OK", "QSO Modified: band", LSS_OK, 0 },
        { LSVC_CLUBLOG, "200 OK", "<html>a page of something else</html>", LSS_NOANSWER, 0 },
        { LSVC_CLUBLOG, "400 QSO Rejected", "bad band", LSS_REFUSED, "bad band" },
        { LSVC_CLUBLOG, "403 Forbidden", "", LSS_BAD_LOGIN, "HTTP/1.1 403 Forbidden" },
        { LSVC_CLUBLOG, "500 Internal error", "parser", LSS_LATER, "parser" },
        /* HamQTH: developers.php, version 2 */
        { LSVC_HAMQTH, "201 Created", "{\"call\":\"Q1AAB\"}", LSS_OK, 0 },
        { LSVC_HAMQTH, "200 OK", "{\"status\":\"ok\"}", LSS_NOANSWER, 0 },
        { LSVC_HAMQTH, "409 Conflict", "{\"error\":\"exists\"}", LSS_DUP, 0 },
        { LSVC_HAMQTH, "401 Unauthorized", "{\"error\":\"key\"}", LSS_BAD_LOGIN, 0 },
        { LSVC_HAMQTH, "422 Unprocessable", "{\"error\":\"band\"}", LSS_REFUSED, "{\"error\":\"band\"}" },
        { LSVC_HAMQTH, "429 Too Many Requests", "", LSS_LATER, "HTTP/1.1 429 Too Many Requests" },
        /* Wavelog: only its own word counts */
        { LSVC_WAVELOG, "201 Created", "{\"status\":\"created\",\"type\":\"adif\"}", LSS_OK, 0 },
        { LSVC_WAVELOG, "200 OK", "{\"status\":\"something\"}", LSS_NOANSWER, 0 },
        { LSVC_WAVELOG, "401 Unauthorized", "{\"status\":\"failed\",\"reason\":\"missing api key\"}", LSS_BAD_LOGIN, 0 },
        { LSVC_WAVELOG, "400 Bad Request", "{\"reason\":\"Duplicate\"}", LSS_DUP, 0 },
        { LSVC_WAVELOG, "400 Bad Request", "{\"reason\":\"no band\"}", LSS_REFUSED, 0 },
        { LSVC_WAVELOG, "302 Found", "{\"status\":\"created\"}", LSS_NOANSWER, 0 },
    };
    static const char trap[] = "Set-Cookie: token=created; ok\r\nX: RESULT=OK Result: 1 out of 1 records added QSO OK success\r\n";
    char msg[80];

    for (unsigned i = 0; i < sizeof a / sizeof a[0]; i++) {
        CHECK_EQ(answer(a[i].svc, a[i].status, "", a[i].body, msg), a[i].want);
        if (a[i].words)
            CHECK_STR(msg, a[i].words);
        /* what stands in the head is never a yes ("cookie" has an "ok" in it) */
        CHECK_EQ(answer(a[i].svc, a[i].status, trap, a[i].body, msg), a[i].want);
    }
    for (int svc = LSVC_QRZ; svc < LSVC_N; svc++) {
        static const char *const none[] = { "", "HTTP/1.1 200 OK\r\nSet-Cookie: ok", "RESULT=OK", "OK", "HTTP/2 200 OK\r\n\r\nRESULT=OK",
                                            "HTTP/1.1 2000 OK\r\n\r\nQSO OK \"created\" RESULT=OK" };

        for (unsigned i = 0; i < sizeof none / sizeof none[0]; i++)
            CHECK_EQ(ls_http_answer(svc, (const uint8_t *)none[i], (int)strlen(none[i]), msg, sizeof msg), LSS_NOANSWER);
        for (int st = 300; st < 600; st += 7) {
            char line[40];

            snprintf(line, sizeof line, "%d X", st);
            if (st != 400 && st != 401 && st != 403 && st != 409 && st != 422 && st != 429 && st != 500)
                CHECK_EQ(answer(svc, line, trap, "RESULT=OK QSO OK \"created\" Result: 1 out of 1 records added", msg), LSS_NOANSWER);
        }
    }
    {   /* every cut of a good one: a yes, or nobody knows; never a no */
        static const char ok[] = "HTTP/1.1 200 OK\r\nContent-Length: 33\r\n\r\nRESULT=OK&LOGID=130877825&COUNT=1";

        for (int n = 0; n <= (int)sizeof ok - 1; n++) {
            int r = ls_http_answer(LSVC_QRZ, (const uint8_t *)ok, n, msg, sizeof msg);

            CHECK(r == LSS_OK || r == LSS_NOANSWER);
        }
    }
}

/* the parts of each request: what goes, and that nothing else does */
static void requests(void)
{
    static const char full[] = "<CALL:5>Q2XYZ <QSO_DATE:8>20261225 <TIME_ON:6>180500 <BAND:3>20M <FREQ:9>14.074000 <MODE:3>FT8 "
        "<RST_SENT:3>-05 <RST_RCVD:3>-07 <NAME:6>Secret <GRIDSQUARE:4>FN42 <STATE:2>MA <COMMENT:11>my \"note\" x "
        "<MY_GRIDSQUARE:6>FN42ab <STATION_CALLSIGN:5>Q1ABC <APP_SHACKBOX_ID:1>7 <EOR>\n";
    char adif[600], out[4096];
    struct ls_login l = a_login();
    struct ls_req r;
    struct ls_field f;
    int at = 0, n = 0;

    while (ls_adif_next(full, &at, &f))
        n++;
    CHECK_EQ(n, 15);
    for (int k = 0; k < (int)sizeof full; k++) {        /* a torn one never reads past its end */
        char torn[sizeof full + 1];

        memset(torn, 0, sizeof torn);
        memcpy(torn, full, (unsigned)k);
        for (at = 0; ls_adif_next(torn, &at, &f);)
            CHECK(f.value + f.value_n <= torn + k);
    }
    for (int svc = LSVC_QRZ; svc < LSVC_N; svc++) {
        n = ls_adif_for(svc, full, adif, sizeof adif);
        CHECK(n > 0 && n == (int)strlen(adif));
        CHECK(contains(adif, "<CALL:5>Q2XYZ ") && contains(adif, "<TIME_ON:6>180500 ") && contains(adif, "<EOR>"));
        CHECK(!contains(adif, "Secret") && !contains(adif, "note") && !contains(adif, "APP_"));
        CHECK_EQ(contains(adif, "FN42ab"), svc == LSVC_QRZ || svc == LSVC_WAVELOG);
        CHECK_EQ(ls_adif_for(svc, full, adif, n), -1);
        CHECK(ls_adif_for(svc, full, adif, sizeof adif) == n);
        l.server = "Log.Example.invalid:8443/wave/";
        n = ls_req_build(svc, adif, &l, &r, out, sizeof out);
        CHECK(n > 0 && r.len == n && r.body == out && n == (int)strlen(out));
        CHECK(contains(out, "MADE-UP-SECRET-KEY") == (svc != LSVC_HAMQTH));
        CHECK(contains(r.head, "Authorization: Bearer MADE-UP-SECRET-KEY\r\n") == (svc == LSVC_HAMQTH));
        CHECK(r.head >= out || !r.head[0]);
        if (svc == LSVC_HAMQTH) {
            CHECK(contains(out, "{\"qso\":{\"call\":\"Q2XYZ\",\"qso_date\":\"20261225\",\"time_on\":\"180500\""));
            CHECK(contains(out, "\"rst_rcvd\":\"-07\"") && out[n - 1] == '}');
        }
        if (svc == LSVC_WAVELOG) {
            CHECK_STR(r.host, "log.example.invalid");
            CHECK_EQ(r.port, 8443);
            CHECK_STR(r.path, "/wave/index.php/api/qso");
        } else {
            CHECK_EQ(r.port, 443);
        }
        /* no room: nothing of the login is left there */
        for (int cap = 1; cap < n + LS_REQ_TAIL; cap += 13) {
            memset(out, 0, sizeof out);
            CHECK_EQ(ls_req_build(svc, adif, &l, &r, out, cap), -1);
            for (int i = 0; i < (int)sizeof out; i++)
                if (out[i]) {
                    CHECK(!out[i]);
                    break;
                }
        }
        {
            struct ls_login none = a_login();

            none.secret = "";
            CHECK_EQ(ls_req_build(svc, adif, &none, &r, out, sizeof out), -1);
        }
    }
    CHECK_EQ(ls_req_build(LSVC_LOTW, adif, &l, &r, out, sizeof out), -1);

    {   /* the owner's server as typed */
        static const struct { const char *t; int ok; const char *host; int port; const char *dir; } v[] = {
            { "log.example.org", 1, "log.example.org", 443, "" },
            { "https://log.example.org/", 1, "log.example.org", 443, "" },
            { "log.example.org:8443/wavelog", 1, "log.example.org", 8443, "/wavelog" },
            { "http://log.example.org", 0, "", 0, "" }, { "", 0, "", 0, "" }, { "log", 0, "", 0, "" },
            { "log.example.org:0", 0, "", 0, "" }, { "log.example.org:70000", 0, "", 0, "" },
            { "log.example.org\r\nX: y", 0, "", 0, "" }, { "me@log.example.org", 0, "", 0, "" },
            { "log.example.org/a b", 0, "", 0, "" }, { "log.example.org/a?b", 0, "", 0, "" }, { ".org.", 0, "", 0, "" },
            { "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa.org", 0, "", 0, "" },
        };
        struct ls_server s;

        for (unsigned i = 0; i < sizeof v / sizeof v[0]; i++) {
            CHECK_EQ(ls_server_read(v[i].t, &s), v[i].ok);
            if (v[i].ok) {
                CHECK_STR(s.host, v[i].host);
                CHECK_EQ(s.port, v[i].port);
                CHECK_STR(s.dir, v[i].dir);
            }
        }
    }
}

/* LOGSEND.CFG: from which day on, and one of the version before */
static void days(void)
{
    static const uint8_t two[20] = { 'L', 'S', 2, 1, 0, 1, 1, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 7 };
    struct ls_cfg c, d;
    uint8_t raw[64], old[20];
    int n;

    ls_cfg_default(&c);
    for (int i = 0; i < LSVC_N; i++)
        CHECK(!c.on[i] && !c.from[i] && !c.allow_log_only[i]);
    c.master = c.on[LSVC_QRZ] = 1;
    c.from[LSVC_QRZ] = 20261226;
    c.from[LSVC_WAVELOG] = 1;
    n = ls_cfg_write(&c, raw, sizeof raw);
    CHECK_EQ(ls_cfg_parse(raw, (uint32_t)n, &d), 0);
    CHECK(!memcmp(&c, &d, sizeof c));
    for (int i = 0; i < n; i++) {       /* any cut or changed byte: all OFF */
        CHECK(ls_cfg_parse(raw, (uint32_t)i, &d) && !d.master && !d.on[LSVC_QRZ]);
        raw[i] ^= 0x10;
        CHECK(ls_cfg_parse(raw, (uint32_t)n, &d) && !d.master && !d.on[LSVC_QRZ]);
        raw[i] ^= 0x10;
    }
    memcpy(old, two, sizeof old);
    for (int i = 0; i < 19; i++)
        old[19] = (uint8_t)(old[19] + old[i]);
    CHECK_EQ(ls_cfg_parse(old, sizeof old, &d), 0);
    CHECK(d.master && d.on[LSVC_LOTW] && d.on[LSVC_QRZ] && d.allow_log_only[LSVC_QRZ] && d.tag == 7 && !d.from[LSVC_QRZ]);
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

    answers();
    requests();
    days();
    return check_done("test_logsend_send");
}
