/* Online lookups: see hs_lookup.h */
#include "lib.h"
#include "hs_lookup.h"
#include "hs_pos.h"

static const char *const names[HSL_N] = { "QRZ", "HamQTH", "RadioID", "aprs.fi" };
static const char *const hosts[HSL_N] = { "xmldata.qrz.com", "www.hamqth.com", "radioid.net", "api.aprs.fi" };

const char *hsl_name(int svc)
{
    return svc >= 0 && svc < HSL_N ? names[svc] : "?";
}

const char *hsl_host(int svc)
{
    return svc >= 0 && svc < HSL_N ? hosts[svc] : "";
}

uint32_t hsl_refresh_s(int svc)
{
    /* a callbook's place moves rarely; an APRS station's often, and aprs.fi
     * asks for data on demand only: a fresh answer for a station heard
     * again after 15 minutes */
    return svc == HSL_APRSFI ? 15 * 60 : 30 * 86400u;
}

enum hsl_gate hsl_gate(int svc, int on, int have_login, int have_tls, const struct hsl_state *st, uint32_t now_s)
{
    if (svc < 0 || svc >= HSL_N || on != 1)
        return HSLG_OFF;
    if (svc != HSL_RADIOID && !have_login)
        return HSLG_NO_LOGIN;
    /* QRZ, HamQTH and aprs.fi carry a password, session key or API key;
     * RadioID nothing secret, but it is asked over HTTPS all the same */
    if (!have_tls)
        return HSLG_NO_TLS;
    if ((int32_t)(now_s - st->next_s) < 0)
        return HSLG_WAIT;
    return HSLG_OK;
}

const char *hsl_gate_text(enum hsl_gate g)
{
    switch (g) {
    case HSLG_OK:       return "ready";
    case HSLG_OFF:      return "off";
    case HSLG_NO_LOGIN: return "no login entered";
    case HSLG_NO_TLS:   return "needs HTTPS, which this radio does not have yet";
    case HSLG_WAIT:     return "waiting";
    }
    return "?";
}

void hsl_done(struct hsl_state *st, int ok, uint32_t now_s)
{
    if (ok)
        st->backoff_s = 0;
    else
        st->backoff_s = !st->backoff_s ? HSL_GAP_S * 3 :
                        st->backoff_s * 2 > HSL_BACKOFF_MAX_S ? HSL_BACKOFF_MAX_S : st->backoff_s * 2;
    st->next_s = now_s + (st->backoff_s > HSL_GAP_S ? st->backoff_s : HSL_GAP_S);
}

/* ------------------------------------------------------------ requests */
struct out {
    char *p;
    int k, size, bad;
};

static void put(struct out *o, const char *s)
{
    for (; *s; s++)
        if (o->k < o->size - 1)
            o->p[o->k++] = *s;
        else
            o->bad = 1;
}

/* @s percent-encoded (RFC 3986's unreserved characters as they are) */
static void put_q(struct out *o, const char *s)
{
    static const char hex[] = "0123456789ABCDEF";

    if (!s || !*s) {
        o->bad = 1;
        return;
    }
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        char t[4] = { (char)c, 0 };

        if (c < 0x20 || c >= 0x7F) {
            o->bad = 1;                 /* control characters and others: refused */
            return;
        }
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
              c == '-' || c == '.' || c == '_' || c == '~')) {
            t[0] = '%';
            t[1] = hex[c >> 4];
            t[2] = hex[c & 15];
            t[3] = 0;
        }
        put(o, t);
    }
}

static int end(struct out *o)
{
    if (o->size < 1)
        return -1;
    o->p[o->k] = 0;
    if (o->bad) {
        memset(o->p, 0, (unsigned)o->size);     /* nothing half-built, nothing of a secret left */
        return -1;
    }
    return o->k;
}

int hsl_login_path(int svc, const char *user, const char *pass, char *path, int size)
{
    struct out o = { path, 0, size, 0 };

    if (svc == HSL_QRZ) {
        put(&o, "/xml/current/?username=");
        put_q(&o, user);
        put(&o, ";password=");
        put_q(&o, pass);
        put(&o, ";agent=" HSL_AGENT);
    } else if (svc == HSL_HAMQTH) {
        put(&o, "/xml.php?u=");
        put_q(&o, user);
        put(&o, "&p=");
        put_q(&o, pass);
    } else {
        o.bad = 1;                      /* RadioID and aprs.fi: no login step */
    }
    return end(&o);
}

int hsl_call_path(int svc, const char *session, const char *call, char *path, int size)
{
    struct out o = { path, 0, size, 0 };

    if (svc == HSL_QRZ) {
        put(&o, "/xml/current/?s=");
        put_q(&o, session);
        put(&o, ";callsign=");
        put_q(&o, call);
    } else if (svc == HSL_HAMQTH) {
        put(&o, "/xml.php?id=");
        put_q(&o, session);
        put(&o, "&callsign=");
        put_q(&o, call);
        put(&o, "&prg=" HSL_AGENT);
    } else if (svc == HSL_APRSFI) {
        put(&o, "/api/get?name=");
        put_q(&o, call);
        put(&o, "&what=loc&apikey=");
        put_q(&o, session);
        put(&o, "&format=json");
    } else {
        o.bad = 1;
    }
    return end(&o);
}

int hsl_id_path(uint32_t dmr_id, char *path, int size)
{
    struct out o = { path, 0, size, 0 };
    char t[12];
    int n = 0;

    if (!dmr_id || dmr_id > 16776415u)
        o.bad = 1;
    do {
        t[n++] = (char)('0' + dmr_id % 10);
        dmr_id /= 10;
    } while (dmr_id);
    put(&o, "/api/dmr/user/?id=");
    while (n) {
        char c[2] = { t[--n], 0 };

        put(&o, c);
    }
    return end(&o);
}

/* ------------------------------------------------------------- answers */
/* the text of the first <tag>..</tag> (any case of the tag) into @out:
 * its length, or -1 */
static int ieq(const char *a, const char *b, int n)
{
    for (int i = 0; i < n; i++) {
        int x = a[i], y = b[i];

        if (x >= 'A' && x <= 'Z')
            x += 32;
        if (y >= 'A' && y <= 'Z')
            y += 32;
        if (x != y)
            return 0;
    }
    return 1;
}

static int xml_tag(const char *body, const char *tag, char *out, int size)
{
    int t = (int)strlen(tag);

    for (const char *p = body; *p; p++)
        if (*p == '<' && ieq(p + 1, tag, t) && p[1 + t] == '>') {
            const char *s = p + 2 + t, *e = s;
            int n;

            while (*e && *e != '<')
                e++;
            if (*e != '<' || e[1] != '/')
                return -1;
            n = (int)(e - s);
            if (n >= size)
                return -1;
            memcpy(out, s, (unsigned)n);
            out[n] = 0;
            return n;
        }
    return -1;
}

/* the string value of "key": in @body after @from (JSON as the services
 * send it: "key":"value" or "key":number): its length, or -1 */
static int json_val(const char *body, const char *key, char *out, int size)
{
    int t = (int)strlen(key);

    for (const char *p = body; *p; p++)
        if (*p == '"' && !strncmp(p + 1, key, (unsigned)t) && p[1 + t] == '"') {
            const char *s = p + 2 + t, *e;
            int n;

            while (*s == ' ' || *s == ':')
                s++;
            if (*s == '"') {
                e = ++s;
                while (*e && *e != '"' && *e != '\\')
                    e++;
                if (*e != '"')
                    return -1;
            } else {
                e = s;
                while (*e && *e != ',' && *e != '}' && *e != ' ')
                    e++;
            }
            n = (int)(e - s);
            if (n >= size)
                return -1;
            memcpy(out, s, (unsigned)n);
            out[n] = 0;
            return n;
        }
    return -1;
}

int hsl_parse_session(int svc, const char *body, char *key, int size)
{
    char t[64];
    int n;

    if (svc == HSL_QRZ)
        n = xml_tag(body, "Key", t, sizeof t);
    else if (svc == HSL_HAMQTH)
        n = xml_tag(body, "session_id", t, sizeof t);
    else
        return -1;
    if (n <= 0 || n >= size)
        return -1;
    for (int i = 0; i < n; i++)
        if (t[i] <= ' ' || t[i] >= 0x7F)
            return -1;
    memcpy(key, t, (unsigned)n + 1);
    memset(t, 0, sizeof t);
    return 0;
}

static int expired(int svc, const char *body)
{
    char t[80];

    if (svc == HSL_QRZ && xml_tag(body, "Error", t, sizeof t) > 0)
        return !strncmp(t, "Session Timeout", 15) || !strncmp(t, "Invalid session key", 19) ? -2 : -1;
    if (svc == HSL_HAMQTH && xml_tag(body, "error", t, sizeof t) > 0)
        return !strncmp(t, "Session", 7) ? -2 : -1;
    return 0;
}

int hsl_parse_place(int svc, const char *body, int32_t *lat_e6, int32_t *lon_e6)
{
    char a[24], b[24];
    int na, nb, r;

    if (!body)
        return -1;
    if ((r = expired(svc, body)) != 0)
        return r;
    if (svc == HSL_QRZ) {
        na = xml_tag(body, "lat", a, sizeof a);
        nb = xml_tag(body, "lon", b, sizeof b);
    } else if (svc == HSL_HAMQTH) {
        na = xml_tag(body, "latitude", a, sizeof a);
        nb = xml_tag(body, "longitude", b, sizeof b);
    } else if (svc == HSL_APRSFI) {
        char res[8], found[8];

        if (json_val(body, "result", res, sizeof res) < 0 || strcmp(res, "ok") ||
            json_val(body, "found", found, sizeof found) < 0 || !strcmp(found, "0"))
            return -1;
        na = json_val(body, "lat", a, sizeof a);
        nb = json_val(body, "lng", b, sizeof b);
    } else {
        return -1;
    }
    if (na <= 0 || nb <= 0 || hs_pos_deg(a, na, 0, lat_e6) || hs_pos_deg(b, nb, 1, lon_e6))
        return -1;
    return 0;
}

int hsl_parse_id(const char *body, char *call, int call_size, char *name, int name_size)
{
    char n[8];

    if (!body || json_val(body, "count", n, sizeof n) <= 0 || !strcmp(n, "0") ||
        json_val(body, "callsign", call, call_size) <= 0)
        return -1;
    for (int i = 0; call[i]; i++)
        if (!((call[i] >= 'A' && call[i] <= 'Z') || (call[i] >= '0' && call[i] <= '9') ||
              (call[i] >= 'a' && call[i] <= 'z') || call[i] == '/')) {
            call[0] = 0;
            return -1;
        }
    if (json_val(body, "fname", name, name_size) < 0)
        name[0] = 0;
    return 0;
}
