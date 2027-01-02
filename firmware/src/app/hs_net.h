/* The hotspot's networks other than DExtra (hs_net.c): DMR Homebrew
 * (hbp.h), the YSF reflector (ysfnet.h) and the M17 reflector (m17net.h),
 * run by the hotspot task (hotspot.c) when SET's hotspot network
 * (settings hsx_net) is one of them. Receive only in this firmware:
 * a call on the network is played (the jitter buffer, hs_frame.h, to the
 * vocoder as the radio's own receiver's frames: codec 1 AMBE+2 for DMR and
 * YSF, codec 4 Codec 2 for M17, codec 3 IMBE for a P25 reflector; an NXDN
 * reflector's call only shown: where its voice is, is not published), shown on the call display and RX
 * HISTORY (call_rx_post), and kept in the heard list (hs_core.h) the
 * hotspot page and the CLOCK page's map show. Sent: the login and
 * keep-alives only. Nothing here keys the transmitter.
 *
 * The DMR password: from the settings into the link only (hbl), registered
 * with log.h's log_secret so no log line can carry it; never shown. */
#ifndef HS_NET_H
#define HS_NET_H

#include <stdint.h>
#include "hs_core.h"
#include "hs_multi.h"
#include "settings.h"

/* a network's call is shown and played for this long at most, then ended;
 * the rest of that stream is ignored until it stops, so one that never
 * ends shuts out neither the handheld nor the other networks */
#define HS_NET_CALL_MAX_MS (4 * 60 * 1000)
#define HS_NET_PKT_MAX 160              /* the longest datagram taken in (YSFD, 155) */
#define HS_NET_OUT_MAX 304              /* the longest sent (RPTC, 302) */

/* the network the settings ask for: HSN_DEXTRA (hsx_net 0, as DV GW was),
 * HSN_DMR, HSN_YSF, HSN_M17 */
int hs_net_of(const struct settings *s);
/* the protocol's own port */
uint16_t hs_net_port(int net);

/* the networks' state lent from the heap the first time (never freed):
 * 0, or -1 no room (the hotspot does not start) */
int hs_net_init(void);
/* Several networks at once (hs_multi.h): the link, 0..HS_LINK_N - 1, that
 * the calls below work on, until the next hs_net_select. 0 after
 * hs_net_init. hs_net_play and hs_net_active are of the one call on,
 * whichever link's. P25 and NXDN: on one link each (one session each in
 * the library; hs_nets.h refuses a second). */
void hs_net_select(int link);
/* the link whose call is on (heard or still playing out), -1 none */
int hs_net_call_link(void);
/* 1 it is @link's and has a voice for us (0: NXDN's, or an encrypted one: shown only, it holds up nobody) */
int hs_net_call_voice(int link);
/* the settings and LINK (@want) into the link of @net; our call @call.
 * "" and 0 into @why when it can go, else why not ("no DMR ID", ...) */
void hs_net_configure(int net, const struct settings *s, const char *call, int want, const char **why);
/* a datagram from the network */
void hs_net_datagram(const uint8_t *p, int n, uint32_t now);
/* a packet hs_net_step gave, before it is sent: hs_pass.h PWF_CARD or
 * PWF_TYPED when it is a login's digest of that password, not bound to a
 * server yet: it may go only once it is server *@srv's (hs_pass_sending);
 * else PWF_NONE */
int hs_net_pass_going(const uint8_t *p, int n, uint32_t *srv);
/* the time passing: a packet to send into @out (HS_NET_OUT_MAX), its
 * length, else 0. Call until 0. */
int hs_net_step(uint32_t now, int net_ok, uint8_t *out);
/* the frames due, to the vocoder, and the call display's messages */
void hs_net_play(uint32_t now);
/* switching off: the goodbye packet into @out, its length (0 none) */
int hs_net_close_now(uint8_t *out);
/* the link's state, for the page: 0 off, 1 linking, 2 linked, 3 waiting */
/* SETUP's NET is about to become @to, or (@moved) the reflector's host or
 * port changes on the same network: the running network's unlink in @out
 * (bytes; 0 none, or the same network and the same reflector), and it is
 * let go (the next hs_net_configure with want links again). The caller
 * sends it to the old reflector BEFORE the socket closes or moves to the
 * new host (seen on the radio 2026-12-23: the socket went first, "a packet
 * not queued", and the old reflector kept the link until its time-out; on
 * a new host the link stayed "linked" until 30 s of silence) */
int hs_net_leave(int to, int moved, uint8_t *out);
int hs_net_link(const char **why, uint32_t *retry_at);
/* the running network's keep-alives sent: DMR's pings, YSF's polls, M17's
 * pongs (it answers the reflector's PING); 0 for DExtra (dextra.c counts
 * its own) or none. The hotspot's status showed DExtra's count for every
 * network (seen on the radio 2026-12-23: 58 kept while M17 sent on). */
uint32_t hs_net_polls(void);
int hs_net_active(void);                /* a call is being played */
/* the heard list (any task: a copy) */
void hs_net_heard(struct hs_heard_list *out);
/* the same into one copy the UI task's pages share (the UI task only) */
const struct hs_heard_list *hs_net_heard_ui(void);
uint32_t hs_net_heard_seq(void);
int hs_net_gaps(void);                  /* hs_frame.h hsj_gaps of the call on, or the last one */
/* the network's own name of where we are linked ("TG 91", "ALL", "M17-XXX C") */
void hs_net_where(char *out, int size);

/* The hotspot's network -> RF path (hotspot.c, hs_air.h): told of each
 * network call (its caller's call or IDs; @priv a private DMR call), each
 * frame as it falls due (9 bytes; Codec 2 8 and the play byte; P25's IMBE
 * 11, hs_refl.h; only a call with a voice is told of at all) and its
 * end, after its last frame. frame() returns 1 when the frame went to the air (then not played
 * on the speaker). The hotspot task's own: set once. */
struct hs_net_hooks {
    void (*begin)(const char *call, uint32_t src, uint32_t dst, int priv);
    int (*frame)(const uint8_t *f);
    void (*end)(void);
    /* several networks: a call of stream @stream wants to begin on @link: 1
     * it may (the channel is its own), 0 turned away, to its end; and that
     * end. 0 pointers: one network, always */
    int (*may)(int link, uint32_t stream, uint32_t now);
    void (*refused_end)(int link);
    /* the network said its call is over (its last frames may still be due,
     * end() follows them): nothing begins for it any more */
    void (*over)(void);
    /* the call was found to be encrypted after it began: nothing of it that
     * is not sent yet may still go out (end() follows) */
    void (*cut)(void);
};
extern const struct hs_net_hooks *volatile hs_net_hooks;

#endif
