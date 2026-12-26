/* The hotspot's several links at once: see hs_multi.h */
#include "lib.h"
#include "hs_multi.h"
#include "hs_core.h"

int hs_links_count(const struct hs_links *ls)
{
    int i, n = 0;

    for (i = 0; i < HS_LINK_N; i++)
        if (ls->l[i].net != HSN_OFF)
            n++;
    return n;
}

int hs_links_linked(const struct hs_links *ls)
{
    int i, n = 0;

    for (i = 0; i < HS_LINK_N; i++)
        if (ls->l[i].net != HSN_OFF && ls->l[i].linked)
            n++;
    return n;
}

int hs_links_default(const struct hs_links *ls)
{
    int i;

    for (i = 0; i < HS_LINK_N; i++)
        if (ls->l[i].net != HSN_OFF && ls->l[i].is_default)
            return i;
    return -1;
}

/* how many decimal digits @v has (0 -> 1) */
static int digits(uint32_t v)
{
    int n = 1;

    while (v >= 10) {
        v /= 10;
        n++;
    }
    return n;
}

/* 1 if @tg's leading decimal digits are exactly @prefix (e.g. prefix 310
 * matches 31075, not 3100 if prefix has more digits than tg) */
static int prefix_match(uint32_t prefix, uint32_t tg)
{
    int pd = digits(prefix), td = digits(tg);
    uint32_t lead = tg;
    int i;

    if (!prefix || td < pd)
        return 0;
    for (i = 0; i < td - pd; i++)
        lead /= 10;
    return lead == prefix;
}

int hs_links_claims(const struct hs_links *ls, int mode, uint32_t tg)
{
    int i;

    if (mode != HSM_DMR || !tg)
        return -1;
    for (i = 0; i < HS_LINK_N; i++)
        if (ls->l[i].net == HSN_DMR && ls->l[i].tg == tg)
            return i;
    for (i = 0; i < HS_LINK_N; i++)
        if (ls->l[i].net == HSN_DMR && prefix_match(ls->l[i].tg_prefix, tg))
            return i;
    return -1;
}

int hs_links_route_rf(const struct hs_links *ls, int mode, uint32_t tg)
{
    int i, want_net = -1;

    /* the network family that carries @mode on its own (HSN_* -> HSM_*) */
    for (i = HSN_OFF + 1; i <= HSN_NXDN; i++)
        if (hs_net_voice(i, HS_TO_NET) == mode) {
            want_net = i;
            break;
        }

    /* 1. a DMR call with a talk group: the link it belongs to, or none */
    i = hs_links_claims(ls, mode, tg);
    if (i >= 0)
        return ls->l[i].linked ? i : -1;
    /* 2. a link whose network's own RF mode is @mode */
    if (want_net > HSN_OFF)
        for (i = 0; i < HS_LINK_N; i++)
            if (ls->l[i].net == want_net && ls->l[i].linked)
                return i;
    /* 3. the default link, if it is up */
    i = hs_links_default(ls);
    if (i >= 0 && ls->l[i].linked)
        return i;
    return -1;
}

void hs_multi_route(const struct hs_links *ls, int mode, uint32_t tg, int xcode,
                    struct hs_mroute *out)
{
    int link = hs_links_route_rf(ls, mode, tg), to_mode;

    out->link = (int8_t)link;
    out->claimed = -1;
    out->to_net = HSN_OFF;
    out->how = HSR_NONE;
    if (link < 0) {
        out->why = HSW_NO_NET;
        out->claimed = (int8_t)hs_links_claims(ls, mode, tg);
        return;
    }
    out->to_net = ls->l[link].net;
    to_mode = hs_net_voice(out->to_net, HS_TO_NET);
    if (to_mode < 0) {                  /* nothing goes to it yet (P25, NXDN: hs_core.h) */
        out->why = out->to_net == HSN_P25 || out->to_net == HSN_NXDN ? HSW_NOT_PROVEN : HSW_NO_NET;
        out->link = -1;
        out->to_net = HSN_OFF;
        return;
    }
    out->how = (uint8_t)hs_how_between(mode, to_mode);
    if (out->how == HSR_TRANSCODE && xcode != 1) {
        out->how = HSR_NONE;
        out->why = HSW_CODEC;
        return;
    }
    out->why = HSW_OK;
}

int hs_links_ok(const struct hs_links *ls)
{
    int i, j, defs = 0;

    for (i = 0; i < HS_LINK_N; i++) {
        const struct hs_mlink *a = &ls->l[i];

        if (a->net == HSN_OFF)
            continue;
        if (a->net > HSN_NXDN)
            return 0;
        if (a->is_default)
            defs++;
        if (a->tg_prefix && (digits(a->tg_prefix) > 7))
            return 0;
        for (j = i + 1; j < HS_LINK_N; j++) {
            const struct hs_mlink *b = &ls->l[j];

            if (b->net == HSN_DMR && a->net == HSN_DMR && a->tg && a->tg == b->tg)
                return 0;               /* two DMR links claiming the same talk group */
        }
    }
    return defs <= 1;
}

/* ------------------------------------------------------------ the one floor */

void hs_mfloor_init(struct hs_mfloor *f, uint32_t hang_ms)
{
    memset(f, 0, sizeof *f);
    f->link = -1;
    f->hang_ms = hang_ms;
}

int hs_mfloor_owner(struct hs_mfloor *f, uint32_t now, int *link)
{
    if (f->who != HS_MF_NONE &&
        (f->ended ? now - f->last_ms >= f->hang_ms : now - f->last_ms >= HS_MF_LOST_MS)) {
        f->who = HS_MF_NONE;
        f->link = -1;
        f->ended = 0;
    }
    if (link)
        *link = f->who == HS_MF_NET ? f->link : -1;
    return f->who;
}

/* the same owner (side and, for NET, the same link) */
static int same_owner(const struct hs_mfloor *f, int who, int link)
{
    return f->who == who && (who != HS_MF_NET || f->link == link);
}

int hs_mfloor_can(struct hs_mfloor *f, int who, int link, uint32_t now)
{
    int o = hs_mfloor_owner(f, now, 0);

    return o == HS_MF_NONE || (same_owner(f, who, link) && f->ended);
}

int hs_mfloor_take(struct hs_mfloor *f, int who, int link, uint32_t now)
{
    int o = hs_mfloor_owner(f, now, 0);

    if (who != HS_MF_RF && who != HS_MF_NET)
        return 0;
    if (who == HS_MF_NET && (link < 0 || link >= HS_LINK_N))
        return 0;
    if (o != HS_MF_NONE && !same_owner(f, who, link)) {
        f->refused++;              /* another side, or another net link: turned away */
        return 0;
    }
    if (o != HS_MF_NONE && !f->ended)  /* the same owner's call is still on */
        return 0;
    f->who = (uint8_t)who;
    f->link = (int8_t)(who == HS_MF_NET ? link : -1);
    f->ended = 0;
    f->last_ms = now;
    return 1;
}

void hs_mfloor_frame(struct hs_mfloor *f, int who, int link, uint32_t now)
{
    if (same_owner(f, who, link) && !f->ended)
        f->last_ms = now;
}

void hs_mfloor_end(struct hs_mfloor *f, int who, int link, uint32_t now)
{
    if (same_owner(f, who, link) && !f->ended) {
        f->ended = 1;
        f->last_ms = now;
    }
}

int hs_mfloor_net(struct hs_mfloor *f, struct hs_mrefused *r, int link, uint32_t stream, uint32_t now)
{
    if (link < 0 || link >= HS_LINK_N)
        return 0;
    if (r->on[link] && r->stream[link] == stream && now - r->at[link] < HS_MF_LOST_MS) {
        r->at[link] = now;
        return 0;                       /* the one refused, still going */
    }
    r->on[link] = 0;
    if (hs_mfloor_take(f, HS_MF_NET, link, now))
        return 1;
    r->on[link] = 1;
    r->stream[link] = stream;
    r->at[link] = now;
    return 0;
}

void hs_mrefused_end(struct hs_mrefused *r, int link)
{
    if (link >= 0 && link < HS_LINK_N)
        r->on[link] = 0;
}
