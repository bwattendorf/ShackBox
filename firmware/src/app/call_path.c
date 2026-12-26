/* The way a digital voice call was heard: see call_path.h. */
#include <string.h>
#include "call_path.h"
#include "qso_entry_logic.h"

void call_path_keep(struct call_entry *e, int shift, int net)
{
    e->flags &= (uint8_t)~(CALL_P_RPT | CALL_P_NET);
    e->flags |= (uint8_t)(CALL_P_KEPT | (shift ? CALL_P_RPT : 0) | (net ? CALL_P_NET : 0));
}

/* what a D-STAR header's repeater field says: 1 a repeater's callsign, -1
 * "DIRECT", 0 nothing (blank, or "*": not received) */
static int rpt_word(const char *t)
{
    int letter = 0, digit = 0;

    while (*t == ' ')
        t++;
    if (!strncmp(t, "DIRECT", 6))
        return -1;
    for (; *t; t++) {
        letter |= (*t >= 'A' && *t <= 'Z') || (*t >= 'a' && *t <= 'z');
        digit |= *t >= '0' && *t <= '9';
    }
    return letter && digit;
}

int call_path_of(const struct call_entry *e, int shift_now)
{
    int kept = (e->flags & CALL_P_KEPT) != 0;
    int rpt = kept ? (e->flags & CALL_P_RPT) != 0 : shift_now;

    if (e->mode == CALL_DSTAR) {
        int a = rpt_word(e->text[CALL_T_RPT1]), b = rpt_word(e->text[CALL_T_RPT2]);

        if (a > 0 || b > 0)
            rpt = 1;
        else if (a < 0 || b < 0)
            rpt = 0;
    }
    return qso_path_from_flags(rpt, kept && e->flags & CALL_P_NET, 0);
}
