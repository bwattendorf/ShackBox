/* What the world map plots: see world_feed.h */
#include "FreeRTOS.h"
#include "task.h"
#include "lvgl.h"
#include "aprs_rx.h"
#include "call_log.h"
#include "../modes/dstar.h"         /* (no -Imodes here: not the VFP's) */
#include "ft8_rx.h"
#include "ft8_view.h"
#include "hc_feed.h"
#include "ids.h"
#include "maiden.h"
#include "prefix.h"
#include "radio.h"
#include "settings.h"
#include "shackbox_hamclock.h"
#include "world_feed.h"
#include "hotspot.h"
#include "hs_card.h"
#include "hs_net.h"
#include "hs_pos.h"
#include "wspr_rx.h"

#define PENDING   4                     /* DMR / P25 IDs waiting for IDS.BIN */
#define PENDING_S 20                    /* given up after this long */

static struct wst_list list;
static struct world_dv dv[WORLD_DV_RECENT];
static int dv_n;
static uint32_t ft8_seen, wspr_seen, aprs_seen, dprs_seen, log_seq, log_at = 0xFFFFFFFFu;
static struct {
    uint32_t id, at_s;
    uint8_t mode;
} pending[PENDING];
static int n_pending;

uint32_t world_feed_now(void)
{
    return (uint32_t)(xTaskGetTickCount() / configTICK_RATE_HZ);
}

const struct wst_list *world_feed_list(void)
{
    return &list;
}

int world_feed_dv(int i, struct world_dv *out)
{
    if (i < 0 || i >= dv_n)
        return -1;
    *out = dv[i];
    return 0;
}

const char *world_feed_mode_name(int mode)
{
    switch (mode) {
    case CALL_DSTAR:  return "D-STAR";
    case CALL_DMR:    return "DMR";
    case CALL_YSF:    return "YSF";
    case CALL_P25:    return "P25";
    case CALL_M17:    return "M17";
    case CALL_NXDN48: case CALL_NXDN96: return "NXDN";
    default:          return "DV";
    }
}

static void copy(char *to, const char *from, int size)
{
    int n = 0;

    while (from[n] && n < size - 1) {
        to[n] = from[n];
        n++;
    }
    to[n] = 0;
}

/* @call (or "ID n") of @mode to the top of the recent list; placed by
 * its prefix on the map if @place */
static void dv_call(const char *call, int mode, int place, uint32_t now)
{
    int32_t lat, lon;
    struct world_dv d;

    copy(d.call, call, sizeof d.call);
    d.mode = (uint8_t)mode;
    d.at_s = now;
    d.placed = place && !prefix_pos(call, &lat, &lon) &&
               !wst_put(&list, call, lat, lon, WST_DV, 1, mode, now);
    if (d.placed) {                     /* the web page too: where the map has it */
        const struct wst *s = wst_find(&list, call);

        if (s)
            hc_feed_spot(call, SBX_HC_DV, s->approx ? SBX_HC_AT_PREFIX : SBX_HC_AT_POS, 0, s->lat_e6,
                         s->lon_e6, world_feed_mode_name(mode), 0, SBX_HC_NO_SNR);
    }
    for (int i = (dv_n < WORLD_DV_RECENT ? dv_n : WORLD_DV_RECENT - 1); i > 0; i--)
        dv[i] = dv[i - 1];
    dv[0] = d;
    if (dv_n < WORLD_DV_RECENT)
        dv_n++;
}

/* a call's text as sent, its spaces cut, "" if there is none */
static void trim_call(char *to, const char *from, int size)
{
    int n = 0;

    while (*from == ' ')
        from++;
    while (from[n] && from[n] != ' ' && n < size - 1) {
        to[n] = from[n];
        n++;
    }
    to[n] = 0;
}

static void ft8_poll(uint32_t now)
{
    uint32_t seq = ft8_rx_seq();
    if (seq - ft8_seen > FT8_LINES)
        ft8_seen = seq - FT8_LINES;
    for (; ft8_seen != seq; ft8_seen++) {
        struct ft8_line l;
        char call[WST_CALL], grid[5];
        int32_t lat, lon;

        if (ft8_rx_line(ft8_seen, &l) || ft8_msg_grid(l.text, grid) || ft8_sender(l.text, call, sizeof call))
            continue;
        if (!maiden_pos(grid, &lat, &lon)) {    /* JT65's with FT8's (the map has no JT65 of its own) */
            (void)wst_put(&list, call, lat, lon, l.mode == FT8_M_FT4 ? WST_FT4 : WST_FT8, 0, 0, now);
            hc_feed_spot(call, l.mode == FT8_M_FT4 ? SBX_HC_FT4 : SBX_HC_FT8, SBX_HC_AT_GRID, grid, 0, 0, 0,
                         l.dial_hz ? (l.dial_hz + l.hz) / 1000u : 0, l.snr_db);
        }
    }
}

static void wspr_poll(uint32_t now)
{
    uint32_t seq = wspr_rx_seq();

    if (seq - wspr_seen > WSPR_SPOTS)
        wspr_seen = seq - WSPR_SPOTS;
    for (; wspr_seen != seq; wspr_seen++) {
        struct wspr_spot s;
        int32_t lat, lon;

        if (!wspr_rx_spot(wspr_seen, &s) && !maiden_pos(s.grid, &lat, &lon)) {
            (void)wst_put(&list, s.call, lat, lon, WST_WSPR, 0, 0, now);
            hc_feed_spot(s.call, SBX_HC_WSPR, SBX_HC_AT_GRID, s.grid, 0, 0, 0,
                         s.dial_hz && s.freq_dhz >= 0 ? (s.dial_hz + (uint32_t)s.freq_dhz / 10u) / 1000u : 0,
                         s.snr_db);
        }
    }
}

static void aprs_poll(uint32_t now)
{
    uint32_t seq = aprs_rx_pos_seq();

    if (seq - aprs_seen > APRS_POS_N)
        aprs_seen = seq - APRS_POS_N;
    for (; aprs_seen != seq; aprs_seen++) {
        struct aprs_pos p;

        if (!aprs_rx_pos(aprs_seen, &p)) {
            (void)wst_put(&list, p.call, p.lat_e6, p.lon_e6, WST_APRS, 0, 0, now);
            /* heard on the receiver: the frequency it is tuned to */
            hc_feed_spot(p.call, SBX_HC_APRS, SBX_HC_AT_POS, 0, p.lat_e6, p.lon_e6, 0, radio.hz / 1000u,
                         SBX_HC_NO_SNR);
        }
    }
}

/* D-STAR callers' own positions (GPS-A / D-PRS, GPS mode NMEA: dstar.h):
 * on the map where they are, solid; the call at its end then only moves
 * their time on (wst_put keeps a real place over a prefix's). On screen
 * only: not written to the card, not given to the RX HISTORY. */
static void dprs_poll(uint32_t now)
{
    uint32_t seq = dstar_pos_seq();

    if (seq - dprs_seen > DSTAR_POS_N - 1)     /* the oldest kept may be being written over */
        dprs_seen = seq - (DSTAR_POS_N - 1);
    for (; dprs_seen != seq; dprs_seen++) {
        struct dprs_pos p;

        if (!dstar_pos_get(dprs_seen, &p)) {
            (void)wst_put(&list, p.call, p.lat_e6, p.lon_e6, WST_DV, 0, CALL_DSTAR, now);
            hc_feed_spot(p.call, SBX_HC_DV, SBX_HC_AT_POS, 0, p.lat_e6, p.lon_e6, "D-STAR", 0, SBX_HC_NO_SNR);
            aprs_rx_dstar(&p);          /* and on the APRS page */
        }
    }
}

/* the RX HISTORY's calls of this start that ended since the last look,
 * oldest first */
static void log_poll(uint32_t now)
{
    struct settings s;
    struct call_entry e;
    int n;

    if (call_log_seq() == log_seq)
        return;
    log_seq = call_log_seq();
    settings_get(&s);
    /* the calls newer than the last taken: the newest first in the log */
    for (n = 0; n < call_log_count() && call_log_get(n, &e); n++)
        if (e.start != s.starts || (log_at != 0xFFFFFFFFu && e.at_s <= log_at))
            break;
    for (int i = n - 1; i >= 0; i--) {
        char call[WST_CALL];

        if (!call_log_get(i, &e))
            continue;
        log_at = e.at_s;
        trim_call(call, e.text[CALL_T_SRC], sizeof call);
        if (call[0] && e.mode != CALL_DMR && e.mode != CALL_P25) {
            dv_call(call, e.mode, 1, now);
        } else if ((e.mode == CALL_DMR || e.mode == CALL_P25) && e.have_ids && e.src) {
            if (n_pending == PENDING) {         /* the oldest given up */
                for (int k = 1; k < PENDING; k++)
                    pending[k - 1] = pending[k];
                n_pending--;
            }
            pending[n_pending].id = e.src;
            pending[n_pending].mode = e.mode;
            pending[n_pending].at_s = now;
            n_pending++;
            ids_want(e.src);
        }
    }
}

/* the IDs looked up in IDS.BIN: their calls */
static void ids_poll_list(uint32_t now)
{
    int k = 0;

    for (int i = 0; i < n_pending; i++) {
        struct ids_info info;
        int r = ids_get(pending[i].id, &info);

        if (r < 0 && now - pending[i].at_s < PENDING_S) {
            pending[k++] = pending[i];  /* not looked up yet */
            continue;
        }
        if (r == 1 && info.callsign[0]) {
            char call[WST_CALL];

            trim_call(call, info.callsign, sizeof call);
            dv_call(call, pending[i].mode, 1, now);
        } else {                        /* not in IDS.BIN (or none): the ID alone, not placed */
            char t[WST_CALL];

            lv_snprintf(t, sizeof t, "ID %lu", (unsigned long)pending[i].id);
            dv_call(t, pending[i].mode, 0, now);
        }
    }
    n_pending = k;
}

/* the hotspot's line on the HamClock web page: running, its default
 * network's mode, talk group or room */
static void hs_to_web(int on)
{
    struct hotspot_nets n;
    char room[HC_ROOM] = "";

    hotspot_nets_get(&n);
    for (int i = 0; on && i < n.count && i < 3; i++) {
        const struct hotspot_net *l = &n.l[i];
        int mode = hs_net_mode(l->net);

        if (!l->is_default || mode < 0)
            continue;
        if (mode != HSM_DMR)            /* DMR's is its time slot */
            lv_snprintf(room, sizeof room, l->mod >= 'A' && l->mod <= 'Z' ? "%s %c" : "%s", l->ref, l->mod);
        hc_feed_hotspot(1, hs_mode_name(mode), l->tg, room);
        return;
    }
    hc_feed_hotspot(on, 0, 0, 0);
}

/* the hotspot's stations (hs_net.h, DMR / YSF / M17 networks): each heard
 * one placed best first (its own place, STATIONS.CSV, LOOKUP.CSV, its
 * prefix: hs_pos.h) with its talk group or room and RF or NET, fading by
 * its last word's age. Once the hotspot runs: the card files asked for
 * then (hs_card.h). */
static void hs_poll(void)
{
    static struct hs_heard_list h;
    static uint32_t seen, at;
    struct hs_status st;
    uint32_t now = world_feed_now();
    int web;

    if (now == at)
        return;
    at = now;
    hotspot_status(&st);
    web = hc_feed_lent();               /* a browser may be looking */
    if (web)
        hs_to_web(st.started && st.link_on);
    if (!st.started)
        return;
    hs_card_request();
    if (hs_net_heard_seq() == seen && now % 10)
        return;                         /* nothing new: again in 10 s for the card files */
    seen = hs_net_heard_seq();
    hs_net_heard(&h);
    hs_pos_fill(&h, hs_card_stations(), hs_card_cache());
    hs_pos_to_map(&h, &list);
    for (int i = web ? h.n - 1 : -1; i >= 0; i--) {     /* oldest first, as the map */
        const struct hs_heard *e = &h.h[i];

        if (e->call[0] && now - e->last_s < HC_EXPIRE_S)
            hc_feed_caller(e->call, hs_mode_name(e->mode), e->side == HS_SIDE_NET, e->group ? e->dst : 0, e->room,
                           e->pos_src == HSP_NONE ? SBX_HC_NO_PLACE :
                           e->pos_src == HSP_PREFIX ? SBX_HC_AT_PREFIX : SBX_HC_AT_POS, e->lat_e6, e->lon_e6,
                           e->last_s);
    }
}

void world_feed_poll(void)
{
    uint32_t now = world_feed_now();

    ft8_poll(now);
    wspr_poll(now);
    aprs_poll(now);
    dprs_poll(now);                     /* before the calls: a real place first */
    hs_poll();                          /* the hotspot's, before the RX HISTORY: a better place first */
    log_poll(now);
    ids_poll_list(now);
    wst_expire(&list, now);
    hc_feed_poll();                     /* the HamClock web page's head, its old stations off */
}
