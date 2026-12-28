/* AllStar Link network node, the radio's side: see allstar.h. Pure; no
 * screen, radio, socket, clock or card. */
#include "allstar.h"
#include "lib.h"

void as_cfg_default(struct as_cfg *c)
{
    if (!c)
        return;
    memset(c, 0, sizeof *c);
    c->port = AS_PORT_DEF;
    /* on = 0, node = 0, pw = "": nothing connects (as_gate). */
}

/* copy @s[0..n) into @d (@size with the NUL), trimmed of surrounding spaces
 * and a trailing '\r'; returns 1 if the whole trimmed value fit, 0 if it was
 * cut short (the caller counts that as a bad line). */
static int field(char *d, int size, const char *s, int n)
{
    int i = 0;

    while (n > 0 && (*s == ' ' || *s == '\t'))
        s++, n--;
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r'))
        n--;
    while (i < size - 1 && i < n) {
        d[i] = s[i];
        i++;
    }
    d[i] = 0;
    return i == n;              /* 1: the whole value fit */
}

/* a key of @n letters at @k equals the NUL-ended @name, case ignored */
static int key_is(const char *k, int n, const char *name)
{
    int i;

    for (i = 0; i < n && name[i]; i++) {
        char x = k[i], y = name[i];
        if (x >= 'a' && x <= 'z')
            x = (char)(x - 'a' + 'A');
        if (y >= 'a' && y <= 'z')
            y = (char)(y - 'a' + 'A');
        if (x != y)
            return 0;
    }
    return i == n && !name[i];
}

/* decimal @s[0..n) (trimmed) into *@v; 1 if it is all digits and fits
 * @max, else 0 and *@v unchanged */
static int num(const char *s, int n, uint32_t max, uint32_t *v)
{
    uint32_t x = 0;
    int i = 0, any = 0;

    while (n > 0 && (*s == ' ' || *s == '\t'))
        s++, n--;
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r'))
        n--;
    for (i = 0; i < n; i++) {
        if (s[i] < '0' || s[i] > '9')
            return 0;
        if (x > (max - (uint32_t)(s[i] - '0')) / 10u)
            return 0;           /* would overflow max */
        x = x * 10u + (uint32_t)(s[i] - '0');
        any = 1;
    }
    if (!any)
        return 0;
    *v = x;
    return 1;
}

/* one line @p[0..end): 1 set a field, 0 blank/comment, -1 malformed */
static int parse_line(struct as_cfg *c, const char *p, const char *end)
{
    const char *eq, *key, *val;
    int keyn, valn;
    uint32_t v;

    while (p < end && (*p == ' ' || *p == '\t'))
        p++;
    if (p == end || *p == '#' || *p == '\r')
        return 0;               /* blank or comment */

    eq = p;
    while (eq < end && *eq != '=')
        eq++;
    if (eq == end)
        return -1;              /* no '=' */
    key = p;
    keyn = (int)(eq - p);
    while (keyn > 0 && (key[keyn - 1] == ' ' || key[keyn - 1] == '\t'))
        keyn--;
    val = eq + 1;
    valn = (int)(end - val);

    if (key_is(key, keyn, "ON")) {
        if (!num(val, valn, 255, &v))
            return -1;
        c->on = v ? 1 : 0;
        return 1;
    }
    if (key_is(key, keyn, "NODE")) {
        if (!num(val, valn, AS_NODE_MAX, &v))
            return -1;
        c->node = v;
        return 1;
    }
    if (key_is(key, keyn, "PORT")) {
        if (!num(val, valn, 65535, &v) || v == 0)
            return -1;
        c->port = (uint16_t)v;
        return 1;
    }
    if (key_is(key, keyn, "SERVER"))
        return field(c->host, sizeof c->host, val, valn) ? 1 : -1;
    if (key_is(key, keyn, "PASSWORD"))
        return field(c->pw, sizeof c->pw, val, valn) ? 1 : -1;

    if (key_is(key, keyn, "FAV")) {
        int k;

        while (valn > 0 && (*val == ' ' || *val == '\t'))
            val++, valn--;
        for (k = 0; k < valn && val[k] >= '0' && val[k] <= '9'; k++)
            ;
        if (c->n_fav >= AS_FAVS || !num(val, k, AS_NODE_MAX, &v) || !v)
            return -1;
        c->fav[c->n_fav].node = v;
        field(c->fav[c->n_fav].name, AS_FAV_NAME, val + k, valn - k);
        c->n_fav++;
        return 1;
    }

    return -1;                  /* an unknown key: counted, harmless */
}

int as_cfg_parse(struct as_cfg *c, const char *text, int len)
{
    const char *p, *e;

    if (!c)
        return 0;
    as_cfg_default(c);
    if (!text || len <= 0)
        return 0;
    p = text;
    e = text + len;
    while (p < e) {
        const char *nl = p;
        int r;

        while (nl < e && *nl != '\n')
            nl++;
        r = parse_line(c, p, nl);
        if (r < 0)
            c->bad++;
        p = (nl < e) ? nl + 1 : e;
    }
    return c->bad;
}

int as_cfg_write(const struct as_cfg *c, char *out, int size, int mask_pw)
{
    char pw[AS_PW];
    int n, i;

    if (!c || !out || size <= 0)
        return -1;
    if (mask_pw) {
        int k = (int)strlen(c->pw);
        for (i = 0; i < k && i < AS_PW - 1; i++)
            pw[i] = '*';
        pw[i] = 0;
    } else {
        for (i = 0; i < AS_PW - 1 && c->pw[i]; i++)
            pw[i] = c->pw[i];
        pw[i] = 0;
    }
    n = format(out, size,
               "# ShackBox AllStar node. Off until you turn it on (ON=1). Your own\n"
               "# node number and its password only; the password is never logged.\n"
               "# SERVER empty: AllStarLink's. FAV=2000 a name: a node to call.\n"
               "ON=%d\n"
               "NODE=%u\n"
               "SERVER=%s\n"
               "PORT=%u\n"
               "PASSWORD=%s\n",
               c->on ? 1 : 0, (unsigned)c->node, c->host,
               (unsigned)c->port, pw);
    /* format() returns what it would have written; -1 if it did not fit */
    if (n < 0 || n >= size)
        return -1;
    for (i = 0; i < c->n_fav; i++) {
        int k = format(out + n, size - n, "FAV=%u %s\n", (unsigned)c->fav[i].node, c->fav[i].name);

        if (k < 0 || k >= size - n)
            return -1;
        n += k;
    }
    return n;
}

enum as_block as_gate(const struct as_cfg *c, const struct as_live *in)
{
    if (!c)
        return AS_OFF;
    if (!c->on)
        return AS_OFF;
    if (c->node == 0)
        return AS_NO_NODE;
    if (c->pw[0] == 0)
        return AS_NO_PASSWORD;
    if (!in || !in->wifi_joined)
        return AS_NO_WIFI;
    return AS_TERMS_OK ? AS_READY : AS_TERMS;
}

const char *as_block_text(enum as_block b)
{
    switch (b) {
    case AS_READY:       return "ready";
    case AS_OFF:         return "off";
    case AS_NO_NODE:     return "needs your node number";
    case AS_NO_PASSWORD: return "needs your node password";
    case AS_NO_WIFI:     return "needs Wi-Fi";
    case AS_TERMS:       return "this build does not connect to AllStarLink yet";
    }
    return "?";
}

int as_may_connect(const struct as_cfg *c, const struct as_live *in)
{
    return as_gate(c, in) == AS_READY;
}

enum as_node_state as_node_from(int reg_state, int call_state)
{
    /* a call, once there is one, wins: that is where audio is */
    switch (call_state) {
    case AS_ST_UP:
        return AS_NS_UP;
    case AS_ST_CALLING:
    case AS_ST_AUTHENTICATING:
    case AS_ST_RINGING:
    case AS_ST_ACCEPTED:
        return AS_NS_RINGING;
    case AS_ST_REJECTED:
    case AS_ST_FAILED:
        return AS_NS_FAILED;
    default:
        break;                  /* AS_ST_IDLE / AS_ST_HUNGUP / AS_ST_NONE: fall to the registration */
    }
    switch (reg_state) {
    case AS_ST_REGISTERED:
        return AS_NS_REGISTERED;
    case AS_ST_REQUESTING:
    case AS_ST_AUTHENTICATING:
        return AS_NS_REGISTERING;
    case AS_ST_REJECTED:
    case AS_ST_FAILED:
        return AS_NS_FAILED;
    default:
        return AS_NS_OFFLINE;
    }
}

const char *as_node_text(enum as_node_state s)
{
    switch (s) {
    case AS_NS_OFFLINE:     return "offline";
    case AS_NS_REGISTERING: return "registering";
    case AS_NS_REGISTERED:  return "registered";
    case AS_NS_RINGING:     return "connecting";
    case AS_NS_UP:          return "in a call";
    case AS_NS_FAILED:      return "failed";
    }
    return "?";
}

void as_fav_add(struct as_cfg *c, uint32_t node, const char *name)
{
    struct as_fav f = { node, "" };
    int i;

    if (!node)
        return;
    for (i = 0; i < c->n_fav && c->fav[i].node != node; i++)
        ;
    if (i < c->n_fav)
        f = c->fav[i];
    else if (c->n_fav < AS_FAVS)
        c->n_fav++;
    else
        i = AS_FAVS - 1;
    for (; i > 0; i--)
        c->fav[i] = c->fav[i - 1];
    if (name && name[0])
        field(f.name, AS_FAV_NAME, name, (int)strlen(name));
    c->fav[0] = f;
}
