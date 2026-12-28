/* The station page's lists (GET /station/feed.json, docs/STATION_PAGE.md):
 * the digital voice call now and the last ones, the calls to you, what the
 * text modes and FT8 decoded, the logbook's newest and the POTA/SOTA spots,
 * with the NEEDED marks. The GUI task makes it once a second while a page
 * asks (its memory lent from the heap, given back 15 s after the last); the
 * Wi-Fi task copies it. Receives nothing, keys nothing, writes nothing. */
#ifndef STATION_FEED_H
#define STATION_FEED_H

#define STATION_JSON_MAX 8192

void station_feed_poll(void);           /* the GUI task, often */
/* the Wi-Fi task: the newest into @out; its length, 0 not made yet (ask
 * again), -1 no room */
int station_feed_get(char *out, int size);

#endif
