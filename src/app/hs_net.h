/* The hotspot's networks other than DExtra (hs_net.c): DMR Homebrew
 * (hbp.h), the YSF reflector (ysfnet.h) and the M17 reflector (m17net.h),
 * run by the hotspot task (hotspot.c) when SET's hotspot network
 * (settings hsx_net) is one of them. Receive only in this firmware:
 * a call on the network is played (the jitter buffer, hs_frame.h, to the
 * vocoder as the radio's own receiver's frames: codec 1 AMBE+2 for DMR and
 * YSF, codec 4 Codec 2 for M17), shown on the call display and RX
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
#include "settings.h"

#define HS_NET_PKT_MAX 160              /* the longest datagram taken in (YSFD, 155) */
#define HS_NET_OUT_MAX 304              /* the longest sent (RPTC, 302) */

/* the network the settings ask for: HSN_DEXTRA (hsx_net 0, as DV GW was),
 * HSN_DMR, HSN_YSF, HSN_M17 */
int hs_net_of(const struct settings *s);
/* the protocol's own port */
uint16_t hs_net_port(int net);

void hs_net_init(void);
/* the settings and LINK (@want) into the link of @net; our call @call.
 * "" and 0 into @why when it can go, else why not ("no DMR ID", ...) */
void hs_net_configure(int net, const struct settings *s, const char *call, int want, const char **why);
/* a datagram from the network */
void hs_net_datagram(const uint8_t *p, int n, uint32_t now);
/* the time passing: a packet to send into @out (HS_NET_OUT_MAX), its
 * length, else 0. Call until 0. */
int hs_net_step(uint32_t now, int net_ok, uint8_t *out);
/* the frames due, to the vocoder, and the call display's messages */
void hs_net_play(uint32_t now);
/* switching off: the goodbye packet into @out, its length (0 none) */
int hs_net_close_now(uint8_t *out);
/* the link's state, for the page: 0 off, 1 linking, 2 linked, 3 waiting */
int hs_net_link(const char **why, uint32_t *retry_at);
int hs_net_active(void);                /* a call is being played */
/* the heard list (any task: a copy) */
void hs_net_heard(struct hs_heard_list *out);
uint32_t hs_net_heard_seq(void);
/* the network's own name of where we are linked ("TG 91", "ALL", "M17-XXX C") */
void hs_net_where(char *out, int size);

#endif
