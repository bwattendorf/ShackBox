/* DV GW SETUP's LIST page, the pure part: see dvdir_pick.h */
#include "lib.h"
#include "hs_core.h"
#include "hs_set.h"
#include "dextra.h"
#include "dvdir_pick.h"

#define HEAD_LEN 16
#define REC_LEN  132
#define TAIL_LEN 4

int dvdir_pick_net(const struct settings *s)
{
    return hs_set_net(s);
}

/* The LIST, one row a kind a NET shows: how a pick of it fills SETUP,
 * or why it is greyed. A network's kinds are its rows; a new network or
 * kind is a new row. Only kinds with ShackBox's own link code are
 * pickable; the rest are listed so the operator sees them, greyed. */
enum { HOW_HOST = 100, HOW_DEXTRA, HOW_TG, HOW_M17, HOW_NXDN };  /* above the DVG_* reasons */
static const struct pick_row {
    uint8_t net, kind, how;             /* HSN_*, SBX_DV_*, HOW_* or a DVG_* reason */
} rows[] = {
    { HSN_DMR,    SBX_DV_DMR, HOW_HOST },       /* hbp.c: SERVER, PORT */
    { HSN_DMR,    SBX_DV_XLX, DVG_XLX_DMR },
    { HSN_DMR,    SBX_DV_TG,  HOW_TG },         /* hbp.c's master: the TG (HSF_TG) */
    { HSN_YSF,    SBX_DV_YSF, HOW_HOST },       /* ysfnet.c: SERVER, PORT */
    { HSN_YSF,    SBX_DV_FCS, DVG_FCS },        /* no FCS link (WIRESX_RESEARCH.md) */
    { HSN_M17,    SBX_DV_M17, HOW_M17 },        /* m17net.c: SERVER, PORT, MOD */
    { HSN_P25,    SBX_DV_P25, HOW_HOST },       /* p25net.c: SERVER, PORT */
    { HSN_NXDN,   SBX_DV_NXDN, HOW_NXDN },      /* nxdnnet.c: SERVER, PORT, and its number the TG */
    { HSN_DEXTRA, SBX_DV_XRF, HOW_DEXTRA },     /* dextra.c: REFL, HOST */
    { HSN_DEXTRA, SBX_DV_XLX, HOW_DEXTRA },     /* XLX runs DExtra: REFL, HOST */
    { HSN_DEXTRA, SBX_DV_REF, DVG_REF_REG },    /* DPlus: needs D-STAR registration, no open link */
    { HSN_DEXTRA, SBX_DV_DCS, DVG_DCS_NOPROTO },/* DCS: no open link protocol */
};
#define N_ROWS ((int)(sizeof rows / sizeof rows[0]))

static int net_of(int net)
{
    return net == HSN_DMR || net == HSN_YSF || net == HSN_M17 || net == HSN_P25 || net == HSN_NXDN ? net : HSN_DEXTRA;
}

static const struct pick_row *row_of(int net, int kind)
{
    net = net_of(net);
    for (int i = 0; i < N_ROWS; i++)
        if (rows[i].net == net && rows[i].kind == kind)
            return &rows[i];
    return 0;
}

uint32_t dvdir_pick_mask(int net)
{
    uint32_t m = 0;

    net = net_of(net);
    for (int i = 0; i < N_ROWS; i++)
        if (rows[i].net == net)
            m |= SBX_DV_BIT(rows[i].kind);
    return m;                           /* never 0: every NET has rows */
}

int dvdir_pick_grey(int net, int kind, int supported)
{
    const struct pick_row *r = row_of(net, kind);

    if (!r)
        return DVG_NO;
    if (r->how < HOW_HOST)
        return r->how;                  /* listed, no link for it */
    return supported == 1 ? DVG_OK : DVG_NO;
}

int dvdir_pick_ok(int net, int kind, int supported)
{
    return dvdir_pick_grey(net, kind, supported) == DVG_OK;
}

int dvdir_pick_room(const char *q, uint32_t *n)
{
    uint32_t v = 0;
    int i;

    for (i = 0; q[i]; i++) {
        if (q[i] < '0' || q[i] > '9' || i >= 5)
            return 0;
        v = v * 10 + (uint32_t)(q[i] - '0');
    }
    if (i != 5 || !v)
        return 0;
    *n = v;
    return 1;
}

/* hs_set.c host_ok's rule (SERVER): letters, digits, '.', '-', under 40 */
static int server_ok(const char *t)
{
    int n = 0;

    for (; t[n]; n++)
        if (!((t[n] >= 'A' && t[n] <= 'Z') || (t[n] >= 'a' && t[n] <= 'z') || (t[n] >= '0' && t[n] <= '9') ||
              t[n] == '.' || t[n] == '-'))
            return 0;
    return n > 0 && n < 40;
}

const char *dvdir_pick_fill(int net, const struct sbx_dv_entry *e, struct dvdir_fill *f)
{
    char host[sizeof e->host], r[DEXTRA_REF_LEN + 1];
    int n;

    memset(f, 0, sizeof *f);
    switch (dvdir_pick_grey(net, e->kind, e->supported)) {
    case DVG_OK:          break;
    case DVG_XLX_DMR:     return "XLX: not on the DMR link yet";
    case DVG_FCS:         return "FCS link not built yet";
    case DVG_REF_REG:     return "REF: needs D-STAR registration";
    case DVG_DCS_NOPROTO: return "DCS: no open link protocol";
    case DVG_NOT_BUILT:   return "link not built yet";
    default:              return "ShackBox cannot link this one yet";
    }
    if (row_of(net, e->kind)->how == HOW_TG) {
        if (!e->number || e->number > 16776415)
            return "a talk group: 1 to 16776415";
        f->tg = e->number;              /* the master stays as SETUP has it */
        return 0;
    }
    memcpy(host, e->host, sizeof host);
    host[sizeof host - 1] = 0;
    n = (int)strlen(host);
    if (!n)
        return "no host in the directory";
    if (n >= (int)sizeof f->host)
        return "host longer than SETUP's 39 characters: type it";
    if (row_of(net, e->kind)->how == HOW_DEXTRA) {
        char name[sizeof e->name];

        memcpy(name, e->name, sizeof name);
        name[sizeof name - 1] = 0;
        /* XRF or XLX: both link with the DExtra code (dextra.c). An XLX
         * reflector has no xreflector.net name, so its HOST must be in the
         * directory entry; the firmware links it by host. */
        if (dextra_dstar_ref(name, r, 0))
            return "not XRF or XLX";
        if (!dextra_host_ok(host))
            return "host: letters, digits, '.', '-'";
        f->dextra = 1;
        memcpy(f->refl, r, sizeof r);
        memcpy(f->host, host, (unsigned)n + 1);
        return 0;
    }
    if (!server_ok(host))
        return "host: letters, digits, '.', '-'";
    if (e->port < 0 || e->port > 65535)
        return "bad port";
    memcpy(f->host, host, (unsigned)n + 1);
    if (e->port)
        format(f->port, sizeof f->port, "%d", (int)e->port);
    if (row_of(net, e->kind)->how == HOW_M17 && e->module >= 'A' && e->module <= 'Z')
        f->mod = (char)e->module;
    if (row_of(net, e->kind)->how == HOW_NXDN && e->number >= 1 && e->number <= 65535)
        f->nxdn_tg = e->number;
    return 0;
}

/* digits only, 0..65535; "" is the protocol's own (hs_set.c's PORT rule) */
static int port_ok(const char *t)
{
    uint32_t v = 0;

    for (; *t; t++)
        if (*t < '0' || *t > '9' || (v = v * 10 + (uint32_t)(*t - '0')) > 65535)
            return 0;
    return 1;
}

const char *dvdir_pick_apply(struct settings *s, const struct dvdir_fill *f)
{
    const char *why;

    if (f->dextra)
        return "DExtra: REFL and HOST";
    if (f->tg) {                        /* a talk group: the TG, as typed */
        char t[12];

        format(t, sizeof t, "%lu", (unsigned long)f->tg);
        return hs_set_field(s, HSF_TG, t);
    }
    /* both checked first, so a refusal leaves @s as it was (no copy of
       the settings, with the password, is made) */
    if (!server_ok(f->host))
        return "host: letters, digits, '.', '-'";
    if (!port_ok(f->port))
        return "a port: 1 to 65535, or empty";
    if ((why = hs_set_field(s, HSF_SERVER, f->host)) != 0)
        return why;
    if ((why = hs_set_field(s, HSF_PORT, f->port)) != 0)
        return why;
    if (f->mod >= 'A' && f->mod <= 'Z')
        s->hsx_mod = (uint8_t)f->mod;   /* M17: the module (SETUP's MOD cycles) */
    if (f->nxdn_tg)
        s->hsx_tg = f->nxdn_tg;         /* NXDN: 1 to 65535, a group call's (as typing it) */
    return 0;
}

static uint32_t get32(const uint8_t *b)
{
    return (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24;
}

const char *dvdir_pick_check(const uint8_t *data, uint32_t n)
{
    uint32_t count;

    if (!data || n < HEAD_LEN + TAIL_LEN)
        return "too short";
    if (memcmp(data, "SBDV", 4))
        return "not a DVDIR.BIN";
    if (data[4] != 1)
        return "a newer format: update ShackBox or rebuild it";
    count = get32(data + 12);
    if (count > (n - HEAD_LEN - TAIL_LEN) / REC_LEN || HEAD_LEN + count * REC_LEN + TAIL_LEN > n)
        return "cut short (copy it again)";
    return 0;
}

int dvdir_pick_dvref(const uint8_t *data, uint32_t n)
{
    return data && n >= HEAD_LEN && !memcmp(data, "SBDV", 4) && (data[5] & DVDIR_FLAG_DVREF) != 0;
}

void dvdir_pick_age(uint32_t built_unix, uint32_t now_unix, char *out, int size)
{
    uint32_t a;

    if (!built_unix || !now_unix || now_unix < built_unix) {
        format(out, size, "?");
        return;
    }
    a = now_unix - built_unix;
    if (a < 3600)
        format(out, size, "%lu min", (unsigned long)(a / 60));
    else if (a < 2 * 86400)
        format(out, size, "%lu h", (unsigned long)(a / 3600));
    else
        format(out, size, "%lu d", (unsigned long)(a / 86400));
}

int dvdir_pick_is_number(const char *q)
{
    int n = 0;

    for (; q[n]; n++)
        if (q[n] < '0' || q[n] > '9')
            return 0;
    return n >= 1 && n <= 10;
}

void dvdir_pick_query(char *out, int cap, const char *q)
{
    int n = 0;

    if (!out || cap <= 0)
        return;
    while (q && q[n] && n < cap - 1)
        n++;
    if (q && q[n])                      /* cut: not inside a character */
        while (n > 0 && ((uint8_t)q[n] & 0xC0) == 0x80)
            n--;
    for (int i = 0; i < cap; i++)
        out[i] = i < n ? q[i] : 0;
}

int dvdir_pick_number_hit(uint32_t number, const char *q)
{
    char d[12];
    int n, m = (int)strlen(q);

    if (!number || !m)
        return 0;
    n = format(d, sizeof d, "%lu", (unsigned long)number);
    for (int i = 0; i + m <= n; i++)
        if (!memcmp(d + i, q, (unsigned)m))
            return 1;
    return 0;
}
