/* DV GW's saved setups: see hs_save.h */
#include "lib.h"
#include "hs_core.h"
#include "hs_pass.h"
#include "hs_save.h"
#include "hs_set.h"

enum { C_NAME, C_NET, C_SERVER, C_PORT, C_TG, C_MOD, C_SLOT, C_CC, C_ESSID, C_HOST, C_OPTS, COLS };

static const uint8_t nets[] = { HSN_DEXTRA, HSN_DMR, HSN_YSF, HSN_M17, HSN_P25, HSN_NXDN };

/* @src of @n bytes, NUL-ended or full, into @out of @n bytes, NUL-ended */
static void text_of(char *out, const char *src, unsigned n)
{
    memcpy(out, src, n);
    out[n - 1] = 0;
}

int hs_saved_take(const struct settings *s, const char *name, struct hs_saved *v)
{
    int n = 0, net = hs_set_net(s);

    memset(v, 0, sizeof *v);
    for (; *name == ' '; name++)
        ;
    for (; *name && n < HS_SAVED_NAME; name++)
        if (*name >= ' ' && *name != 127 && *name != '|')
            v->name[n++] = *name;
    while (n && v->name[n - 1] == ' ')
        v->name[--n] = 0;
    if (!n || v->name[0] == '#')
        return -1;
    v->net = (uint8_t)net;
    v->slot = 2, v->cc = 1;             /* (D-STAR has neither: as read back) */
    if (net == HSN_DEXTRA) {
        text_of(v->server, s->hs_ref, sizeof s->hs_ref);
        text_of(v->host, s->hs_host, sizeof s->hs_host);
        v->mod = s->hs_mod;
    } else {
        text_of(v->server, s->hsx_host, sizeof s->hsx_host);
        v->mod = s->hsx_mod;
        v->port = s->hsx_port;
        v->tg = s->hsx_tg;
        v->slot = s->hsx_slot == 1 ? 1 : 2;
        v->cc = s->hsx_cc >= 1 && s->hsx_cc <= 15 ? s->hsx_cc : 1;
        v->essid = s->hsx_essid <= 99 ? s->hsx_essid : 0;
        text_of(v->opts, s->hsx_opts, sizeof s->hsx_opts);
        for (char *c = v->opts; *c; c++)
            if (*c < ' ' || *c > '~')
                *c = ' ';
    }
    if (v->mod < 'A' || v->mod > 'Z')
        v->mod = 'A';
    return v->server[0] ? 0 : -1;
}

static int ref_ok(const char *t)        /* as hotspot_set_ref: XRF and three digits */
{
    return t[0] == 'X' && t[1] == 'R' && t[2] == 'F' && t[3] >= '0' && t[3] <= '9' && t[4] >= '0' && t[4] <= '9' &&
           t[5] >= '0' && t[5] <= '9' && !t[6];
}

static const char *use(struct settings *s, const struct hs_saved *v)
{
    char t[16];
    const char *why;

    for (int i = 0; i < 16 && hs_set_net(s) != v->net; i++)
        hs_set_next(s, HSF_NET);        /* as tapped: the passwords keep their servers */
    if (v->net == HSN_DEXTRA) {
        if (!ref_ok(v->server))
            return "XRF and three digits";
        memset(s->hs_ref, 0, sizeof s->hs_ref);
        memcpy(s->hs_ref, v->server, strlen(v->server));
        memset(s->hs_host, 0, sizeof s->hs_host);
        memcpy(s->hs_host, v->host, strlen(v->host));
        s->hs_mod = v->mod;
        return 0;
    }
    if ((why = hs_set_field(s, HSF_SERVER, v->server)) != 0)
        return why;
    format(t, sizeof t, "%u", v->port);
    if ((why = hs_set_field(s, HSF_PORT, t)) != 0 || (why = hs_set_field(s, HSF_OPTS, v->opts)) != 0)
        return why;
    s->hsx_tg = v->tg;
    s->hsx_mod = v->mod;
    s->hsx_slot = v->slot;
    s->hsx_cc = v->cc;
    s->hsx_essid = v->essid;
    return 0;
}

const char *hs_saved_use(struct settings *s, const struct hs_saved *v)
{
    struct settings n = *s;
    const char *why = use(&n, v);

    if (!why)
        *s = n;
    memset(&n, 0, sizeof n);            /* the password in it */
    return why;
}

int hs_saved_is(const struct settings *s, const struct hs_saved *v)
{
    struct hs_saved now;

    if (hs_saved_take(s, v->name, &now) || now.net != v->net || strcmp(now.server, v->server))
        return 0;
    if (v->net == HSN_DEXTRA || v->net == HSN_M17)
        return now.mod == v->mod && now.port == v->port;
    return now.port == v->port && now.tg == v->tg;
}

/* digits to @max: 0 and the value, "" 0; -1 another */
static int number(const char *t, uint32_t max, uint32_t *v)
{
    for (*v = 0; *t; t++) {
        if (*t < '0' || *t > '9' || *v > max / 10 || *v * 10 + (uint32_t)(*t - '0') > max)
            return -1;
        *v = *v * 10 + (uint32_t)(*t - '0');
    }
    return 0;
}

static int copy(char *out, unsigned size, const char *t)
{
    if (strlen(t) >= size)
        return -1;
    memcpy(out, t, strlen(t) + 1);
    return 0;
}

static int host_chars(const char *t)
{
    for (; *t; t++)
        if (!((*t >= 'A' && *t <= 'Z') || (*t >= 'a' && *t <= 'z') || (*t >= '0' && *t <= '9') || *t == '.' || *t == '-'))
            return 0;
    return 1;
}

static int line(char *t, struct hs_saved *v)
{
    char *col[COLS];
    uint32_t port, tg, slot, cc, essid;
    int k = 0, n;

    memset(v, 0, sizeof *v);
    col[k++] = t;
    for (; *t; t++) {
        if (*t == '|' && k < COLS) {    /* (OPTIONS, the last, may hold one) */
            *t = 0;
            col[k++] = t + 1;
        } else if (*t < ' ' || *t == 127) {
            return -1;
        }
    }
    if (k != COLS || !col[C_NAME][0] || copy(v->name, sizeof v->name, col[C_NAME]) || !col[C_SERVER][0] ||
        copy(v->server, sizeof v->server, col[C_SERVER]) || copy(v->host, sizeof v->host, col[C_HOST]) ||
        copy(v->opts, sizeof v->opts, col[C_OPTS]) || !host_chars(v->server) || !host_chars(v->host))
        return -1;
    for (n = 0; n < (int)sizeof nets && strcmp(col[C_NET], hs_set_net_name(nets[n])); n++)
        ;
    if (n == (int)sizeof nets || (nets[n] == HSN_DEXTRA && !ref_ok(v->server)))
        return -1;
    v->net = nets[n];
    n = (int)strlen(col[C_TG]);
    if (n && col[C_TG][n - 1] == 'P') {
        col[C_TG][n - 1] = 0;
        v->tg = HSX_TG_PRIVATE;
    }
    if (number(col[C_PORT], 65535, &port) || number(col[C_TG], 16776415, &tg) || (v->tg && !tg) ||
        number(col[C_SLOT], 2, &slot) || number(col[C_CC], 15, &cc) || number(col[C_ESSID], 99, &essid) ||
        col[C_MOD][0] < 'A' || col[C_MOD][0] > 'Z' || col[C_MOD][1])
        return -1;
    v->port = (uint16_t)port;
    v->tg |= tg;
    v->mod = (uint8_t)col[C_MOD][0];
    v->slot = slot == 1 ? 1 : 2;
    v->cc = (uint8_t)(cc ? cc : 1);
    v->essid = (uint8_t)essid;
    return 0;
}

int hs_saved_read(const char *text, struct hs_saved *out, int *bad)
{
    char t[256];
    int n = 0;

    *bad = 0;
    while (*text) {
        int len = 0, cut;

        while (text[len] && text[len] != '\n')
            len++;
        cut = len && text[len - 1] == '\r' ? len - 1 : len;
        if (cut && text[0] != '#') {
            if (cut < (int)sizeof t && n < HS_SAVED_MAX) {
                memcpy(t, text, (unsigned)cut);
                t[cut] = 0;
                if (line(t, &out[n]))
                    (*bad)++;
                else
                    n++;
            } else {
                (*bad)++;
            }
        }
        text += len + (text[len] == '\n');
    }
    return n;
}

int hs_saved_write(const struct hs_saved *v, int n, char *out, int size)
{
    static const char head[] = "# ShackBox DV GW > SAVED: NAME|NET|SERVER|PORT|TG|MODULE|SLOT|CC|ESSID|HOST|OPTIONS\r\n";
    char t[256];
    int at = sizeof head - 1;

    if (size <= at)
        return -1;
    memcpy(out, head, sizeof head);
    for (int i = 0; i < n; i++, v++) {
        int len;

        format(t, sizeof t, "%s|%s|%s|%u|%u%s|%c|%u|%u|%u|%s|%s\r\n", v->name, hs_set_net_name(v->net), v->server, v->port,
               (unsigned)(v->tg & ~HSX_TG_PRIVATE), v->tg & HSX_TG_PRIVATE ? "P" : "", v->mod, v->slot, v->cc, v->essid,
               v->host, v->opts);
        len = (int)strlen(t);
        if (at + len >= size)
            return -1;
        memcpy(out + at, t, (unsigned)len + 1);
        at += len;
    }
    return at;
}

int hs_saved_put(struct hs_saved *list, int n, const struct hs_saved *v)
{
    int i = 0;

    while (i < n && strcmp(list[i].name, v->name))
        i++;
    if (i >= HS_SAVED_MAX)
        return -1;
    list[i] = *v;
    return i == n ? n + 1 : n;
}

void hs_saved_text(const struct hs_saved *v, char *out, int size)
{
    char more[20];

    more[0] = 0;
    if (v->net == HSN_DEXTRA || v->net == HSN_M17)
        format(more, sizeof more, "  %c", v->mod);
    else if (v->tg)
        format(more, sizeof more, v->tg & HSX_TG_PRIVATE ? "  ID %u" : "  TG %u", (unsigned)(v->tg & ~HSX_TG_PRIVATE));
    format(out, (unsigned)size, "%s  %s%s", hs_set_net_name(v->net), v->server, more);
}
