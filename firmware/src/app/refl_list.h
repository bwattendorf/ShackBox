/* The reflector host list: \SHACKBOX\CONFIG\REFLECT.CSV (sd_paths.h
 * REFL_FILE; one put in \IC-705 moves there at start), the operator's own
 * list of where reflectors are, because the old XRFnnn.xreflector.net
 * names no longer resolve (seen on the radio 2026-12-23). Pure: the text
 * in, no card, no heap, no static state (hs_card.c reads the file).
 *
 * One reflector a line:
 *     NAME,HOST[,PORT][,NETWORK]
 * NAME: up to REFL_NAME_MAX letters, digits, '-' or '_' ("XRF757",
 * "M17-M17"), matched case-insensitively. HOST: a name or IPv4, letters,
 * digits, '.', '-', up to DEXTRA_HOST_MAX. PORT: 1..65535, or empty for
 * the network's own. NETWORK: DEXTRA, DMR, YSF, M17, P25 or NXDN (any case), or
 * empty for any network; a third field that is a network's word (no
 * fourth) is the NETWORK ("REFLECTOR,ysf.example.net,YSF"). Spaces around
 * a field are dropped; a CR before the line's end is. A line starting
 * with '#' and an empty line are skipped; a first field "NAME" (a header
 * row) is too. Any other line that does not read is a bad line: skipped
 * and counted. The first line that fits wins. */
#ifndef REFL_LIST_H
#define REFL_LIST_H

#include <stdint.h>
#include "dextra.h"

#define REFL_NAME_MAX 16
#define REFL_LIST_MAX 8192              /* REFLECT.CSV read at most: bytes (~150 lines) */

struct refl_entry {
    char name[REFL_NAME_MAX + 1];       /* as written */
    char host[DEXTRA_HOST_MAX + 1];
    uint16_t port;                      /* 0: the network's own */
    int net;                            /* hs_core.h HSN_DEXTRA, HSN_DMR, HSN_YSF, HSN_M17, HSN_P25, HSN_NXDN; HSN_OFF: any */
};

/* one line (@n bytes, no '\n'): 1 an entry into @e, 0 a line to skip
 * (empty, '#', a header), -1 a bad line */
int refl_line(const char *line, int n, struct refl_entry *e);

/* @text (NUL-ended; 0 is no list): its entries and bad lines */
void refl_count(const char *text, int *entries, int *bad);

/* @name for network @net in @text: 0 and the first entry that fits
 * (its network @net or any) into @e, else -1 (also for an empty @name
 * or no @text) */
int refl_find(const char *text, const char *name, int net, struct refl_entry *e);

/* where a host came from (refl_pick) */
enum refl_from {
    REFL_NONE,                          /* nothing typed, the name not in the list */
    REFL_TYPED,                         /* the host as typed */
    REFL_LIST,                          /* the list's */
    REFL_OLD,                           /* (the caller's) DExtra's old xreflector.net name */
};

/* where the host came from, for the log and the console, into @out:
 * "from the list (REFLECT.CSV 3 reflectors, 1 bad line skipped)". @list:
 * REFL_READ_* (0 no list read, 1 read, 2 on the card but past
 * REFL_LIST_MAX bytes, so not read) */
enum { REFL_READ_NONE, REFL_READ_OK, REFL_READ_BIG };
void refl_from_text(int from, int list, int entries, int bad, char *out, int size);

/* The host to link to on network @net: @typed (the HOST or SERVER field
 * as saved) or the list's entry for @name.
 *  - DExtra: a typed HOST with a '.' (a host or IPv4) always wins; a
 *    bare name typed there ("XRF757") is looked up in the list (#93: a
 *    typed name finds its host), kept as typed if not in it; an empty
 *    HOST: @name (the REFL, "XRF757") looked up.
 *  - The others have no reflector-name field: a SERVER that is a bare
 *    name (no '.': "M17-M17", "REFLECTOR") is looked up in the list first
 *    (@name is not used); a SERVER with a '.' (a host or IPv4) always wins;
 *    a bare name not in the list is kept as typed.
 * The host into @host (@size), the list's port into *@port (0: the
 * network's own; 0 for a typed host). Returns enum refl_from. */
int refl_pick(const char *text, int net, const char *typed, const char *name, char *host, int size,
              uint16_t *port);

/* "DEXTRA", "DMR", "YSF", "M17", "P25", "NXDN", "" (any) */
const char *refl_net_word(int net);

#endif
