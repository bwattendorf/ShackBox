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
    return s->hsx_net == HSN_DMR || s->hsx_net == HSN_YSF || s->hsx_net == HSN_M17 ? s->hsx_net : HSN_DEXTRA;
}

uint32_t dvdir_pick_mask(int net)
{
    switch (net) {
    case HSN_DMR: return SBX_DV_BIT(SBX_DV_DMR) | SBX_DV_BIT(SBX_DV_XLX);
    case HSN_YSF: return SBX_DV_BIT(SBX_DV_YSF);
    case HSN_M17: return SBX_DV_BIT(SBX_DV_M17);
    default:      return SBX_DV_BIT(SBX_DV_XRF);
    }
}

/* the one kind @net links to */
static int own_kind(int net)
{
    switch (net) {
    case HSN_DMR: return SBX_DV_DMR;
    case HSN_YSF: return SBX_DV_YSF;
    case HSN_M17: return SBX_DV_M17;
    default:      return SBX_DV_XRF;
    }
}

int dvdir_pick_ok(int net, int kind, int supported)
{
    return supported == 1 && kind == own_kind(net);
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
    if (!dvdir_pick_ok(net, e->kind, e->supported))
        return e->kind == SBX_DV_XLX ? "XLX: not on the DMR link yet"
                                     : "ShackBox cannot link this one yet";
    memcpy(host, e->host, sizeof host);
    host[sizeof host - 1] = 0;
    n = (int)strlen(host);
    if (!n)
        return "no host in the directory";
    if (n >= (int)sizeof f->host)
        return "host longer than SETUP's 39 characters: type it";
    if (own_kind(net) == SBX_DV_XRF) {
        char name[sizeof e->name];

        memcpy(name, e->name, sizeof name);
        name[sizeof name - 1] = 0;
        if (dextra_ref(name, r))
            return "not XRF and three digits";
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
    /* both checked first, so a refusal leaves @s as it was (no copy of
       the settings, with the password, is made) */
    if (!server_ok(f->host))
        return "host: letters, digits, '.', '-'";
    if (!port_ok(f->port))
        return "a port: 1 to 65535, or empty";
    if ((why = hs_set_field(s, HSF_SERVER, f->host)) != 0)
        return why;
    return hs_set_field(s, HSF_PORT, f->port);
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
