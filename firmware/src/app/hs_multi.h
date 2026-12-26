/* hs_multi.c: the hotspot linked to more than one network at once (up to
 * HS_LINK_N). Pure: no OS, radio, socket or screen. Two things it decides,
 * apart from the per-network link code (hbp.h, ysfnet.h, m17net.h,
 * dextra.h) and the task (hotspot.c):
 *
 *  1. The router (hs_links_route_rf): where a handheld's RF call goes, by
 *     its talk group or its mode, else the default link. It routes ONLY an
 *     RF-originated call; there is deliberately no net-to-net router, so a
 *     call from one network is never passed to another (no bridging, no
 *     loops).
 *  2. The one floor across every link (hs_mfloor): one call at a time,
 *     first come first served, then the hang time for the side that spoke.
 *     A second call, from the handheld or from another linked network, is
 *     refused while one is on, never queued.
 *
 * This keeps the existing single-network settings working: a single link is
 * just HS_LINK_N with one slot used. */
#ifndef HS_MULTI_H
#define HS_MULTI_H

#include <stdint.h>

#define HS_LINK_N 3

struct hs_mlink {
    uint8_t net;            /* hs_core.h HSN_*; HSN_OFF: the slot is unused */
    uint8_t linked;         /* 1: this link is up */
    uint8_t is_default;     /* 1: unmatched calls go here (at most one default) */
    uint32_t tg;            /* DMR link: its static talk group; 0 none */
    uint32_t tg_prefix;     /* DMR link: a handheld talk group whose leading
                             * decimal digits are these is routed here; 0 none */
};

struct hs_links {
    struct hs_mlink l[HS_LINK_N];
};

/* Which link a handheld RF call goes to, or -1 if none accepts it. @mode is
 * HSM_*; @tg is the DMR talk group (0 for a non-DMR call or none). The
 * rules, in order (the first match wins):
 *   1. a DMR call with a talk group: the DMR link whose tg == @tg, else the
 *      DMR link whose tg_prefix matches @tg's leading digits. That link is
 *      down: -1, never another one (there it is another talk group, with
 *      other people in it);
 *   and among the links that are up:
 *   2. a link whose network's own RF mode == @mode (a YSF handheld -> a YSF
 *      link, a DMR handheld -> a DMR link, ...);
 *   3. the default link.
 * The codec check (whether that link's network can carry @mode, and whether
 * XCODE is on) stays in hs_route_rf, called per chosen link by the task. */
int hs_links_route_rf(const struct hs_links *ls, int mode, uint32_t tg);
/* the link that rule 1 says a DMR call to @tg belongs to, up or not; -1 none */
int hs_links_claims(const struct hs_links *ls, int mode, uint32_t tg);

/* Part 3: the chosen link AND how the call travels there, for DV GW to show
 * "mode heard -> network used" and "converted" when transcoded. */
struct hs_mroute {
    int8_t link;            /* the link index, or -1 none accepts the call */
    uint8_t to_net;         /* that link's network (HSN_*) when link >= 0 */
    uint8_t how;            /* hs_core.h HSR_*: NONE when why != HSW_OK */
    uint8_t why;            /* hs_core.h HSW_* */
    int8_t claimed;         /* HSW_NO_NET: the link whose talk group it is, which is down; else -1 */
};
/* Pick the link (hs_links_route_rf) and decide how an RF call of HSM_*
 * @mode (DMR talk group @tg) reaches it: HSR_SAME / HSR_REFRAME, or
 * HSR_TRANSCODE only when @xcode is 1 (else HSW_CODEC). A P25 or NXDN
 * network is no destination while sending to it is not proven
 * (hs_net_voice(net, HS_TO_NET), hs_core.h): HSW_NOT_PROVEN, link -1. No
 * link accepts, or the one it belongs to is down (.claimed says which):
 * HSW_NO_NET, link -1. */
void hs_multi_route(const struct hs_links *ls, int mode, uint32_t tg, int xcode,
                    struct hs_mroute *out);

int hs_links_count(const struct hs_links *ls);    /* slots with net != HSN_OFF */
int hs_links_linked(const struct hs_links *ls);   /* slots that are up */
int hs_links_default(const struct hs_links *ls);   /* the default link index, or -1 */
/* 1 when the config is sane: at most one default, no two DMR links with the
 * same non-zero tg, every tg_prefix 1..7 decimal digits. */
int hs_links_ok(const struct hs_links *ls);

/* ------------------------------------------------------------ the one floor
 * One call at a time across every link. The owner is the RF side or one
 * network link; while it holds the floor (and for the hang time after its
 * call ends) every other taker is refused. */
#define HS_MF_LOST_MS 1500u

enum hs_mf_who { HS_MF_NONE, HS_MF_RF, HS_MF_NET };

struct hs_mfloor {
    uint8_t who;            /* HS_MF_* */
    int8_t link;            /* HS_MF_NET: which link index; else -1 */
    uint8_t ended;          /* the owner's call ended: the hang time runs */
    uint32_t last_ms;
    uint32_t hang_ms;
    uint32_t refused;       /* takers turned away while held */
};

void hs_mfloor_init(struct hs_mfloor *f, uint32_t hang_ms);
/* @who takes the floor at @now (HS_MF_NET names @link; HS_MF_RF ignores it,
 * pass -1). 1 taken, 0 refused (another owner, even another net link, holds
 * it, or its hang time has not run out, or the same owner's call is still
 * on). */
int hs_mfloor_take(struct hs_mfloor *f, int who, int link, uint32_t now);
/* 1 if that take would be granted now (nothing taken, nothing counted) */
int hs_mfloor_can(struct hs_mfloor *f, int who, int link, uint32_t now);
void hs_mfloor_frame(struct hs_mfloor *f, int who, int link, uint32_t now);
void hs_mfloor_end(struct hs_mfloor *f, int who, int link, uint32_t now);
/* HS_MF_*, the time passed; *link (if given) is the owning net link, or -1 */
int hs_mfloor_owner(struct hs_mfloor *f, uint32_t now, int *link);

/* A network call turned away stays turned away to its end: its frames go on
 * coming, and when the floor frees they must not begin it in the middle
 * (that would be a queue). One a link: the stream refused, until its end
 * or HS_MF_LOST_MS without a packet of it. */
struct hs_mrefused {
    uint8_t on[HS_LINK_N];
    uint32_t stream[HS_LINK_N];
    uint32_t at[HS_LINK_N];
};
/* a packet of stream @stream (0: the network has no numbers) on net link
 * @link, no call of that link on: 1 its call begins (the floor taken), 0
 * refused. Counted once a call. */
int hs_mfloor_net(struct hs_mfloor *f, struct hs_mrefused *r, int link, uint32_t stream, uint32_t now);
/* the network said that stream is over */
void hs_mrefused_end(struct hs_mrefused *r, int link);

#endif
