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

/* JSON string escape of @s's @len bytes (without the surrounding quotes). */
static int put_json_n(char *out, int cap, int *n, const char *s, int len)
{
    static const char hex[] = "0123456789abcdef";
    for (; len > 0; s++, len--) {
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

static int put_json(char *out, int cap, int *n, const char *s)
{
    return put_json_n(out, cap, n, s, (int)strlen(s));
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
static int http_post(char *out, int cap, const char *ua, const struct ls_req *r, const char *body)
{
    int n = 0;
    char num[16];
    if (!put(out, cap, &n, "POST ") || !put(out, cap, &n, r->path) ||
        !put(out, cap, &n, " HTTP/1.1\r\nHost: ") || !put(out, cap, &n, r->host) ||
        !put(out, cap, &n, "\r\n") || !put(out, cap, &n, r->head) ||
        !put(out, cap, &n, "User-Agent: ") ||
        !put(out, cap, &n, ua && ua[0] ? ua : "ShackBox") ||
        !put(out, cap, &n, "\r\nContent-Type: ") || !put(out, cap, &n, r->type) ||
        !put(out, cap, &n, "\r\nContent-Length: "))
        return -1;
    format(num, sizeof num, "%d", r->len);
    if (!put(out, cap, &n, num) ||
        !put(out, cap, &n, "\r\nConnection: close\r\n\r\n") ||
        !putn(out, cap, &n, body, r->len))
        return -1;
    return n;
}

/* ---- a record's fields ---- */

static char low(char c)
{
    return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c;
}

int ls_adif_next(const char *adif, int *at, struct ls_field *f)
{
    int i = *at, n = 0;

    while (adif[i] && adif[i] != '<')
        i++;
    if (!adif[i])
        return 0;
    f->name = adif + ++i;
    while (adif[i] && adif[i] != ':' && adif[i] != '>')
        i++;
    f->name_n = (int)(adif + i - f->name);
    if (adif[i] != ':')
        return 0;                       /* <EOR>, or torn */
    for (i++; adif[i] >= '0' && adif[i] <= '9' && n < 10000; i++)
        n = n * 10 + adif[i] - '0';
    while (adif[i] && adif[i] != '>')
        i++;
    if (!adif[i])
        return 0;
    f->value = adif + ++i;
    f->value_n = n;
    for (; n; n--, i++)
        if (!adif[i])
            return 0;                   /* longer than what is there */
    *at = i;
    return 1;
}

/* What each service gets of a contact, and no more: never the name, the
 * comment, or a field that a later log has and this list does not. */
#define TO(s) (1u << LSVC_##s)
#define TO_ALL (TO(QRZ) | TO(EQSL) | TO(CLUBLOG) | TO(HAMQTH) | TO(WAVELOG))
#define TO_BOOK (TO(QRZ) | TO(WAVELOG))
static const struct { const char *name; uint8_t to; } sent[] = {
    { "CALL", TO_ALL }, { "QSO_DATE", TO_ALL }, { "TIME_ON", TO_ALL }, { "BAND", TO_ALL }, { "FREQ", TO_ALL },
    { "MODE", TO_ALL }, { "SUBMODE", TO_ALL }, { "RST_SENT", TO_ALL }, { "RST_RCVD", TO_ALL & ~TO(EQSL) },
    { "GRIDSQUARE", TO_ALL & ~TO(EQSL) }, { "DXCC", TO_ALL & ~TO(EQSL) }, { "STATE", TO_BOOK },
    { "PROP_MODE", TO_ALL & ~TO(HAMQTH) }, { "SAT_NAME", TO_ALL & ~TO(HAMQTH) },
    { "STATION_CALLSIGN", TO_ALL & ~TO(HAMQTH) }, { "OPERATOR", TO_BOOK }, { "MY_GRIDSQUARE", TO_BOOK },
    { "TX_PWR", TO_BOOK }, { "POTA_REF", TO_BOOK }, { "SOTA_REF", TO_BOOK }, { "WWFF_REF", TO_BOOK },
    { "MY_POTA_REF", TO_BOOK }, { "MY_SOTA_REF", TO_BOOK }, { "MY_WWFF_REF", TO_BOOK },
};

static int goes(int svc, const struct ls_field *f)
{
    for (unsigned i = 0; i < sizeof sent / sizeof sent[0]; i++)
        if ((int)strlen(sent[i].name) == f->name_n && !memcmp(sent[i].name, f->name, (unsigned)f->name_n))
            return sent[i].to >> svc & 1;
    return 0;
}

int ls_adif_for(int svc, const char *adif, char *out, int cap)
{
    struct ls_field f;
    int n = 0;
    char len[16];

    for (int at = 0; ls_adif_next(adif, &at, &f);) {
        if (!f.value_n || !goes(svc, &f))
            continue;
        format(len, sizeof len, ":%d>", f.value_n);
        if (!put(out, cap, &n, "<") || !putn(out, cap, &n, f.name, f.name_n) || !put(out, cap, &n, len) ||
            !putn(out, cap, &n, f.value, f.value_n) || !put(out, cap, &n, " "))
            return -1;
    }
    if (!n || !put(out, cap, &n, "<EOR>"))
        return -1;
    out[n] = 0;
    return n;
}

/* ---- per-service request builders (B2; docs/PROVENANCE.md) ---- */

static int bad(const char *s) { return !s || !s[0]; }

static int body_qrz(const char *adif, const struct ls_login *login, struct ls_req *r, char *out, int cap)
{
    int b = 0;

    if (bad(login->secret))
        return -1;
    r->path = "/api";
    r->type = "application/x-www-form-urlencoded";
    return put(out, cap, &b, "KEY=") && put_form(out, cap, &b, login->secret) &&
           put(out, cap, &b, "&ACTION=INSERT&ADIF=") && put_form(out, cap, &b, adif) ? b : -1; /* never OPTION=REPLACE */
}

static int body_clublog(const char *adif, const struct ls_login *login, struct ls_req *r, char *out, int cap)
{
    int b = 0;

    if (bad(login->user) || bad(login->secret) || bad(login->prog_key))
        return -1;
    r->path = "/realtime.php";
    r->type = "application/x-www-form-urlencoded";
    return put(out, cap, &b, "email=") && put_form(out, cap, &b, login->user) &&
           put(out, cap, &b, "&password=") && put_form(out, cap, &b, login->secret) &&
           put(out, cap, &b, "&callsign=") && put_form(out, cap, &b, login->profile ? login->profile : "") &&
           put(out, cap, &b, "&api=") && put_form(out, cap, &b, login->prog_key) &&
           put(out, cap, &b, "&adif=") && put_form(out, cap, &b, adif) ? b : -1;
}

/* HamQTH's version 2: the contact as JSON, the names small, and the user's
 * own API key in a header line. (/api/v2/log/uploads replaces the whole log
 * there: never used.) */
static int body_hamqth(const char *adif, const struct ls_login *login, struct ls_req *r, char *out, int cap)
{
    struct ls_field f;
    int b = 0, n = 0;

    if (bad(login->secret))
        return -1;
    r->path = "/api/v2/log/qso";
    r->type = "application/json";
    if (!put(out, cap, &b, "{\"qso\":{"))
        return -1;
    for (int at = 0; ls_adif_next(adif, &at, &f); n++) {
        if (!put(out, cap, &b, n ? ",\"" : "\""))
            return -1;
        for (int i = 0; i < f.name_n; i++) {
            char c[2] = { low(f.name[i]), 0 };

            if (!put(out, cap, &b, c))
                return -1;
        }
        if (!put(out, cap, &b, "\":\"") || !put_json_n(out, cap, &b, f.value, f.value_n) || !put(out, cap, &b, "\""))
            return -1;
    }
    return n && put(out, cap, &b, "}}") ? b : -1;
}

static int body_wavelog(const char *adif, const struct ls_login *login, struct ls_req *r, char *out, int cap)
{
    int b = 0;

    if (bad(login->server) || bad(login->secret) || bad(login->profile))
        return -1;
    r->type = "application/json";
    return put(out, cap, &b, "{\"key\":\"") && put_json(out, cap, &b, login->secret) &&
           put(out, cap, &b, "\",\"station_profile_id\":\"") && put_json(out, cap, &b, login->profile) &&
           put(out, cap, &b, "\",\"type\":\"adif\",\"string\":\"") && put_json(out, cap, &b, adif) &&
           put(out, cap, &b, "\"}") ? b : -1;
}

/* A multipart body: the user/password as form fields and the ADIF (an
 * <EOH> header then the record) as the file field "Filename". */
#define EQSL_BND "shackboxEQSL"
#define EQSL_PART "--" EQSL_BND "\r\nContent-Disposition: form-data; name="
static int body_eqsl(const char *adif, const struct ls_login *login, struct ls_req *r, char *out, int cap)
{
    int b = 0;

    if (bad(login->user) || bad(login->secret))
        return -1;
    r->path = "/qslcard/ImportADIF.cfm";
    r->type = "multipart/form-data; boundary=" EQSL_BND;
    return put(out, cap, &b, EQSL_PART "\"EQSL_USER\"\r\n\r\n") && put(out, cap, &b, login->user) &&
           put(out, cap, &b, "\r\n" EQSL_PART "\"EQSL_PSWD\"\r\n\r\n") && put(out, cap, &b, login->secret) &&
           put(out, cap, &b, "\r\n" EQSL_PART "\"Filename\"; filename=\"u.adi\"\r\n"
                             "Content-Type: application/octet-stream\r\n\r\n<PROGRAMID:8>ShackBox <EOH>\r\n") &&
           put(out, cap, &b, adif) && put(out, cap, &b, "\r\n--" EQSL_BND "--\r\n") ? b : -1;
}

int ls_req_build(int svc, const char *adif, const struct ls_login *login, struct ls_req *r, char *out, int cap)
{
    static int (*const body_of[LSVC_N])(const char *adif, const struct ls_login *login, struct ls_req *r, char *out,
                                        int cap) = {
        [LSVC_QRZ] = body_qrz, [LSVC_EQSL] = body_eqsl, [LSVC_CLUBLOG] = body_clublog,
        [LSVC_HAMQTH] = body_hamqth, [LSVC_WAVELOG] = body_wavelog,
    };
    struct ls_endpoint ep;
    int n;

    memset(r, 0, sizeof *r);
    r->head = "";
    if (svc <= LSVC_LOTW || svc >= LSVC_N || !login || !adif || cap <= LS_REQ_TAIL || ls_endpoint_for(svc, login, &ep))
        return -1;                      /* LoTW is built with sbx_tq8_multipart, not here */
    cap -= LS_REQ_TAIL;                 /* the texts of its head, after the body: all of it is wiped together */
    r->host = ep.host;
    r->port = ep.port;
    if (svc == LSVC_WAVELOG) {
        struct ls_server v;

        if (!ls_server_read(login->server, &v) ||
            format(out + cap, TCP_STREAM_HOST_MAX + 1, "%s", v.host) > TCP_STREAM_HOST_MAX)
            goto no;
        r->host = out + cap;
        r->port = v.port;
        r->path = out + cap + TCP_STREAM_HOST_MAX + 1;
        format(out + cap + TCP_STREAM_HOST_MAX + 1, LS_REQ_TAIL - TCP_STREAM_HOST_MAX - 1, "%s/index.php/api/qso", v.dir);
    }
    if ((n = body_of[svc](adif, login, r, out, cap)) < 0)
        goto no;
    if (svc == LSVC_HAMQTH) {
        if (strlen(login->secret) > LS_REQ_TAIL - 32)
            goto no;
        format(out + cap, LS_REQ_TAIL, "Authorization: Bearer %s\r\n", login->secret);
        r->head = out + cap;
    }
    r->body = out;
    r->len = n;
    return n;
no:
    zero_bytes(out, (uint32_t)(cap + LS_REQ_TAIL));     /* half of one may have the password in it */
    return -1;
}

/* the body while it is built: a login's password is in it, so it is one
 * place, zeros again after every request */
static char body[2048 + LS_REQ_TAIL];

int ls_http_request(int svc, const char *adif, const struct ls_login *login,
                    char *out, int cap)
{
    struct ls_req r;
    int n = ls_req_build(svc, adif, login, &r, body, sizeof body);

    if (n >= 0)
        n = http_post(out, cap, login->app_name, &r, body);
    zero_bytes(body, sizeof body);
    if (n < 0 && out && cap > 0)
        zero_bytes(out, (uint32_t)cap);         /* half of one may have the password in it */
    return n;
}

/* ---- the owner's own server ---- */

int ls_server_read(const char *s, struct ls_server *v)
{
    int n = 0;
    uint32_t port = 0;

    memset(v, 0, sizeof *v);
    if (!strncmp(s, "https://", 8))
        s += 8;
    for (; *s && *s != ':' && *s != '/'; s++) {
        char c = low(*s);

        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '-') || n >= TCP_STREAM_HOST_MAX)
            return 0;
        v->host[n++] = c;
    }
    if (n < 4 || v->host[0] == '.' || v->host[n - 1] == '.' || !strchr(v->host, '.'))
        return 0;
    v->port = 443;
    if (*s == ':') {
        for (s++; *s >= '0' && *s <= '9' && port < 100000; s++)
            port = port * 10 + (uint32_t)(*s - '0');
        if (!port || port > 65535)
            return 0;
        v->port = (uint16_t)port;
    }
    for (n = 0; *s; s++) {
        char c = low(*s);

        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_' || c == '/' ||
              c == '~') || n >= (int)sizeof v->dir - 1)
            return 0;
        v->dir[n++] = *s;
    }
    while (n && v->dir[n - 1] == '/')
        v->dir[--n] = 0;
    return !n || v->dir[0] == '/';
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

/* ---- a whole answer, as the radio gets it ---- */

/* the status of the HTTP answer @b, and its body at *@at; 0 it is none */
static int http_status(const uint8_t *b, int n, int *at)
{
    int st;

    if (n < 16 || memcmp(b, "HTTP/1.", 7) || (b[7] != '0' && b[7] != '1') || b[8] != ' ' || b[12] > ' ')
        return 0;
    for (int i = 9; i < 12; i++)
        if (b[i] < '0' || b[i] > '9')
            return 0;
    st = (b[9] - '0') * 100 + (b[10] - '0') * 10 + b[11] - '0';
    for (int i = 12; i + 4 <= n; i++)
        if (!memcmp(b + i, "\r\n\r\n", 4)) {
            *at = i + 4;
            return st;
        }
    return 0;                           /* the line broke before its head's end */
}

/* @word (small letters) in @b, whatever letters that has */
static int says(const uint8_t *b, int n, const char *word)
{
    int k = (int)strlen(word);

    for (int i = 0; i + k <= n; i++) {
        int j = 0;

        while (j < k && low((char)b[i + j]) == word[j])
            j++;
        if (j == k)
            return i + 1;
    }
    return 0;
}

/* the first line of @b with something on it, its tags left out */
static void words_of(char *msg, uint32_t cap, const uint8_t *b, int n)
{
    uint32_t k = 0;
    int tag = 0;

    for (int i = 0; i < n && k + 1 < cap; i++) {
        if (b[i] == '<')
            tag = 1;
        else if (b[i] == '>')
            tag = 0;
        else if ((b[i] == '\n' || b[i] == '\r') && k)
            break;
        else if (!tag && (b[i] > ' ' || k) && b[i] >= ' ' && b[i] <= '~')
            msg[k++] = (char)b[i];
    }
    msg[k] = 0;
}

/* the value of RESULT= or REASON= in QRZ's answer: its place + 1 */
static int qrz_field(const uint8_t *b, int n, const char *name)
{
    int k = (int)strlen(name);

    for (int i = 0; i + k <= n; i++)
        if ((!i || b[i - 1] == '&' || b[i - 1] <= ' ') && !memcmp(b + i, name, (unsigned)k))
            return i + k + 1;
    return 0;
}

/* @word stands at @at of @b */
static int here(const uint8_t *b, int n, int at, const char *word)
{
    int k = (int)strlen(word);

    return at >= 0 && at + k <= n && !memcmp(b + at, word, (unsigned)k);
}

static int answer_qrz(const uint8_t *b, int n, char *msg, uint32_t cap)
{
    int r = qrz_field(b, n, "RESULT=") - 1, y = qrz_field(b, n, "REASON=") - 1, len = 0;

    if (y >= 0) {
        while (y + len < n && b[y + len] != '&')
            len++;
        words_of(msg, cap, b + y, len);
    }
    if (here(b, n, r, "AUTH"))
        return LSS_BAD_LOGIN;
    if (here(b, n, r, "OK"))
        return LSS_OK;
    if (!here(b, n, r, "FAIL"))
        return LSS_NOANSWER;
    return says(b + (y < 0 ? 0 : y), len, "duplicate") ? LSS_DUP :
           says(b + (y < 0 ? 0 : y), len, "api key") || says(b + (y < 0 ? 0 : y), len, "subscription") ? LSS_BAD_LOGIN :
           LSS_REFUSED;
}

/* Club Log's three kinds of yes, in the status line or the body */
static int answer_clublog(const uint8_t *all, int at, int len)
{
    int line = 12;

    while (line < at && all[line] != '\r')
        line++;
    if (says(all + 12, line - 12, "duplicate") || says(all + at, len - at, "duplicate"))
        return LSS_DUP;
    if (says(all + 12, line - 12, "qso ok") || says(all + 12, line - 12, "modified") ||
        says(all + at, len - at, "qso ok") || says(all + at, len - at, "modified") || here(all, len, at, "OK"))
        return LSS_OK;
    return LSS_NOANSWER;
}

static int answer_eqsl(const uint8_t *b, int n, char *msg, uint32_t cap)
{
    int e = says(b, n, "error:"), r = says(b, n, "result:"), w = says(b, n, "warning:");

    if (e) {
        words_of(msg, cap, b + e - 1, n - e + 1);
        /* the login's; every other one of these says that nothing was taken in */
        return says(b, n, "eqsl_user") || says(b, n, "eqsl_pswd") || says(b, n, "password") ? LSS_BAD_LOGIN : LSS_LATER;
    }
    if (!r || !says(b, n, "records added"))
        return LSS_NOANSWER;
    for (r += 6; r < n && b[r] == ' '; r++)
        ;
    if (r < n && b[r] >= '1' && b[r] <= '9')
        return LSS_OK;
    if (r >= n || b[r] != '0')
        return LSS_NOANSWER;
    words_of(msg, cap, b + (w ? w : says(b, n, "result:")) - 1, n - (w ? w : says(b, n, "result:")) + 1);
    return says(b, n, "duplicate") ? LSS_DUP : LSS_REFUSED;
}

int ls_http_answer(int svc, const uint8_t *reply, int len, char *msg, uint32_t msgcap)
{
    int at = 0, st = reply && len > 0 ? http_status(reply, len, &at) : 0, n = len - at, r;
    const uint8_t *b = reply + at;

    msg[0] = 0;
    if (!st)
        return LSS_NOANSWER;
    if (st == 429) {                    /* too many: it did not look at it */
        words_of(msg, msgcap, reply, len);
        return LSS_LATER;
    }
    if (svc == LSVC_QRZ && st == 200)
        return answer_qrz(b, n, msg, msgcap);
    if (svc == LSVC_EQSL && st == 200)
        return answer_eqsl(b, n, msg, msgcap);
    words_of(msg, msgcap, b, n);
    if (!msg[0])
        words_of(msg, msgcap, reply, len);      /* "HTTP/1.1 403 Forbidden" */
    if (st == 401 || st == 403)
        return LSS_BAD_LOGIN;
    r = LSS_NOANSWER;
    if (svc == LSVC_CLUBLOG)
        r = st == 200 ? answer_clublog(reply, at, len) : st == 400 ? LSS_REFUSED : st == 500 ? LSS_LATER : r;
    if (svc == LSVC_HAMQTH)
        r = st == 201 ? LSS_OK : st == 409 ? LSS_DUP : st == 400 || st == 422 ? LSS_REFUSED : r;
    if (svc == LSVC_WAVELOG)
        r = st / 100 == 2 ? (says(b, n, "\"created\"") ? LSS_OK : says(b, n, "duplicate") ? LSS_DUP : r) :
            st == 400 ? (says(b, n, "duplicate") ? LSS_DUP : LSS_REFUSED) : r;
    return r;
}

/* ---- the SEND page's saved config ---- */

#define LS_CFG_MAGIC0 'L'
#define LS_CFG_MAGIC1 'S'
#define LS_CFG_VER    3
#define LS_CFG_NEED(v) (6u + (uint32_t)LSVC_N * ((v) == 2 ? 2u : 6u) + 2u)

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
 * from[0..N-1] (4 bytes each, not in version 2) tag checksum. The 0 was once a leave to use a link not checked: whatever a
 * file has there, there is no such leave. */
int ls_cfg_write(const struct ls_cfg *c, uint8_t *out, uint32_t cap)
{
    uint32_t n = 0;
    if (cap < LS_CFG_NEED(LS_CFG_VER))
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
    for (int i = 0; i < LSVC_N * 4; i++)
        out[n++] = (uint8_t)(c->from[i / 4] >> (i % 4 * 8));
    out[n++] = c->tag;
    out[n] = cfg_sum(out, n);
    n++;
    return (int)n;
}

int ls_cfg_parse(const uint8_t *data, uint32_t len, struct ls_cfg *c)
{
    ls_cfg_default(c);
    uint32_t need;
    if (!data || len < 3 || data[0] != LS_CFG_MAGIC0 || data[1] != LS_CFG_MAGIC1 ||
        (data[2] != LS_CFG_VER && data[2] != 2))
        return -1;
    need = LS_CFG_NEED(data[2]);
    if (len < need)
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
    for (int i = 0; data[2] != 2 && i < LSVC_N * 4; i++)
        c->from[i / 4] |= (uint32_t)data[p++] << (i % 4 * 8);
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
