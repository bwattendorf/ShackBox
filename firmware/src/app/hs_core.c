/* The hotspot's core: see hs_core.h. */
#include "lib.h"
#include "call_rx.h"
#include "hs_core.h"

static const uint8_t codec_of[HSM_N] = {
    [HSM_DSTAR] = HSC_DSTAR, [HSM_DMR] = HSC_AMBE2, [HSM_YSF] = HSC_AMBE2,
    [HSM_P25] = HSC_IMBE, [HSM_NXDN] = HSC_AMBE2, [HSM_M17] = HSC_C2,
};

int hs_codec_of(int mode)
{
    return mode == HSM_FM ? HSC_PCM : mode >= 0 && mode < HSM_N ? codec_of[mode] : HSC_NONE;
}

const char *hs_mode_name(int mode)
{
    static const char *const n[HSM_N] = { "D-STAR", "DMR", "YSF", "P25", "NXDN", "M17" };

    return mode == HSM_FM ? "FM" : mode >= 0 && mode < HSM_N ? n[mode] : "?";
}

int hs_mode_of_call(int call_mode)
{
    switch (call_mode) {
    case CALL_DSTAR: return HSM_DSTAR;
    case CALL_DMR: return HSM_DMR;
    case CALL_YSF: return HSM_YSF;
    case CALL_P25: return HSM_P25;
    case CALL_M17: return HSM_M17;
    case CALL_NXDN48:
    case CALL_NXDN96: return HSM_NXDN;
    case HS_CALL_FM: return HSM_FM;
    }
    return -1;
}

int hs_call_mode(int mode)
{
    static const uint8_t m[HSM_N] = { CALL_DSTAR, CALL_DMR, CALL_YSF, CALL_P25, CALL_NXDN48, CALL_M17 };

    return mode >= 0 && mode < HSM_N ? m[mode] : -1;
}

int hs_net_mode(int net)
{
    switch (net) {
    case HSN_DMR: return HSM_DMR;
    case HSN_YSF: return HSM_YSF;
    case HSN_M17: return HSM_M17;
    case HSN_DEXTRA: return HSM_DSTAR;
    /* P25 and NXDN: hs_net_voice */
    }
    return -1;
}

/* open for P25 and NXDN, a bit a way (1 << HS_FROM_NET, 1 << HS_TO_NET) */
static volatile uint8_t open_p25 = 1 << HS_FROM_NET, open_nxdn;

int hs_net_voice(int net, int way)
{
    if (way != HS_FROM_NET && way != HS_TO_NET)
        return -1;
    if (net == HSN_P25)
        return open_p25 >> way & 1 ? HSM_P25 : -1;
    if (net == HSN_NXDN)
        return open_nxdn >> way & 1 ? HSM_NXDN : -1;
    return hs_net_mode(net);
}

void hs_net_proven(int net, int way, int ok)
{
    uint8_t bit;

    if (way != HS_FROM_NET && way != HS_TO_NET)
        return;
    bit = (uint8_t)(1 << way);
    if (net == HSN_P25)
        open_p25 = (uint8_t)(ok == 1 ? open_p25 | bit : open_p25 & ~bit);
    else if (net == HSN_NXDN && way == HS_FROM_NET)     /* (nothing makes its packets) */
        open_nxdn = (uint8_t)(ok == 1 ? open_nxdn | bit : open_nxdn & ~bit);
}

const char *hs_net_name(int net)
{
    switch (net) {
    case HSN_DMR: return "DMR (Homebrew)";
    case HSN_YSF: return "YSF reflector";
    case HSN_M17: return "M17 reflector";
    case HSN_DEXTRA: return "D-STAR DExtra";
    case HSN_P25: return "P25 reflector";
    case HSN_NXDN: return "NXDN reflector";
    }
    return "off";
}

const char *hs_why_text(int why)
{
    static const char *const t[HSW_N] = {
        [HSW_OK] = "",
        [HSW_OFF] = "hotspot off",
        [HSW_MODE_OFF] = "mode not on the hotspot",
        [HSW_NO_NET] = "no network linked",
        [HSW_RELAY_OFF] = "RELAY off: local only",
        [HSW_CODEC] = "other voice codec: XCODE off",
        [HSW_RF_TX_OFF] = "RF TX off: heard only",
        [HSW_TX_LOCKED] = "RF TX locked (bench check first)",
        [HSW_BAD_MODE] = "unknown mode",
        [HSW_NO_ID] = "no call or ID to send",
        [HSW_FLOOR] = "the other side has the channel",
        [HSW_XC_MEM] = "no memory to transcode",
        [HSW_XC_SLOW] = "transcoding too slow",
        [HSW_CRYPT] = "encrypted: not transcoded",
        [HSW_PRIV] = "encrypted: not passed on",
        [HSW_OFF_FREQ] = "the radio is not on the hotspot FREQ",
        [HSW_NOT_PROVEN] = "not proven on this network yet",
    };

    return why >= 0 && why < HSW_N ? t[why] : "?";
}

static struct hs_route route(int how, int why, int to)
{
    struct hs_route r = { (uint8_t)how, (uint8_t)why, (uint8_t)to };

    if (why != HSW_OK)
        r.how = HSR_NONE;
    return r;
}

/* how a call goes from @from to @to: same mode, same codec, or neither */
int hs_how_between(int from, int to)
{
    if (from == to)
        return HSR_SAME;
    if (hs_codec_of(from) == hs_codec_of(to))
        return HSR_REFRAME;
    return HSR_TRANSCODE;
}

static int how_between(int from, int to)
{
    return hs_how_between(from, to);
}

struct hs_route hs_route_rf(const struct hs_cfg *c, int mode, int linked)
{
    int to = hs_net_voice(c->net, HS_TO_NET), how;

    if (hs_codec_of(mode) == HSC_NONE)
        return route(HSR_NONE, HSW_BAD_MODE, 0);
    if (!c->on)
        return route(HSR_NONE, HSW_OFF, 0);
    if (!(c->rf_modes & HSM_BIT(mode)))
        return route(HSR_NONE, HSW_MODE_OFF, 0);
    if (to < 0 && linked && (c->net == HSN_P25 || c->net == HSN_NXDN))
        return route(HSR_NONE, HSW_NOT_PROVEN, 0);
    if (to < 0 || !linked)
        return route(HSR_NONE, HSW_NO_NET, 0);
    if (c->relay != 1)
        return route(HSR_NONE, HSW_RELAY_OFF, to);
    if (c->off_freq)
        return route(HSR_NONE, HSW_OFF_FREQ, to);
    how = how_between(mode, to);
    if (how == HSR_TRANSCODE && c->xcode != 1)  /* XCODE off: docs/HOTSPOT.md */
        return route(HSR_NONE, HSW_CODEC, to);
    return route(how, HSW_OK, to);
}

struct hs_route hs_route_net(const struct hs_cfg *c)
{
    int from = hs_net_voice(c->net, HS_FROM_NET), to = c->rf_tx_mode, how;

    if (!c->on)
        return route(HSR_NONE, HSW_OFF, 0);
    if (from < 0)
        return route(HSR_NONE, c->net == HSN_P25 || c->net == HSN_NXDN ? HSW_NOT_PROVEN : HSW_NO_NET, 0);
    if (hs_codec_of(to) == HSC_NONE || (to == HSM_FM && c->rf_auto))    /* FM (hs_fm_out.h): RF MODE FIXED only */
        return route(HSR_NONE, HSW_BAD_MODE, 0);
    if (c->rf_tx != 1)
        return route(HSR_NONE, HSW_RF_TX_OFF, to);
    if (!(c->rf_modes & HSM_BIT(to)))
        return route(HSR_NONE, HSW_MODE_OFF, to);
    how = to == HSM_FM ? HSR_TRANSCODE : how_between(from, to);
    if (how == HSR_TRANSCODE && c->xcode != 1)
        return route(HSR_NONE, HSW_CODEC, to);
    if (c->tx_unlocked != 1 || (to == HSM_FM && c->fm_unlocked != 1))   /* last: everything else said first */
        return route(HSR_NONE, HSW_TX_LOCKED, to);
    return route(how, HSW_OK, to);
}

/* ------------------------------------------------------------ the channel */

void hs_floor_init(struct hs_floor *f, uint32_t hang_ms)
{
    memset(f, 0, sizeof *f);
    f->hang_ms = hang_ms;
}

int hs_floor_owner(struct hs_floor *f, uint32_t now)
{
    if (f->side == HS_SIDE_NONE)
        return HS_SIDE_NONE;
    if (f->ended ? now - f->last_ms >= f->hang_ms : now - f->last_ms >= HS_FLOOR_LOST_MS) {
        f->side = HS_SIDE_NONE;
        f->ended = 0;
    }
    return f->side;
}

int hs_floor_take(struct hs_floor *f, int side, uint32_t now)
{
    int o = hs_floor_owner(f, now);

    if (side != HS_SIDE_RF && side != HS_SIDE_NET)
        return 0;
    if (o != HS_SIDE_NONE && o != side) {
        f->refused++;
        return 0;
    }
    if (o == side && !f->ended)         /* a second call on the same side while one runs */
        return 0;
    f->side = (uint8_t)side;
    f->ended = 0;
    f->last_ms = now;
    return 1;
}

void hs_floor_frame(struct hs_floor *f, int side, uint32_t now)
{
    if (f->side == side && !f->ended)
        f->last_ms = now;
}

void hs_floor_end(struct hs_floor *f, int side, uint32_t now)
{
    if (f->side == side && !f->ended) {
        f->ended = 1;
        f->last_ms = now;
    }
}

/* ------------------------------------------------------------ the calls heard */

void hs_heard_clear(struct hs_heard_list *l)
{
    memset(l, 0, sizeof *l);
}

static int same_station(const struct hs_heard *a, const struct hs_heard *b)
{
    if (a->side != b->side)
        return 0;
    if (a->call[0] && b->call[0])
        return !strcmp(a->call, b->call);
    return !a->call[0] && !b->call[0] && a->id && a->id == b->id;
}

int hs_heard_start(struct hs_heard_list *l, const struct hs_heard *who, uint32_t now_s)
{
    struct hs_heard e = *who, old;
    int i, found = -1;

    e.call[HS_CALL_LEN - 1] = 0;
    e.name[HS_NAME_LEN - 1] = 0;
    e.room[HS_ROOM_LEN - 1] = 0;
    for (i = 0; i < l->n; i++)
        if (same_station(&l->h[i], &e)) {
            found = i;
            break;
        }
    if (found >= 0) {
        old = l->h[found];
        if (e.pos_src == HSP_NONE || e.pos_src < old.pos_src) {
            e.pos_src = old.pos_src;    /* the better place it had stays */
            e.lat_e6 = old.lat_e6;
            e.lon_e6 = old.lon_e6;
        }
        if (!e.name[0])
            memcpy(e.name, old.name, sizeof e.name);
        memmove(&l->h[1], &l->h[0], (unsigned)found * sizeof l->h[0]);
    } else {
        int keep = l->n < HS_HEARD_N ? l->n : HS_HEARD_N - 1;

        memmove(&l->h[1], &l->h[0], (unsigned)keep * sizeof l->h[0]);
        l->n = keep + 1;
    }
    /* any other call still marked on is over now: one at a time */
    for (i = 1; i < l->n; i++)
        l->h[i].active = 0;
    e.active = 1;
    e.start_s = now_s;
    e.last_s = now_s;
    l->h[0] = e;
    l->seq++;
    return 0;
}

void hs_heard_touch(struct hs_heard_list *l, int active, uint32_t now_s)
{
    if (!l->n || !l->h[0].active)
        return;
    l->h[0].last_s = now_s;
    if (!active) {
        l->h[0].active = 0;
        l->seq++;
    }
}

int hs_heard_place(struct hs_heard_list *l, int i, int src, int32_t lat_e6, int32_t lon_e6)
{
    struct hs_heard *h;

    if (i < 0 || i >= l->n || src <= HSP_NONE || src > HSP_SENT)
        return 0;
    if (lat_e6 < -90000000 || lat_e6 > 90000000 || lon_e6 < -180000000 || lon_e6 > 180000000)
        return 0;
    h = &l->h[i];
    if (src < h->pos_src)
        return 0;
    h->pos_src = (uint8_t)src;
    h->lat_e6 = lat_e6;
    h->lon_e6 = lon_e6;
    l->seq++;
    return 1;
}

void hs_heard_label(const struct hs_heard *h, char *out, int size)
{
    if (h->call[0])
        format(out, size, "%s", h->call);
    else if (h->id)
        format(out, size, "ID %lu", (unsigned long)h->id);
    else
        format(out, size, "?");
}

/* ------------------------------------------------------------ the DMR IDs */

int hs_dmr_id_ok(uint32_t id)
{
    return id >= 1 && id <= 16776415u;
}

uint32_t hs_dmr_hotspot_id(uint32_t dmr_id, int essid)
{
    if (!hs_dmr_id_ok(dmr_id) || essid < 0 || essid > 99)
        return 0;
    return essid ? dmr_id * 100u + (uint32_t)essid : dmr_id;
}
