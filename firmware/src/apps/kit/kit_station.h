/* Who a callsign is, in a card app (kit_station.c): ShackBox's one station
 * look-up and its station page (docs/LOOKUPS.md, app/stn_ui.h), the same
 * facts from the same card files in the same order. One call:
 *
 *     kit_station_open("K1ABC");
 *
 * opens the page over the app's; EXIT, its return key or a touch outside
 * goes back to the app's page as it was. A row, a marker or a decoded text
 * opens it by touch as ShackBox's do:
 *
 *     stn_touch(row, STN_TAP, pick, i);     a tap that did nothing before
 *     stn_touch(row, STN_HOLD, pick, i);    a hold, where a tap does something
 *     stn_touch_text(label);                a tap on a call in a text
 *
 * An app asks for it with two lines:
 *
 *     .station = &kit_station,              in its app_def
 *     $(KIT_STATION_SRC)                    in its sources (apps/pages.mk;
 *                                           with its own screen, no kit
 *                                           page: $(KIT_STATION_OWN))
 *
 * It shows: it never tunes, never keys, writes nothing and reaches no
 * network. The card is read by the remote task, a part a turn. A call that
 * nothing is known of still opens, with what its prefix says and why each
 * source had nothing. The gui task, but where said. */
#ifndef KIT_STATION_H
#define KIT_STATION_H

#include "app_kit.h"
#include "stn_touch.h"

/* app_def.station */
struct kit_station_if {
    void (*card_turn)(void);            /* the remote task, every turn */
    int (*input)(const struct input_event *e);      /* 1 taken: the page is open, EXIT closed it */
};
extern const struct kit_station_if kit_station;

/* the station page on @call */
void kit_station_open(const char *call);
/* 1 while it is open */
int kit_station_is_open(void);

#endif
