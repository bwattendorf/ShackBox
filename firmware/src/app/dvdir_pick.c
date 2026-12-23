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
        return e->kind == SBX_DV_XLX ? "XLX: the DMR link logs in to a DMR master only"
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
        format(f->port, sizeof f->port, "%d", e->port);
    return 0;
}

const char *dvdir_pick_apply(struct settings *s, const struct dvdir_fill *f)
{
    static struct settings t;           /* not on the stack: the struct is big */
    const char *why;

    if (f->dextra)
        return "DExtra: REFL and HOST";
    memcpy(&t, s, sizeof t);
    if ((why = hs_set_field(&t, HSF_SERVER, f->host)) != 0 || (why = hs_set_field(&t, HSF_PORT, f->port)) != 0) {
        memset(&t, 0, sizeof t);
        return why;
    }
    memcpy(s, &t, sizeof t);
    memset(&t, 0, sizeof t);            /* no copy of the password left */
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
