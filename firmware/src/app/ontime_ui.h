/* Whose time a page's slots run on, in words for the page, when it is not
 * the GPS's (rtos/ontime.h): FT8, WSPR, Scout, the satellites, POTA. A
 * header alone, for the pages that have the language table (lang.h). */
#ifndef ONTIME_UI_H
#define ONTIME_UI_H

#include "lang.h"
#include "lib.h"
#include "ntp_text.h"
#include "ontime.h"

/* the network's or the PC's time is in use: 1, and into @t "Network time, 12
 * min old" or "PC time, 12 min old" (@brief: "NET 12 min", "PC 12 min", where
 * there is little room); else 0 and "" */
static inline int ontime_pc_words(char *t, int size, int brief)
{
    struct ontime o;

    t[0] = 0;
    ontime_get(&o);
    if (o.src == ONTIME_NET) {
        ntp_words(t, size, brief, (unsigned)(o.age_s / 60));
        return 1;
    }
    if (o.src != ONTIME_PC)
        return 0;
    format(t, size, brief ? tr(STR_MENU_CLOCK_PC_SHORT) : tr(STR_MENU_CLOCK_PC), (unsigned)(o.age_s / 60));
    return 1;
}

/* no time, and the PC gave one that is too old for the slots by now: 1, and
 * into @t "PC time too old: send it again"; else 0, @t as it was */
static inline int ontime_old_words(char *t, int size)
{
    struct ontime o;

    if (ontime_get(&o) != ONTIME_NONE || !o.pc_old)
        return 0;
    format(t, size, "%s", tr(STR_MENU_CLOCK_PC_OLD));
    return 1;
}

#endif
