/* What ShackBox itself remembers of a station (stn_heard.c), for the
 * station page (stn_ui.h stn_ui_heard_from) when the page that opened it
 * says less: the RX HISTORY's last call of it, else the world map's; a
 * place it sent (the map's, not a prefix's guess). The GUI task. */
#ifndef STN_HEARD_H
#define STN_HEARD_H

#include "stn_text.h"

void stn_heard_fill(struct stn_open *o);

#endif
