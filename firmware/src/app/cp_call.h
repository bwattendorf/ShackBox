/* Who is calling, from the code plug (cp_call.c; docs/CODEPLUG.md "On the
 * radio"): a heard station's callsign, name and place, and a heard talk
 * group's name, from CODEPLUG.BIN (cp_card.h).
 *
 * The order for a heard station: the code plug's own destinations (a
 * private contact of that ID), then its people (by DMR, NXDN or P25 ID; by
 * callsign for D-STAR, YSF and M17); what the call itself sends (the talker
 * alias, the callsign) is the caller's last word (call_ui.c). Without a
 * code plug that has people, IDS.BIN is asked as before (CPW_IDS).
 *
 * Never on the audio path: the GUI task asks (cp_call_get, cp_call_tg:
 * an answer kept, or the question queued), the remote task, the card's
 * owner, looks up at its next turn (cp_call_poll: a handful of block
 * reads), and a question not answered within CP_CALL_WAIT_MS is given up
 * on (as not found) so the line never waits on a busy card. */
#ifndef CP_CALL_H
#define CP_CALL_H

#include <stdint.h>

#define CP_CALL_N       8               /* answers kept (the oldest goes) */
#define CP_CALL_WAIT_MS 1500            /* a question's time-out */
#define CP_CALL_CALL    11              /* a callsign as kept: 10 and the NUL */

struct cp_who {
    char call[CP_CALL_CALL];            /* the callsign, or the contact's name */
    char name[25];                      /* the station's name ("" none) */
    char place[48];                     /* "city, state, country" ("" none) */
};

enum {
    CPW_IDS = -2,                       /* no code plug with people: ask IDS.BIN as before */
    CPW_WAIT = -1,                      /* asked: it comes a little later */
    CPW_NO = 0,                         /* not in the code plug (or the question timed out) */
    CPW_YES = 1,                        /* *out */
};

/* the GUI task: @mode (RADIO_*) caller @id (DMR, P25, NXDN) or @call
 * (D-STAR, YSF, M17: @id 0), CPW_* */
int cp_call_get(int mode, uint32_t id, const char *call, struct cp_who *out);
/* the GUI task: talk group @tg's name in @mode (RADIO_DMR, P25, NXDN):
 * 1 and @name (16 and the NUL), else 0 (not there, or asked) */
int cp_call_tg(int mode, uint32_t tg, char name[17]);

void cp_call_poll(void);                /* the remote task: the questions asked */

#endif
