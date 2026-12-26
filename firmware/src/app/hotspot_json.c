/* The hotspot's state as JSON: see hotspot_json.h */
#include "hotspot_json.h"

struct out {
    char *o;
    int n, limit, full;                 /* full: something did not fit */
};

static void put_c(struct out *w, char c)
{
    if (w->n + 1 >= w->limit) {         /* the NUL's place kept */
        w->full = 1;
        return;
    }
    w->o[w->n++] = c;
}

static void put(struct out *w, const char *t)
{
    while (*t)
        put_c(w, *t++);
}

static void put_u(struct out *w, uint32_t v)
{
    char d[10];
    int k = 0;

    do
        d[k++] = (char)('0' + v % 10);
    while ((v /= 10) && k < 10);
    while (k)
        put_c(w, d[--k]);
}

/* @t, at most @max bytes of it, as a JSON string */
static void put_s(struct out *w, const char *t, int max)
{
    static const char hex[] = "0123456789abcdef";

    put_c(w, '"');
    for (int i = 0; i < max && t[i]; i++) {
        unsigned char c = (unsigned char)t[i];

        if (c == '"' || c == '\\') {
            put_c(w, '\\');
            put_c(w, (char)c);
        } else if (c < 0x20) {
            put(w, "\\u00");
            put_c(w, hex[c >> 4]);
            put_c(w, hex[c & 15]);
        } else {
            put_c(w, c >= 0x7F ? '?' : (char)c);
        }
    }
    put_c(w, '"');
}

#define S(w, field) put_s(w, field, (int)sizeof field)

static void put_call(struct out *w, const struct hs_call *c)
{
    put(w, "{\"utc\":");
    put_s(w, c->utc[0] ? c->utc : "--", (int)sizeof c->utc);
    put(w, ",\"call\":");
    S(w, c->my);
    put(w, ",\"sfx\":");
    S(w, c->sfx);
    put(w, ",\"ur\":");
    S(w, c->ur);
    put(w, ",\"r1\":");
    S(w, c->rpt1);
    put(w, ",\"r2\":");
    S(w, c->rpt2);
    put(w, ",\"src\":\"net\",\"dur\":");
    put_u(w, c->dur_ms / 1000);
    put(w, ",\"msg\":");
    S(w, c->msg);
    put_c(w, '}');
}

const char *hs_link_name(enum hs_link l)
{
    static const char *const names[] = {
        "off", "no My Call", "no reflector", "no Wi-Fi", "finding the reflector",
        "reflector name not found: type its host (HOST)", "linking", "linked", "waiting to try again",
    };

    return (unsigned)l < sizeof names / sizeof names[0] ? names[l] : "?";
}

int hs_json(char *out, int size, const struct hs_status *s)
{
    struct out w = { out, 0, size, 0 };
    char mod[2] = { s->mod, 0 };
    int n;

    if (size <= 0)
        return -1;
    w.limit = size - 2;                 /* "]}" kept for the end */
    put(&w, "{\"link\":");
    put_s(&w, hs_link_name(s->link), 40);
    put(&w, ",\"ref\":");
    S(&w, s->ref);
    put(&w, ",\"mod\":");
    put_s(&w, mod, 1);
    put(&w, ",\"on\":");
    put_c(&w, s->link_on ? '1' : '0');
    put(&w, ",\"for\":");
    put_u(&w, s->link == HS_LINKED ? s->linked_s : 0);
    put(&w, ",\"why\":");
    put_s(&w, s->why ? s->why : "", 64);
    put(&w, ",\"rf\":");
    put_s(&w, s->rf_why ? s->rf_why : "", 64);
    put(&w, ",\"cur\":");
    n = w.n;
    if (s->have_last && s->last.active)
        put_call(&w, &s->last);
    else
        put(&w, "null");
    put(&w, ",\"heard\":[");
    if (w.full) {                       /* the call does not fit (with what follows): none */
        w.n = n;
        w.full = 0;
        put(&w, "null,\"heard\":[");
    }
    if (w.full) {
        out[0] = 0;
        return -1;
    }
    for (int i = 0; i < s->recent_n && i < HOTSPOT_RECENT; i++) {
        n = w.n;
        if (i)
            put_c(&w, ',');
        put_call(&w, &s->recent[i]);
        if (w.full) {
            w.n = n;                    /* this one and the older left out */
            break;
        }
    }
    w.limit = size;
    w.full = 0;
    put(&w, "]}");
    if (w.full) {
        out[0] = 0;
        return -1;
    }
    out[w.n] = 0;
    return w.n;
}
