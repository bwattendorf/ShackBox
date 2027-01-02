/* The network time's words (app/qso_ntp.h), a line each in the one text
 * STR_NTP_TEXTS: ShackBox's own table of texts is nearly full (lang.h). A
 * header alone, for the pages that have the language table. */
#ifndef NTP_TEXT_H
#define NTP_TEXT_H

#include "lang.h"
#include "lib.h"

enum ntp_text {
    NTPT_AGE,                           /* "Network time, %u min old" */
    NTPT_AGE_SHORT,                     /* "NET %u min", where there is little room */
    NTPT_CHOOSE,                        /* no server chosen yet */
    NTPT_TYPE,                          /* the key: a server's name typed */
    NTPT_OFF,
    NTPT_SOON,                          /* ON, not asked yet */
    NTPT_NO_WIFI, NTPT_NO_NAME, NTPT_NO_ANSWER,
    NTPT_REFUSED,                       /* the server said not to ask (kiss of death) */
    NTPT_BAD,                           /* an answer that is not to be used */
    NTPT_CLOCKS,                        /* not good enough for the slots */
    NTPT_APART,                         /* "%s from the PC's time" */
};

/* line @i into @out */
static inline const char *ntp_text(enum ntp_text i, char *out, int size)
{
    const char *t = tr(STR_NTP_TEXTS);
    int n = 0;

    for (int k = (int)i; k > 0 && *t; t++)
        k -= *t == '\n';
    while (t[n] && t[n] != '\n' && n < size - 1) {
        out[n] = t[n];
        n++;
    }
    out[n] = 0;
    return out;
}

/* "Network time, 12 min old", or (@brief) "NET 12 min" */
static inline void ntp_words(char *t, int size, int brief, unsigned min)
{
    char f[64];

    format(t, size, ntp_text(brief ? NTPT_AGE_SHORT : NTPT_AGE, f, sizeof f), min);
}

#endif
