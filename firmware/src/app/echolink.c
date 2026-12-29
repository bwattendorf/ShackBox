/* EchoLink, the operator's side: echolink.h. Pure. */
#include "echolink.h"
#include "lib.h"

int el_call(const char *s, char *out)
{
    int n = 0, letters = 0;

    memset(out, 0, EL_CALL);
    while (*s == ' ')
        s++;
    for (; *s && *s != ' ' && *s != '\r'; s++) {
        char c = *s;

        if (c >= 'a' && c <= 'z')
            c = (char)(c - 'a' + 'A');
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '/' || c == '*' || c == '_') ||
            n >= EL_CALL - 1) {
            out[0] = 0;
            return 0;
        }
        letters += c >= 'A' && c <= 'Z';
        out[n++] = c;
    }
    if (n < 3 || !letters) {
        out[0] = 0;
        return 0;
    }
    out[n] = 0;
    return 1;
}

static void base(struct el_cfg *c)
{
    memset(c, 0, sizeof *c);
    c->port = EL_PORT_DEF;
}

void el_cfg_default(struct el_cfg *c)
{
    base(c);
    el_fav_add(c, EL_ECHOTEST);
}

/* @s[0..n) without the blanks around it into @d (@size with the NUL),
 * printable ASCII only; 1 if all of it fitted */
static int field(char *d, int size, const char *s, int n)
{
    int k = 0;

    while (n > 0 && (*s == ' ' || *s == '\t'))
        s++, n--;
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r'))
        n--;
    for (int i = 0; i < n; i++) {
        if (s[i] < ' ' || s[i] > '~' || k >= size - 1) {
            d[0] = 0;                   /* half a password is none */
            return 0;
        }
        d[k++] = s[i];
    }
    d[k] = 0;
    return 1;
}

static int key_is(const char *k, int n, const char *name)
{
    int i;

    for (i = 0; i < n && name[i]; i++) {
        char x = k[i];

        if (x >= 'a' && x <= 'z')
            x = (char)(x - 'a' + 'A');
        if (x != name[i])
            return 0;
    }
    return i == n && !name[i];
}

/* 1 understood, 0 nothing on it, -1 not understood */
static int line(struct el_cfg *c, const char *p, const char *end)
{
    char t[EL_CALL * 2], call[EL_CALL];
    const char *eq, *v;
    int k, n;

    while (p < end && (*p == ' ' || *p == '\t'))
        p++;
    if (p == end || *p == '#' || *p == '\r')
        return 0;
    for (eq = p; eq < end && *eq != '='; eq++)
        ;
    if (eq == end)
        return -1;
    for (k = (int)(eq - p); k > 0 && (p[k - 1] == ' ' || p[k - 1] == '\t'); k--)
        ;
    v = eq + 1;
    n = (int)(end - v);
    if (key_is(p, k, "ON") || key_is(p, k, "ENABLE")) {
        if (!field(t, sizeof t, v, n) || (t[0] != '0' && t[0] != '1') || t[1])
            return -1;
        c->on = t[0] == '1';
        return 1;
    }
    if (key_is(p, k, "CALL")) {
        if (!field(t, sizeof t, v, n))
            return -1;
        return !t[0] || el_call(t, c->call) ? 1 : -1;
    }
    if (key_is(p, k, "FAV")) {
        if (c->n_fav >= EL_FAVS || !field(t, sizeof t, v, n) || !el_call(t, call))
            return -1;
        memcpy(c->fav[c->n_fav++], call, EL_CALL);
        return 1;
    }
    if (key_is(p, k, "PORT")) {
        uint32_t x = 0;

        if (!field(t, sizeof t, v, n) || !t[0])
            return -1;
        for (int i = 0; t[i]; i++) {
            if (t[i] < '0' || t[i] > '9' || (x = x * 10 + (uint32_t)(t[i] - '0')) > 65535)
                return -1;
        }
        if (!x)
            return -1;
        c->port = (uint16_t)x;
        return 1;
    }
    if (key_is(p, k, "NAME"))
        return field(c->name, sizeof c->name, v, n) ? 1 : -1;
    if (key_is(p, k, "PLACE"))
        return field(c->place, sizeof c->place, v, n) ? 1 : -1;
    if (key_is(p, k, "SERVER"))
        return field(c->host, sizeof c->host, v, n) ? 1 : -1;
    if (key_is(p, k, "PASSWORD"))
        return field(c->pw, sizeof c->pw, v, n) ? 1 : -1;
    return -1;
}

int el_cfg_parse(struct el_cfg *c, const char *text, int len)
{
    const char *p = text, *e = text + (text && len > 0 ? len : 0);

    base(c);
    while (p < e) {
        const char *nl = p;

        while (nl < e && *nl != '\n')
            nl++;
        if (line(c, p, nl) < 0)
            c->bad++;
        p = nl < e ? nl + 1 : e;
    }
    return c->bad;
}

int el_cfg_write(const struct el_cfg *c, char *out, int size, int mask_pw)
{
    char pw[EL_PW];
    int n, i;

    if (size <= 0)
        return -1;
    for (i = 0; i < EL_PW - 1 && c->pw[i]; i++)
        pw[i] = mask_pw ? '*' : c->pw[i];
    pw[i] = 0;
    n = format(out, (unsigned)size,
               "# ShackBox EchoLink. Off until you turn it on (ON=1). Your own call\n"
               "# sign, validated at echolink.org, and its password; never logged.\n"
               "# CALL empty: SET > My Station's. SERVER empty: EchoLink's own.\n"
               "# FAV=*ECHOTEST* a station to call.\n"
               "ON=%d\nCALL=%s\nNAME=%s\nPLACE=%s\nSERVER=%s\nPORT=%u\nPASSWORD=%s\n",
               c->on ? 1 : 0, c->call, c->name, c->place, c->host, (unsigned)c->port, pw);
    memset(pw, 0, sizeof pw);
    __asm__ volatile("" ::"r"(pw) : "memory");  /* really wiped */
    for (i = 0; n >= 0 && n < size && i < c->n_fav; i++)
        n += format(out + n, (unsigned)(size - n), "FAV=%s\n", c->fav[i]);
    return n < 0 || n >= size ? -1 : n;
}

void el_fav_add(struct el_cfg *c, const char *call)
{
    char f[EL_CALL];
    int i;

    if (!el_call(call, f))
        return;
    for (i = 0; i < c->n_fav && strcmp(c->fav[i], f); i++)
        ;
    if (i == c->n_fav) {
        if (c->n_fav < EL_FAVS)
            c->n_fav++;
        else
            i = EL_FAVS - 1;
    }
    for (; i > 0; i--)
        memcpy(c->fav[i], c->fav[i - 1], EL_CALL);
    memcpy(c->fav[0], f, EL_CALL);
}

const char *el_my_call(const struct el_cfg *c, const char *station)
{
    return c->call[0] ? c->call : station ? station : "";
}

enum el_block el_gate(const struct el_cfg *c, const char *station, int wifi)
{
    char call[EL_CALL];
    int n;

    if (!c->on)
        return EL_OFF;
    if (!el_call(el_my_call(c, station), call))
        return EL_NO_CALL;
    n = (int)strlen(call);
    if (call[0] == '*' || (call[n - 2] == '-' && (call[n - 1] == 'L' || call[n - 1] == 'R')))
        return EL_LINK_CALL;
    if (!c->pw[0])
        return EL_NO_PASSWORD;
    return wifi ? EL_READY : EL_NO_WIFI;
}

const char *el_block_text(enum el_block b)
{
    static const char *const t[] = { "ready", "off", "needs your call sign",
                                     "your own call sign, without -L or -R: this is no link", "needs your password",
                                     "needs Wi-Fi" };

    return (unsigned)b < sizeof t / sizeof t[0] ? t[b] : "?";
}
