/* The hotspot map's card files (hs_card.c), \SHACKBOX\CONFIG:
 * STATIONS.CSV, the operator's own list of where stations are,
 * REFLECT.CSV, the hotspot's reflector host list (refl_list.h), and
 * LOOKUP.CSV, the cache of online lookups (hs_pos.h). Read once when
 * asked (hs_card_request, any task) by the remote task, the card's owner
 * (hs_card_poll, main.c card_poll), into the heap; kept. Read only: this
 * firmware writes neither (no online lookup can run: hs_lookup.h, TLS). */
#ifndef HS_CARD_H
#define HS_CARD_H

#include "hs_pos.h"
#include "hs_nets.h"

#define HS_CARD_MAX 8192                /* STATIONS.CSV's longest: bytes */

void hs_card_request(void);
void hs_card_poll(void);
/* once read (else 0): STATIONS.CSV's text, NUL-ended; the cache */
const char *hs_card_stations(void);
const struct hs_cache *hs_card_cache(void);
/* HOTSPOT.TXT's DMR_PASSWORD (nt_core.h nt_card_pass), once read: the
 * DMR password for @host alone (DMR_PASSWORD@host=), and the one of the
 * line without a server (hs_pass.h says which server that is for); 0 none
 * (or not read yet), "" a line that could not be taken. Never logged or
 * shown; hs_net_configure registers it with log_secret when it takes it.
 * Read with the map's files (hs_card_request). */
const char *hs_card_dmr_own(const char *host);
const char *hs_card_dmr_plain(void);
/* HOTSPOT.TXT's NET1= .. NET3= lines (hs_nets.h), once read: HS_LINK_N of
 * them; 0 none (or not read yet) */
const struct hs_xnet *hs_card_nets(void);
/* REFLECT.CSV (sd_paths.h REFL_FILE, refl_list.h), read with the map's
 * files (at most REFL_LIST_MAX bytes, into the heap, kept): its text,
 * NUL-ended, or 0 (not read yet, none, too big, or no heap room); its
 * entries and bad lines into *@entries, *@bad (either may be 0). Read
 * once a run: a list changed on the card is taken at the next start. */
const char *hs_card_refl(int *entries, int *bad);
/* 1 once read if REFLECT.CSV is on the card but past REFL_LIST_MAX bytes
 * (so hs_card_refl gave 0): said as "too big", not "none" (#107) */
int hs_card_refl_big(void);
/* 1 once the files are read (or found missing) */
int hs_card_done(void);

/* a server HOTSPOT.TXT has a password for with @word in its name; 0 none */
const char *hs_card_dmr_host(const char *word);
/* the GUI task: @host's DMR password into HOTSPOT.TXT (nt_core.h
 * nt_card_pass_put), the remote task writes it at its turn and it is used
 * from the next login on. 0 asked for, -1 not (one is being saved, too long) */
enum { HCP_NONE, HCP_BUSY, HCP_SAVED, HCP_FAILED };
int hs_card_pass_put(const char *host, const char *pass);
int hs_card_pass_state(void);

#endif
