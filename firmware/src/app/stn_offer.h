/* A callsign being typed (ui/entry.h): the name and state of the station,
 * offered beside it (stn_offer.c, ui_entry_offer). Never written for the
 * operator: it is a note, and ENT gives the page what was typed and no
 * more. The call is looked up once it has been left alone a moment, so
 * typing on asks nothing. The GUI task. */
#ifndef STN_OFFER_H
#define STN_OFFER_H

/* the keyboard's watch: @call as typed so far */
void stn_offer_call(const char *call);
/* the page's update: the look-up, and its answer to the keyboard */
void stn_offer_poll(void);

#endif
