/* LOG SEND, the sending side (docs/LOGGING_DESIGN.md C3/B2/B4). See
 * logsend_send.h. Pure glue, request builders and answer readers; the
 * crypto/.tq8 is the FFI, the socket is a callback. Nothing here keys,
 * tunes or asks to transmit.
 *
 * The record services' exact fields and reply markers are from B2 (the
 * ARRL/QRZ/eQSL/Club Log/HamQTH/Wavelog developer pages). Several are
 * marked "not confirmed" there; the readers encode the documented markers
 * and are checked on the laptop against a captured reply before the real
 * server is used (docs/cloud/b4-log-upload.md). */
#include "logsend_send.h"
#include "lib.h"            /* memset, memcpy, format, strlen */
#include "tcp_stream.h"     /* TCP_STREAM_TLS */
#include "shackbox_tq8.h"   /* SBX_TQ8_UPL_* */

/* ---- secrets: a wipe the compiler may not drop ---- */
static void zero_bytes(void *p, uint32_t n)
{
    volatile uint8_t *b = (volatile uint8_t *)p;
    while (n--)
        *b++ = 0;
}

void ls_send_reset(struct ls_send *s)
{
    zero_bytes(s, sizeof *s);
}

void ls_send_wipe(struct ls_send *s)
{
    zero_bytes(s->key_der, sizeof s->key_der);
    s->key_len = 0;
    s->have_key = 0;
    zero_bytes(s->pass, sizeof s->pass);
}

int ls_send_has_secret(const struct ls_send *s)
{
    for (uint32_t i = 0; i < sizeof s->key_der; i++)
        if (s->key_der[i])
            return 1;
    for (uint32_t i = 0; i < sizeof s->pass; i++)
        if (s->pass[i])
            return 1;
    return 0;
}

int ls_send_expired(const struct ls_send *s, uint32_t now_ms)
{
    if (!s->have_key)
        return 0;
    return (uint32_t)(now_ms - s->opened_ms) >= LS_SEND_UNLOCK_MS;
}

/* ---- small writers ---- */

/* Append @s to @out at *@n (@cap). 1 ok, 0 too small. */
static int put(char *out, int cap, int *n, const char *s)
{
    int i = 0;
    while (s[i]) {
        if (*n + 1 >= cap)
            return 0;
        out[(*n)++] = s[i++];
    }
    return 1;
}

/* Append @len bytes of @s. */
static int putn(char *out, int cap, int *n, const char *s, int len)
{
    for (int i = 0; i < len; i++) {
        if (*n + 1 >= cap)
            return 0;
        out[(*n)++] = s[i];
    }
    return 1;
}

/* Form (application/x-www-form-urlencoded) escape of @s. */
static int put_form(char *out, int cap, int *n, const char *s)
{
    static const char hex[] = "0123456789ABCDEF";
    for (; *s; s++) {
        char c = *s;
        int keep = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                   (c >= '0' && c <= '9') || c == '-' || c == '_' ||
                   c == '.' || c == '~';
        if (keep) {
            if (*n + 1 >= cap)
                return 0;
            out[(*n)++] = c;
        } else {
            if (*n + 3 >= cap)
                return 0;
            out[(*n)++] = '%';
            out[(*n)++] = hex[(uint8_t)c >> 4];
            out[(*n)++] = hex[(uint8_t)c & 15];
        }
    }
    return 1;
}

/* JSON string escape of @s (without the surrounding quotes). */
static int put_json(char *out, int cap, int *n, const char *s)
{
    static const char hex[] = "0123456789abcdef";
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') {
            if (*n + 2 >= cap)
                return 0;
            out[(*n)++] = '\\';
            out[(*n)++] = (char)c;
        } else if (c < 0x20) {
            if (*n + 6 >= cap)
                return 0;
            out[(*n)++] = '\\';
            out[(*n)++] = 'u';
            out[(*n)++] = '0';
            out[(*n)++] = '0';
            out[(*n)++] = hex[c >> 4];
            out[(*n)++] = hex[c & 15];
        } else {
            if (*n + 1 >= cap)
                return 0;
            out[(*n)++] = (char)c;
        }
    }
    return 1;
}

/* A naive case-sensitive substring test. */
static int has_sub(const uint8_t *hay, int hlen, const char *needle)
{
    int nl = (int)strlen(needle);
    if (nl == 0 || hlen < nl)
        return 0;
    for (int i = 0; i + nl <= hlen; i++) {
        int j = 0;
        while (j < nl && hay[i + j] == (uint8_t)needle[j])
            j++;
        if (j == nl)
            return 1;
    }
    return 0;
}

/* ---- endpoints (B2) ---- */

int ls_endpoint_for(int svc, const struct ls_login *login, struct ls_endpoint *ep)
{
    ep->port = 443;
    ep->secure = TCP_STREAM_TLS;
    switch (svc) {
    case LSVC_QRZ:
        ep->host = "logbook.qrz.com";
        return 0;
    case LSVC_EQSL:
        ep->host = "www.eqsl.cc";
        return 0;
    case LSVC_CLUBLOG:
        ep->host = "clublog.org";
        return 0;
    case LSVC_HAMQTH:
        ep->host = "www.hamqth.com";
        return 0;
    case LSVC_WAVELOG:
        if (!login || !login->server || !login->server[0])
            return -1;
        ep->host = login->server; /* the user's own server */
        return 0;
    default:
        return -1; /* LoTW is a multipart the caller builds; others unknown */
    }
}

/* Assemble "POST <path> HTTP/1.1\r\nHost:..\r\n<extra>Content-Type:..\r\n
 * Content-Length:..\r\nConnection: close\r\nUser-Agent:..\r\n\r\n<body>". */
static int http_post(char *out, int cap, const char *host, const char *path,
                     const char *ctype, const char *ua, const char *extra,
                     const char *body, int body_len)
{
    int n = 0;
    char num[16];
    if (!put(out, cap, &n, "POST ") || !put(out, cap, &n, path) ||
        !put(out, cap, &n, " HTTP/1.1\r\nHost: ") || !put(out, cap, &n, host) ||
        !put(out, cap, &n, "\r\n"))
        return -1;
    if (extra && !put(out, cap, &n, extra))
        return -1;
    if (!put(out, cap, &n, "User-Agent: ") ||
        !put(out, cap, &n, ua && ua[0] ? ua : "ShackBox") ||
        !put(out, cap, &n, "\r\nContent-Type: ") || !put(out, cap, &n, ctype) ||
        !put(out, cap, &n, "\r\nContent-Length: "))
        return -1;
    format(num, sizeof num, "%d", body_len);
    if (!put(out, cap, &n, num) ||
        !put(out, cap, &n, "\r\nConnection: close\r\n\r\n") ||
        !putn(out, cap, &n, body, body_len))
        return -1;
    return n;
}

/* ---- per-service request builders (B2) ---- */

/* the body while it is built: a login's password is in it, so it is one
 * place, zeros again after every request (ls_http_request) */
static char body[2048];

static int req_qrz(const char *adif, const struct ls_login *login,
                   char *out, int cap)
{
    if (!login || !login->secret || !login->secret[0])
        return -1;
    int b = 0;
    if (!put(body, (int)sizeof body, &b, "KEY=") ||
        !put_form(body, (int)sizeof body, &b, login->secret) ||
        !put(body, (int)sizeof body, &b, "&ACTION=INSERT&ADIF=") ||
        !put_form(body, (int)sizeof body, &b, adif)) /* never OPTION=REPLACE */
        return -1;
    return http_post(out, cap, "logbook.qrz.com", "/api",
                     "application/x-www-form-urlencoded", login->app_name,
                     0, body, b);
}

static int req_clublog(const char *adif, const struct ls_login *login,
                       char *out, int cap)
{
    if (!login || !login->user || !login->user[0] || !login->secret ||
        !login->secret[0] || !login->prog_key || !login->prog_key[0])
        return -1;
    int b = 0;
    if (!put(body, (int)sizeof body, &b, "email=") ||
        !put_form(body, (int)sizeof body, &b, login->user) ||
        !put(body, (int)sizeof body, &b, "&password=") ||
        !put_form(body, (int)sizeof body, &b, login->secret) ||
        !put(body, (int)sizeof body, &b, "&callsign=") ||
        !put_form(body, (int)sizeof body, &b, login->profile ? login->profile : "") ||
        !put(body, (int)sizeof body, &b, "&api=") ||
        !put_form(body, (int)sizeof body, &b, login->prog_key) ||
        !put(body, (int)sizeof body, &b, "&adif=") ||
        !put_form(body, (int)sizeof body, &b, adif))
        return -1;
    return http_post(out, cap, "clublog.org", "/realtime.php",
                     "application/x-www-form-urlencoded", login->app_name,
                     0, body, b);
}

static int req_hamqth(const char *adif, const struct ls_login *login,
                      char *out, int cap)
{
    if (!login || !login->secret || !login->secret[0])
        return -1;
    /* v2: an ADIF upload keyed by the user's API key, sent as JSON. */
    int b = 0;
    if (!put(body, (int)sizeof body, &b, "{\"key\":\"") ||
        !put_json(body, (int)sizeof body, &b, login->secret) ||
        !put(body, (int)sizeof body, &b, "\",\"adif\":\"") ||
        !put_json(body, (int)sizeof body, &b, adif) ||
        !put(body, (int)sizeof body, &b, "\"}"))
        return -1;
    return http_post(out, cap, "www.hamqth.com", "/api/v2/log/qso",
                     "application/json", login->app_name, 0, body, b);
}

static int req_wavelog(const char *adif, const struct ls_login *login,
                       char *out, int cap)
{
    if (!login || !login->server || !login->server[0] || !login->secret ||
        !login->secret[0] || !login->profile || !login->profile[0])
        return -1;
    int b = 0;
    if (!put(body, (int)sizeof body, &b, "{\"key\":\"") ||
        !put_json(body, (int)sizeof body, &b, login->secret) ||
        !put(body, (int)sizeof body, &b, "\",\"station_profile_id\":\"") ||
        !put_json(body, (int)sizeof body, &b, login->profile) ||
        !put(body, (int)sizeof body, &b, "\",\"type\":\"adif\",\"string\":\"") ||
        !put_json(body, (int)sizeof body, &b, adif) ||
        !put(body, (int)sizeof body, &b, "\"}"))
        return -1;
    return http_post(out, cap, login->server, "/index.php/api/qso",
                     "application/json", login->app_name, 0, body, b);
}

static int req_eqsl(const char *adif, const struct ls_login *login,
                    char *out, int cap)
{
    if (!login || !login->user || !login->user[0] || !login->secret ||
        !login->secret[0])
        return -1;
    /* A multipart body: the user/password as form fields and the ADIF (an
     * <EOH> header then the record) as the file field "Filename". */
    const char *bnd = "shackboxEQSL";
    int b = 0;
    /* EQSL_USER */
    if (!put(body, (int)sizeof body, &b, "--") || !put(body, (int)sizeof body, &b, bnd) ||
        !put(body, (int)sizeof body, &b,
             "\r\nContent-Disposition: form-data; name=\"EQSL_USER\"\r\n\r\n") ||
        !put(body, (int)sizeof body, &b, login->user) || !put(body, (int)sizeof body, &b, "\r\n"))
        return -1;
    /* EQSL_PSWD */
    if (!put(body, (int)sizeof body, &b, "--") || !put(body, (int)sizeof body, &b, bnd) ||
        !put(body, (int)sizeof body, &b,
             "\r\nContent-Disposition: form-data; name=\"EQSL_PSWD\"\r\n\r\n") ||
        !put(body, (int)sizeof body, &b, login->secret) || !put(body, (int)sizeof body, &b, "\r\n"))
        return -1;
    /* the ADIF file */
    if (!put(body, (int)sizeof body, &b, "--") || !put(body, (int)sizeof body, &b, bnd) ||
        !put(body, (int)sizeof body, &b,
             "\r\nContent-Disposition: form-data; name=\"Filename\"; "
             "filename=\"u.adi\"\r\nContent-Type: application/octet-stream\r\n\r\n") ||
        !put(body, (int)sizeof body, &b, "<EOH>\r\n") ||
        !put(body, (int)sizeof body, &b, adif) || !put(body, (int)sizeof body, &b, "\r\n"))
        return -1;
    if (!put(body, (int)sizeof body, &b, "--") || !put(body, (int)sizeof body, &b, bnd) ||
        !put(body, (int)sizeof body, &b, "--\r\n"))
        return -1;
    return http_post(out, cap, "www.eqsl.cc", "/qslcard/ImportADIF.cfm",
                     "multipart/form-data; boundary=shackboxEQSL",
                     login->app_name, 0, body, b);
}

static int http_request(int svc, const char *adif, const struct ls_login *login,
                    char *out, int cap)
{
    switch (svc) {
    case LSVC_QRZ:
        return req_qrz(adif, login, out, cap);
    case LSVC_EQSL:
        return req_eqsl(adif, login, out, cap);
    case LSVC_CLUBLOG:
        return req_clublog(adif, login, out, cap);
    case LSVC_HAMQTH:
        return req_hamqth(adif, login, out, cap);
    case LSVC_WAVELOG:
        return req_wavelog(adif, login, out, cap);
    default:
        return -1; /* LoTW is built with sbx_tq8_multipart, not here */
    }
}

int ls_http_request(int svc, const char *adif, const struct ls_login *login,
                    char *out, int cap)
{
    int n = http_request(svc, adif, login, out, cap);

    zero_bytes(body, sizeof body);
    if (n < 0 && out && cap > 0)
        zero_bytes(out, (uint32_t)cap);         /* half of one may have the password in it */
    return n;
}

/* ---- per-service answer readers (B2) ---- */

/* Copy up to @cap-1 bytes of @src (cut at the first newline) into @msg. */
static void first_line(char *msg, uint32_t cap, const uint8_t *src, int len)
{
    if (!msg || cap == 0)
        return;
    uint32_t n = 0;
    for (int i = 0; i < len && n + 1 < cap; i++) {
        if (src[i] == '\n' || src[i] == '\r')
            break;
        msg[n++] = (char)src[i];
    }
    msg[n] = 0;
}

int ls_http_reply(int svc, const uint8_t *reply, int len, char *msg, uint32_t msgcap)
{
    if (msg && msgcap)
        msg[0] = 0;
    if (!reply || len <= 0)
        return LSS_NOANSWER;

    switch (svc) {
    case LSVC_QRZ:
        /* RESULT=OK | RESULT=AUTH | RESULT=FAIL&REASON=.. */
        if (has_sub(reply, len, "RESULT=AUTH"))
            return LSS_BAD_LOGIN;
        if (has_sub(reply, len, "RESULT=OK"))
            return LSS_OK;
        if (has_sub(reply, len, "RESULT=FAIL")) {
            first_line(msg, msgcap, reply, len);
            if (has_sub(reply, len, "duplicate") || has_sub(reply, len, "Duplicate"))
                return LSS_DUP;
            return LSS_REFUSED;
        }
        return LSS_NOANSWER; /* no RESULT at all: the link gave us nothing useful */
    case LSVC_EQSL:
        /* "Result: x out of y records added"; a bad login names it */
        if (has_sub(reply, len, "Bad") &&
            (has_sub(reply, len, "assword") || has_sub(reply, len, "ser")))
            return LSS_BAD_LOGIN;
        if (has_sub(reply, len, "out of")) {
            first_line(msg, msgcap, reply, len);
            if (has_sub(reply, len, "Result: 0 out of"))
                return has_sub(reply, len, "uplicate") ? LSS_DUP : LSS_REFUSED;
            return LSS_OK;
        }
        if (has_sub(reply, len, "uplicate"))
            return LSS_DUP;
        return LSS_NOANSWER;
    case LSVC_CLUBLOG:
        if (has_sub(reply, len, "password") || has_sub(reply, len, "Invalid") ||
            has_sub(reply, len, "403") || has_sub(reply, len, "blocked"))
            return LSS_BAD_LOGIN;
        if (has_sub(reply, len, "uplicate"))
            return LSS_DUP;
        if (has_sub(reply, len, "OK") || has_sub(reply, len, "ok"))
            return LSS_OK;
        first_line(msg, msgcap, reply, len);
        return LSS_REFUSED;
    case LSVC_HAMQTH:
    case LSVC_WAVELOG:
        if (has_sub(reply, len, "nauthor") || has_sub(reply, len, "401") ||
            has_sub(reply, len, "nvalid key") || has_sub(reply, len, "nvalid API"))
            return LSS_BAD_LOGIN;
        if (has_sub(reply, len, "uplicate"))
            return LSS_DUP;
        if (has_sub(reply, len, "\"ok\"") || has_sub(reply, len, "created") ||
            has_sub(reply, len, "success") || has_sub(reply, len, "\"status\":\"ok"))
            return LSS_OK;
        first_line(msg, msgcap, reply, len);
        return LSS_REFUSED;
    default:
        return LSS_BADARG;
    }
}

/* ---- the SEND page's saved config ---- */

#define LS_CFG_MAGIC0 'L'
#define LS_CFG_MAGIC1 'S'
#define LS_CFG_VER    2

void ls_cfg_default(struct ls_cfg *c)
{
    zero_bytes(c, sizeof *c); /* everything off, first-time not seen */
}

static uint8_t cfg_sum(const uint8_t *b, uint32_t n)
{
    uint8_t s = 0;
    for (uint32_t i = 0; i < n; i++)
        s = (uint8_t)(s + b[i]);
    return s;
}

/* Layout: 'L' 'S' VER master 0 seen_first on[0..N-1] allow_log_only[0..N-1]
 * tag checksum. The 0 was once a leave to use a link not checked: whatever a
 * file has there, there is no such leave. */
int ls_cfg_write(const struct ls_cfg *c, uint8_t *out, uint32_t cap)
{
    uint32_t n = 0;
    uint32_t need = 6u + (uint32_t)LSVC_N * 2u + 2u;
    if (cap < need)
        return -1;
    out[n++] = LS_CFG_MAGIC0;
    out[n++] = LS_CFG_MAGIC1;
    out[n++] = LS_CFG_VER;
    out[n++] = c->master ? 1 : 0;
    out[n++] = 0;
    out[n++] = c->seen_first ? 1 : 0;
    for (int i = 0; i < LSVC_N; i++)
        out[n++] = c->on[i] ? 1 : 0;
    for (int i = 0; i < LSVC_N; i++)
        out[n++] = c->allow_log_only[i] ? 1 : 0;
    out[n++] = c->tag;
    out[n] = cfg_sum(out, n);
    n++;
    return (int)n;
}

int ls_cfg_parse(const uint8_t *data, uint32_t len, struct ls_cfg *c)
{
    ls_cfg_default(c);
    uint32_t need = 6u + (uint32_t)LSVC_N * 2u + 2u;
    if (!data || len < need)
        return -1;
    if (data[0] != LS_CFG_MAGIC0 || data[1] != LS_CFG_MAGIC1 || data[2] != LS_CFG_VER)
        return -1;
    if (cfg_sum(data, need - 1) != data[need - 1])
        return -1;
    c->master = data[3] ? 1 : 0;
    c->seen_first = data[5] ? 1 : 0;
    uint32_t p = 6;
    for (int i = 0; i < LSVC_N; i++)
        c->on[i] = data[p++] ? 1 : 0;
    for (int i = 0; i < LSVC_N; i++)
        c->allow_log_only[i] = data[p++] ? 1 : 0;
    c->tag = data[p];
    return 0;
}

void ls_cfg_to_queue(const struct ls_cfg *c, int checked_tls,
                     const uint8_t have_login[LSVC_N], int clublog_key_missing,
                     struct ls_queue_cfg *q)
{
    zero_bytes(q, sizeof *q);
    q->master_on = c->master;
    for (int i = 0; i < LSVC_N; i++) {
        q->svc[i].on = c->on[i];
        q->svc[i].checked_tls = checked_tls ? 1 : 0;
        q->svc[i].have_login = have_login ? (have_login[i] ? 1 : 0) : 0;
        q->svc[i].allow_log_only = c->allow_log_only[i];
    }
    /* LoTW needs no login; its "login" is a loaded certificate, checked per
     * contact by the queue's has_cert, so leave have_login as given. */
    q->svc[LSVC_CLUBLOG].key_missing = clublog_key_missing ? 1 : 0;
}

/* ---- LOG.STA state writing ---- */

int ls_sta_sent(uint8_t *sta, uint32_t cap, uint32_t *len,
                uint32_t id, uint16_t rev, int svc)
{
    struct ls_sta_rec r = { id, rev, (uint8_t)svc, LSQ_SENT, 0 };
    return logsend_sta_append(sta, cap, len, &r, "");
}

int ls_record(uint8_t *sta, uint32_t cap, uint32_t *len,
              uint32_t id, uint16_t rev, int svc, int outcome, const char *msg)
{
    struct ls_sta_rec r = { id, rev, (uint8_t)svc, 0, 0 };
    switch (outcome) {
    case LSS_OK:
    case LSS_DUP:
        r.state = LSQ_DONE;
        logsend_sta_append(sta, cap, len, &r, "");
        return LSQ_DONE;
    case LSS_REFUSED:
        r.state = LSQ_REFUSED;
        logsend_sta_append(sta, cap, len, &r, msg);
        return LSQ_REFUSED;
    case LSS_BAD_LOGIN: {
        r.state = LSQ_REFUSED;
        logsend_sta_append(sta, cap, len, &r, msg && msg[0] ? msg : "bad login");
        struct ls_sta_rec stop = { 0, 0, (uint8_t)svc, LSQ_STOP, 0 };
        logsend_sta_append(sta, cap, len, &stop, "");
        return LSQ_STOP;
    }
    case LSS_NOANSWER:
    default:
        return LSQ_SENT; /* nothing written: the SENT stands, a retry later */
    }
}

int ls_lotw_to_outcome(int upl_status)
{
    switch (upl_status) {
    case SBX_TQ8_UPL_ACCEPTED:
        return LSS_OK;
    case SBX_TQ8_UPL_REJECTED:
        return LSS_REFUSED;
    default: /* SBX_TQ8_UPL_NONE: neither comment, the file was swallowed */
        return LSS_NOANSWER;
    }
}

int ls_send_one(int svc, uint32_t id, uint16_t rev,
                const char *adif, const struct ls_login *login,
                int (*send)(void *ctx, const uint8_t *req, int reqlen,
                            uint8_t *reply, int replycap),
                void *ctx,
                uint8_t *sta, uint32_t sta_cap, uint32_t *sta_len)
{
    char req[4096];
    uint8_t reply[2048];
    char msg[80];

    if (svc == LSVC_LOTW)
        return LSS_BADARG;
    int rl = ls_http_request(svc, adif, login, req, (int)sizeof req);
    if (rl < 0)
        return LSS_BADARG;

    /* SENT before the request, so a cut leaves SENT (a resend, not a loss). */
    if (ls_sta_sent(sta, sta_cap, sta_len, id, rev, svc) != 0)
        return LSS_BADARG;

    int n = send(ctx, (const uint8_t *)req, rl, reply, (int)sizeof reply);
    /* wipe the request buffer: it held the login secret */
    zero_bytes(req, sizeof req);
    if (n < 0)
        return ls_record(sta, sta_cap, sta_len, id, rev, svc, LSS_NOANSWER, "");

    int outcome = ls_http_reply(svc, reply, n, msg, sizeof msg);
    return ls_record(sta, sta_cap, sta_len, id, rev, svc, outcome, msg);
}
