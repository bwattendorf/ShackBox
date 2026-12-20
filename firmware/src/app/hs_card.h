/* The hotspot map's card files (hs_card.c), \SHACKBOX\CONFIG:
 * STATIONS.CSV, the operator's own list of where stations are, and
 * LOOKUP.CSV, the cache of online lookups (hs_pos.h). Read once when
 * asked (hs_card_request, any task) by the remote task, the card's owner
 * (hs_card_poll, main.c card_poll), into the heap; kept. Read only: this
 * firmware writes neither (no online lookup can run: hs_lookup.h, TLS). */
#ifndef HS_CARD_H
#define HS_CARD_H

#include "hs_pos.h"

#define HS_CARD_MAX 8192                /* STATIONS.CSV's longest: bytes */

void hs_card_request(void);
void hs_card_poll(void);
/* once read (else 0): STATIONS.CSV's text, NUL-ended; the cache */
const char *hs_card_stations(void);
const struct hs_cache *hs_card_cache(void);
/* HOTSPOT.TXT's DMR_PASSWORD (nt_core.h nt_card_pass), once read: the
 * DMR network's password in place of the one typed in DV GW SETUP; "" none
 * (or not read yet). Never logged or shown; hs_net_configure registers it
 * with log_secret when it takes it. Read with the map's files
 * (hs_card_request). */
const char *hs_card_dmr_pass(void);

#endif
