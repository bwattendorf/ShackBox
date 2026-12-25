/* The one station look-up every page asks (stn_card.c): who a call or an
 * ID is and where, from the card, by stn_look.h's rule. docs/LOOKUPS.md.
 *
 * A page asks with stn_ask() and draws what it gives: at once what the
 * station sent and what the call's prefix says, then each source's part as
 * it comes. The card is the remote task's: stn_ask() only leaves the
 * question (any task but the audio's), stn_card_poll() answers it, a
 * source or a few sectors a turn, so nothing else waits for it. Never
 * asked from the audio path: a call is decoded there, and looked up here.
 *
 * What it reads for one question: CODEPLUG.BIN's index (a few blocks,
 * however many people it has), IDS.BIN by the ID (ids.c), STATIONS.CSV,
 * LOOKUP.BIN and LOOKUP.CSV from one end to the other (small files), and
 * for the station page the logs. Only STN_KEEP answers are kept, and one
 * work area of about 4 KB is taken from the heap while there are questions.
 * Nothing here writes the card, reaches a network, tunes or keys. */
#ifndef STN_CARD_H
#define STN_CARD_H

#include "stn_look.h"

#define STN_KEEP       16               /* answers kept; the one not asked for longest goes */
#define STN_KEEP_MS    60000            /* a kept answer older than this is looked up again */
#define STN_LOG_FILES  64               /* POTA's logs: the newest so many are read */
#define STN_LOG_TAIL   (512u * 1024u)   /* a log's last so many bytes are read */

/* What is known of @q's station now, into @out, the look-up asked for if
 * it was not: 1 whole, 0 more to come. @logs, enum stn_ask_logs: the past
 * contacts too (a list does without); the station page's own also keeps the
 * saved online records for stn_saved(), and asks again when they are
 * another station's (the web page never takes them from it). */
enum stn_ask_logs { STN_ASK_LIST, STN_ASK_LOGS, STN_ASK_PAGE };
int stn_ask(const struct stn_q *q, int logs, struct stn_info *out);
/* the station page's: saved online record @n (0..) of the station last
 * asked for by STN_ASK_PAGE, QRZ's, HamQTH's, RadioID's, then aprs.fi's: 1, or 0 no
 * more (or @q is not that station) */
#define STN_SAVED_N 4
struct sbx_lookup_rec;
int stn_saved(const struct stn_q *q, int n, struct sbx_lookup_rec *out);
/* the kept answers thrown away (a file on the card changed) */
void stn_forget(void);

/* the remote task, every turn */
void stn_card_poll(void);

/* for the console's "stn": questions answered, sectors read for the last */
void stn_card_report(void);

/* stn_cp.c, the remote task: @i's station in the code plug, by @q's ID or
 * its call: STN_ST_*. The code plug's reader is app/cp_card.c's; a build
 * without it says STN_ST_NOBUILD. */
int stn_cp_look(struct stn_info *i, const struct stn_q *q);

#endif
